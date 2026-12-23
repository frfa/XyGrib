/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "MeteoFranceProvider.h"
#include "GribCropper.h"
#include "Util.h"

#include <QNetworkReply>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <algorithm>
#include <cstring>

namespace {
const char *BASE_URL = "https://meteofrance-pnt.s3.rbx.io.cloud.ovh.net";
const int HEADER_BYTES = 512;       // sections 0 to 4 take about 200 bytes
const int MAX_TRIES = 3;

// Parameter as one number: discipline, category, number
constexpr int param(int discipline, int category, int number)
{
    return (discipline << 16) | (category << 8) | number;
}

constexpr int PARAM_GUST = param(0, 2, 22);

quint32 u32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | p[3];
}

// GRIB2 signed integers use sign and magnitude; micro-degrees
double degrees(const uchar *p)
{
    quint32 v = u32(p);
    double d = (v & 0x7FFFFFFFu) / 1e6;
    return (v & 0x80000000u) ? -d : d;
}
}

MeteoFranceProvider::MeteoFranceProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      maxHour(0),
      interval(3),
      runIndex(0),
      fileIndex(0),
      offset(0),
      current(),
      jumpFrom(0),
      jumpFraction(0),
      requestFrom(0),
      inWantedBlock(false),
      gustBucketEnd(-1),
      bytesDownloaded(0),
      state(LIST_RUNS),
      tries(0),
      lastFrom(-1),
      lastTo(-1)
{
}

MeteoFranceProvider::~MeteoFranceProvider()
{
    stop();
}

void MeteoFranceProvider::stop()
{
    AbstractGribProvider::stop();
    if (currentReply) currentReply->abort();
}

void MeteoFranceProvider::abort()
{
    stop();
}

//---------------------------------------------------------------------
// Sections 0 to 4 of the message that starts at data[at]
//---------------------------------------------------------------------
bool MeteoFranceProvider::parseHeader(const QByteArray &data, int at, Message &m)
{
    const uchar *base = reinterpret_cast<const uchar *>(data.constData());
    const int size = data.size();
    if (at < 0 || at + 21 > size || memcmp(base + at, "GRIB", 4) != 0 || base[at + 7] != 2)
        return false;
    // Section 1 (21 bytes) follows section 0
    if (u32(base + at + 8) != 0 || u32(base + at + 16) != 21 || base[at + 20] != 1)
        return false;
    m.length = u32(base + at + 12);
    if (m.length < 100) return false;
    const int discipline = base[at + 6];
    m.gridKnown = false;

    qint64 pos = at + 16;
    while (pos + 5 <= size) {
        const uchar *s = base + pos;
        const qint64 len = u32(s);
        const int num = s[4];
        if (len < 5 || pos + len > size) return false;
        if (num == 3 && len >= 72 && s[12] == 0 && s[13] == 0) {
            m.gridKnown = true;
            const double la1 = degrees(s + 46), la2 = degrees(s + 55);
            m.latMin = qMin(la1, la2);
            m.latMax = qMax(la1, la2);
            m.lonFirst = degrees(s + 50);
            m.lonLast = degrees(s + 59);
        }
        if (num == 4) {
            if (len < 34) return false;
            const int pdt = (s[7] << 8) | s[8];
            m.param = param(discipline, s[9], s[10]);
            const int unit = s[17];             // 0: minutes, 1: hours
            qint64 hour = u32(s + 18);
            if (unit == 0) hour /= 60;
            else if (unit != 1) return false;
            if (pdt == 8) {                     // add the accumulation length
                if (len < 53) return false;
                qint64 span = u32(s + 49);
                if (s[48] == 0) span /= 60;
                else if (s[48] != 1) return false;
                hour += span;
            }
            m.hour = int(hour);
            return true;
        }
        pos += len;
    }
    return false;
}

