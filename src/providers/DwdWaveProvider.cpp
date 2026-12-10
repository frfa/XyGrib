/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "DwdWaveProvider.h"
#include "DwdIconProvider.h"
#include "GribCropper.h"
#include "Util.h"
#include <cstdio>
#include <QTimer>
#include <QDateTime>

namespace {
const char *DWD_WAVE_BASE = "https://opendata.dwd.de/weather/maritime/wave_models";
const int   PAUSE_MS      = 1000;   // courtesy pause between requests
const int   MAX_RETRIES   = 2;      // retries per file (2 s, then 5 s)

// Bytes per forecast step as stored in the saved file (decompressed GRIB2),
// measured with grib_ls (totalLength) on real 12 UTC runs; the sum of a full
// step matched the size of the saved file exactly.
//   sgwh = swh;  swell = shts + swdir + mpts;  wwav = shww + wvdir + mpww
//   wtot = mwd + tm10 (measured on a 00 UTC run)
//   wvwind = dd_10m + sp_10m (measured on a 00 UTC run)
const qint64 GWAM_SGWH = 1069254, GWAM_SWELL = 3550762, GWAM_WWAV = 3636512;
const qint64 EWAM_SGWH =  220575, EWAM_SWELL =  767439, EWAM_WWAV =  765516;
const qint64 GWAM_WTOT = 2567258, EWAM_WTOT =  562240;
const qint64 GWAM_WIND = 2653008, EWAM_WIND =  562240;
}

DwdWaveProvider::DwdWaveProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      stepIndex(0), varIndex(0), attempt(0),
      currentReply(nullptr), probeReply(nullptr), downloadGeneration(0)
{
}

DwdWaveProvider::~DwdWaveProvider()
{
    downloadGeneration++;
    if (currentReply) { currentReply->deleteLater(); currentReply = nullptr; }
    if (probeReply)   { probeReply->deleteLater();   probeReply = nullptr; }
}

bool DwdWaveProvider::handles(const QString &atmModel, const QString &wvModel)
{
    return atmModel == "None" && (wvModel == "GWAM" || wvModel == "EWAM");
}

int DwdWaveProvider::horizonHours(const QString &wvModel)
{
    return wvModel == "EWAM" ? 78 : 174;
}

qint64 DwdWaveProvider::bytesPerStep(const QString &wvModel, bool sgwh, bool swell,
                                     bool wwav, bool wtot, bool wvwind)
{
    bool ewam = (wvModel == "EWAM");
    qint64 perStep = 0;
    if (sgwh)  perStep += ewam ? EWAM_SGWH  : GWAM_SGWH;
    if (swell) perStep += ewam ? EWAM_SWELL : GWAM_SWELL;
    if (wwav)  perStep += ewam ? EWAM_WWAV  : GWAM_WWAV;
    if (wtot)  perStep += ewam ? EWAM_WTOT  : GWAM_WTOT;
    if (wvwind) perStep += ewam ? EWAM_WIND  : GWAM_WIND;
    return perStep;
}

qint64 DwdWaveProvider::estimateBytes(const QString &wvModel, bool sgwh, bool swell,
                                      bool wwav, bool wtot, bool wvwind, int days, int interval)
{
    if (interval < 1 || days < 1) return 0;
    int hours = qMin(days * 24, horizonHours(wvModel));
    qint64 nbrec = hours / interval + 1;
    return nbrec * bytesPerStep(wvModel, sgwh, swell, wwav, wtot, wvwind);
}

double DwdWaveProvider::areaShare(const QString &wvModel, double xmin, double xmax,
                                  double ymin, double ymax)
{
    // Grids of the DWD files: GWAM 1440x699 at 0.25 deg, EWAM 526x721 at
    // 0.1 x 0.05 deg. The saved file keeps the area plus one node on each
    // side (GribCropper); four extra nodes per axis keep the figure on the
    // safe side.
    bool ewam = (wvModel == "EWAM");
    const double nLon = ewam ? 526.0 : 1440.0;
    const double nLat = ewam ? 721.0 : 699.0;
    const double dLon = ewam ? 0.1 : 0.25;
    const double dLat = ewam ? 0.05 : 0.25;
    double nx = qMin(double(int(qAbs(xmax - xmin) / dLon) + 4), nLon);
    double ny = qMin(double(int(qAbs(ymax - ymin) / dLat) + 4), nLat);
    return (nx * ny) / (nLon * nLat);
}

void DwdWaveProvider::stop()
{
    AbstractGribProvider::stop();
    downloadGeneration++;
    if (currentReply) currentReply->abort();
    if (probeReply)   probeReply->abort();
}

