#include "GribCropper.h"

#include <libaec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace {

typedef std::vector<unsigned char> Bytes;

const int64_t FULL_CIRCLE = 360000000;  // micro-degrees

//---------------------------------------------------------------------
// Big-endian helpers (GRIB2 signed integers use sign and magnitude)
//---------------------------------------------------------------------
uint32_t getU16(const unsigned char *p)
{
    return (uint32_t(p[0]) << 8) | p[1];
}

uint32_t getU32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16)
         | (uint32_t(p[2]) << 8) | p[3];
}

uint64_t getU64(const unsigned char *p)
{
    return (uint64_t(getU32(p)) << 32) | getU32(p + 4);
}

void putU32(unsigned char *p, uint32_t v)
{
    p[0] = (v >> 24) & 0xFF;
    p[1] = (v >> 16) & 0xFF;
    p[2] = (v >> 8) & 0xFF;
    p[3] = v & 0xFF;
}

void putU64(unsigned char *p, uint64_t v)
{
    putU32(p, uint32_t(v >> 32));
    putU32(p + 4, uint32_t(v & 0xFFFFFFFFu));
}

int64_t getS32(const unsigned char *p)
{
    uint32_t v = getU32(p);
    int64_t m = v & 0x7FFFFFFFu;
    return (v & 0x80000000u) ? -m : m;
}

void putS32(unsigned char *p, int64_t v)
{
    uint32_t m = uint32_t(v < 0 ? -v : v) & 0x7FFFFFFFu;
    if (v < 0)
        m |= 0x80000000u;
    putU32(p, m);
}

int getS16(const unsigned char *p)
{
    uint16_t v = uint16_t(getU16(p));
    int m = v & 0x7FFF;
    return (v & 0x8000) ? -m : m;
}

void putS16(unsigned char *p, int v)
{
    uint16_t m = uint16_t(v < 0 ? -v : v) & 0x7FFFu;
    if (v < 0)
        m |= 0x8000u;
    p[0] = (m >> 8) & 0xFF;
    p[1] = m & 0xFF;
}

int64_t wrap360(int64_t v)
{
    v %= FULL_CIRCLE;
    return v < 0 ? v + FULL_CIRCLE : v;
}

//---------------------------------------------------------------------
// Bit access
//---------------------------------------------------------------------
inline int getBit(const unsigned char *buf, uint64_t pos)
{
    return (buf[pos >> 3] >> (7 - (pos & 7))) & 1;
}

// Reads n bits (n <= 32); the buffer must have 8 bytes of padding.
inline uint32_t getBits(const unsigned char *buf, uint64_t pos, int n)
{
    if (n == 0)
        return 0;
    const unsigned char *p = buf + (pos >> 3);
    uint64_t w = 0;
    for (int k = 0; k < 5; k++)
        w = (w << 8) | p[k];
    int shift = 40 - int(pos & 7) - n;
    return uint32_t((w >> shift) & ((uint64_t(1) << n) - 1));
}

class BitWriter
{
public:
    explicit BitWriter(Bytes &out) : out(out), acc(0), nacc(0) {}
    void put(uint32_t v, int n)
    {
        for (int b = n - 1; b >= 0; b--) {
            acc = (acc << 1) | ((v >> b) & 1);
            if (++nacc == 8) {
                out.push_back(acc);
                acc = 0;
                nacc = 0;
            }
        }
    }
    void flush()
    {
        if (nacc > 0) {
            out.push_back(acc << (8 - nacc));
            acc = 0;
            nacc = 0;
        }
    }
private:
    Bytes &out;
    unsigned char acc;
    int nacc;
};

//---------------------------------------------------------------------
struct Area {
    int64_t west, east, south, north;  // micro-degrees, west <= east
};

struct Section {
    const unsigned char *p;
    size_t len;
};

void appendSection(Bytes &out, const unsigned char *p, size_t len)
{
    out.insert(out.end(), p, p + len);
}

void appendSection(Bytes &out, const Bytes &s)
{
    out.insert(out.end(), s.begin(), s.end());
}

// Sets the 4-byte section length at the start of s.
void setSectionLength(Bytes &s)
{
    putU32(s.data(), uint32_t(s.size()));
}