// Forecast hours in [from, to]: hourly up to +48 h, then every 3 h. It only
// sizes the requests, the block ends are found from the message headers.
int MeteoFranceProvider::countSteps(int from, int to)
{
    int n = 0;
    for (int h = from; h <= to; h++)
        if (h <= 48 || h % 3 == 0) n++;
    return n;
}

//---------------------------------------------------------------------
// Network: one request at a time
//---------------------------------------------------------------------
void MeteoFranceProvider::get(const QString &url, State next, qint64 from, qint64 to)
{
    state = next;
    lastUrl = url;
    lastFrom = from;
    lastTo = to;
    requestFrom = from;
    QNetworkRequest req = Util::makeNetworkRequest(url);
    if (from >= 0)
        req.setRawHeader("Range", QString("bytes=%1-%2").arg(from).arg(to).toLatin1());
    currentReply = networkManager->get(req);
    connect(currentReply.data(), &QNetworkReply::finished,
            this, &MeteoFranceProvider::slotReplyFinished);
}

void MeteoFranceProvider::slotReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (isAborted) return;

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool ranged = lastFrom >= 0;
    bool ok = reply->error() == QNetworkReply::NoError && status == (ranged ? 206 : 200);
    QByteArray body;
    if (ok) {
        body = reply->readAll();
        if (ranged && body.size() != lastTo - lastFrom + 1) ok = false;
    }
    if (!ok) {
        if (++tries >= MAX_TRIES || status == 404) {
            fail(tr("Météo-France download failed (HTTP %1): %2")
                     .arg(status).arg(reply->errorString()));
            return;
        }
        get(lastUrl, state, lastFrom, lastTo);
        return;
    }
    tries = 0;
    bytesDownloaded += body.size();

    switch (state) {
    case LIST_RUNS: {
        QXmlStreamReader xml(body);
        static const QRegularExpression re("^pnt/(\\d{4}-\\d{2}-\\d{2}T(\\d{2}):00:00Z)/$");
        QString cyc = requestParams.cycle.toLower();
        if (cyc == "last") cyc.clear();
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement
                    && xml.name() == QLatin1String("Prefix")) {
                const auto match = re.match(xml.readElementText());
                if (match.hasMatch()
                        && (cyc.isEmpty() || match.captured(2).toInt() == cyc.toInt()))
                    runs << match.captured(1);
            }
        }
        std::sort(runs.begin(), runs.end());
        std::reverse(runs.begin(), runs.end());
        runIndex = 0;
        listNextRun();
        break;
    }
    case LIST_FILES:
        readRunFiles(body);
        break;
    case HEADER: {
        Message m;
        if (!parseHeader(body, 0, m)) {
            fail(tr("Météo-France did not return GRIB data."));
            return;
        }
        handleMessage(m, body);
        break;
    }
    case JUMP:
        readJump(body);
        break;
    case MESSAGE:
        readMessage(body);
        break;
    }
}

//---------------------------------------------------------------------
// Start: the newest run whose files reach the last hour needed
//---------------------------------------------------------------------
void MeteoFranceProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    pendingHeader.clear();
    inWantedBlock = false;
    gustBucket.clear();
    gustBucketEnd = -1;
    gustPartial = false;
    accumulatedGribData.clear();
    runs.clear();
    bytesDownloaded = 0;
    tries = 0;

    baseUrl = openDataUrl();

    int modelMax = 102;
    if (params.atmModel.startsWith("Arome")) {
        modelDir = "arome/0025";
        modelMax = 51;
    }
    else if (params.atmModel == "Arpege-EU")
        modelDir = "arpege/01";
    else
        modelDir = "arpege/025";

    maxHour = qMin(params.days * 24, modelMax);
    interval = params.interval > 0 ? params.interval : 3;
    const bool fixedRun = !params.cycleDate.isEmpty();
    if (fixedRun && !params.forecastHours.isEmpty())
        maxHour = qMin(params.forecastHours.last(), modelMax);

    wantedParams.clear();
    if (params.pressure) wantedParams << param(0, 3, 1);        // MSL pressure
    if (params.GUSTsfc) wantedParams << param(0, 2, 22);
    if (params.wind) wantedParams << param(0, 2, 2) << param(0, 2, 3);
    if (params.temp) wantedParams << param(0, 0, 0);
    if (params.humid) wantedParams << param(0, 1, 1);
    if (params.cloud) wantedParams << param(0, 6, 1);
    if (params.rain) wantedParams << param(0, 1, 52);           // accumulated
    if (wantedParams.isEmpty())
        wantedParams << param(0, 3, 1) << param(0, 2, 2) << param(0, 2, 3);

    emit signalGribStartLoadData();
    emit signalGribSendMessage(tr("Météo-France: looking for the latest run..."));
    emit signalGribReadProgress(1, 0, 1);
    if (fixedRun) {
        runs << QString("%1-%2-%3T%4:00:00Z")
                .arg(params.cycleDate.left(4), params.cycleDate.mid(4, 2),
                     params.cycleDate.mid(6, 2), params.cycle);
        runIndex = 0;
        listNextRun();
        return;
    }
    listRuns();
}

