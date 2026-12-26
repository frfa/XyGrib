/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "MfwamComboProvider.h"
#include "MeteoFranceProvider.h"
#include "MfwamProvider.h"
#include "Util.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QTimer>

namespace {
const int MAX_HOUR = 48;
const int MAX_RETRIES = 2;
const int BACK_HOURS = 48;      // how far back a run is looked for

// MFWAM 0.025 stops at +48 h on the 00z and 12z runs, at +42 h on 06z and 18z
QVector<int> hoursInRun(const QVector<int> &hours, const QString &run)
{
    const int horizon = (run.mid(11, 2).toInt() % 12 == 0) ? MAX_HOUR : 42;
    QVector<int> out;
    for (int h : hours) {
        if (h <= horizon) out.append(h);
    }
    return out;
}
}

MfwamComboProvider::MfwamComboProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      probeStage(0), attempt(0), generation(0),
      waveProvider(nullptr), atmProvider(nullptr)
{
}

MfwamComboProvider::~MfwamComboProvider()
{
    generation++;
    if (probeReply) probeReply->deleteLater();
}

bool MfwamComboProvider::handles(const QString &atmModel, const QString &wvModel)
{
    return atmModel.startsWith("Arome") && wvModel == "MFWAM";
}

QVector<int> MfwamComboProvider::commonHours(int days, int interval)
{
    QVector<int> out;
    for (int h : MfwamProvider::stepsFor(days, interval, true)) {
        if (h <= MAX_HOUR) out.append(h);
    }
    return out;
}

void MfwamComboProvider::stop()
{
    AbstractGribProvider::stop();
    generation++;
    if (probeReply)   probeReply->abort();
    if (waveProvider) waveProvider->stop();
    if (atmProvider)  atmProvider->stop();
}

void MfwamComboProvider::abort()
{
    stop();
}

void MfwamComboProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    generation++;
    attempt = 0;
    probeStage = 0;
    skippedRun.clear();
    waveData.clear();
    accumulatedGribData.clear();

    // Outside the 0.025 deg domain MfwamProvider would use the global grid
    if (!MfwamProvider::useRegional(params.x0, params.x1, params.y0, params.y1)) {
        emit signalGribLoadError(tr("AROME + MFWAM needs an area inside 38-53 N, 8 W - 12 E."));
        return;
    }
    hours = commonHours(params.days, params.interval > 0 ? params.interval : 3);
    if (hours.isEmpty()) {
        emit signalGribLoadError(tr("No forecast step is common to AROME and MFWAM."));
        return;
    }

    emit signalGribStartLoadData();
    emit signalGribSendMessage(tr("Météo-France: looking for the latest AROME + MFWAM run..."));

    // MFWAM runs are 6 h apart: newest first, never in the future
    baseUrl = MeteoFranceProvider::openDataUrl();
    const bool last = params.cycle.isEmpty() || params.cycle.toLower() == "last";
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QDateTime t = now.addSecs(-(now.time().hour() % 6 * 3600
                                      + now.time().minute() * 60 + now.time().second()));
    candidates.clear();
    for (int back = 0; back <= BACK_HOURS; back += 6) {
        const QDateTime run = t.addSecs(-back * 3600);
        if (last || run.time().hour() == params.cycle.toInt())
            candidates << run.toString("yyyy-MM-dd'T'HH':00:00Z'");
    }
    sendProbe();
}

void MfwamComboProvider::sendProbe()
{
    if (isAborted) return;
    if (candidates.isEmpty()) {
        emit signalGribLoadError(tr("No Météo-France run with both AROME and MFWAM data "
                                    "up to +%1 h was found on the server.").arg(hours.last()));
        return;
    }
    const QString run = candidates.first();
    const QString url = (probeStage == 0)
            ? MeteoFranceProvider::listingUrl(baseUrl, run, "arome/0025")
            : MfwamProvider::fileUrl(baseUrl, run, "0025", hoursInRun(hours, run).last());

    QNetworkRequest request = Util::makeNetworkRequest(url);
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    request.setTransferTimeout(30000);
#endif
    probeReply = (probeStage == 0) ? networkManager->get(request)
                                   : networkManager->head(request);
    connect(probeReply.data(), &QNetworkReply::finished,
            this, &MfwamComboProvider::slotProbeFinished);
}