void DwdWaveProvider::abort()
{
    stop();
}

QString DwdWaveProvider::fileUrl(const QString &variable, int hour) const
{
    return urlFor(model, cycleDate, cycleHour, variable, hour);
}

QString DwdWaveProvider::urlFor(const QString &model, const QString &cycleDate,
                                const QString &cycleHour, const QString &variable, int hour)
{
    // <base>/<model>/grib/<CC>/<var>/<MODEL>_<VAR>_<YYYYMMDD><CC>_<HHH>.grib2.bz2
    QString file = model + "_" + variable.toUpper() + "_" + cycleDate + cycleHour
                   + "_" + QString::number(hour).rightJustified(3, '0') + ".grib2.bz2";
    return QString(DWD_WAVE_BASE) + "/" + model.toLower() + "/grib/" + cycleHour
           + "/" + variable + "/" + file;
}

void DwdWaveProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    model = params.wvModel;
    isAborted = false;
    downloadGeneration++;
    accumulatedGribData.clear();
    stepBuffer.clear();
    note.clear();
    stepIndex = 0;
    varIndex = 0;
    attempt = 0;

    // Variable order inside each forecast step.
    variables.clear();
    if (params.sgwh)  variables << "swh";
    if (params.swell) variables << "shts" << "mdts" << "mpts";
    if (params.wwav)  variables << "shww" << "mdww" << "mpww";
    if (params.wtot)  variables << "mwd" << "tm10";
    if (params.wvwind) variables << "dd_10m" << "sp_10m";
    if (variables.isEmpty()) {
        emit signalGribLoadError(tr("No wave parameter selected."));
        return;
    }

    int interval = params.interval > 0 ? params.interval : 3;
    int hours = qMin(params.days * 24, horizonHours(model));
    forecastHours.clear();
    for (int h = 0; h <= hours; h += interval) forecastHours.append(h);
    if (!params.forecastHours.isEmpty()) forecastHours = params.forecastHours;

    emit signalGribStartLoadData();

    // Cycle and hours fixed by DwdComboProvider: no probing.
    if (!params.cycleDate.isEmpty()) {
        cycleDate = params.cycleDate;
        cycleHour = QString("%1").arg(params.cycle.toInt(), 2, 10, QChar('0'));
        startSteps();
        return;
    }
    emit signalGribSendMessage(tr("Detecting latest DWD %1 cycle...").arg(model));

    // Candidate cycles (00 and 12 UTC), newest first, never in the future.
    probeCandidates.clear();
    QDateTime now = QDateTime::currentDateTimeUtc();
    QString wanted;
    if (params.cycle != "" && params.cycle.toLower() != "last") {
        wanted = QString("%1").arg(params.cycle.toInt(), 2, 10, QChar('0'));
    }
    for (int back = 0; back <= 2; ++back) {
        QDate d = now.date().addDays(-back);
        const char *hh[] = { "12", "00" };
        for (int i = 0; i < 2; ++i) {
            QString h = hh[i];
            if (!wanted.isEmpty() && h != wanted) continue;
            QDateTime t(d, QTime(h.toInt(), 0), Qt::UTC);
            if (t > now) continue;
            probeCandidates.append(qMakePair(d.toString("yyyyMMdd"), h));
        }
    }
    probeNextCandidate();
}

void DwdWaveProvider::probeNextCandidate()
{
    if (isAborted) return;
    if (probeCandidates.isEmpty()) {
        emit signalGribLoadError(tr("No complete DWD %1 forecast cycle was found on the server.")
                                 .arg(model));
        return;
    }
    QPair<QString,QString> c = probeCandidates.takeFirst();
    cycleDate = c.first;
    cycleHour = c.second;

    // The last file of the series is published last: if it exists, the cycle is complete.
    QNetworkRequest request = Util::makeNetworkRequest(fileUrl("swh", forecastHours.last()));
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    request.setTransferTimeout(30000);
#endif
    if (probeReply) probeReply->deleteLater();
    probeReply = networkManager->head(request);
    connect(probeReply, SIGNAL(finished()), this, SLOT(slotProbeFinished()));
}

void DwdWaveProvider::slotProbeFinished()
{
    if (isAborted || !probeReply) return;
    bool ok = (probeReply->error() == QNetworkReply::NoError);
    probeReply->deleteLater();
    probeReply = nullptr;
    if (ok) startSteps();
    else    probeNextCandidate();
}

