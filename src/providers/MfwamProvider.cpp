/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "MfwamProvider.h"
#include "GribCropper.h"
#include "Util.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

const char *MFWAM_BASE_URL = "https://meteofrance-pnt.s3.rbx.io.cloud.ovh.net";
const int HEADER_BYTES = 512;
const int MAX_RETRIES = 2;          // 2 s, then 5 s
const int MAX_RUN_CANDIDATES = 6;

// Measured sizes from hour 001H of cycle 2026-12-18T12:00:00Z.
// Regional 0.025 deg (bytes per message):
//   sgwh (10/0/3): 272443
//   wtot (10/0/14 + 10/0/15): 240020 + 258117
//   swell (10/0/7 + 10/0/8 + 10/0/9): 272542 + 294381 + 291196
//   wwav (10/0/4 + 10/0/5 + 10/0/6): 273145 + 324182 + 300955
//   wvwind (0/2/0 + 0/2/1): 273843 + 302628
const qint64 REG_SGWH = 272443;
const qint64 REG_WTOT = 240020 + 258117;
const qint64 REG_SWELL = 272542 + 294381 + 291196;
const qint64 REG_WWAV = 273145 + 324182 + 300955;
const qint64 REG_WVWIND = 273843 + 302628;

// Global 0.1 deg (MiB at hour 001H converted to bytes: MiB * 1048576):
//   sgwh 4.2, wtot 8.7, swell 13.3, wwav 14.4, wvwind 10.8
const qint64 GLO_SGWH = qRound64(4.2 * 1048576.0);
const qint64 GLO_WTOT = qRound64(8.7 * 1048576.0);
const qint64 GLO_SWELL = qRound64(13.3 * 1048576.0);
const qint64 GLO_WWAV = qRound64(14.4 * 1048576.0);
const qint64 GLO_WVWIND = qRound64(10.8 * 1048576.0);

constexpr int makeParam(int discipline, int category, int number)
{
    return (discipline << 16) | (category << 8) | number;
}

QString formatParam(int p)
{
    return QString("%1/%2/%3")
            .arg((p >> 16) & 0xff)
            .arg((p >> 8) & 0xff)
            .arg(p & 0xff);
}

quint32 readU32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16)
         | (quint32(p[2]) << 8) | quint32(p[3]);
}

qint64 readU64(const uchar *p)
{
    return (qint64(readU32(p)) << 32) | qint64(readU32(p + 4));
}

bool parseHeaderInfo(const QByteArray &data, qint64 &msgLen, int &param)
{
    const uchar *base = reinterpret_cast<const uchar *>(data.constData());
    const int size = data.size();
    if (size < 21 || std::memcmp(base, "GRIB", 4) != 0 || base[7] != 2)
        return false;

    const int discipline = base[6];
    msgLen = readU64(base + 8);
    if (msgLen < 21)
        return false;

    qint64 pos = 16;
    while (pos + 5 <= size) {
        const uchar *s = base + pos;
        const qint64 secLen = readU32(s);
        const int secNum = s[4];
        if (secLen < 5)
            return false;
        if (secNum == 4) {
            if (secLen < 11 || pos + 11 > size)
                return false;
            param = makeParam(discipline, s[9], s[10]);
            return true;
        }
        pos += secLen;
    }
    return false;
}

qint64 parseContentRangeTotal(const QByteArray &header)
{
    int slash = header.lastIndexOf('/');
    if (slash < 0)
        return -1;
    bool ok = false;
    qint64 total = header.mid(slash + 1).trimmed().toLongLong(&ok);
    return (ok && total > 0) ? total : -1;
}

} // namespace

MfwamProvider::MfwamProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      regional(false),
      runIndex(0),
      stepIndex(0),
      fileOffset(0),
      fileSize(-1),
      groupIndex(0),
      state(LIST_RUNS),
      lastIsHead(false),
      lastFrom(-1),
      lastTo(-1),
      attempt(0),
      downloadGeneration(0)
{
}

MfwamProvider::~MfwamProvider()
{
    downloadGeneration++;
    if (currentReply) {
        currentReply->deleteLater();
        currentReply = nullptr;
    }
}

bool MfwamProvider::handles(const QString &atmModel, const QString &wvModel)
{
    return atmModel == "None" && wvModel == "MFWAM";
}

