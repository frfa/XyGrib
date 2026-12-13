/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "EcmwfProvider.h"
#include "GribCropper.h"
#include "Util.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <algorithm>

namespace {
// Also on the cloud mirrors with the same layout, e.g.
// https://ecmwf-forecasts.s3.eu-central-1.amazonaws.com (setting ecmwfOpenDataUrl)
const char *BASE_URL = "https://data.ecmwf.int/forecasts";
const int LAST_STEP_SHORT_RUN = 144;   // 06 and 18 UTC runs
const int LAST_STEP_LONG_RUN = 360;    // 00 and 12 UTC runs
const int THREE_HOURLY_UNTIL = 144;    // then 6-hourly
const int MAX_IN_FLIGHT = 4;           // parallel range requests
const int MAX_TRIES = 3;

QString key(const QString &param, const QString &levtype, int level)
{
    return QString("%1/%2/%3").arg(param, levtype).arg(level);
}

bool isLongRun(const QDateTime &run)
{
    return run.time().hour() % 12 == 0;
}
}

EcmwfProvider::EcmwfProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      candidateIndex(0),
      stepIndex(0),
      nextPending(0),
      inFlight(0),
      fieldsInStep(0),
      bytesDownloaded(0)
{
}

EcmwfProvider::~EcmwfProvider()
{
    stop();
}

void EcmwfProvider::stop()
{
    AbstractGribProvider::stop();
    if (probeReply) probeReply->abort();
    if (indexReply) indexReply->abort();
    for (const QPointer<QNetworkReply> &r : rangeReplies)
        if (r) r->abort();
}

void EcmwfProvider::abort()
{
    stop();
}

//---------------------------------------------------------------------
// What to download
//---------------------------------------------------------------------
QVector<int> EcmwfProvider::forecastHoursFor(int days, int interval, bool longRun)
{
    QVector<int> hours;
    int last = qMin(days * 24, longRun ? LAST_STEP_LONG_RUN : LAST_STEP_SHORT_RUN);
    int step = interval > 0 ? interval : 6;
    for (int h = 0; h <= last; h += step) {
        if (h > THREE_HOURLY_UNTIL && h % 6 != 0)
            continue;               // not published
        hours.append(h);
    }
    return hours;
}

QVector<int> EcmwfProvider::skewTLevels()
{
    // Levels of SkewT::initFromGriddedReader that IFS open data publishes
    // (it also has 250, 150 and 50 hPa, which the diagram does not use)
    return { 1000, 925, 850, 700, 600, 500, 400, 300, 200, 100 };
}

QSet<QString> EcmwfProvider::buildFieldList() const
{
    const GribRequestParams &p = requestParams;
    QSet<QString> f;
    auto sfc = [&f](const char *param) { f.insert(key(param, "sfc", 0)); };
    auto pl = [&f](const char *param, int hpa) { f.insert(key(param, "pl", hpa)); };

    if (p.pressure) sfc("msl");
    if (p.wind) { sfc("10u"); sfc("10v"); }
    if (p.temp) sfc("2t");
    // No 2 m relative humidity in IFS open data: 2 m temperature and dew
    // point, from which GribReader computes it
    if (p.humid) { sfc("2t"); sfc("2d"); }
    if (p.rain) sfc("tp");
    if (p.cloud) sfc("tcc");
    if (p.GUSTsfc) sfc("10fg");          // maximum since the previous step
    if (p.CAPEsfc) sfc("mucape");        // most unstable CAPE

    const struct { bool on; int hpa; } alt[] = {
        { p.altitudeData200, 200 }, { p.altitudeData300, 300 },
        { p.altitudeData400, 400 }, { p.altitudeData500, 500 },
        { p.altitudeData600, 600 }, { p.altitudeData700, 700 },
        { p.altitudeData850, 850 }, { p.altitudeData925, 925 } };
    for (const auto &a : alt) {
        if (!a.on) continue;
        for (const char *v : { "gh", "t", "r", "u", "v" })
            pl(v, a.hpa);
    }
    // Skew-T: temperature, humidity and wind on the levels of the diagram,
    // surface pressure, 2 m temperature and dew point, CAPE
    if (p.skewTData) {
        for (int hpa : skewTLevels())
            for (const char *v : { "t", "r", "u", "v" })
                pl(v, hpa);
        for (const char *v : { "sp", "2t", "2d", "mucape" })
            sfc(v);
    }
    const bool waves = p.wvModel == "ECMWF" && (p.sgwh || p.wtot);
    if (f.isEmpty() && !waves) {
        sfc("msl"); sfc("10u"); sfc("10v");
    }
    // Wave fields come from their own file: "wave" stands for the levtype
    if (waves) {
        if (p.sgwh) f.insert(key("swh", "wave", 0));
        if (p.wtot) {
            f.insert(key("mwd", "wave", 0));
            f.insert(key("mwp", "wave", 0));
        }
    }
    return f;
}

