/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "DwdIconProvider.h"

#include <QTimer>
#include <functional>
#include "Util.h"
#include <bzlib.h>
#include <cstdio>
#include <QDebug>
#include <QDateTime>

DwdIconProvider::DwdIconProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      global(false),
      currentStepIndex(0),
      currentParamIndex(0),
      bytesDownloaded(0),
      currentReply(nullptr),
      probeReply(nullptr),
      gridReply(nullptr)
{
}

DwdIconProvider::~DwdIconProvider()
{
    if (currentReply) {
        currentReply->deleteLater();
        currentReply = nullptr;
    }
    if (probeReply) {
        probeReply->deleteLater();
        probeReply = nullptr;
    }
    if (gridReply) {
        gridReply->deleteLater();
        gridReply = nullptr;
    }
}

void DwdIconProvider::stop()
{
    AbstractGribProvider::stop();
    if (currentReply) {
        currentReply->abort();
    }
    if (probeReply) {
        probeReply->abort();
    }
    if (gridReply) {
        gridReply->abort();
    }
}

void DwdIconProvider::abort()
{
    stop();
}

QStringList DwdIconProvider::buildParamList()
{
    QStringList params;
    if (requestParams.pressure) params.append("pmsl");
    if (requestParams.wind) {
        params.append("u_10m");
        params.append("v_10m");
    }
    if (requestParams.temp) params.append("t_2m");
    if (requestParams.humid) params.append("relhum_2m");
    if (requestParams.rain) params.append("tot_prec");
    if (requestParams.cloud) params.append("clct");
    if (requestParams.GUSTsfc) params.append("vmax_10m");
    if (requestParams.snowDepth) params.append("h_snow");
    if (requestParams.CAPEsfc) params.append("cape_ml");
    if (requestParams.CINsfc) params.append("cin_ml");
    if (requestParams.isotherm0) params.append("hzerocl");   // height of 0 deg C

    // Pressure levels ("VAR@hPa"): geopotential (as geopotential height),
    // temperature, relative humidity and wind for the altitude charts
    const struct { bool on; int hpa; } alt[] = {
        { requestParams.altitudeData200, 200 }, { requestParams.altitudeData300, 300 },
        { requestParams.altitudeData400, 400 }, { requestParams.altitudeData500, 500 },
        { requestParams.altitudeData600, 600 }, { requestParams.altitudeData700, 700 },
        { requestParams.altitudeData850, 850 }, { requestParams.altitudeData925, 925 } };
    for (const auto &a : alt) {
        if (!a.on) continue;
        for (const char *v : { "fi", "t", "relhum", "u", "v" })
            params.append(QString("%1@%2").arg(v).arg(a.hpa));
    }

    // Skew-T: temperature, humidity and wind on every level of the diagram
    // that the model has, plus surface pressure, 2 m temperature and dew
    // point (surface point of the sounding) and CAPE / CIN.
    if (requestParams.skewTData) {
        for (int hpa : skewTLevels(global))
            for (const char *v : { "t", "relhum", "u", "v" })
                params.append(QString("%1@%2").arg(v).arg(hpa));
        for (const char *v : { "ps", "t_2m", "td_2m", "cape_ml", "cin_ml" })
            params.append(v);
    }
    params.removeDuplicates();

    if (params.isEmpty()) {
        params.append("pmsl");
        params.append("u_10m");
        params.append("v_10m");
    }
    return params;
}

void DwdIconProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    retries = 0;
    accumulatedGribData.clear();
    bytesDownloaded = 0;
    currentStepIndex = 0;
    currentParamIndex = 0;

    // Native grid interpolated onto DWD's former regular grids (IconRegridder)
    global = (requestParams.atmModel == "ICON");
    bool inside = global
        ? regridder.setTarget(IconRegridder::GL_LAT0, IconRegridder::GL_LON0,
                              IconRegridder::GL_D, IconRegridder::GL_D,
                              IconRegridder::GL_NJ, IconRegridder::GL_NI,
                              params.x0, params.x1, params.y0, params.y1)
        : regridder.setTarget(IconRegridder::EU_LAT0, IconRegridder::EU_LON0,
                              IconRegridder::EU_D, IconRegridder::EU_D,
                              IconRegridder::EU_NJ, IconRegridder::EU_NI,
                              params.x0, params.x1, params.y0, params.y1);
    if (!inside) {
        emit signalGribLoadError(global
            ? tr("Invalid area for DWD ICON.")
            : tr("The selected area is outside the ICON-EU domain "
                 "(23.5W - 62.5E, 29.5N - 70.5N)."));
        return;
    }
    forecastHours = requestParams.forecastHours.isEmpty()
                    ? forecastHoursFor(requestParams.days, requestParams.interval, global)
                    : requestParams.forecastHours;
    if (forecastHours.isEmpty()) {
        emit signalGribLoadError(tr("No forecast step of DWD %1 matches the request.")
                                 .arg(modelName()));
        return;
    }

    // Cycle and hours fixed by DwdComboProvider: no probing.
    if (!params.cycleDate.isEmpty()) {
        cycleDate = params.cycleDate;
        cycleHour = QString("%1").arg(params.cycle.toInt(), 2, 10, QChar('0'));
        buildForecastHoursAndStart();
        return;
    }

    // ICON-EU runs every 3 hours (00, 03, ... 21 UTC), ICON every 6 hours
    // (00, 06, 12, 18 UTC); files appear about 2-4 hours after the run time.
    if (params.cycle != "" && params.cycle.toLower() != "last") {
        cycleHour = params.cycle;
        if (cycleHour.length() == 1) cycleHour = "0" + cycleHour;
        // Determine date based on requested cycle
        QDateTime now = QDateTime::currentDateTimeUtc();
        cycleDate = now.toString("yyyyMMdd");
        // If cycle hour > current hour, use previous day
        if (cycleHour.toInt() > now.time().hour()) {
            cycleDate = now.addDays(-1).toString("yyyyMMdd");
        }
        buildForecastHoursAndStart();
    } else {
        // Auto-detect: probe the server for the latest available run
        emit signalGribSendMessage(tr("Detecting latest DWD %1 cycle...").arg(modelName()));
        probeForLatestCycle();
    }
}

void DwdIconProvider::probeForLatestCycle()
{
    // Build a list of candidate (date, cycleHour) pairs, most recent first,
    // going back up to 2 days to cover all likely scenarios.
    QDateTime now = QDateTime::currentDateTimeUtc();
    const int every = global ? 6 : 3;   // hours between runs

    probeCandidates.clear();
    for (int i = 0; i < 48 / every + 1; i++) {
        // Step back i runs from now
        QDateTime t = now.addSecs((qint64)(-i) * every * 3600);
        // Round down to the run before
        int ch = (t.time().hour() / every) * every;
        QDateTime cycleTime = QDateTime(t.date(), QTime(ch, 0, 0), Qt::UTC);
        QString cDate = cycleTime.toString("yyyyMMdd");
        QString cHour = QString("%1").arg(ch, 2, 10, QChar('0'));
        QPair<QString,QString> candidate(cDate, cHour);
        if (!probeCandidates.contains(candidate)) {
            probeCandidates.append(candidate);
        }
    }

    probeNextCandidate();
}

void DwdIconProvider::probeNextCandidate()
{
    if (isAborted) return;
    if (probeCandidates.isEmpty()) {
        emit signalGribLoadError(tr("Could not determine latest DWD %1 cycle with data up to +%2 h. "
                                    "The DWD server may be updating. Please try again in a few minutes.")
                                 .arg(modelName()).arg(forecastHours.last()));
        return;
    }

    auto candidate = probeCandidates.first();
    probeCandidates.removeFirst();

    QString probeDate = candidate.first;
    QString probeHour = candidate.second;

    // Probe for PMSL at the last step needed: a run is published step by
    // step, and the 06/18 UTC ICON runs end earlier than the 00/12 UTC ones.
    probing = candidate;
    QString probeUrl = urlFor(probeDate, probeHour, "pmsl", forecastHours.last(), global);

    emit signalGribSendMessage(tr("Probing DWD %1 %2z %3...")
                               .arg(modelName()).arg(probeHour).arg(probeDate));

    QNetworkRequest request = Util::makeNetworkRequest(probeUrl);
    request.setTransferTimeout(kTransferTimeoutMs);
    // Use HEAD request to avoid downloading the full file
    if (probeReply) probeReply->deleteLater();
    probeReply = networkManager->head(request);
    connect(probeReply, SIGNAL(finished()), this, SLOT(slotProbeFinished()));
}