bool MfwamProvider::useRegional(float x0, float x1, float y0, float y1)
{
    double latMin = qMin(double(y0), double(y1));
    double latMax = qMax(double(y0), double(y1));
    if (latMin < 38.0 || latMax > 53.0)
        return false;

    double width = double(x1) - double(x0);
    if (width < 0.0)
        width += 360.0;

    double west = std::fmod(double(x0), 360.0);
    if (west < 0.0)
        west += 360.0;

    // Regional domain spans 352 E (-8 E) eastward to 12 E (width 20 deg).
    double relWest = west - 352.0;
    if (relWest < 0.0)
        relWest += 360.0;

    return relWest + width <= 20.0;
}

int MfwamProvider::horizonHours(bool regional)
{
    return regional ? 51 : 102;
}

QList<int> MfwamProvider::stepsFor(int days, int interval, bool regional)
{
    QList<int> steps;
    if (days < 1 || interval < 1)
        return steps;
    int maxH = qMin(days * 24, horizonHours(regional));
    for (int h = interval; h <= maxH; h += interval)
        steps.append(h);
    return steps;
}

qint64 MfwamProvider::bytesPerStep(bool regional, bool sgwh, bool wtot,
                                   bool swell, bool wwav, bool wvwind)
{
    qint64 total = 0;
    if (sgwh)   total += regional ? REG_SGWH   : GLO_SGWH;
    if (wtot)   total += regional ? REG_WTOT   : GLO_WTOT;
    if (swell)  total += regional ? REG_SWELL  : GLO_SWELL;
    if (wwav)   total += regional ? REG_WWAV   : GLO_WWAV;
    if (wvwind) total += regional ? REG_WVWIND : GLO_WVWIND;
    return total;
}

qint64 MfwamProvider::estimateBytes(float x0, float x1, float y0, float y1,
                                    bool sgwh, bool wtot, bool swell, bool wwav,
                                    bool wvwind, int days, int interval)
{
    bool reg = useRegional(x0, x1, y0, y1);
    QList<int> steps = stepsFor(days, interval, reg);
    return qint64(steps.size()) * bytesPerStep(reg, sgwh, wtot, swell, wwav, wvwind);
}

void MfwamProvider::stop()
{
    AbstractGribProvider::stop();
    downloadGeneration++;
    if (currentReply)
        currentReply->abort();
}

void MfwamProvider::abort()
{
    stop();
}

QString MfwamProvider::stepUrl(const QString &runId, int hour) const
{
    return fileUrl(baseUrl, runId, resCode, hour);
}

QString MfwamProvider::fileUrl(const QString &baseUrl, const QString &runId,
                               const QString &resCode, int hour)
{
    QString hhh = QString::number(hour).rightJustified(3, '0');
    return QString("%1/pnt/%2/vague-surcote/MFWAM/%3/SP1/vague-surcote-MFWAM__%3__SP1__%4H__%2.grib2")
            .arg(baseUrl, runId, resCode, hhh);
}

void MfwamProvider::issueRequest(const QString &url, State nextState,
                                 bool isHead, qint64 from, qint64 to)
{
    if (isAborted)
        return;

    state = nextState;
    lastUrl = url;
    lastIsHead = isHead;
    lastFrom = from;
    lastTo = to;

    QNetworkRequest req = Util::makeNetworkRequest(url);
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    req.setTransferTimeout(30000);
#endif
    if (from >= 0)
        req.setRawHeader("Range", QString("bytes=%1-%2").arg(from).arg(to).toLatin1());

    if (currentReply)
        currentReply->deleteLater();
    currentReply = isHead ? networkManager->head(req) : networkManager->get(req);
    connect(currentReply.data(), &QNetworkReply::finished,
            this, &MfwamProvider::slotReplyFinished);
}

void MfwamProvider::retryLastRequest()
{
    int delay = (attempt == 0) ? 2000 : 5000;
    attempt++;
    int gen = downloadGeneration;
    QTimer::singleShot(delay, this, [this, gen]() {
        if (gen != downloadGeneration || isAborted)
            return;
        issueRequest(lastUrl, state, lastIsHead, lastFrom, lastTo);
    });
}

void MfwamProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    downloadGeneration++;
    accumulatedGribData.clear();
    stepBuffer.clear();
    candidateRuns.clear();
    notes.clear();
    runIndex = 0;
    stepIndex = 0;
    attempt = 0;

    wantedParams.clear();
    if (params.sgwh)
        wantedParams << makeParam(10, 0, 3);
    if (params.wtot)
        wantedParams << makeParam(10, 0, 14) << makeParam(10, 0, 15);
    if (params.swell)
        wantedParams << makeParam(10, 0, 7) << makeParam(10, 0, 8) << makeParam(10, 0, 9);
    if (params.wwav)
        wantedParams << makeParam(10, 0, 4) << makeParam(10, 0, 5) << makeParam(10, 0, 6);
    if (params.wvwind)
        wantedParams << makeParam(0, 2, 0) << makeParam(0, 2, 1);

    if (wantedParams.isEmpty()) {
        emit signalGribLoadError(tr("No wave parameter selected."));
        return;
    }

    baseUrl = Util::getSetting("meteoFranceOpenDataUrl", QString(MFWAM_BASE_URL)).toString();
    while (baseUrl.endsWith('/'))
        baseUrl.chop(1);

    regional = useRegional(params.x0, params.x1, params.y0, params.y1);
    resCode = regional ? "0025" : "01";

    int interval = params.interval > 0 ? params.interval : 3;
    const bool fixedRun = !params.cycleDate.isEmpty();
    if (fixedRun) {
        forecastHours.clear();
        for (int h : params.forecastHours)
            forecastHours.append(h);
    } else {
        forecastHours = stepsFor(params.days, interval, regional);
    }
    if (forecastHours.isEmpty()) {
        emit signalGribLoadError(tr("No wave forecast steps requested."));
        return;
    }

    if (!fixedRun && regional && params.days * 24 > horizonHours(true))
        notes << tr("the 0.025° grid covers up to +51 h");

    emit signalGribStartLoadData();
    emit signalGribSendMessage(tr("Météo-France: looking for the latest MFWAM run..."));
    emit signalGribReadProgress(1, 0, 100);
    if (fixedRun) {
        selectedRun = QString("%1-%2-%3T%4:00:00Z")
                .arg(params.cycleDate.left(4), params.cycleDate.mid(4, 2),
                     params.cycleDate.mid(6, 2), params.cycle);
        startSteps();
        return;
    }
    listRuns();
}

void MfwamProvider::listRuns(const QString &continuationToken)
{
    QString url = baseUrl + "/?list-type=2&prefix=pnt/&delimiter=/";
    if (!continuationToken.isEmpty())
        url += "&continuation-token=" + QString::fromLatin1(QUrl::toPercentEncoding(continuationToken));
    issueRequest(url, LIST_RUNS);
}

void MfwamProvider::probeNextRun()
{
    if (isAborted)
        return;
    if (runIndex >= candidateRuns.size() || runIndex >= MAX_RUN_CANDIDATES) {
        fail(tr("No Météo-France MFWAM cycle with the requested forecast range is available yet."));
        return;
    }
    const QString &runId = candidateRuns[runIndex];
    attempt = 0;
    issueRequest(stepUrl(runId, forecastHours.last()), PROBE_RUN, true);
}

void MfwamProvider::startSteps()
{
    // selectedRun format: YYYY-MM-DDTHH:00:00Z
    cycleDate = selectedRun.left(10).remove('-');
    cycleHour = selectedRun.mid(11, 2);

    emit signalGribSendMessage(tr("Météo-France MFWAM: cycle %1 %2z (%3°)")
                               .arg(cycleDate, cycleHour, regional ? "0.025" : "0.1"));
    stepIndex = 0;
    startCurrentStep();
}

void MfwamProvider::startCurrentStep()
{
    if (isAborted)
        return;

    int total = forecastHours.size();
    emit signalGribReadProgress(1, total > 0 ? (stepIndex * 100) / total : 0, 100);
    emit signalGribSendMessage(tr("Fetching Météo-France MFWAM +%1h (%2/%3)...")
                               .arg(forecastHours[stepIndex])
                               .arg(stepIndex + 1)
                               .arg(total));

    fileOffset = 0;
    fileSize = -1;
    foundMessages.clear();
    foundParams.clear();
    rangeGroups.clear();
    groupIndex = 0;
    stepBuffer.clear();
    attempt = 0;
    scanNextHeader();
}