void DwdWaveProvider::startSteps()
{
    emit signalGribSendMessage(tr("DWD %1: cycle %2 %3z")
                               .arg(model).arg(cycleDate).arg(cycleHour));
    stepIndex = 0;
    varIndex = 0;
    attempt = 0;
    fetchNext();
}

void DwdWaveProvider::scheduleFetch(int delayMs)
{
    int gen = downloadGeneration;
    QTimer::singleShot(delayMs, this, [this, gen]() {
        if (gen != downloadGeneration || isAborted) return;
        fetchNext();
    });
}

void DwdWaveProvider::fetchNext()
{
    if (isAborted) return;
    int total = forecastHours.size() * variables.size();
    int done = stepIndex * variables.size() + varIndex;
    emit signalGribReadProgress(1, total > 0 ? done * 100 / total : 0, 100);
    emit signalGribSendMessage(tr("Fetching DWD %1 +%2h (%3/%4)...")
                               .arg(model).arg(forecastHours[stepIndex])
                               .arg(done + 1).arg(total));

    QNetworkRequest request = Util::makeNetworkRequest(
            fileUrl(variables[varIndex], forecastHours[stepIndex]));
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    request.setTransferTimeout(30000);
#endif
    if (currentReply) currentReply->deleteLater();
    currentReply = networkManager->get(request);
    connect(currentReply, SIGNAL(finished()), this, SLOT(slotFileFinished()));
}

void DwdWaveProvider::slotFileFinished()
{
    if (isAborted || !currentReply) return;

    QNetworkReply *reply = currentReply;
    currentReply = nullptr;
    QNetworkReply::NetworkError err = reply->error();
    int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray body = (err == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
    reply->deleteLater();

    if (err != QNetworkReply::NoError) {
        bool transient = (http == 429 || http >= 500 || http == 0);
        if (transient && attempt < MAX_RETRIES) {
            int delay = (attempt == 0) ? 2000 : 5000;
            attempt++;
            fprintf(stderr, "[DWD wave] HTTP %d, retry %d\n", http, attempt);
            scheduleFetch(delay);
            return;
        }
        failCurrent(http == 404 ? tr("file not published")
                                : tr("network error (HTTP %1)").arg(http));
        return;
    }

    QByteArray grib;
    if (body.startsWith("BZh")) grib = DwdIconProvider::decompressBz2(body);
    if (!grib.startsWith("GRIB")) {
        failCurrent(tr("invalid data received"));
        return;
    }

    attempt = 0;
    stepBuffer.append(grib);
    varIndex++;
    if (varIndex >= variables.size()) {
        finishStep();
    } else {
        scheduleFetch(PAUSE_MS);
    }
}

void DwdWaveProvider::failCurrent(const QString &reason)
{
    // A step is kept only if all its variables arrived; the series stops at
    // the first failure so that a file never mixes different cycles or gaps.
    int hour = forecastHours[stepIndex];
    fprintf(stderr, "[DWD wave] %s +%dh %s: %s\n", qPrintable(model), hour,
            qPrintable(variables[varIndex]), qPrintable(reason));
    if (stepIndex == 0) {
        emit signalGribLoadError(tr("DWD %1 download failed at +%2h (%3).")
                                 .arg(model).arg(hour).arg(reason));
        return;
    }
    note = tr("incomplete: DWD published data only up to +%1 h (%2)")
           .arg(forecastHours[stepIndex - 1]).arg(reason);
    finishDownload();
}

void DwdWaveProvider::finishStep()
{
    accumulatedGribData.append(stepBuffer);
    stepBuffer.clear();
    emit signalGribReadProgress(2, accumulatedGribData.size(), accumulatedGribData.size() + 1024);
    stepIndex++;
    varIndex = 0;
    if (stepIndex >= forecastHours.size()) finishDownload();
    else scheduleFetch(PAUSE_MS);
}

void DwdWaveProvider::finishDownload()
{
    if (isAborted) return;
    QString outFileName = QString("%1_%2_%3z.grb2")
            .arg(model.toLower()).arg(cycleDate).arg(cycleHour);
    QString msg = tr("DWD %1 data downloaded (cycle %2 %3z)")
                  .arg(model).arg(cycleDate).arg(cycleHour);
    if (!note.isEmpty()) msg += " - " + note;
    msg += tr(" - Source: Deutscher Wetterdienst, CC BY 4.0");
    emit signalGribReadProgress(1, 100, 100);
    emit signalGribSendMessage(msg);
    accumulatedGribData = GribCropper::cropToArea(accumulatedGribData,
            requestParams.x0, requestParams.x1, requestParams.y0, requestParams.y1);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}
