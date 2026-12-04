/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#include "DwdComboProvider.h"
#include "DwdWaveProvider.h"
#include "DwdIconProvider.h"
#include "Util.h"
#include <QDateTime>

DwdComboProvider::DwdComboProvider(QNetworkAccessManager *manager, QObject *parent)
    : AbstractGribProvider(manager, parent),
      probeStage(0), probeReply(nullptr),
      waveProvider(nullptr), iconProvider(nullptr)
{
}

DwdComboProvider::~DwdComboProvider()
{
    if (probeReply) { probeReply->deleteLater(); probeReply = nullptr; }
}

bool DwdComboProvider::handles(const QString &atmModel, const QString &wvModel)
{
    return atmModel == "ICON-EU" && (wvModel == "GWAM" || wvModel == "EWAM");
}

QVector<int> DwdComboProvider::commonHours(const QString &wvModel, int days, int interval)
{
    // GWAM is 3-hourly up to +174 h, EWAM hourly up to +78 h.
    int horizon = DwdWaveProvider::horizonHours(wvModel);
    bool hourly = (wvModel == "EWAM");
    QVector<int> out;
    for (int h : DwdIconProvider::forecastHoursFor(days, interval)) {
        if (h <= horizon && (hourly || h % 3 == 0)) out.append(h);
    }
    return out;
}

void DwdComboProvider::stop()
{
    AbstractGribProvider::stop();
    if (probeReply)   probeReply->abort();
    if (waveProvider) waveProvider->stop();
    if (iconProvider) iconProvider->stop();
}

void DwdComboProvider::abort()
{
    stop();
}

void DwdComboProvider::startDownload(const GribRequestParams &params)
{
    requestParams = params;
    isAborted = false;
    waveData.clear();
    accumulatedGribData.clear();

    hours = commonHours(params.wvModel, params.days, params.interval);
    if (hours.isEmpty()) {
        emit signalGribLoadError(tr("No forecast step is common to ICON-EU and %1.")
                                 .arg(params.wvModel));
        return;
    }

    emit signalGribStartLoadData();
    emit signalGribSendMessage(tr("Detecting latest DWD cycle for ICON-EU + %1...")
                               .arg(params.wvModel));

    // Candidate cycles: 00 and 12 UTC (the only ones of the wave models),
    // newest first, never in the future.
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
    probeStage = 0;
    sendProbe();
}

void DwdComboProvider::sendProbe()
{
    if (isAborted) return;
    if (probeCandidates.isEmpty()) {
        emit signalGribLoadError(tr("No DWD cycle with both ICON-EU and %1 data up to +%2 h "
                                    "was found on the server.")
                                 .arg(requestParams.wvModel).arg(hours.last()));
        return;
    }
    // The last step of each series is published last: if it exists for both
    // models, the cycle is complete for the two of them.
    QString date = probeCandidates.first().first;
    QString hour = probeCandidates.first().second;
    QString url = (probeStage == 0)
            ? DwdWaveProvider::urlFor(requestParams.wvModel, date, hour, "swh", hours.last())
            : DwdIconProvider::urlFor(date, hour, "pmsl", hours.last());

    QNetworkRequest request = Util::makeNetworkRequest(url);
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    request.setTransferTimeout(30000);
#endif
    if (probeReply) probeReply->deleteLater();
    probeReply = networkManager->head(request);
    connect(probeReply, &QNetworkReply::finished, this, &DwdComboProvider::slotProbeFinished);
}

void DwdComboProvider::slotProbeFinished()
{
    if (isAborted || !probeReply) return;
    bool ok = (probeReply->error() == QNetworkReply::NoError);
    probeReply->deleteLater();
    probeReply = nullptr;

    if (ok && probeStage == 0) {
        probeStage = 1;
        sendProbe();
        return;
    }
    if (ok) {
        cycleDate = probeCandidates.first().first;
        cycleHour = probeCandidates.first().second;
        emit signalGribSendMessage(tr("DWD ICON-EU + %1: cycle %2 %3z")
                                   .arg(requestParams.wvModel).arg(cycleDate).arg(cycleHour));
        startWaves();
        return;
    }
    probeCandidates.removeFirst();
    probeStage = 0;
    sendProbe();
}

GribRequestParams DwdComboProvider::childParams() const
{
    GribRequestParams p = requestParams;
    p.cycle = cycleHour;
    p.cycleDate = cycleDate;
    p.forecastHours = hours;
    return p;
}

void DwdComboProvider::forwardSignals(AbstractGribProvider *child)
{
    connect(child, &AbstractGribProvider::signalGribReadProgress,
            this, &AbstractGribProvider::signalGribReadProgress);
    connect(child, &AbstractGribProvider::signalGribSendMessage,
            this, &AbstractGribProvider::signalGribSendMessage);
    connect(child, &AbstractGribProvider::signalGribLoadError,
            this, &AbstractGribProvider::signalGribLoadError);
}

void DwdComboProvider::startWaves()
{
    waveProvider = new DwdWaveProvider(networkManager, this);
    forwardSignals(waveProvider);
    connect(waveProvider, &AbstractGribProvider::signalGribDataReceived,
            this, &DwdComboProvider::slotWaveData);
    waveProvider->startDownload(childParams());
}

void DwdComboProvider::slotWaveData(QByteArray *content, QString)
{
    if (isAborted) return;
    waveData = *content;
    startIcon();
}

void DwdComboProvider::startIcon()
{
    iconProvider = new DwdIconProvider(networkManager, this);
    forwardSignals(iconProvider);
    connect(iconProvider, &AbstractGribProvider::signalGribDataReceived,
            this, &DwdComboProvider::slotIconData);
    iconProvider->startDownload(childParams());
}

void DwdComboProvider::slotIconData(QByteArray *content, QString)
{
    if (isAborted) return;
    accumulatedGribData = *content;
    accumulatedGribData.append(waveData);
    waveData.clear();

    QString outFileName = QString("icon-eu-%1_%2_%3z.grb2")
            .arg(requestParams.wvModel.toLower()).arg(cycleDate).arg(cycleHour);
    emit signalGribReadProgress(1, 100, 100);
    emit signalGribSendMessage(tr("DWD ICON-EU + %1 data downloaded (cycle %2 %3z)")
                               .arg(requestParams.wvModel).arg(cycleDate).arg(cycleHour)
                               + tr(" - Source: Deutscher Wetterdienst, CC BY 4.0"));
    emit signalGribDataReceived(&accumulatedGribData, outFileName);
}