QStringList EcmwfProvider::filesOfStep() const
{
    bool hasSfc = false, hasPl = false, hasWave = false;
    for (const QString &k : fields) {
        if (k.contains("/wave/")) hasWave = true;
        else if (k.contains("/pl/")) hasPl = true;
        else hasSfc = true;
    }
    QStringList files;
    if (resolDir == "0p25") {
        if (hasSfc || hasPl) files << "";    // one combined file
    } else {
        if (hasSfc) files << "sfc";
        if (hasPl) files << "pl";
    }
    if (hasWave) files << "wave";
    return files;
}

QString EcmwfProvider::fileUrl(const QDateTime &r, int hour, const QString &levtype,
                               const QString &ext) const
{
    // .../20261207/00z/ifs/0p25/oper/20261207000000-24h-oper-fc.grib2
    // .../20261207/00z/ifs/0p1/oper/20261207000000-24h-oper-fc-sfc.grib2
    QString date = r.toString("yyyyMMdd");
    QString hh = r.toString("HH");
    if (levtype == "wave")                   // published at 0.25 deg only
        return QString("%1/%2/%3z/ifs/0p25/wave/%2%3%4-%5h-wave-fc.%6")
                .arg(baseUrl, date, hh, QString("0000"))
                .arg(hour)
                .arg(ext);
    return QString("%1/%2/%3z/ifs/%4/oper/%2%3%5-%6h-oper-fc%7.%8")
            .arg(baseUrl, date, hh, resolDir, QString("0000"))
            .arg(hour)
            .arg(levtype.isEmpty() ? QString() : "-" + levtype, ext);
}

//---------------------------------------------------------------------
// Start: pick the newest run that has published the last step needed
//---------------------------------------------------------------------
void EcmwfProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    accumulatedGribData.clear();
    bytesDownloaded = 0;
    missing.clear();
    note.clear();
    baseUrl = Util::getSetting("ecmwfOpenDataUrl", QString(BASE_URL)).toString();
    while (baseUrl.endsWith('/')) baseUrl.chop(1);
    resolDir = (params.resolution > 0 && params.resolution < 0.2f) ? "0p1" : "0p25";
    fields = buildFieldList();
    wantedHours = forecastHoursFor(params.days, params.interval, true);

    QDateTime now = QDateTime::currentDateTimeUtc();
    QDateTime base(now.date(), QTime(now.time().hour() - now.time().hour() % 6, 0), Qt::UTC);
    candidates.clear();
    QString cyc = params.cycle.toLower();
    if (cyc.isEmpty() || cyc == "last") {
        // The newest run first. Past +144 h only the 00 and 12 UTC runs.
        bool needLong = !wantedHours.isEmpty() && wantedHours.last() > LAST_STEP_SHORT_RUN;
        for (int i = 0; i < 12 && candidates.size() < 6; i++) {
            QDateTime r = base.addSecs(-6 * 3600 * i);
            if (needLong && !isLongRun(r)) continue;
            candidates.append(r);
        }
    } else {
        int hh = cyc.toInt();
        QDateTime r(now.date(), QTime(hh, 0), Qt::UTC);
        if (r > now) r = r.addDays(-1);
        for (int i = 0; i < 3; i++)
            candidates.append(r.addDays(-i));
    }
    candidateIndex = 0;

    emit signalGribStartLoadData();
    emit signalGribSendMessage(tr("ECMWF open data: looking for the latest run..."));
    emit signalGribReadProgress(1, 0, 1);
    probeNextRun();
}

void EcmwfProvider::probeNextRun()
{
    if (isAborted) return;
    if (candidateIndex >= candidates.size()) {
        fail(tr("No ECMWF run with the requested forecast range is available yet."));
        return;
    }
    run = candidates[candidateIndex];
    forecastHours = forecastHoursFor(requestParams.days, requestParams.interval, isLongRun(run));
    if (forecastHours.isEmpty()) { candidateIndex++; probeNextRun(); return; }

    // The files of a run appear step by step: the index of the last step
    // needed tells that the run has got that far (a small file, so a plain
    // GET rather than relying on HEAD)
    QStringList files = filesOfStep();
    QNetworkRequest req = Util::makeNetworkRequest(
            fileUrl(run, forecastHours.last(), files.last(), "index"));
    probeReply = networkManager->get(req);
    connect(probeReply.data(), &QNetworkReply::finished, this, &EcmwfProvider::slotProbeFinished);
}

