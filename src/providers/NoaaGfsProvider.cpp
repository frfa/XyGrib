/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "NoaaGfsProvider.h"
#include "Util.h"
#include <QDebug>
#include <QEventLoop>

NoaaGfsProvider::NoaaGfsProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      currentStepIndex(0),
      usingNomadsFilter(true),
      usingFallback(false),
      totalBytesDownloaded(0),
      currentReply(nullptr),
      currentRangeIndex(0),
      currentHour(0),
      atmRequested(true),
      waveRequested(false),
      inWavePhase(false),
      waveStepIndex(0),
      waveFilesOk(0)
{
}

NoaaGfsProvider::~NoaaGfsProvider()
{
    if (currentReply) {
        currentReply->deleteLater();
        currentReply = nullptr;
    }
}

void NoaaGfsProvider::stop()
{
    AbstractGribProvider::stop();
    if (currentReply) {
        currentReply->abort();
    }
}

void NoaaGfsProvider::abort()
{
    stop();
}

void NoaaGfsProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    downloadGeneration++;   // drop requests still waiting from a previous download
    accumulatedGribData.clear();
    totalBytesDownloaded = 0;
    currentStepIndex = 0;
    usingNomadsFilter = true;
    usingFallback = false;
    inWavePhase = false;
    waveStepIndex = 0;
    waveFilesOk = 0;
    waveNote.clear();

    // The only wave source available without the legacy server is NOAA GFS-Wave,
    // which is a WAVEWATCH III run: it is what the "WW3" entry maps to.
    // GWAM and EWAM (DWD) are downloaded directly (DwdWaveProvider) only as
    // wave-only requests; combining them with an atmospheric model is not supported yet.
    if (params.wvModel == "GWAM" || params.wvModel == "EWAM") {
        emit signalGribLoadError(tr(
            "The %1 wave model can only be downloaded directly with the "
            "atmospheric model set to 'None'.\n\n"
            "Please select 'None' as atmospheric model, or use 'WW3' "
            "(NOAA GFS-Wave) together with this atmospheric model.").arg(params.wvModel));
        return;
    }

    atmRequested = (params.atmModel != "None");
    bool waveParams = params.sgwh || params.swell || params.wwav;
    waveRequested = (params.wvModel == "WW3") && waveParams;

    // WW3 selected but none of the wave checkboxes ticked: nothing to download
    if (params.wvModel == "WW3" && !waveParams) {
        if (!atmRequested) {
            emit signalGribLoadError(tr("No wave parameters are selected."));
            return;
        }
        waveNote = tr("No wave parameters selected: wave data skipped");
    }

    // Build forecast hours list
    forecastHours.clear();
    int maxHours = params.days * 24;
    int stepInt = params.interval > 0 ? params.interval : 3;
    for (int h = 0; h <= maxHours; h += stepInt) {
        forecastHours.append(h);
    }

    // Wave only: skip the atmospheric phase and go straight to GFS-Wave
    if (!atmRequested) {
        currentStepIndex = forecastHours.size();
    }

    emit signalGribSendMessage(tr("Checking latest NOAA cycle..."));
    emit signalGribStartLoadData();

    resolveCycleAndStart();
}

void NoaaGfsProvider::resolveCycleAndStart()
{
    if (isAborted) return;

    if (requestParams.cycle != "" && requestParams.cycle.toLower() != "last") {
        cycleHour = requestParams.cycle;
        if (cycleHour.length() == 1) cycleHour = "0" + cycleHour;
        cycleDate = QDateTime::currentDateTimeUtc().toString("yyyyMMdd");
        processNextStep();
        return;
    }

    QDateTime now = QDateTime::currentDateTimeUtc();
    int hourUtc = now.time().hour();

    // NOAA GFS runs (00, 06, 12, 18) are published ~4.5 hours after run time
    if (hourUtc >= 22) cycleHour = "18";
    else if (hourUtc >= 16) cycleHour = "12";
    else if (hourUtc >= 10) cycleHour = "06";
    else if (hourUtc >= 4) cycleHour = "00";
    else {
        // Earlier than 04:00 UTC -> yesterday's 18z run
        cycleHour = "18";
        now = now.addDays(-1);
    }
    cycleDate = now.toString("yyyyMMdd");

    processNextStep();
}