bool parseSections(const unsigned char *msg, size_t msgLen, Section sec[8])
{
    if (msgLen < 20 || memcmp(msg, "GRIB", 4) != 0 || msg[7] != 2)
        return false;
    for (int k = 0; k < 8; k++) {
        sec[k].p = nullptr;
        sec[k].len = 0;
    }
    size_t pos = 16;
    while (pos + 4 <= msgLen) {
        if (memcmp(msg + pos, "7777", 4) == 0)
            break;
        if (pos + 5 > msgLen)
            return false;
        size_t len = getU32(msg + pos);
        int num = msg[pos + 4];
        if (len < 5 || pos + len > msgLen || num < 1 || num > 7
                || sec[num].p != nullptr)
            return false;
        sec[num].p = msg + pos;
        sec[num].len = len;
        pos += len;
    }
    if (pos + 4 != msgLen || memcmp(msg + pos, "7777", 4) != 0)
        return false;
    for (int k = 1; k <= 7; k++) {
        if (k != 2 && sec[k].p == nullptr)
            return false;
    }
    return true;
}

bool unpackField(const Section sec[8], int64_t npts,
                 std::vector<double> &vals, std::vector<uint8_t> &valid)
{
    const unsigned char *s5 = sec[5].p;
    const unsigned char *s6 = sec[6].p;
    const unsigned char *s7 = sec[7].p;
    if (sec[5].len < 21 || sec[6].len < 6)
        return false;

    const int64_t ndpts = getU32(s5 + 5);
    const int drt = getU16(s5 + 9);
    const int nbits = s5[19];
    if (!(drt == 0 || (drt == 42 && sec[5].len >= 25)) || nbits > 32)
        return false;

    const int bmInd = s6[5];
    const bool hasBitmap = (bmInd == 0);
    if (!hasBitmap && bmInd != 255)
        return false;
    if (hasBitmap && uint64_t(sec[6].len - 6) * 8 < uint64_t(npts))
        return false;
    if (!hasBitmap && ndpts != npts)
        return false;

    std::vector<uint32_t> raw(size_t(ndpts), 0);
    if (nbits > 0 && ndpts > 0) {
        const size_t dataLen = sec[7].len - 5;
        if (drt == 0) {
            if (uint64_t(dataLen) * 8 < uint64_t(ndpts) * uint64_t(nbits))
                return false;
            Bytes data(s7 + 5, s7 + 5 + dataLen);
            data.resize(dataLen + 8, 0);
            for (int64_t j = 0; j < ndpts; j++)
                raw[size_t(j)] = getBits(data.data(), uint64_t(j) * nbits, nbits);
        } else {
            const unsigned int flags = s5[21];
            const unsigned int blockSize = s5[22];
            const unsigned int rsi = getU16(s5 + 23);
            const int bps = nbits <= 8 ? 1 : nbits <= 16 ? 2
                          : nbits <= 24 ? ((flags & AEC_DATA_3BYTE) ? 3 : 4) : 4;
            Bytes samples(size_t(ndpts) * bps);
            struct aec_stream strm;
            memset(&strm, 0, sizeof(strm));
            strm.flags = flags;
            strm.bits_per_sample = nbits;
            strm.block_size = blockSize;
            strm.rsi = rsi;
            strm.next_in = s7 + 5;
            strm.avail_in = dataLen;
            strm.next_out = samples.data();
            strm.avail_out = samples.size();
            if (aec_buffer_decode(&strm) != AEC_OK)
                return false;

            const bool msb = (flags & AEC_DATA_MSB) != 0;
            for (int64_t j = 0; j < ndpts; j++) {
                uint32_t v = 0;
                const unsigned char *sp = &samples[size_t(j) * bps];
                if (msb) {
                    for (int b = 0; b < bps; b++)
                        v = (v << 8) | sp[b];
                } else {
                    for (int b = bps - 1; b >= 0; b--)
                        v = (v << 8) | sp[b];
                }
                raw[size_t(j)] = v;
            }
        }
    }

    const uint32_t rBits = getU32(s5 + 11);
    float rFloat = 0;
    memcpy(&rFloat, &rBits, 4);
    const double R = double(rFloat);
    const double scaleE = std::ldexp(1.0, getS16(s5 + 15));
    const double scaleD = std::pow(10.0, -getS16(s5 + 17));

    vals.assign(size_t(npts), 0.0);
    valid.assign(size_t(npts), 0);
    if (!hasBitmap) {
        for (int64_t i = 0; i < npts; i++) {
            vals[size_t(i)] = (R + double(raw[size_t(i)]) * scaleE) * scaleD;
            valid[size_t(i)] = 1;
        }
    } else {
        const unsigned char *bitmap = s6 + 6;
        int64_t idx = 0;
        for (int64_t i = 0; i < npts; i++) {
            if (getBit(bitmap, uint64_t(i))) {
                if (idx >= ndpts)
                    return false;
                vals[size_t(i)] = (R + double(raw[size_t(idx++)]) * scaleE) * scaleD;
                valid[size_t(i)] = 1;
            }
        }
        if (idx != ndpts)
            return false;
    }
    return true;
}

