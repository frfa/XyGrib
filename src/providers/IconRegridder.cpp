#include "IconRegridder.h"

#include <libaec.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

const double IconRegridder::EU_LAT0 = 29.5;
const double IconRegridder::EU_LON0 = -23.5;
const double IconRegridder::EU_D = 0.0625;
const int IconRegridder::EU_NJ = 657;
const int IconRegridder::EU_NI = 1377;
const double IconRegridder::GL_LAT0 = -90.0;
const double IconRegridder::GL_LON0 = -180.0;
const double IconRegridder::GL_D = 0.125;
const int IconRegridder::GL_NJ = 1441;
const int IconRegridder::GL_NI = 2880;

namespace {

typedef std::vector<unsigned char> Bytes;

const double DEG = 3.14159265358979323846 / 180.0;
const double MAX_DIST_DEG = 0.25;   // farther from every cell: missing
const double BUCKET_DEG = 0.25;     // size of the search buckets
const int K = 4;                    // neighbours per node

uint32_t getU16(const unsigned char *p) { return (uint32_t(p[0]) << 8) | p[1]; }
uint32_t getU32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
uint64_t getU64(const unsigned char *p) { return (uint64_t(getU32(p)) << 32) | getU32(p + 4); }
int getS16(const unsigned char *p)   // sign and magnitude
{
    int v = int(getU16(p));
    return (v & 0x8000) ? -(v & 0x7FFF) : v;
}
float getF32(const unsigned char *p)
{
    uint32_t u = getU32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
void putU16(unsigned char *p, uint32_t v) { p[0] = (v >> 8) & 0xFF; p[1] = v & 0xFF; }
void putU32(unsigned char *p, uint32_t v)
{
    p[0] = (v >> 24) & 0xFF; p[1] = (v >> 16) & 0xFF; p[2] = (v >> 8) & 0xFF; p[3] = v & 0xFF;
}
void putU64(unsigned char *p, uint64_t v) { putU32(p, uint32_t(v >> 32)); putU32(p + 4, uint32_t(v)); }
void putS32(unsigned char *p, int64_t v)
{
    uint32_t m = uint32_t(v < 0 ? -v : v) & 0x7FFFFFFFu;
    if (v < 0) m |= 0x80000000u;
    putU32(p, m);
}

inline uint32_t getBits(const unsigned char *buf, uint64_t pos, int n)
{
    // n <= 32; buf has 8 bytes of padding
    if (n == 0) return 0;
    const unsigned char *p = buf + (pos >> 3);
    uint64_t w = 0;
    for (int k = 0; k < 5; k++) w = (w << 8) | p[k];
    int shift = 40 - int(pos & 7) - n;
    return uint32_t((w >> shift) & ((uint64_t(1) << n) - 1));
}

class BitWriter
{
public:
    explicit BitWriter(Bytes &o) : out(o), acc(0), nacc(0) {}
    void put(uint32_t v, int n)
    {
        acc = (acc << n) | (n == 32 ? v : (v & ((uint64_t(1) << n) - 1)));
        nacc += n;
        while (nacc >= 8) {
            nacc -= 8;
            out.push_back((acc >> nacc) & 0xFF);
        }
    }
    void flush() { if (nacc > 0) { out.push_back((acc << (8 - nacc)) & 0xFF); nacc = 0; } acc = 0; }
private:
    Bytes &out;
    uint64_t acc;
    int nacc;
};

struct Sections {
    const unsigned char *p[8];
    size_t len[8];
};

// Sections 1..7 of a single-field message; false if not one.
bool splitSections(const unsigned char *msg, size_t msgLen, Sections &s)
{
    for (int k = 0; k < 8; k++) { s.p[k] = nullptr; s.len[k] = 0; }
    if (msgLen < 20 || memcmp(msg, "GRIB", 4) != 0 || msg[7] != 2)
        return false;
    size_t pos = 16;
    while (pos + 4 <= msgLen) {
        if (memcmp(msg + pos, "7777", 4) == 0) break;
        if (pos + 5 > msgLen) return false;
        size_t len = getU32(msg + pos);
        int num = msg[pos + 4];
        if (len < 5 || pos + len > msgLen || num < 1 || num > 7 || s.p[num])
            return false;
        s.p[num] = msg + pos;
        s.len[num] = len;
        pos += len;
    }
    if (pos + 4 != msgLen || memcmp(msg + pos, "7777", 4) != 0)
        return false;
    for (int k = 1; k <= 7; k++)
        if (k != 2 && !s.p[k]) return false;
    return true;
}

struct Packing {
    double R;
    int E, D, nbits;
};

}  // namespace

//---------------------------------------------------------------------
bool IconRegridder::decodeValues(const unsigned char *msg, size_t len,
                                 std::vector<double> &values, int *gridTemplate)
{
    Sections s;
    if (!splitSections(msg, len, s))
        return false;
    if (s.len[3] < 14 || s.len[5] < 21 || s.len[6] < 6)
        return false;
    int64_t npts = getU32(s.p[3] + 6);
    if (gridTemplate) *gridTemplate = int(getU16(s.p[3] + 12));

    const unsigned char *s5 = s.p[5];
    int64_t ndpts = getU32(s5 + 5);
    int drt = int(getU16(s5 + 9));
    Packing pk;
    pk.R = getF32(s5 + 11);
    pk.E = getS16(s5 + 15);
    pk.D = getS16(s5 + 17);
    pk.nbits = s5[19];
    if (!(drt == 0 || (drt == 42 && s.len[5] >= 25)) || pk.nbits > 32)
        return false;

    const unsigned char *s6 = s.p[6];
    int bmInd = s6[5];
    if (bmInd != 0 && bmInd != 255)
        return false;
    bool hasBitmap = bmInd == 0;
    if (hasBitmap && uint64_t(s.len[6] - 6) * 8 < uint64_t(npts))
        return false;
    if (!hasBitmap && ndpts != npts)
        return false;

    // Packed integers
    std::vector<uint32_t> X(size_t(ndpts), 0);
    const unsigned char *s7 = s.p[7];
    size_t dataLen = s.len[7] - 5;
    if (pk.nbits > 0) {
        if (drt == 0) {
            if (uint64_t(dataLen) * 8 < uint64_t(ndpts) * pk.nbits)
                return false;
            Bytes data(s7 + 5, s7 + 5 + dataLen);
            data.resize(dataLen + 8, 0);
            for (int64_t k = 0; k < ndpts; k++)
                X[k] = getBits(data.data(), uint64_t(k) * pk.nbits, pk.nbits);
        } else {
            unsigned int flags = s5[21];
            int bps = pk.nbits <= 8 ? 1 : pk.nbits <= 16 ? 2
                    : pk.nbits <= 24 ? ((flags & AEC_DATA_3BYTE) ? 3 : 4) : 4;
            Bytes samples(size_t(ndpts) * bps);
            struct aec_stream strm;
            memset(&strm, 0, sizeof(strm));
            strm.flags = flags;
            strm.bits_per_sample = pk.nbits;
            strm.block_size = s5[22];
            strm.rsi = getU16(s5 + 23);
            strm.next_in = s7 + 5;
            strm.avail_in = dataLen;
            strm.next_out = samples.data();
            strm.avail_out = samples.size();
            if (aec_buffer_decode(&strm) != AEC_OK)
                return false;
            bool msb = (flags & AEC_DATA_MSB) != 0;
            for (int64_t k = 0; k < ndpts; k++) {
                const unsigned char *q = &samples[size_t(k) * bps];
                uint32_t v = 0;
                for (int b = 0; b < bps; b++)
                    v |= uint32_t(q[msb ? b : bps - 1 - b]) << (8 * (bps - 1 - b));
                X[k] = v;
            }
        }
    }

    const double f2 = std::ldexp(1.0, pk.E);
    const double f10 = std::pow(10.0, -pk.D);
    values.assign(size_t(npts), std::numeric_limits<double>::quiet_NaN());
    int64_t k = 0;
    for (int64_t i = 0; i < npts; i++) {
        if (hasBitmap && !((s6[6 + (i >> 3)] >> (7 - (i & 7))) & 1))
            continue;
        if (k >= ndpts) return false;
        values[i] = (pk.R + double(X[k++]) * f2) * f10;
    }
    return k == ndpts;
}

//---------------------------------------------------------------------
IconRegridder::IconRegridder()
    : nCells(0), tLat0(0), tLon0(0), tDlat(0), tDlon(0), tNi(0), tNj(0)
{
}

bool IconRegridder::setGrid(const QByteArray &clatMsg, const QByteArray &clonMsg,
                            QString *error)
{
    auto fail = [&](const QString &e) { if (error) *error = e; nCells = 0; return false; };
    std::vector<double> la, lo;
    int t1 = -1, t2 = -1;
    if (!decodeValues(reinterpret_cast<const unsigned char *>(clatMsg.constData()),
                      size_t(clatMsg.size()), la, &t1)
            || !decodeValues(reinterpret_cast<const unsigned char *>(clonMsg.constData()),
                             size_t(clonMsg.size()), lo, &t2))
        return fail("cannot decode CLAT / CLON");
    if (la.size() != lo.size() || la.empty())
        return fail("CLAT and CLON differ in size");

    nCells = int(la.size());
    clat.assign(la.begin(), la.end());
    clon.assign(lo.begin(), lo.end());
    cx.resize(nCells); cy.resize(nCells); cz.resize(nCells);
    for (int i = 0; i < nCells; i++) {
        double phi = la[i] * DEG, lam = lo[i] * DEG;
        cx[i] = std::cos(phi) * std::cos(lam);
        cy[i] = std::cos(phi) * std::sin(lam);
        cz[i] = std::sin(phi);
    }
    if (tNi > 0) buildNeighbours();
    return true;
}

bool IconRegridder::setTarget(double lat0, double lon0, double dlat, double dlon,
                              int nj, int ni,
                              double west, double east, double south, double north)
{
    if (west > east) std::swap(west, east);
    if (south > north) std::swap(south, north);
    // area plus one node of margin, inside the grid
    int j0 = std::max(0, int(std::floor((south - lat0) / dlat)) - 1);
    int j1 = std::min(nj - 1, int(std::ceil((north - lat0) / dlat)) + 1);
    // longitudes of the area relative to the grid's first column
    double w = west, e = east;
    while (w < lon0 - 180) { w += 360; e += 360; }
    while (w >= lon0 + 180) { w -= 360; e -= 360; }
    int i0 = int(std::floor((w - lon0) / dlon)) - 1;
    int i1 = int(std::ceil((e - lon0) / dlon)) + 1;
    if (ni * dlon >= 360.0 - 1e-9) {
        // global grid: the area may cross the grid's first column
        if (i1 - i0 + 1 > ni) i1 = i0 + ni - 1;
    } else {
        i0 = std::max(0, i0);
        i1 = std::min(ni - 1, i1);
    }
    if (j1 - j0 < 1 || i1 - i0 < 1) {
        tNi = tNj = 0;
        return false;
    }
    tLat0 = lat0 + j0 * dlat;
    tLon0 = lon0 + i0 * dlon;
    tDlat = dlat;
    tDlon = dlon;
    tNj = j1 - j0 + 1;
    tNi = i1 - i0 + 1;
    if (nCells > 0) buildNeighbours();
    return true;
}

//---------------------------------------------------------------------
void IconRegridder::buildNeighbours()
{
    const int nbLat = int(std::ceil(180.0 / BUCKET_DEG));
    const int nbLon = int(std::ceil(360.0 / BUCKET_DEG));
    auto bLat = [&](double lat) {
        return std::min(nbLat - 1, std::max(0, int(std::floor((lat + 90.0) / BUCKET_DEG))));
    };
    auto bLon = [&](double lon) {
        double l = std::fmod(lon + 180.0, 360.0);
        if (l < 0) l += 360.0;
        return std::min(nbLon - 1, int(std::floor(l / BUCKET_DEG)));
    };

    // Cells by bucket (CSR)
    std::vector<int32_t> start(size_t(nbLat) * nbLon + 1, 0);
    std::vector<int32_t> bucketOf(nCells);
    for (int c = 0; c < nCells; c++) {
        bucketOf[c] = bLat(clat[c]) * nbLon + bLon(clon[c]);
        start[bucketOf[c] + 1]++;
    }
    for (size_t b = 1; b < start.size(); b++) start[b] += start[b - 1];
    std::vector<int32_t> fill(start.begin(), start.end() - 1);
    std::vector<int32_t> cells(nCells);
    for (int c = 0; c < nCells; c++) cells[fill[bucketOf[c]]++] = c;

    const double maxChord = 2.0 * std::sin(MAX_DIST_DEG * DEG / 2.0);
    const int maxRing = int(std::ceil(MAX_DIST_DEG / BUCKET_DEG)) + 1;
    const size_t nNodes = size_t(tNi) * tNj;
    nbIdx.assign(nNodes * K, -1);
    nbW.assign(nNodes * K, 0.0f);

    for (int j = 0; j < tNj; j++) {
        const double lat = tLat0 + j * tDlat;
        const double phi = lat * DEG;
        // longitude buckets needed to cover maxRing latitude buckets of
        // distance; near a pole the neighbours can be at any longitude
        int diMin, diMax;
        const double latEdge = std::fabs(lat) + (maxRing + 1) * BUCKET_DEG;
        int ringLon = nbLon;
        if (latEdge < 89.0)
            ringLon = int(std::ceil(maxRing / std::cos(latEdge * DEG)));
        if (2 * ringLon + 1 >= nbLon) {         // whole circle, each bucket once
            diMin = -(nbLon / 2);
            diMax = diMin + nbLon - 1;
        } else {
            diMin = -ringLon;
            diMax = ringLon;
        }
        const int bj = bLat(lat);
        for (int i = 0; i < tNi; i++) {
            const double lon = tLon0 + i * tDlon;
            const double lam = lon * DEG;
            const double px = std::cos(phi) * std::cos(lam), py = std::cos(phi) * std::sin(lam),
                         pz = std::sin(phi);
            const int bi = bLon(lon);
            double bestD[K];
            int bestC[K];
            for (int k = 0; k < K; k++) { bestD[k] = 1e9; bestC[k] = -1; }
            for (int dj = -maxRing; dj <= maxRing; dj++) {
                int rb = bj + dj;
                if (rb < 0 || rb >= nbLat) continue;
                for (int di = diMin; di <= diMax; di++) {
                    int cb = ((bi + di) % nbLon + nbLon) % nbLon;
                    size_t b = size_t(rb) * nbLon + cb;
                    for (int32_t q = start[b]; q < start[b + 1]; q++) {
                        int c = cells[q];
                        double dx = cx[c] - px, dy = cy[c] - py, dz = cz[c] - pz;
                        double d = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (d >= bestD[K - 1]) continue;
                        int k = K - 1;
                        while (k > 0 && bestD[k - 1] > d) {
                            bestD[k] = bestD[k - 1];
                            bestC[k] = bestC[k - 1];
                            k--;
                        }
                        bestD[k] = d;
                        bestC[k] = c;
                    }
                }
            }
            const size_t n = (size_t(j) * tNi + i) * K;
            if (bestC[0] < 0 || bestD[0] > maxChord)
                continue;   // outside the model domain
            if (bestD[0] < 1e-12) {
                nbIdx[n] = bestC[0];
                nbW[n] = 1.0f;
                continue;
            }
            for (int k = 0; k < K; k++) {
                if (bestC[k] < 0 || bestD[k] > maxChord) break;
                nbIdx[n + k] = bestC[k];
                nbW[n + k] = float(1.0 / (bestD[k] * bestD[k]));
            }
        }
    }
}

//---------------------------------------------------------------------
QByteArray IconRegridder::regrid(const QByteArray &data) const
{
    const unsigned char *p = reinterpret_cast<const unsigned char *>(data.constData());
    const size_t size = size_t(data.size());
    QByteArray result;
    size_t pos = 0;
    std::vector<double> v;
    while (pos < size) {
        const size_t left = size - pos;
        uint64_t len = 0;
        if (left >= 16 && memcmp(p + pos, "GRIB", 4) == 0 && p[pos + 7] == 2)
            len = getU64(p + pos + 8);
        if (len < 20 || len > left) {
            result.append(reinterpret_cast<const char *>(p + pos), int(left));
            break;
        }
        const unsigned char *msg = p + pos;
        pos += size_t(len);

        Sections s;
        int gt = -1;
        bool native = nCells > 0 && tNi > 0 && splitSections(msg, size_t(len), s)
                && s.len[3] >= 14 && getU16(s.p[3] + 12) == 101
                && int64_t(getU32(s.p[3] + 6)) == nCells;
        if (!native || !decodeValues(msg, size_t(len), v, &gt)) {
            result.append(reinterpret_cast<const char *>(msg), int(len));
            continue;
        }

        // Geopotential (0-3-4, m2/s2, DWD's FI) becomes geopotential height
        // (0-3-5, gpm), the parameter XyGrib displays and plots.
        const unsigned char *s4 = s.p[4];
        const int disc = msg[6];
        const int cat = s.len[4] >= 11 ? s4[9] : -1, num = s.len[4] >= 11 ? s4[10] : -1;
        const bool geopot = disc == 0 && cat == 3 && num == 4;
        const double G0 = 9.80665;
        if (geopot)
            for (double &x : v) x /= G0;

        // DWD's "undefined" markers: CIN_ML -999.9 (no CIN), HZEROCL -999
        // (no 0 deg C level). Missing, never averaged with real values.
        if (disc == 0 && ((cat == 7 && num == 7) || (cat == 3 && num == 6)))
            for (double &x : v)
                if (x <= -999.0) x = std::numeric_limits<double>::quiet_NaN();

        // Smooth state fields (temperature, dew point, relative humidity,
        // wind components, pressure, geopotential): inverse-distance mean of
        // the 4 nearest cells. Every other field (gusts, precipitation,
        // CAPE / CIN, cloud cover, snow, 0 deg C level ...): nearest cell,
        // which keeps the model's own values and extremes (the mean lowers
        // peaks by a few percent: gusts, precipitation, CAPE).
        const bool smooth = disc == 0
                && ((cat == 0 && (num == 0 || num == 6))
                    || (cat == 1 && num == 1)
                    || (cat == 2 && (num == 2 || num == 3))
                    || (cat == 3 && (num == 0 || num == 1 || num == 4 || num == 5)));

        // Interpolation
        const size_t nNodes = size_t(tNi) * tNj;
        std::vector<double> out(nNodes, std::numeric_limits<double>::quiet_NaN());
        bool anyMissing = false;
        for (size_t n = 0; n < nNodes; n++) {
            if (!smooth) {
                int c = nbIdx[n * K];          // neighbours are sorted: nearest first
                if (c >= 0 && !std::isnan(v[c])) out[n] = v[c];
                else anyMissing = true;
                continue;
            }
            double sw = 0, sv = 0;
            for (int k = 0; k < K; k++) {
                int c = nbIdx[n * K + k];
                if (c < 0) break;
                double x = v[c];
                if (std::isnan(x)) continue;
                sw += nbW[n * K + k];
                sv += nbW[n * K + k] * x;
            }
            if (sw > 0) out[n] = sv / sw;
            else anyMissing = true;
        }

        // Packing of the native message (template 5.0 and 5.42 share it)
        const unsigned char *s5 = s.p[5];
        float R = getF32(s5 + 11);
        int E = getS16(s5 + 15);
        const int D = getS16(s5 + 17);
        if (geopot) {
            // values / g0: reference value / g0, step 2^E / 8 (finer than
            // 2^E / g0, and the range / g0 still fits in the same bits)
            R = float(R / G0);
            E -= 3;
        }
        const int nbits = s5[19];
        const double maxX = nbits >= 32 ? 4294967295.0 : std::ldexp(1.0, nbits) - 1;

        Bytes bitmap, packed(5);
        BitWriter bw(bitmap), pw(packed);
        size_t nValues = 0;
        for (size_t n = 0; n < nNodes; n++) {
            bool ok = !std::isnan(out[n]);
            if (anyMissing) bw.put(ok ? 1 : 0, 1);
            if (!ok) continue;
            nValues++;
            if (nbits > 0) {
                double x = std::floor((out[n] * std::pow(10.0, D) - R) / std::ldexp(1.0, E) + 0.5);
                x = std::min(maxX, std::max(0.0, x));
                pw.put(uint32_t(x), nbits);
            }
        }
        bw.flush();
        pw.flush();

        // Section 3: regular lat/lon (template 3.0), south to north
        Bytes s3(72, 0);
        putU32(&s3[0], 72);
        s3[4] = 3;
        putU32(&s3[6], uint32_t(nNodes));
        putU16(&s3[12], 0);
        s3[14] = 6;                            // sphere, R = 6371229 m (ICON)
        for (int k = 15; k < 30; k++) s3[k] = 0;
        putU32(&s3[30], uint32_t(tNi));
        putU32(&s3[34], uint32_t(tNj));
        putU32(&s3[38], 0);                    // basic angle: micro-degrees
        putU32(&s3[42], 0xFFFFFFFFu);
        auto wrap = [](double lon) { double l = std::fmod(lon, 360.0); return l < 0 ? l + 360.0 : l; };
        putS32(&s3[46], std::llround(tLat0 * 1e6));
        putS32(&s3[50], std::llround(wrap(tLon0) * 1e6));
        s3[54] = 0x30;                         // increments given
        putS32(&s3[55], std::llround((tLat0 + (tNj - 1) * tDlat) * 1e6));
        putS32(&s3[59], std::llround(wrap(tLon0 + (tNi - 1) * tDlon) * 1e6));
        putU32(&s3[63], uint32_t(std::llround(tDlon * 1e6)));
        putU32(&s3[67], uint32_t(std::llround(tDlat * 1e6)));
        s3[71] = 64;                           // +i, +j (south to north)

        // Section 5: simple packing
        Bytes s5n(21, 0);
        putU32(&s5n[0], 21);
        s5n[4] = 5;
        putU32(&s5n[5], uint32_t(nValues));
        putU16(&s5n[9], 0);
        {
            uint32_t ru;
            memcpy(&ru, &R, 4);
            putU32(&s5n[11], ru);
            putU16(&s5n[15], E < 0 ? (0x8000u | uint32_t(-E)) : uint32_t(E));
            memcpy(&s5n[17], s5 + 17, 2);      // D unchanged
        }
        s5n[19] = uint8_t(nbits);
        s5n[20] = s5[20];

        // Section 6
        Bytes s6(6, 0);
        s6[4] = 6;
        s6[5] = anyMissing ? 0 : 255;
        if (anyMissing) s6.insert(s6.end(), bitmap.begin(), bitmap.end());
        putU32(&s6[0], uint32_t(s6.size()));

        // Section 7
        putU32(&packed[0], uint32_t(packed.size()));
        packed[4] = 7;

        Bytes m(msg, msg + 16);
        m.insert(m.end(), s.p[1], s.p[1] + s.len[1]);
        if (s.p[2]) m.insert(m.end(), s.p[2], s.p[2] + s.len[2]);
        m.insert(m.end(), s3.begin(), s3.end());
        size_t s4pos = m.size();
        m.insert(m.end(), s.p[4], s.p[4] + s.len[4]);
        if (geopot) m[s4pos + 10] = 5;         // geopotential height
        m.insert(m.end(), s5n.begin(), s5n.end());
        m.insert(m.end(), s6.begin(), s6.end());
        m.insert(m.end(), packed.begin(), packed.end());
        m.insert(m.end(), {'7', '7', '7', '7'});
        putU64(&m[8], m.size());
        result.append(reinterpret_cast<const char *>(m.data()), int(m.size()));
    }
    return result;
}