QString MeteoFranceProvider::openDataUrl()
{
    QString url = Util::getSetting("meteoFranceOpenDataUrl", QString(BASE_URL)).toString();
    while (url.endsWith('/')) url.chop(1);
    return url;
}

QString MeteoFranceProvider::listingUrl(const QString &baseUrl, const QString &run,
                                        const QString &modelDir)
{
    return QString("%1/?list-type=2&prefix=pnt/%2/%3/SP1/").arg(baseUrl, run, modelDir);
}

void MeteoFranceProvider::listRuns()
{
    get(baseUrl + "/?list-type=2&prefix=pnt/&delimiter=/", LIST_RUNS);
}

void MeteoFranceProvider::listNextRun()
{
    if (runIndex >= runs.size() || runIndex >= 12) {
        fail(tr("No Météo-France run with the requested forecast range is available yet."));
        return;
    }
    run = runs[runIndex];
    get(listingUrl(baseUrl, run, modelDir), LIST_FILES);
}

QVector<MeteoFranceProvider::File> MeteoFranceProvider::parseListing(const QByteArray &data)
{
    static const QRegularExpression re("__(\\d{2,3})H(\\d{2,3})H__.*\\.grib2$");
    QXmlStreamReader xml(data);
    QVector<File> all;
    QString key;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if (xml.name() == QLatin1String("Key"))
            key = xml.readElementText();
        else if (xml.name() == QLatin1String("Size")) {
            const qint64 size = xml.readElementText().toLongLong();
            const auto match = re.match(key);
            if (match.hasMatch())
                all.append({ key, size, match.captured(1).toInt(), match.captured(2).toInt() });
        }
    }
    std::sort(all.begin(), all.end(),
              [](const File &a, const File &b) { return a.firstHour < b.firstHour; });
    return all;
}

bool MeteoFranceProvider::listingReaches(const QByteArray &xml, int hour)
{
    int reached = -1;
    for (const File &f : parseListing(xml)) {
        if (f.firstHour > hour) break;
        reached = f.lastHour;
    }
    return reached >= hour;
}

void MeteoFranceProvider::readRunFiles(const QByteArray &data)
{
    const QVector<File> all = parseListing(data);
    // The files of a run appear one by one
    files.clear();
    int reached = 0;
    for (const File &f : all) {
        if (f.firstHour > maxHour) break;
        files.append(f);
        reached = f.lastHour;
    }
    if (reached < maxHour) {
        runIndex++;
        listNextRun();
        return;
    }
    fileIndex = 0;
    startFile();
}

//---------------------------------------------------------------------
// One file: block after block
//---------------------------------------------------------------------
void MeteoFranceProvider::startFile()
{
    if (isAborted) return;
    if (fileIndex >= files.size()) {
        finishDownload();
        return;
    }
    pendingParams = wantedParams;
    pendingHeader.clear();
    inWantedBlock = false;
    readAt(0);
}