bool readPdt8Hours(const unsigned char *s4, size_t len, uint32_t &startH, uint32_t &endH)
{
    if (len < 53 || getU16(s4 + 7) != 8)
        return false;
    uint32_t t = getU32(s4 + 18);
    if (s4[17] == 0)
        t /= 60;
    else if (s4[17] != 1)
        return false;
    uint32_t span = getU32(s4 + 49);
    if (s4[48] == 0)
        span /= 60;
    else if (s4[48] != 1)
        return false;
    startH = t;
    endH = t + span;
    return true;
}

//---------------------------------------------------------------------
// Crops one GRIB2 message. Returns false when the message must be kept
// unchanged (unsupported layout, no overlap, nothing to cut, ...).
//---------------------------------------------------------------------
bool cropMessage(const unsigned char *msg, size_t msgLen, const Area &area,
                 Bytes &out)
{
    // Sections 1 to 7, each one present at most once (one field)
    Section sec[8];
    if (!parseSections(msg, msgLen, sec))
        return false;

    //----- Section 3: regular lat/lon grid
    const unsigned char *s3 = sec[3].p;
    if (sec[3].len < 72 || s3[5] != 0 || s3[10] != 0 || getU16(s3 + 12) != 0)
        return false;
    uint32_t basicAngle = getU32(s3 + 38);
    if (basicAngle != 0 && basicAngle != 0xFFFFFFFFu)
        return false;
    int64_t npts = getU32(s3 + 6);
    int64_t ni = getU32(s3 + 30);
    int64_t nj = getU32(s3 + 34);
    int64_t la1 = getS32(s3 + 46);
    int64_t lo1 = getS32(s3 + 50);
    int64_t la2 = getS32(s3 + 55);
    int64_t lo2 = getS32(s3 + 59);
    int64_t di = getU32(s3 + 63);
    int scan = s3[71];
    if (ni < 2 || nj < 2 || ni * nj != npts || di <= 0)
        return false;
    if (!((scan == 0 && la1 > la2) || (scan == 64 && la1 < la2)))
        return false;

    int64_t latSpan = la2 - la1;  // signed
    int64_t dj = (latSpan < 0 ? -latSpan : latSpan) / (nj - 1);
    int64_t lonSpan = wrap360(lo2 - lo1);
    bool global = std::llabs(lonSpan + di - FULL_CIRCLE) <= di / 20;
    if (dj <= 0)
        return false;

    auto latOf = [&](int64_t r) { return la1 + latSpan * r / (nj - 1); };
    auto lonOf = [&](int64_t c) { return wrap360(lo1 + lonSpan * c / (ni - 1)); };

    //----- Rows: area plus one node of margin
    int64_t latMin = area.south - dj;
    int64_t latMax = area.north + dj;
    int64_t r0 = -1, r1 = -1;
    for (int64_t r = 0; r < nj; r++) {
        int64_t lat = latOf(r);
        if (lat >= latMin && lat <= latMax) {
            if (r0 < 0)
                r0 = r;
            r1 = r;
        }
    }
    if (r0 < 0)
        return false;
    int64_t nRows = r1 - r0 + 1;

    //----- Columns: area plus one node of margin, modulo 360 degrees
    int64_t lonStart = area.west - di;
    int64_t width = (area.east - area.west) + 2 * di;
    std::vector<char> sel(ni, 1);
    if (width < FULL_CIRCLE) {
        for (int64_t c = 0; c < ni; c++)
            sel[c] = wrap360(lonOf(c) - lonStart) <= width;
    }
    int64_t cStart = -1, nCols = 0;
    if (global) {
        for (int64_t c = 0; c < ni; c++)
            nCols += sel[c];
        if (nCols == ni) {
            cStart = 0;
        } else {
            for (int64_t c = 0; c < ni; c++) {
                if (sel[c] && !sel[(c + ni - 1) % ni]) {
                    cStart = c;
                    break;
                }
            }
        }
    } else {
        int64_t c0 = -1, c1 = -1;
        for (int64_t c = 0; c < ni; c++) {
            if (sel[c]) {
                if (c0 < 0)
                    c0 = c;
                c1 = c;
            }
        }
        if (c0 >= 0) {
            cStart = c0;
            nCols = c1 - c0 + 1;
        }
    }
    if (cStart < 0 || nCols < 2 || nRows < 2)
        return false;
    if (nCols == ni && nRows == nj)
        return false;  // nothing to cut
    std::vector<int64_t> cols(nCols);
    for (int64_t t = 0; t < nCols; t++)
        cols[t] = (cStart + t) % ni;

    //----- Section 5: simple (5.0) or CCSDS (5.42) packing
    const unsigned char *s5 = sec[5].p;
    if (sec[5].len < 21)
        return false;
    int64_t ndpts = getU32(s5 + 5);
    int drt = getU16(s5 + 9);
    int nbits = s5[19];
    if (!(drt == 0 || (drt == 42 && sec[5].len >= 25)) || nbits > 32)
        return false;

    //----- Section 6: bitmap present (0) or absent (255)
    const unsigned char *s6 = sec[6].p;
    if (sec[6].len < 6)
        return false;
    int bmInd = s6[5];
    bool hasBitmap = (bmInd == 0);
    if (!hasBitmap && bmInd != 255)
        return false;
    const unsigned char *bitmap = s6 + 6;
    if (hasBitmap && uint64_t(sec[6].len - 6) * 8 < uint64_t(npts))
        return false;
    if (!hasBitmap && ndpts != npts)
        return false;

    //----- Value index of each kept point, and the new bitmap
    std::vector<int64_t> picks;
    picks.reserve(size_t(nRows * nCols));
    Bytes newBitmap;
    BitWriter bmWriter(newBitmap);
    std::vector<int64_t> rowIdx(ni);
    int64_t count = 0;
    for (int64_t r = 0; r <= r1; r++) {
        const uint64_t base = uint64_t(r) * uint64_t(ni);
        for (int64_t c = 0; c < ni; c++) {
            if (!hasBitmap) {
                rowIdx[c] = int64_t(base) + c;
            } else if (getBit(bitmap, base + c)) {
                rowIdx[c] = count++;
            } else {
                rowIdx[c] = -1;
            }
        }
        if (r < r0)
            continue;
        for (int64_t t = 0; t < nCols; t++) {
            int64_t idx = rowIdx[cols[t]];
            if (hasBitmap)
                bmWriter.put(idx >= 0 ? 1 : 0, 1);
            if (idx >= 0)
                picks.push_back(idx);
        }
    }
    bmWriter.flush();
    if (hasBitmap) {
        // Count the remaining rows too, to check the value count
        for (int64_t k = int64_t(r1 + 1) * ni; k < npts; k++)
            count += getBit(bitmap, uint64_t(k));
        if (count != ndpts)
            return false;
    }
    if (picks.empty())
        return false;  // no data point in the area (land only)

    //----- Section 7: copy the packed integers of the kept points
    const unsigned char *s7 = sec[7].p;
    size_t dataLen = sec[7].len - 5;
    Bytes s7new(s7, s7 + 5);
    if (nbits > 0) {
        if (drt == 0) {
            if (uint64_t(dataLen) * 8 < uint64_t(ndpts) * uint64_t(nbits))
                return false;
            Bytes data(s7 + 5, s7 + 5 + dataLen);
            data.resize(dataLen + 8, 0);
            BitWriter w(s7new);
            for (int64_t idx : picks)
                w.put(getBits(data.data(), uint64_t(idx) * nbits, nbits), nbits);
            w.flush();
        } else {
            unsigned int flags = s5[21];
            unsigned int blockSize = s5[22];
            unsigned int rsi = getU16(s5 + 23);
            int bps = nbits <= 8 ? 1 : nbits <= 16 ? 2
                    : nbits <= 24 ? ((flags & AEC_DATA_3BYTE) ? 3 : 4) : 4;

            Bytes samples(size_t(ndpts) * bps);
            struct aec_stream strm;
            memset(&strm, 0, sizeof(strm));
            strm.flags = flags;
            strm.bits_per_sample = nbits;
            strm.block_size = blockSize;
            strm.rsi = rsi;
            strm.next_in = s7 + 5;
            strm.avail_in = dataLen;
            strm.next_out = samples.data();
            strm.avail_out = samples.size();
            if (aec_buffer_decode(&strm) != AEC_OK)
                return false;

            Bytes kept(picks.size() * bps);
            for (size_t k = 0; k < picks.size(); k++)
                memcpy(&kept[k * bps], &samples[size_t(picks[k]) * bps], bps);

            Bytes packed(kept.size() + kept.size() / 2 + 1024);
            memset(&strm, 0, sizeof(strm));
            strm.flags = flags;
            strm.bits_per_sample = nbits;
            strm.block_size = blockSize;
            strm.rsi = rsi;
            strm.next_in = kept.data();
            strm.avail_in = kept.size();
            strm.next_out = packed.data();
            strm.avail_out = packed.size();
            if (aec_buffer_encode(&strm) != AEC_OK)
                return false;
            s7new.insert(s7new.end(), packed.begin(),
                         packed.begin() + strm.total_out);
        }
    }
    setSectionLength(s7new);

    //----- New sections 3, 5 and 6
    Bytes s3new(s3, s3 + sec[3].len);
    putU32(&s3new[6], uint32_t(nRows * nCols));
    putU32(&s3new[30], uint32_t(nCols));
    putU32(&s3new[34], uint32_t(nRows));
    putS32(&s3new[46], latOf(r0));
    putS32(&s3new[50], lonOf(cols.front()));
    putS32(&s3new[55], latOf(r1));
    putS32(&s3new[59], lonOf(cols.back()));

    Bytes s5new(s5, s5 + sec[5].len);
    putU32(&s5new[5], uint32_t(picks.size()));

    Bytes s6new(s6, s6 + 6);
    if (hasBitmap)
        s6new.insert(s6new.end(), newBitmap.begin(), newBitmap.end());
    setSectionLength(s6new);

    //----- Assemble the message
    out.clear();
    appendSection(out, msg, 16);
    appendSection(out, sec[1].p, sec[1].len);
    if (sec[2].p)
        appendSection(out, sec[2].p, sec[2].len);
    appendSection(out, s3new);
    appendSection(out, sec[4].p, sec[4].len);
    appendSection(out, s5new);
    appendSection(out, s6new);
    appendSection(out, s7new);
    appendSection(out, reinterpret_cast<const unsigned char *>("7777"), 4);
    putU64(&out[8], out.size());
    return true;
}

}  // namespace