void MfwamComboProvider::nextCandidate()
{
    candidates.removeFirst();
    probeStage = 0;
    sendProbe();
}

void MfwamComboProvider::slotProbeFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (isAborted || reply != probeReply) return;
    probeReply = nullptr;

    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool ok = reply->error() == QNetworkReply::NoError && http == 200;

    // A network or server problem must not silently select an older run
    if (!ok && (http == 0 || http == 429 || http >= 500)) {
        if (attempt++ >= MAX_RETRIES) {
            emit signalGribLoadError(tr("Météo-France server error (HTTP %1): %2")
                                     .arg(http).arg(reply->errorString()));
            return;
        }
        const int gen = generation;
        QTimer::singleShot(2000, this, [this, gen]() {
            if (gen == generation) sendProbe();
        });
        return;
    }
    attempt = 0;

    if (probeStage == 0) {
        const QByteArray xml = ok ? reply->readAll() : QByteArray();
        if (ok && MeteoFranceProvider::listingReaches(xml,
                       hoursInRun(hours, candidates.first()).last())) {
            probeStage = 1;
            sendProbe();
            return;
        }
        if (ok && skippedRun.isEmpty() && MeteoFranceProvider::listingReaches(xml, 0))
            skippedRun = candidates.first();
        nextCandidate();
        return;
    }
    if (!ok) {
        if (skippedRun.isEmpty()) skippedRun = candidates.first();
        nextCandidate();
        return;
    }
    hours = hoursInRun(hours, candidates.first());
    emit signalGribSendMessage(tr("AROME + MFWAM: run %1z").arg(candidates.first().left(13)));
    startWaves();
}

GribRequestParams MfwamComboProvider::childParams() const
{
    const QString run = candidates.first();
    GribRequestParams p = requestParams;
    p.cycleDate = run.left(10).remove('-');
    p.cycle = run.mid(11, 2);
    p.forecastHours = hours;
    return p;
}

void MfwamComboProvider::forwardSignals(AbstractGribProvider *child)
{
    connect(child, &AbstractGribProvider::signalGribReadProgress,
            this, &AbstractGribProvider::signalGribReadProgress);
    connect(child, &AbstractGribProvider::signalGribSendMessage,
            this, &AbstractGribProvider::signalGribSendMessage);
    connect(child, &AbstractGribProvider::signalGribLoadError,
            this, &AbstractGribProvider::signalGribLoadError);
}

void MfwamComboProvider::startWaves()
{
    if (waveProvider) waveProvider->deleteLater();
    waveProvider = new MfwamProvider(networkManager, this);
    forwardSignals(waveProvider);
    connect(waveProvider, &AbstractGribProvider::signalGribDataReceived,
            this, &MfwamComboProvider::slotWaveData);
    waveProvider->startDownload(childParams());
}

void MfwamComboProvider::slotWaveData(QByteArray *content, QString)
{
    if (isAborted) return;
    waveData = *content;
    startAtmosphere();
}

void MfwamComboProvider::startAtmosphere()
{
    if (atmProvider) atmProvider->deleteLater();
    atmProvider = new MeteoFranceProvider(networkManager, this);
    forwardSignals(atmProvider);
    connect(atmProvider, &AbstractGribProvider::signalGribDataReceived,
            this, &MfwamComboProvider::slotAtmData);
    atmProvider->startDownload(childParams());
}

void MfwamComboProvider::slotAtmData(QByteArray *content, QString)
{
    if (isAborted) return;
    accumulatedGribData = *content;
    accumulatedGribData.append(waveData);
    waveData.clear();

    const QString run = candidates.first();
    const QString outFileName = QString("arome-mfwam_0p025_%1_%2z.grb2")
            .arg(run.left(10).remove('-'), run.mid(11, 2));
    QString msg = tr("AROME + MFWAM data downloaded (run %1z) - Source: Météo-France")
                      .arg(run.left(13));
    const int asked = commonHours(requestParams.days,
            requestParams.interval > 0 ? requestParams.interval : 3).last();
    if (hours.last() < asked)
        msg += "\n" + tr("MFWAM limits this run to +%1 h").arg(hours.last());
    if (!skippedRun.isEmpty())
        msg += "\n" + tr("The newer run %1z is not complete for both models yet")
                          .arg(skippedRun.left(13));
    emit signalGribReadProgress(1, 100, 100);
    emit signalGribSendMessage(msg);
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}