void MeteoFranceProvider::readAt(qint64 at)
{
    offset = at;
    const File &f = files[fileIndex];
    emit signalGribSendMessage(tr("Météo-France run %1: file %2/%3, %4 MB downloaded")
                                   .arg(run.left(13)).arg(fileIndex + 1).arg(files.size())
                                   .arg(bytesDownloaded / 1048576.0, 0, 'f', 1));
    emit signalGribReadProgress(1, int(1000 * fileIndex + 1000 * at / f.size),
                                1000 * files.size());
    get(baseUrl + "/" + f.key, HEADER, at, qMin(at + HEADER_BYTES, f.size) - 1);
}

bool MeteoFranceProvider::overlapsArea(const Message &m) const
{
    if (!m.gridKnown) return true;
    if (requestParams.y0 > m.latMax || requestParams.y1 < m.latMin) return false;
    double east = m.lonLast;
    while (east < m.lonFirst) east += 360;
    if (east - m.lonFirst > 359) return true;      // global
    for (int k = -720; k <= 720; k += 360)
        if (requestParams.x0 + k <= east && requestParams.x1 + k >= m.lonFirst) return true;
    return false;
}

// current message: the one at offset
void MeteoFranceProvider::handleMessage(const Message &m, const QByteArray &headerData)
{
    if (inWantedBlock && m.param != current.param) {
        endBlock(offset, &m, &headerData);      // the block ended before its last hour
        return;
    }
    current = m;
    if (!overlapsArea(m)) {
        fail(tr("The selected area is outside the domain of this model."));
        return;
    }
    if (pendingParams.contains(m.param)) {
        inWantedBlock = true;
        if (!isMessageWanted(m)) {
            advanceMessage();
        } else if (m.length <= headerData.size()) {
            if (processMessage(headerData.left(int(m.length))))
                advanceMessage();
        } else {
            pendingHeader = headerData;
            fetchMessage();
        }
    }
    else if (m.hour >= files[fileIndex].lastHour) {
        endBlock(offset + m.length);
    }
    else {
        jumpFraction = 0.9;
        jump();
    }
}

bool MeteoFranceProvider::isMessageWanted(const Message &m) const
{
    if (m.hour > maxHour)
        return false;
    // With a fixed run, keep only the listed hours (the waves have no +0 h)
    const auto listed = [this](int h) {
        return requestParams.cycleDate.isEmpty() || requestParams.forecastHours.contains(h);
    };
    if (m.param == PARAM_GUST && interval > 1) {
        if (m.hour <= 0)
            return false;
        const int bucketEnd = ((m.hour + interval - 1) / interval) * interval;
        return bucketEnd <= maxHour && listed(bucketEnd);
    }
    return m.hour % interval == 0 && listed(m.hour);
}

void MeteoFranceProvider::fetchMessage()
{
    const File &f = files[fileIndex];
    const qint64 from = offset + pendingHeader.size();
    const qint64 to = qMin(offset + current.length, f.size) - 1;
    get(baseUrl + "/" + f.key, MESSAGE, from, to);
}

void MeteoFranceProvider::readMessage(const QByteArray &data)
{
    QByteArray msg = pendingHeader;
    msg.append(data);
    pendingHeader.clear();
    if (msg.size() != current.length) {
        fail(tr("Unexpected data in a Météo-France file."));
        return;
    }
    if (processMessage(msg))
        advanceMessage();
}

bool MeteoFranceProvider::processMessage(const QByteArray &msg)
{
    const QByteArray cropped = GribCropper::cropToArea(msg,
            requestParams.x0, requestParams.x1, requestParams.y0, requestParams.y1);
    if (current.param == PARAM_GUST && interval > 1) {
        const int bucketEnd = ((current.hour + interval - 1) / interval) * interval;
        if (gustBucketEnd != bucketEnd && !flushGustBucket())
            return false;
        gustBucketEnd = bucketEnd;
        gustBucket.append(cropped);
        if (current.hour >= bucketEnd && !flushGustBucket())
            return false;
    } else {
        accumulatedGribData.append(cropped);
    }
    return true;
}