QByteArray GribCropper::cropToArea(const QByteArray &data,
                                   double west, double east,
                                   double south, double north)
{
    if (west > east)
        std::swap(west, east);
    if (south > north)
        std::swap(south, north);
    Area area;
    area.west = std::llround(west * 1e6);
    area.east = std::llround(east * 1e6);
    area.south = std::llround(south * 1e6);
    area.north = std::llround(north * 1e6);

    const unsigned char *p =
        reinterpret_cast<const unsigned char *>(data.constData());
    const size_t size = size_t(data.size());
    QByteArray result;
    size_t pos = 0;
    Bytes cropped;
    while (pos < size) {
        const size_t left = size - pos;
        uint64_t len = 0;
        if (left >= 16 && memcmp(p + pos, "GRIB", 4) == 0 && p[pos + 7] == 2)
            len = getU64(p + pos + 8);
        if (len < 20 || len > left) {
            // Not a GRIB2 message we can delimit: keep the rest as it is
            result.append(reinterpret_cast<const char *>(p + pos), int(left));
            break;
        }
        if (cropMessage(p + pos, size_t(len), area, cropped))
            result.append(reinterpret_cast<const char *>(cropped.data()),
                          int(cropped.size()));
        else
            result.append(reinterpret_cast<const char *>(p + pos), int(len));
        pos += size_t(len);
    }
    return result;
}