void EcmwfProvider::slotProbeFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (isAborted) return;
    int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        candidateIndex++;
        probeNextRun();
        return;
    }
    if (!isLongRun(run) && !wantedHours.isEmpty() && wantedHours.last() > LAST_STEP_SHORT_RUN)
        note = tr("the %1z run ends at +%2 h").arg(run.toString("HH")).arg(LAST_STEP_SHORT_RUN);
    stepIndex = 0;
    startStep();
}

//---------------------------------------------------------------------
// One forecast step: index(es), then the ranges of the wanted fields
//---------------------------------------------------------------------
void EcmwfProvider::startStep()
{
    if (isAborted) return;
    if (stepIndex >= forecastHours.size()) {
        finishDownload();
        return;
    }
    stepFiles = filesOfStep();
    pending.clear();
    stepParts.clear();
    nextPending = 0;
    inFlight = 0;
    fieldsInStep = 0;
    emit signalGribSendMessage(tr("ECMWF %1 %2z: step +%3 h (%4/%5), %6 MB downloaded")
            .arg(run.toString("yyyy-MM-dd")).arg(run.toString("HH"))
            .arg(forecastHours[stepIndex]).arg(stepIndex + 1).arg(forecastHours.size())
            .arg(bytesDownloaded / 1048576.0, 0, 'f', 1));
    fetchNextIndex();
}

void EcmwfProvider::fetchNextIndex()
{
    if (isAborted) return;
    if (stepFiles.isEmpty()) {
        startRanges();
        return;
    }
    currentFile = stepFiles.takeFirst();
    QNetworkRequest req = Util::makeNetworkRequest(
            fileUrl(run, forecastHours[stepIndex], currentFile, "index"));
    indexReply = networkManager->get(req);
    connect(indexReply.data(), &QNetworkReply::finished, this, &EcmwfProvider::slotIndexFinished);
}

void EcmwfProvider::slotIndexFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (isAborted) return;
    if (reply->error() != QNetworkReply::NoError) {
        fail(tr("ECMWF index not available (+%1 h): %2")
                .arg(forecastHours[stepIndex]).arg(reply->errorString()));
        return;
    }
    // One JSON object per line, e.g.
    // {"param": "t", "levtype": "pl", "levelist": "500", ..., "_offset": 123, "_length": 456}
    QVector<Range> ranges;
    QSet<QString> found;
    const QList<QByteArray> lines = reply->readAll().split('\n');
    for (const QByteArray &line : lines) {
        if (line.trimmed().isEmpty()) continue;
        QJsonObject o = QJsonDocument::fromJson(line).object();
        QString levtype = currentFile == "wave" ? currentFile
                                                : o.value("levtype").toString();
        int level = levtype == "pl" ? o.value("levelist").toVariant().toInt() : 0;
        QString k = key(o.value("param").toString(), levtype, level);
        if (!fields.contains(k) || found.contains(k)) continue;
        found.insert(k);
        ranges.append({ (qint64) o.value("_offset").toDouble(),
                        (qint64) o.value("_length").toDouble(), 0 });
    }
    // Fields of this file that it does not have (e.g. the gust at +0 h)
    for (const QString &k : fields) {
        const bool isWave = k.contains("/wave/");
        bool inThisFile = currentFile == "wave" ? isWave
                : !isWave && (resolDir == "0p25" || k.contains("/" + currentFile + "/"));
        if (inThisFile && !found.contains(k)) missing.insert(k);
    }
    fieldsInStep += found.size();

    // In file order; neighbouring fields in one request
    std::sort(ranges.begin(), ranges.end(),
              [](const Range &a, const Range &b) { return a.offset < b.offset; });
    for (const Range &r : ranges) {
        if (!pending.isEmpty() && pending.last().first == currentFile
                && pending.last().second.offset + pending.last().second.length == r.offset) {
            pending.last().second.length += r.length;
        } else {
            Range n = r;
            n.slot = pending.size();
            pending.append(qMakePair(currentFile, n));
        }
    }
    fetchNextIndex();
}

void EcmwfProvider::startRanges()
{
    stepParts = QVector<QByteArray>(pending.size());
    if (pending.isEmpty()) {
        finishStep();
        return;
    }
    rangeReplies.clear();
    while (inFlight < MAX_IN_FLIGHT && nextPending < pending.size()) {
        const QString &file = pending[nextPending].first;
        const Range &r = pending[nextPending].second;
        QNetworkRequest req = Util::makeNetworkRequest(
                fileUrl(run, forecastHours[stepIndex], file, "grib2"));
        req.setRawHeader("Range", QString("bytes=%1-%2")
                         .arg(r.offset).arg(r.offset + r.length - 1).toLatin1());
        QNetworkReply *reply = networkManager->get(req);
        reply->setProperty("slot", r.slot);
        reply->setProperty("tries", 1);
        rangeReplies.append(reply);
        connect(reply, &QNetworkReply::finished, this, &EcmwfProvider::slotRangeFinished);
        inFlight++;
        nextPending++;
    }
}