void MfwamProvider::scanNextHeader()
{
    qint64 to = fileOffset + HEADER_BYTES - 1;
    if (fileSize > 0 && to >= fileSize)
        to = fileSize - 1;
    issueRequest(stepUrl(selectedRun, forecastHours[stepIndex]), SCAN_HEADER, false, fileOffset, to);
}

void MfwamProvider::buildRangeGroups()
{
    rangeGroups.clear();
    for (const MsgSpan &m : foundMessages) {
        if (!rangeGroups.isEmpty()) {
            RangeGroup &last = rangeGroups.last();
            if (last.offset + last.totalLength == m.offset) {
                last.totalLength += m.length;
                last.msgs.append(m);
                continue;
            }
        }
        RangeGroup g;
        g.offset = m.offset;
        g.totalLength = m.length;
        g.msgs.append(m);
        rangeGroups.append(g);
    }
}

void MfwamProvider::fetchNextGroup()
{
    const RangeGroup &g = rangeGroups[groupIndex];
    attempt = 0;
    issueRequest(stepUrl(selectedRun, forecastHours[stepIndex]), FETCH_GROUP,
                 false, g.offset, g.offset + g.totalLength - 1);
}

void MfwamProvider::finishStep()
{
    QByteArray cropped = GribCropper::cropToArea(stepBuffer,
                                                 requestParams.x0, requestParams.x1,
                                                 requestParams.y0, requestParams.y1);
    stepBuffer.clear();
    if (cropped.isEmpty()) {
        fail(tr("Failed to crop Météo-France MFWAM data to the requested area."));
        return;
    }
    accumulatedGribData.append(cropped);

    stepIndex++;
    if (stepIndex >= forecastHours.size())
        finishDownload();
    else
        startCurrentStep();
}

void MfwamProvider::handleStep404()
{
    int hour = forecastHours[stepIndex];
    if (stepIndex == 0) {
        fail(tr("Météo-France MFWAM download failed at +%1h (file not published).").arg(hour));
        return;
    }
    notes << tr("incomplete: data published only up to +%1 h").arg(forecastHours[stepIndex - 1]);
    finishDownload();
}

void MfwamProvider::finishDownload()
{
    if (isAborted)
        return;

    QString resTag = regional ? "0p025" : "0p1";
    QString resDeg = regional ? "0.025" : "0.1";
    QString outFileName = QString("mfwam_%1_%2_%3z.grb2").arg(resTag, cycleDate, cycleHour);

    QString msg = tr("Météo-France MFWAM data downloaded (cycle %1 %2z, %3°)")
                      .arg(cycleDate, cycleHour, resDeg);
    if (!notes.isEmpty())
        msg += " - " + notes.join("; ");
    msg += tr(" - Source: Météo-France");

    emit signalGribReadProgress(1, 100, 100);
    emit signalGribSendMessage(msg);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}

void MfwamProvider::fail(const QString &reason)
{
    emit signalGribLoadError(reason);
}