void NoaaGfsProvider::processNextStep()
{
    if (isAborted) return;

    if (currentStepIndex >= forecastHours.size()) {
        // Atmospheric phase complete. Wave data follows on the same cycle,
        // unless the atmosphere produced nothing (then it is reported as an error).
        if (waveRequested && !inWavePhase
                && (!atmRequested || !accumulatedGribData.isEmpty())) {
            inWavePhase = true;
            waveStepIndex = 0;
            waveFilesOk = 0;
            processNextWaveStep();
            return;
        }
        finishDownload();
        return;
    }

    currentHour = forecastHours[currentStepIndex];
    int percent = (currentStepIndex * 100) / forecastHours.size();
    
    if (usingNomadsFilter) {
        emit signalGribReadProgress(1, percent, 100);
        fetchNomadsForStep(currentHour);
    } else {
        emit signalGribSendMessage(tr("Fetching NOAA AWS S3 index (+%1h)...").arg(currentHour));
        emit signalGribReadProgress(1, percent, 100);
        fetchIdxForStep(currentHour);
    }
}

QUrl NoaaGfsProvider::buildNomadsFilterUrl(int hour)
{
    QString resScript = "filter_gfs_0p25.pl";
    QString resStr = "0p25";
    if (requestParams.resolution == 0.50f) {
        resScript = "filter_gfs_0p50.pl";
        resStr = "0p50";
    } else if (requestParams.resolution == 1.0f) {
        resScript = "filter_gfs_1p00.pl";
        resStr = "1p00";
    }

    QString hourStr = QString("%1").arg(hour, 3, 10, QChar('0'));
    // The 0.50 deg GFS is published as "pgrb2full": the NOMADS filter rejects
    // "pgrb2" for it with HTTP 500 ("Filename does not match legal pattern").
    QString gfsFile = (resStr == "0p50") ? "pgrb2full" : "pgrb2";
    QString fileName = QString("gfs.t%1z.%2.%3.f%4").arg(cycleHour).arg(gfsFile).arg(resStr).arg(hourStr);
    QString dirPath = QString("/gfs.%1/%2/atmos").arg(cycleDate).arg(cycleHour);

    QUrlQuery query;
    query.addQueryItem("file", fileName);
    query.addQueryItem("dir", dirPath);

    // Subregion bounds clipping
    query.addQueryItem("subregion", "on");
    query.addQueryItem("toplat", QString::number(requestParams.y1, 'f', 2));
    query.addQueryItem("bottomlat", QString::number(requestParams.y0, 'f', 2));
    query.addQueryItem("leftlon", QString::number(requestParams.x0, 'f', 2));
    query.addQueryItem("rightlon", QString::number(requestParams.x1, 'f', 2));

    // Variable & Level filters
    if (requestParams.pressure) {
        query.addQueryItem("var_PRMSL", "on");
        query.addQueryItem("lev_mean_sea_level", "on");
    }
    if (requestParams.wind) {
        query.addQueryItem("var_UGRD", "on");
        query.addQueryItem("var_VGRD", "on");
        query.addQueryItem("lev_10_m_above_ground", "on");
    }
    if (requestParams.temp) {
        query.addQueryItem("var_TMP", "on");
        query.addQueryItem("lev_2_m_above_ground", "on");
    }
    if (requestParams.humid) {
        query.addQueryItem("var_RH", "on");
        query.addQueryItem("lev_2_m_above_ground", "on");
    }
    if (requestParams.rain) {
        query.addQueryItem("var_APCP", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.cloud) {
        query.addQueryItem("var_TCDC", "on");
        query.addQueryItem("lev_entire_atmosphere", "on");
    }
    if (requestParams.isotherm0) {
        query.addQueryItem("var_HGT", "on");
        query.addQueryItem("lev_0C_isotherm", "on");
    }
    if (requestParams.GUSTsfc) {
        query.addQueryItem("var_GUST", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.CAPEsfc) {
        query.addQueryItem("var_CAPE", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.CINsfc) {
        query.addQueryItem("var_CIN", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.reflectivity) {
        query.addQueryItem("var_REFC", "on");
        query.addQueryItem("lev_entire_atmosphere", "on");
    }
    if (requestParams.snowDepth) {
        query.addQueryItem("var_SNOD", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.snowCateg) {
        query.addQueryItem("var_CSNOW", "on");
        query.addQueryItem("lev_surface", "on");
    }
    if (requestParams.frzRainCateg) {
        query.addQueryItem("var_CFRZR", "on");
        query.addQueryItem("lev_surface", "on");
    }

    // Isobaric Levels
    bool hasIsobaric = false;
    if (requestParams.altitudeData200) { query.addQueryItem("lev_200_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData300) { query.addQueryItem("lev_300_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData400) { query.addQueryItem("lev_400_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData500) { query.addQueryItem("lev_500_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData600) { query.addQueryItem("lev_600_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData700) { query.addQueryItem("lev_700_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData850) { query.addQueryItem("lev_850_mb", "on"); hasIsobaric = true; }
    if (requestParams.altitudeData925) { query.addQueryItem("lev_925_mb", "on"); hasIsobaric = true; }

    if (hasIsobaric) {
        query.addQueryItem("var_HGT", "on");
        query.addQueryItem("var_TMP", "on");
        query.addQueryItem("var_UGRD", "on");
        query.addQueryItem("var_VGRD", "on");
        query.addQueryItem("var_RH", "on");
    }

    QUrl url(QString("https://nomads.ncep.noaa.gov/cgi-bin/%1").arg(resScript));
    url.setQuery(query);
    return url;
}

// Single exit point towards NOMADS: waits for whatever is left of the pause, then requests.
// While waiting it reports the countdown; when done it emits fetchMsg.
void NoaaGfsProvider::nomadsGet(const QUrl &url, void (NoaaGfsProvider::*slot)(), const QString &fetchMsg)
{
    nomadsTick(url, slot, downloadGeneration, fetchMsg);
}

// One step of the wait. Re-reads the lastNomadsEnd clock on every tick (no drift)
// and re-arms itself with singleShot, so there is no QTimer object to free.
void NoaaGfsProvider::nomadsTick(const QUrl &url, void (NoaaGfsProvider::*slot)(), int gen, const QString &fetchMsg)
{
    // aborted, or restarted, while waiting: leave without emitting anything
    if (isAborted || gen != downloadGeneration) return;

    int remaining = 0;
    if (lastNomadsEnd.isValid())
        remaining = kNomadsPauseMs - (int) lastNomadsEnd.elapsed();

    if (remaining > 0) {
        emit signalGribSendMessage(tr("Waiting %1 s (NOMADS policy)...").arg((remaining + 999) / 1000));

        // Keep the bar moving during the wait: step in flight plus the share of
        // the pause already elapsed, as a percentage of the current phase.
        const int nSteps = forecastHours.size();
        if (nSteps > 0) {
            const int stepNow = inWavePhase ? waveStepIndex : currentStepIndex;
            const double frac = 1.0 - double(remaining) / double(kNomadsPauseMs);
            emit signalGribReadProgress(1, int(100.0 * (stepNow + frac) / nSteps), 100);
        }
        QTimer::singleShot(qMin(remaining, 1000), this, [this, url, slot, gen, fetchMsg]() {
            nomadsTick(url, slot, gen, fetchMsg);
        });
        return;
    }

    emit signalGribSendMessage(fetchMsg);
    QNetworkRequest request = Util::makeNetworkRequest(url.toString());
    if (currentReply) {
        currentReply->deleteLater();
    }
    currentReply = networkManager->get(request);
    connect(currentReply, &QNetworkReply::finished, this, slot);
}

void NoaaGfsProvider::fetchNomadsForStep(int hour)
{
    QUrl nomadsUrl = buildNomadsFilterUrl(hour);

    nomadsGet(nomadsUrl, &NoaaGfsProvider::slotNomadsStepFinished,
              tr("Fetching NOAA NOMADS GRIB filter (+%1h, bounded area)...").arg(hour));
}

void NoaaGfsProvider::slotNomadsStepFinished()
{
    lastNomadsEnd.start();
    if (isAborted) return;

    if (currentReply && currentReply->error() == QNetworkReply::NoError) {
        QByteArray chunk = currentReply->readAll();
        
        // Verify valid GRIB stream (starts with "GRIB")
        if (chunk.size() >= 4 && chunk.startsWith("GRIB")) {
            accumulatedGribData.append(chunk);
            totalBytesDownloaded += chunk.size();

            emit signalGribReadProgress(2, accumulatedGribData.size(), accumulatedGribData.size() + 1024);
            emit signalGribSendMessage(tr("Downloaded %1 KB (step %2/%3)...")
                                          .arg(totalBytesDownloaded / 1024)
                                          .arg(currentStepIndex + 1)
                                          .arg(forecastHours.size()));

            currentReply->deleteLater();
            currentReply = nullptr;

            currentStepIndex++;
            processNextStep();
            return;
        }
    }

    // If NOMADS CGI filter failed or returned non-GRIB error message, switch to S3 Range requests
    if (currentReply) {
        currentReply->deleteLater();
        currentReply = nullptr;
    }

    usingNomadsFilter = false;
    processNextStep();
}

void NoaaGfsProvider::fetchIdxForStep(int hour)
{
    QString host = "https://noaa-gfs-bdp-pds.s3.amazonaws.com";
    QString resStr = "0p25";
    if (requestParams.resolution == 0.50f) resStr = "0p50";
    else if (requestParams.resolution == 1.0f) resStr = "1p00";

    QString hourStr = QString("%1").arg(hour, 3, 10, QChar('0'));
    QString urlStr = QString("%1/gfs.%2/%3/atmos/gfs.t%3z.pgrb2.%4.f%5.idx")
                         .arg(host)
                         .arg(cycleDate)
                         .arg(cycleHour)
                         .arg(resStr)
                         .arg(hourStr);

    QNetworkRequest request = Util::makeNetworkRequest(urlStr);
    if (currentReply) {
        currentReply->deleteLater();
    }
    currentReply = networkManager->get(request);
    connect(currentReply, SIGNAL(finished()), this, SLOT(slotIdxFinished()));
}

void NoaaGfsProvider::slotIdxFinished()
{
    if (isAborted) return;

    if (!currentReply || currentReply->error() != QNetworkReply::NoError) {
        if (currentStepIndex == 0) {
            emit signalGribLoadError(tr("Failed to fetch GFS index file from NOAA server: ") + 
                                     (currentReply ? currentReply->errorString() : "Unknown error"));
            return;
        }
        currentStepIndex++;
        processNextStep();
        return;
    }

    QByteArray idxData = currentReply->readAll();
    currentReply->deleteLater();
    currentReply = nullptr;

    QString idxText = QString::fromUtf8(idxData);
    QStringList lines = idxText.split('\n');

    QVector<ByteRange> ranges;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].trimmed().isEmpty()) continue;
        QStringList parts = lines[i].split(':');
        if (parts.size() < 5) continue;

        qint64 startByte = parts[1].toLongLong();
        qint64 endByte = -1;
        if (i + 1 < lines.size()) {
            QStringList nextParts = lines[i + 1].split(':');
            if (nextParts.size() >= 2) {
                endByte = nextParts[1].toLongLong() - 1;
            }
        }

        QString varName = parts[3];
        QString levelStr = parts[4];

        if (isVariableRequested(varName, levelStr)) {
            ByteRange br;
            br.start = startByte;
            br.end = endByte;
            ranges.append(br);
        }
    }

    if (ranges.isEmpty()) {
        ByteRange fullRange = {0, -1};
        ranges.append(fullRange);
    }

    pendingRanges = ranges;
    currentRangeIndex = 0;
    fetchByteRangesForStep(currentHour, pendingRanges);
}

bool NoaaGfsProvider::isVariableRequested(const QString &var, const QString &level)
{
    if (requestParams.pressure && (var == "PRMSL" || var == "MSLET")) return true;
    if (requestParams.wind && (var == "UGRD" || var == "VGRD") && level.contains("10 m above ground")) return true;
    if (requestParams.temp && var == "TMP" && level.contains("2 m above ground")) return true;
    if (requestParams.humid && var == "RH" && level.contains("2 m above ground")) return true;
    if (requestParams.rain && (var == "APCP" || var == "PRATE")) return true;
    if (requestParams.cloud && (var == "TCDC" || var == "LCDC" || var == "MCDC" || var == "HCDC")) return true;
    if (requestParams.isotherm0 && var == "HGT" && level.contains("0C isotherm")) return true;
    if (requestParams.snowDepth && var == "SNOD") return true;
    if (requestParams.snowCateg && var == "CSNOW") return true;
    if (requestParams.frzRainCateg && var == "CFRZR") return true;
    if (requestParams.CAPEsfc && var == "CAPE" && level.contains("surface")) return true;
    if (requestParams.CINsfc && var == "CIN" && level.contains("surface")) return true;
    if (requestParams.reflectivity && (var == "REFC" || var == "Reflectivity")) return true;
    if (requestParams.GUSTsfc && var == "GUST" && level.contains("surface")) return true;

    if (level.contains("mb") || level.contains("hPa")) {
        bool levelMatched = false;
        if (requestParams.altitudeData200 && level.contains("200")) levelMatched = true;
        if (requestParams.altitudeData300 && level.contains("300")) levelMatched = true;
        if (requestParams.altitudeData400 && level.contains("400")) levelMatched = true;
        if (requestParams.altitudeData500 && level.contains("500")) levelMatched = true;
        if (requestParams.altitudeData600 && level.contains("600")) levelMatched = true;
        if (requestParams.altitudeData700 && level.contains("700")) levelMatched = true;
        if (requestParams.altitudeData850 && level.contains("850")) levelMatched = true;
        if (requestParams.altitudeData925 && level.contains("925")) levelMatched = true;

        if (levelMatched && (var == "HGT" || var == "TMP" || var == "UGRD" || var == "VGRD" || var == "RH" || var == "VVEL")) {
            return true;
        }
    }

    return false;
}

void NoaaGfsProvider::fetchByteRangesForStep(int hour, const QVector<ByteRange> &ranges)
{
    if (isAborted) return;

    if (currentRangeIndex >= ranges.size()) {
        currentStepIndex++;
        processNextStep();
        return;
    }

    ByteRange range = ranges[currentRangeIndex];

    QString host = "https://noaa-gfs-bdp-pds.s3.amazonaws.com";
    QString resStr = "0p25";
    if (requestParams.resolution == 0.50f) resStr = "0p50";
    else if (requestParams.resolution == 1.0f) resStr = "1p00";

    QString hourStr = QString("%1").arg(hour, 3, 10, QChar('0'));
    QString urlStr = QString("%1/gfs.%2/%3/atmos/gfs.t%3z.pgrb2.%4.f%5")
                         .arg(host)
                         .arg(cycleDate)
                         .arg(cycleHour)
                         .arg(resStr)
                         .arg(hourStr);

    QNetworkRequest request = Util::makeNetworkRequest(urlStr);
    if (range.end >= 0) {
        QString rangeHeader = QString("bytes=%1-%2").arg(range.start).arg(range.end);
        request.setRawHeader("Range", rangeHeader.toUtf8());
    } else if (range.start > 0) {
        QString rangeHeader = QString("bytes=%1-").arg(range.start);
        request.setRawHeader("Range", rangeHeader.toUtf8());
    }

    if (currentReply) {
        currentReply->deleteLater();
    }
    currentReply = networkManager->get(request);
    connect(currentReply, SIGNAL(finished()), this, SLOT(signalGribByteChunkFinished()));
}

void NoaaGfsProvider::signalGribByteChunkFinished()
{
    if (isAborted) return;

    if (currentReply && (currentReply->error() == QNetworkReply::NoError || 
                         currentReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 206)) {
        QByteArray chunk = currentReply->readAll();
        accumulatedGribData.append(chunk);
        totalBytesDownloaded += chunk.size();

        emit signalGribReadProgress(2, accumulatedGribData.size(), accumulatedGribData.size() + 1024);
        emit signalGribSendMessage(tr("Downloaded %1 KB (step %2/%3)...")
                                      .arg(totalBytesDownloaded / 1024)
                                      .arg(currentStepIndex + 1)
                                      .arg(forecastHours.size()));
    }

    currentReply->deleteLater();
    currentReply = nullptr;

    currentRangeIndex++;
    fetchByteRangesForStep(currentHour, pendingRanges);
}

// ---------------------------------------------------------------------------
// GFS-Wave (NOAA WAVEWATCH III) through the NOMADS wave filter
// ---------------------------------------------------------------------------

QUrl NoaaGfsProvider::buildWaveFilterUrl(int hour)
{
    QString hourStr = QString("%1").arg(hour, 3, 10, QChar('0'));
    QString fileName = QString("gfswave.t%1z.global.0p25.f%2.grib2").arg(cycleHour).arg(hourStr);
    QString dirPath = QString("/gfs.%1/%2/wave/gridded").arg(cycleDate).arg(cycleHour);

    QUrlQuery query;
    query.addQueryItem("dir", dirPath);
    query.addQueryItem("file", fileName);

    // All variables and levels, as in xygrib-noaa.sh: the wave filter returns the
    // swell partitions encoded with typeOfFirstFixedSurface = 241 and XyGrib keeps
    // only the records it knows how to display.
    query.addQueryItem("all_var", "on");
    query.addQueryItem("all_lev", "on");

    // Subregion bounds clipping
    query.addQueryItem("subregion", "");
    query.addQueryItem("toplat", QString::number(requestParams.y1, 'f', 2));
    query.addQueryItem("bottomlat", QString::number(requestParams.y0, 'f', 2));
    query.addQueryItem("leftlon", QString::number(requestParams.x0, 'f', 2));
    query.addQueryItem("rightlon", QString::number(requestParams.x1, 'f', 2));

    QUrl url("https://nomads.ncep.noaa.gov/cgi-bin/filter_gfswave.pl");
    url.setQuery(query);
    return url;
}

void NoaaGfsProvider::processNextWaveStep()
{
    if (isAborted) return;

    if (waveStepIndex >= forecastHours.size()) {
        finishDownload();
        return;
    }

    currentHour = forecastHours[waveStepIndex];
    int percent = (waveStepIndex * 100) / forecastHours.size();

    emit signalGribReadProgress(1, percent, 100);

    nomadsGet(buildWaveFilterUrl(currentHour), &NoaaGfsProvider::slotWaveStepFinished,
              tr("Fetching NOAA GFS-Wave (+%1h, bounded area)...").arg(currentHour));
}

void NoaaGfsProvider::slotWaveStepFinished()
{
    lastNomadsEnd.start();
    if (isAborted) return;

    // Three outcomes, reported differently to the user:
    //  - WaveStepOk     : a GRIB message was received
    //  - WaveStepEnd    : the file is not there (HTTP 404, or NOMADS answering with a
    //                     non-GRIB body): not published yet, or end of the published horizon
    //  - WaveStepFailed : anything else (network error, timeout, HTTP 5xx...)
    enum WaveStepOutcome { WaveStepOk, WaveStepEnd, WaveStepFailed };
    WaveStepOutcome outcome = WaveStepFailed;
    QString failure = tr("no reply");

    if (currentReply) {
        int httpCode = currentReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QNetworkReply::NetworkError netError = currentReply->error();

        if (netError == QNetworkReply::NoError) {
            QByteArray chunk = currentReply->readAll();
            // NOMADS can answer 200 with an HTML message when the file is not there
            if (chunk.size() >= 4 && chunk.startsWith("GRIB")) {
                accumulatedGribData.append(chunk);
                totalBytesDownloaded += chunk.size();
                waveFilesOk++;
                outcome = WaveStepOk;

                emit signalGribReadProgress(2, accumulatedGribData.size(), accumulatedGribData.size() + 1024);
                emit signalGribSendMessage(tr("Downloaded %1 KB (wave step %2/%3)...")
                                              .arg(totalBytesDownloaded / 1024)
                                              .arg(waveStepIndex + 1)
                                              .arg(forecastHours.size()));
            } else {
                outcome = WaveStepEnd;
            }
        } else if (httpCode == 404 || netError == QNetworkReply::ContentNotFoundError) {
            outcome = WaveStepEnd;
        } else {
            failure = (httpCode > 0) ? tr("HTTP error %1").arg(httpCode)
                                     : currentReply->errorString();
        }
        currentReply->deleteLater();
        currentReply = nullptr;
    }

    if (outcome == WaveStepOk) {
        waveStepIndex++;
        processNextWaveStep();
        return;
    }

    // The wave phase stops here. What was already received is kept, and the
    // cycle is never mixed with another one (same policy as xygrib-noaa.sh).
    if (waveFilesOk > 0) {
        int lastOk = forecastHours[waveStepIndex - 1];
        if (outcome == WaveStepEnd)
            waveNote = tr("GFS-Wave is published only up to +%1h (requested +%2h)")
                           .arg(lastOk).arg(forecastHours.last());
        else
            waveNote = tr("GFS-Wave download interrupted after +%1h (%2)")
                           .arg(lastOk).arg(failure);
    } else {
        if (outcome == WaveStepEnd)
            waveNote = tr("GFS-Wave is not available for the %1z cycle of %2")
                           .arg(cycleHour).arg(cycleDate);
        else
            waveNote = tr("GFS-Wave download failed (%1)").arg(failure);
    }
    finishDownload();
}

void NoaaGfsProvider::finishDownload()
{
    if (accumulatedGribData.isEmpty()) {
        if (atmRequested) {
            emit signalGribLoadError(tr("No data downloaded from NOAA provider."));
        } else {
            QString msg = tr("No GFS-Wave data downloaded from NOAA provider.");
            if (!waveNote.isEmpty())
                msg += "\n\n" + waveNote + ".";
            msg += tr(" Try again later.");
            emit signalGribLoadError(msg);
        }
        return;
    }

    QString prefix = "gfs";
    if (waveFilesOk > 0)
        prefix = atmRequested ? "gfs_ww3" : "gfswave";

    QString outFileName = QString("%1_%2_%3z.grb2").arg(prefix).arg(cycleDate).arg(cycleHour);

    // The wave note goes in the final message: a message emitted earlier would be
    // replaced by this one before the user could read it.
    QString doneMsg = tr("Finished downloading %1 KB").arg(accumulatedGribData.size() / 1024);
    if (!waveNote.isEmpty())
        doneMsg += " - " + waveNote + ".";
    emit signalGribSendMessage(doneMsg);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}