QByteArray GribCropper::mergeMax(const QVector<QByteArray> &messages)
{
    if (messages.isEmpty())
        return QByteArray();
    if (messages.size() == 1)
        return messages.first();

    Section secFirst[8], secLast[8];
    const unsigned char *firstPtr =
        reinterpret_cast<const unsigned char *>(messages.first().constData());
    const unsigned char *lastPtr =
        reinterpret_cast<const unsigned char *>(messages.last().constData());
    if (!parseSections(firstPtr, size_t(messages.first().size()), secFirst)
            || !parseSections(lastPtr, size_t(messages.last().size()), secLast))
        return QByteArray();

    if (secFirst[3].len < 10 || secLast[3].len < 10)
        return QByteArray();
    const int64_t npts = getU32(secLast[3].p + 6);
    if (npts <= 0 || int64_t(getU32(secFirst[3].p + 6)) != npts)
        return QByteArray();

    uint32_t startH = 0, tmpEnd = 0, tmpStart = 0, endH = 0;
    if (!readPdt8Hours(secFirst[4].p, secFirst[4].len, startH, tmpEnd)
            || !readPdt8Hours(secLast[4].p, secLast[4].len, tmpStart, endH))
        return QByteArray();

    std::vector<double> maxVals(size_t(npts), 0.0);
    std::vector<uint8_t> maxValid(size_t(npts), 0);
    int maxBits = 0;
    for (int k = 0; k < messages.size(); k++) {
        Section sec[8];
        const unsigned char *mp =
            reinterpret_cast<const unsigned char *>(messages[k].constData());
        if (!parseSections(mp, size_t(messages[k].size()), sec))
            return QByteArray();
        if (sec[3].len < 10 || int64_t(getU32(sec[3].p + 6)) != npts)
            return QByteArray();
        std::vector<double> vals;
        std::vector<uint8_t> valid;
        if (!unpackField(sec, npts, vals, valid))
            return QByteArray();
        maxBits = std::max(maxBits, int(sec[5].p[19]));
        for (int64_t i = 0; i < npts; i++) {
            if (!valid[size_t(i)])
                continue;
            if (!maxValid[size_t(i)] || vals[size_t(i)] > maxVals[size_t(i)]) {
                maxVals[size_t(i)] = vals[size_t(i)];
                maxValid[size_t(i)] = 1;
            }
        }
    }

    //----- Section 4: update statistical period to [startH, endH]
    Bytes s4new(secLast[4].p, secLast[4].p + secLast[4].len);
    s4new[17] = 1;  // hours
    putU32(&s4new[18], startH);
    s4new[48] = 1;  // hours
    putU32(&s4new[49], endH > startH ? endH - startH : 0);

    //----- Section 6: bitmap only if any point is missing
    std::vector<double> kept;
    kept.reserve(size_t(npts));
    bool allValid = true;
    for (int64_t i = 0; i < npts; i++) {
        if (maxValid[size_t(i)])
            kept.push_back(maxVals[size_t(i)]);
        else
            allValid = false;
    }
    if (kept.empty())
        return QByteArray();

    Bytes s6new(secLast[6].p, secLast[6].p + 6);
    if (allValid) {
        s6new[5] = 255;
    } else {
        s6new[5] = 0;
        Bytes bm;
        BitWriter bmWriter(bm);
        for (int64_t i = 0; i < npts; i++)
            bmWriter.put(maxValid[size_t(i)] ? 1 : 0, 1);
        bmWriter.flush();
        s6new.insert(s6new.end(), bm.begin(), bm.end());
    }
    setSectionLength(s6new);

    //----- Section 5 & Section 7: pack the merged maximum values
    const unsigned char *s5 = secLast[5].p;
    int drtOut = getU16(s5 + 9);
    int D = getS16(s5 + 17);
    int E = 0;
    int nbitsOut = 0;

    auto minmaxIt = std::minmax_element(kept.begin(), kept.end());
    const double vMin = *minmaxIt.first;
    const double vMax = *minmaxIt.second;
    float rFloat = float(vMin);

    Bytes s7new(secLast[7].p, secLast[7].p + 5);
    if (vMax <= vMin) {
        D = 0;
    } else {
        nbitsOut = maxBits > 0 ? maxBits : 16;
        const uint64_t maxInt = (nbitsOut == 32) ? 0xFFFFFFFFULL
                              : ((uint64_t(1) << nbitsOut) - 1ULL);
        const double scaleD = std::pow(10.0, D);
        const double vMinScaled = vMin * scaleD;
        rFloat = float(vMinScaled);
        if (double(rFloat) > vMinScaled)
            rFloat = std::nextafter(rFloat, -std::numeric_limits<float>::infinity());
        const double span = vMax * scaleD - double(rFloat);
        E = span > 0.0 ? int(std::ceil(std::log2(span / double(maxInt)))) : 0;
        if (E < -32767) E = -32767;
        if (E > 32767) E = 32767;
        const double invStep = std::ldexp(1.0, -E);

        std::vector<uint32_t> q(kept.size());
        for (size_t j = 0; j < kept.size(); j++) {
            double scaled = (kept[j] * scaleD - double(rFloat)) * invStep;
            long long iv = std::llround(scaled);
            if (iv < 0) iv = 0;
            if (uint64_t(iv) > maxInt) iv = static_cast<long long>(maxInt);
            q[j] = uint32_t(iv);
        }

        bool encoded = false;
        if (drtOut == 42 && secLast[5].len >= 25) {
            const unsigned int flags = s5[21];
            const unsigned int blockSize = s5[22];
            const unsigned int rsi = getU16(s5 + 23);
            const int bps = nbitsOut <= 8 ? 1 : nbitsOut <= 16 ? 2
                          : nbitsOut <= 24 ? ((flags & AEC_DATA_3BYTE) ? 3 : 4) : 4;
            const bool msb = (flags & AEC_DATA_MSB) != 0;
            Bytes samples(q.size() * bps);
            for (size_t j = 0; j < q.size(); j++) {
                uint32_t v = q[j];
                unsigned char *sp = &samples[j * bps];
                if (msb) {
                    for (int b = bps - 1; b >= 0; b--) {
                        sp[b] = v & 0xFF;
                        v >>= 8;
                    }
                } else {
                    for (int b = 0; b < bps; b++) {
                        sp[b] = v & 0xFF;
                        v >>= 8;
                    }
                }
            }
            Bytes packed(samples.size() + samples.size() / 2 + 1024);
            struct aec_stream strm;
            memset(&strm, 0, sizeof(strm));
            strm.flags = flags;
            strm.bits_per_sample = nbitsOut;
            strm.block_size = blockSize;
            strm.rsi = rsi;
            strm.next_in = samples.data();
            strm.avail_in = samples.size();
            strm.next_out = packed.data();
            strm.avail_out = packed.size();
            if (aec_buffer_encode(&strm) == AEC_OK) {
                s7new.insert(s7new.end(), packed.begin(),
                             packed.begin() + strm.total_out);
                encoded = true;
            } else {
                drtOut = 0;
            }
        }
        if (!encoded) {
            drtOut = 0;
            BitWriter w(s7new);
            for (uint32_t v : q)
                w.put(v, nbitsOut);
            w.flush();
        }
    }
    setSectionLength(s7new);

    Bytes s5new(s5, s5 + (drtOut == 42 ? secLast[5].len : 21));
    setSectionLength(s5new);
    putU32(&s5new[5], uint32_t(kept.size()));
    s5new[9] = uint8_t((drtOut >> 8) & 0xFF);
    s5new[10] = uint8_t(drtOut & 0xFF);
    uint32_t rBits = 0;
    memcpy(&rBits, &rFloat, 4);
    putU32(&s5new[11], rBits);
    putS16(&s5new[15], E);
    putS16(&s5new[17], D);
    s5new[19] = uint8_t(nbitsOut);

    //----- Assemble the merged message
    Bytes out;
    appendSection(out, lastPtr, 16);
    appendSection(out, secLast[1].p, secLast[1].len);
    if (secLast[2].p)
        appendSection(out, secLast[2].p, secLast[2].len);
    appendSection(out, secLast[3].p, secLast[3].len);
    appendSection(out, s4new);
    appendSection(out, s5new);
    appendSection(out, s6new);
    appendSection(out, s7new);
    appendSection(out, reinterpret_cast<const unsigned char *>("7777"), 4);
    putU64(&out[8], out.size());
    return QByteArray(reinterpret_cast<const char *>(out.data()), int(out.size()));
}