void MeteoFranceProvider::advanceMessage()
{
    offset += current.length;
    if (current.hour >= files[fileIndex].lastHour || offset >= files[fileIndex].size)
        endBlock(offset);
    else
        readAt(offset);
}

bool MeteoFranceProvider::flushGustBucket()
{
    if (!gustBucket.isEmpty()) {
        if (gustBucket.size() < interval)
            gustPartial = true;
        const QByteArray merged = GribCropper::mergeMax(gustBucket);
        gustBucket.clear();
        if (merged.isEmpty()) {
            gustBucketEnd = -1;
            fail(tr("Failed to merge Météo-France wind gust data."));
            return false;
        }
        accumulatedGribData.append(merged);
    }
    gustBucketEnd = -1;
    return true;
}

// The block is not wanted: look for a message near its end
void MeteoFranceProvider::jump()
{
    const File &f = files[fileIndex];
    const int after = countSteps(current.hour, f.lastHour) - 1;
    const int skip = int(after * jumpFraction) - 1;
    const qint64 target = offset + current.length * (skip + 1);
    const qint64 window = current.length + current.length / 2 + HEADER_BYTES;
    if (after < 3 || skip < 1 || target + HEADER_BYTES >= f.size) {
        readAt(offset + current.length);                 // walk
        return;
    }
    jumpFrom = offset;
    get(baseUrl + "/" + f.key, JUMP, target, qMin(target + window, f.size) - 1);
}

void MeteoFranceProvider::readJump(const QByteArray &data)
{
    for (int at = data.indexOf("GRIB"); at >= 0; at = data.indexOf("GRIB", at + 1)) {
        Message m;
        if (!parseHeader(data, at, m)) continue;
        if (m.param == current.param && m.hour > current.hour) {
            offset = requestFrom + at;
            handleMessage(m, data.mid(at, qMin(HEADER_BYTES, data.size() - at)));
            return;
        }
        break;      // landed in a later block
    }
    // Too far, or nothing found: shorter jump from the same message
    offset = jumpFrom;
    jumpFraction /= 2;
    jump();
}

void MeteoFranceProvider::endBlock(qint64 nextOffset, const Message *nextMsg,
                                   const QByteArray *nextHeader)
{
    inWantedBlock = false;
    pendingHeader.clear();
    pendingParams.removeAll(current.param);
    if (pendingParams.isEmpty() || nextOffset >= files[fileIndex].size) {
        finishFile();
        return;
    }
    if (nextMsg && nextHeader) {
        offset = nextOffset;
        handleMessage(*nextMsg, *nextHeader);
        return;
    }
    readAt(nextOffset);
}

void MeteoFranceProvider::finishFile()
{
    fileIndex++;
    startFile();
}

void MeteoFranceProvider::finishDownload()
{
    if (isAborted) return;
    if (!flushGustBucket())
        return;
    if (accumulatedGribData.isEmpty()) {
        fail(tr("No Météo-France data could be downloaded."));
        return;
    }
    const QString outFileName = QString("mf_%1_%2_%3z.grb2")
            .arg(modelDir.section('/', 0, 0) + modelDir.section('/', 1))
            .arg(run.left(10).remove('-')).arg(run.mid(11, 2));
    emit signalGribReadProgress(1, 100, 100);
    QString msg(tr("Météo-France data downloaded (run %1z, %2 MB) - "
                                  "Source: Météo-France open data")
                                   .arg(run.left(13))
                                   .arg(bytesDownloaded / 1048576.0, 0, 'f', 1));
    if (gustPartial)
        msg += "\n" + tr("Some wind gusts cover only part of the interval");
    emit signalGribSendMessage(msg);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}

void MeteoFranceProvider::fail(const QString &msg)
{
    if (isAborted) return;
    stop();
    emit signalGribLoadError(msg);
}