void MfwamProvider::slotReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply)
        return;
    if (reply == currentReply)
        currentReply = nullptr;

    QNetworkReply::NetworkError err = reply->error();
    int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray contentRange = reply->rawHeader("Content-Range");
    QByteArray body = (err == QNetworkReply::NoError && !lastIsHead) ? reply->readAll() : QByteArray();
    reply->deleteLater();

    if (isAborted)
        return;

    if (state == PROBE_RUN) {
        if (err == QNetworkReply::NoError && http == 200) {
            attempt = 0;
            selectedRun = candidateRuns[runIndex];
            startSteps();
            return;
        }
        bool transient = (http == 429 || http >= 500 || http == 0);
        if (transient && attempt < MAX_RETRIES) {
            retryLastRequest();
            return;
        }
        runIndex++;
        probeNextRun();
        return;
    }

    if (err != QNetworkReply::NoError) {
        if (http == 404 && (state == SCAN_HEADER || state == FETCH_GROUP)) {
            handleStep404();
            return;
        }
        bool transient = (http == 429 || http >= 500 || http == 0);
        if (transient && attempt < MAX_RETRIES) {
            retryLastRequest();
            return;
        }
        fail(tr("Météo-France MFWAM download failed (HTTP %1): %2")
                 .arg(http).arg(reply->errorString()));
        return;
    }

    attempt = 0;

    switch (state) {
    case LIST_RUNS: {
        QXmlStreamReader xml(body);
        static const QRegularExpression re("^pnt/(\\d{4}-\\d{2}-\\d{2}T\\d{2}:00:00Z)/$");
        bool isTruncated = false;
        QString nextToken;
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement) {
                if (xml.name() == QLatin1String("Prefix")) {
                    const auto match = re.match(xml.readElementText());
                    if (match.hasMatch())
                        candidateRuns << match.captured(1);
                } else if (xml.name() == QLatin1String("IsTruncated")) {
                    isTruncated = (xml.readElementText().trimmed().compare("true", Qt::CaseInsensitive) == 0);
                } else if (xml.name() == QLatin1String("NextContinuationToken")) {
                    nextToken = xml.readElementText();
                }
            }
        }
        if (isTruncated && !nextToken.isEmpty()) {
            listRuns(nextToken);
            return;
        }
        std::sort(candidateRuns.begin(), candidateRuns.end());
        std::reverse(candidateRuns.begin(), candidateRuns.end());
        runIndex = 0;
        probeNextRun();
        break;
    }
    case SCAN_HEADER: {
        if (http != 206 && http != 200) {
            fail(tr("Unexpected HTTP status %1 while reading MFWAM header.").arg(http));
            return;
        }
        if (fileSize < 0) {
            fileSize = parseContentRangeTotal(contentRange);
            if (fileSize < 0 && http == 200)
                fileSize = body.size();
            if (fileSize < 0) {
                fail(tr("Missing Content-Range header from Météo-France server."));
                return;
            }
        }
        qint64 msgLen = 0;
        int param = 0;
        if (!parseHeaderInfo(body, msgLen, param)) {
            fail(tr("Invalid GRIB2 header in Météo-France MFWAM file at +%1h.")
                     .arg(forecastHours[stepIndex]));
            return;
        }
        if (fileOffset + msgLen > fileSize) {
            fail(tr("Truncated GRIB2 message in Météo-France MFWAM file at +%1h.")
                     .arg(forecastHours[stepIndex]));
            return;
        }
        if (wantedParams.contains(param)) {
            MsgSpan span{fileOffset, msgLen, param};
            foundMessages.append(span);
            if (!foundParams.contains(param))
                foundParams.append(param);
        }
        fileOffset += msgLen;

        if (foundParams.size() < wantedParams.size() && fileOffset + 21 <= fileSize) {
            scanNextHeader();
            return;
        }

        QStringList missing;
        for (int wp : wantedParams) {
            if (!foundParams.contains(wp))
                missing << formatParam(wp);
        }
        if (!missing.isEmpty()) {
            fail(tr("Missing requested parameter(s) %1 in MFWAM +%2h file.")
                     .arg(missing.join(", ")).arg(forecastHours[stepIndex]));
            return;
        }

        buildRangeGroups();
        groupIndex = 0;
        fetchNextGroup();
        break;
    }
    case FETCH_GROUP: {
        const RangeGroup &g = rangeGroups[groupIndex];
        if (body.size() != g.totalLength) {
            fail(tr("Incomplete byte range received for MFWAM +%1h (%2 of %3 bytes).")
                     .arg(forecastHours[stepIndex]).arg(body.size()).arg(g.totalLength));
            return;
        }
        const uchar *base = reinterpret_cast<const uchar *>(body.constData());
        for (const MsgSpan &m : g.msgs) {
            qint64 rel = m.offset - g.offset;
            if (rel < 0 || rel + m.length > body.size() || m.length < 20
                    || std::memcmp(base + rel, "GRIB", 4) != 0
                    || std::memcmp(base + rel + m.length - 4, "7777", 4) != 0
                    || readU64(base + rel + 8) != m.length) {
                fail(tr("Corrupt GRIB2 message %1 in MFWAM +%2h.")
                         .arg(formatParam(m.param)).arg(forecastHours[stepIndex]));
                return;
            }
        }
        stepBuffer.append(body);
        groupIndex++;
        if (groupIndex < rangeGroups.size()) {
            fetchNextGroup();
            return;
        }
        finishStep();
        break;
    }
    case PROBE_RUN:
        break;
    }
}