void DwdIconProvider::slotProbeFinished()
{
    if (isAborted) return;

    if (!probeReply) return;

    bool found = (probeReply->error() == QNetworkReply::NoError);

    probeReply->deleteLater();
    probeReply = nullptr;

    if (found) {
        cycleDate = probing.first;
        cycleHour = probing.second;
        buildForecastHoursAndStart();
    } else {
        probeNextCandidate();
    }
}

void DwdIconProvider::buildForecastHoursAndStart()
{
    requestedParams = buildParamList();

    emit signalGribSendMessage(tr("Starting DWD %1 download (%2z cycle, %3)...")
                                   .arg(modelName()).arg(cycleHour).arg(cycleDate));
    emit signalGribStartLoadData();

    clatMsg.clear();
    fetchGrid();
}

// The native grid's cell centres (CLAT, then CLON) of the same run, needed to
// interpolate every field onto the regular grid.
void DwdIconProvider::fetchGrid()
{
    if (isAborted) return;
    QString param = clatMsg.isEmpty() ? "clat" : "clon";
    emit signalGribSendMessage(tr("Fetching DWD %1 grid (%2)...").arg(modelName()).arg(param.toUpper()));
    QNetworkRequest request = Util::makeNetworkRequest(urlFor(cycleDate, cycleHour, param, 0, global));
    request.setTransferTimeout(kTransferTimeoutMs);
    if (gridReply) gridReply->deleteLater();
    gridReply = networkManager->get(request);
    connect(gridReply, SIGNAL(finished()), this, SLOT(slotGridFinished()));
}

void DwdIconProvider::slotGridFinished()
{
    if (isAborted || !gridReply) return;
    bool ok = (gridReply->error() == QNetworkReply::NoError);
    QByteArray body = ok ? gridReply->readAll() : QByteArray();
    QString errText = gridReply->errorString();
    const bool transient = isTransient(gridReply);
    gridReply->deleteLater();
    gridReply = nullptr;

    if (!ok && transient && retries < kMaxRetries) {
        retryLater([this]() { fetchGrid(); });
        return;
    }
    retries = 0;
    if (!ok || body.isEmpty()) {
        emit signalGribLoadError(tr("Could not download the DWD %1 grid: %2").arg(modelName()).arg(errText));
        return;
    }
    if (clatMsg.isEmpty()) {
        clatMsg = body;
        fetchGrid();
        return;
    }
    QString err;
    if (!regridder.setGrid(clatMsg, body, &err)) {
        emit signalGribLoadError(tr("Invalid DWD %1 grid (%2).").arg(modelName()).arg(err));
        return;
    }
    clatMsg.clear();
    processNextFile();
}