void EcmwfProvider::slotRangeFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (isAborted) return;
    inFlight--;
    int slot = reply->property("slot").toInt();
    int tries = reply->property("tries").toInt();
    const Range &r = pending[slot].second;
    int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray body = reply->readAll();
    if (reply->error() == QNetworkReply::NoError && status == 200 && body.size() > r.length)
        body = body.mid(r.offset, r.length);    // server ignored the range
    if (reply->error() != QNetworkReply::NoError || body.size() != r.length) {
        if (tries >= MAX_TRIES) {
            fail(tr("ECMWF download failed (+%1 h): %2")
                    .arg(forecastHours[stepIndex]).arg(reply->errorString()));
            return;
        }
        QNetworkRequest req = reply->request();
        QNetworkReply *again = networkManager->get(req);
        again->setProperty("slot", slot);
        again->setProperty("tries", tries + 1);
        rangeReplies.append(again);
        connect(again, &QNetworkReply::finished, this, &EcmwfProvider::slotRangeFinished);
        inFlight++;
        return;
    }
    bytesDownloaded += body.size();
    stepParts[slot] = body;

    if (nextPending < pending.size()) {
        // keep MAX_IN_FLIGHT requests going
        const QString &nfile = pending[nextPending].first;
        const Range &n = pending[nextPending].second;
        QNetworkRequest req = Util::makeNetworkRequest(
                fileUrl(run, forecastHours[stepIndex], nfile, "grib2"));
        req.setRawHeader("Range", QString("bytes=%1-%2")
                         .arg(n.offset).arg(n.offset + n.length - 1).toLatin1());
        QNetworkReply *next = networkManager->get(req);
        next->setProperty("slot", n.slot);
        next->setProperty("tries", 1);
        rangeReplies.append(next);
        connect(next, &QNetworkReply::finished, this, &EcmwfProvider::slotRangeFinished);
        inFlight++;
        nextPending++;
    }
    else if (inFlight == 0) {
        finishStep();
    }
}

void EcmwfProvider::finishStep()
{
    if (isAborted) return;
    QByteArray step;
    for (const QByteArray &part : stepParts)
        step.append(part);
    stepParts.clear();
    // Global fields: keep only the area (plus one node), step by step so
    // that memory stays small
    if (!step.isEmpty())
        accumulatedGribData.append(GribCropper::cropToArea(step,
                requestParams.x0, requestParams.x1, requestParams.y0, requestParams.y1));
    rangeReplies.clear();
    stepIndex++;
    emit signalGribReadProgress(1, stepIndex, forecastHours.size());
    startStep();
}

void EcmwfProvider::finishDownload()
{
    if (isAborted) return;
    if (accumulatedGribData.isEmpty()) {
        fail(tr("No ECMWF data could be downloaded."));
        return;
    }
    // Fields that no step had (gust and precipitation have no +0 h field;
    // those are not worth a note)
    QStringList absent;
    for (const QString &k : missing) {
        QString name = k.section('/', 0, 0);
        if ((name == "10fg" || name == "tp") && forecastHours.size() > 1) continue;
        absent << QString(k).replace("/sfc/0", "").replace("/wave/0", "").replace("/pl/", "@");
    }
    absent.sort();

    QString outFileName = QString("ecmwf_ifs_%1_%2z.grb2")
            .arg(run.toString("yyyyMMdd")).arg(run.toString("HH"));
    QString msg = tr("ECMWF IFS data downloaded (run %1 %2z, %3 MB from ECMWF)")
            .arg(run.toString("yyyy-MM-dd")).arg(run.toString("HH"))
            .arg(bytesDownloaded / 1048576.0, 0, 'f', 1);
    if (!note.isEmpty()) msg += " - " + note;
    if (!absent.isEmpty()) msg += " - " + tr("not in the files: %1").arg(absent.join(", "));
    msg += tr(" - Source: ECMWF open data, CC BY 4.0");
    emit signalGribReadProgress(1, 100, 100);
    emit signalGribSendMessage(msg);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}

void EcmwfProvider::fail(const QString &msg)
{
    if (isAborted) return;
    stop();
    emit signalGribLoadError(msg);
}