void DwdIconProvider::processNextFile()
{
    if (isAborted) return;

    if (currentStepIndex >= forecastHours.size()) {
        if (accumulatedGribData.isEmpty()) {
            emit signalGribLoadError(tr("No DWD %1 data could be downloaded. "
                                        "Check selected cycle/date or try again later.").arg(modelName()));
            return;
        }

        QString outFileName = QString("%1_%2_%3z.grb2").arg(global ? "icon" : "icon-eu")
                                  .arg(cycleDate).arg(cycleHour);
        emit signalGribSendMessage(tr("%1 download complete: %2 KB").arg(modelName())
                                   .arg(accumulatedGribData.size() / 1024));
        emit signalGribReadProgress(1, 1, 1);
        // Already limited to the area by the regridder
        emit signalGribDataReceived(&accumulatedGribData, outFileName);
        return;
    }

    if (currentParamIndex >= requestedParams.size()) {
        currentParamIndex = 0;
        currentStepIndex++;
        processNextFile();
        return;
    }

    int hour = forecastHours[currentStepIndex];
    QString param = requestedParams[currentParamIndex];

    QString paramUpper = param.toUpper().replace('@', ' ');
    if (param.contains('@')) paramUpper += " hPa";
    QString urlStr = urlFor(cycleDate, cycleHour, param, hour, global);

    int totalFiles = forecastHours.size() * requestedParams.size();
    int currentFileNum = currentStepIndex * requestedParams.size() + currentParamIndex + 1;
    emit signalGribSendMessage(tr("Fetching DWD %1 [%2/%3] +%4h %5 (%6 MB)...")
                                   .arg(modelName())
                                   .arg(currentFileNum)
                                   .arg(totalFiles)
                                   .arg(hour)
                                   .arg(paramUpper)
                                   .arg(bytesDownloaded / 1048576));
    // files done / files to download
    emit signalGribReadProgress(1, currentFileNum - 1, totalFiles);

    QNetworkRequest request = Util::makeNetworkRequest(urlStr);
    request.setTransferTimeout(kTransferTimeoutMs);
    if (currentReply) {
        currentReply->deleteLater();
    }
    currentReply = networkManager->get(request);
    connect(currentReply, SIGNAL(finished()), this, SLOT(slotFileFinished()));
}

void DwdIconProvider::slotFileFinished()
{
    if (isAborted) return;

    if (currentReply) {
        if (currentReply->error() == QNetworkReply::NoError) {
            QByteArray body = currentReply->readAll();
            bytesDownloaded += body.size();
            if (body.startsWith("BZh"))
                body = decompressBz2(body);
            // native grid -> regular lat/lon grid of the area
            QByteArray regular = regridder.regrid(body);
            if (!regular.isEmpty())
                accumulatedGribData.append(regular);
        } else if (isTransient(currentReply) && retries < kMaxRetries) {
            // stalled (transfer timeout), refused or a server error: the
            // same file again, after a pause
            currentReply->deleteLater();
            currentReply = nullptr;
            retryLater([this]() { processNextFile(); });
            return;
        } else {
            int httpCode = currentReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // 404 at hour=0 is unusual; for later hours it can mean the step doesn't exist
            if (httpCode != 404) {
                fprintf(stderr, "[DWD ICON Warning] %s returned HTTP %d (%s)\n",
                        qPrintable(currentReply->url().toString()),
                        httpCode,
                        qPrintable(currentReply->errorString()));
            }
        }
        currentReply->deleteLater();
        currentReply = nullptr;
    }

    retries = 0;
    currentParamIndex++;
    processNextFile();
}

// A request that stalls (no data for kTransferTimeoutMs), cannot connect,
// or gets 429/5xx is retried up to kMaxRetries times, as in DwdWaveProvider;
// without a timeout a stalled transfer kept the download waiting forever.
bool DwdIconProvider::isTransient (QNetworkReply *reply)
{
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return http == 0 || http == 429 || http >= 500;
}

void DwdIconProvider::retryLater (std::function<void()> again)
{
    retries++;
    const int delayMs = retries == 1 ? 2000 : 5000;
    fprintf(stderr, "[DWD ICON] request failed, retry %d in %d s\n", retries, delayMs / 1000);
    emit signalGribSendMessage(tr("DWD %1: no answer, retrying (%2/%3)...")
                               .arg(modelName()).arg(retries).arg(kMaxRetries));
    QTimer::singleShot(delayMs, this, [this, again]() {
        if (!isAborted)
            again();
    });
}

QVector<int> DwdIconProvider::forecastHoursFor(int days, int interval, bool global)
{
    // Hourly steps up to +78 h, 3-hourly beyond, up to +120 h (ICON-EU) or
    // +180 h (ICON, 00/12 UTC runs). Beyond +78 h an interval of 1 h
    // gives the 3-hourly steps.
    QVector<int> hours;
    const int last = qMin(days * 24, global ? 180 : 120);
    const int step = interval > 0 ? interval : 1;
    for (int h = 0; h <= last; h++) {
        int every = (h <= 78) ? step : qMax(step, 3);
        if (h % every == 0 && (h <= 78 || h % 3 == 0))
            hours.append(h);
    }
    return hours;
}

QString DwdIconProvider::urlFor(const QString &cycleDate, const QString &cycleHour,
                                const QString &param, int hour, bool global)
{
    // DWD ended the regular lat/lon tree (/weather/nwp/icon-eu/grib/...)
    // after the 2026-12-03 03 UTC run. The run time is written with an
    // encoded ':' (%3A), so the URL is built without QString::arg().
    // "VAR@hPa" is a pressure level: .../p/VAR/lvt1/100/lv1/<Pa>/r/...
    QString var = param.section('@', 0, 0).toUpper();
    QString level;
    if (param.contains('@'))
        level = QString("lvt1/100/lv1/%1/").arg(param.section('@', 1).toInt() * 100);
    QString run = QDate::fromString(cycleDate, "yyyyMMdd").toString("yyyy-MM-dd")
                  + "T" + cycleHour + "%3A00";
    QString step = QString("PT%1H00M").arg(hour, 3, 10, QChar('0'));
    return QString("https://opendata.dwd.de/weather/nwp/v1/m/")
           + (global ? "icon" : "icon-eu") + "/p/" + var + "/"
           + level + "r/" + run + "/s/" + step + ".grib2";
}

QVector<int> DwdIconProvider::skewTLevels(bool global)
{
    // Levels of the Skew-T diagram (SkewT::initFromGriddedReader) that the
    // model publishes (v1 tree, December 2026)
    if (global)
        return { 1000, 950, 925, 900, 850, 800, 700, 600, 500, 400, 300, 200, 100 };
    return { 1000, 950, 925, 900, 875, 850, 825, 800, 775, 700, 600, 500, 400, 300, 200, 100 };
}

qint64 DwdIconProvider::bytesPerStep(bool pressure, bool wind, bool temp, bool humid,
                                     bool rain, bool cloud, bool gust, bool snowDepth,
                                     int extraFields)
{
    // GRIB2 bytes per field and step in the saved file for the whole
    // ICON-EU domain: 1377x657 points at 16 bits (simple packing after
    // regridding, the bits per value of DWD's native files), 1809584 bytes
    // per field (24 more with a statistical product definition).
    const qint64 F = 1809600;
    const qint64 PMSL = F, U_10M = F, V_10M = F, T_2M = F, RELHUM_2M = F,
                 TOT_PREC = F, CLCT = F, VMAX_10M = F, H_SNOW = F;
    if (!(pressure || wind || temp || humid || rain || cloud || gust || snowDepth)
            && extraFields == 0)
        return PMSL + U_10M + V_10M;    // default set of buildParamList()
    qint64 n = qint64(extraFields) * F;
    if (pressure)  n += PMSL;
    if (wind)      n += U_10M + V_10M;
    if (temp)      n += T_2M;
    if (humid)     n += RELHUM_2M;
    if (rain)      n += TOT_PREC;
    if (cloud)     n += CLCT;
    if (gust)      n += VMAX_10M;
    if (snowDepth) n += H_SNOW;
    return n;
}

QByteArray DwdIconProvider::decompressBz2(const QByteArray &compressedData)
{
    if (compressedData.isEmpty()) return QByteArray();

    unsigned int uncompressedLen = compressedData.size() * 15 + 100000;
    QByteArray uncompressed;
    uncompressed.resize(uncompressedLen);

    int ret = BZ2_bzBuffToBuffDecompress(uncompressed.data(), &uncompressedLen,
                                         const_cast<char*>(compressedData.constData()),
                                         compressedData.size(), 0, 0);

    if (ret == BZ_OUTBUFF_FULL) {
        uncompressedLen = compressedData.size() * 50 + 500000;
        uncompressed.resize(uncompressedLen);
        ret = BZ2_bzBuffToBuffDecompress(uncompressed.data(), &uncompressedLen,
                                         const_cast<char*>(compressedData.constData()),
                                         compressedData.size(), 0, 0);
    }

    if (ret == BZ_OK) {
        uncompressed.resize(uncompressedLen);
        return uncompressed;
    }

    fprintf(stderr, "[DWD ICON Error] bzip2 decompression failed, error code %d\n", ret);
    return QByteArray();
}
