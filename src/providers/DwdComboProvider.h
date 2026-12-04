/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef DWD_COMBO_PROVIDER_H
#define DWD_COMBO_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QVector>
#include <QPair>

class DwdWaveProvider;
class DwdIconProvider;

// ICON-EU (atmosphere) together with a DWD wave model (GWAM or EWAM) in a
// single GRIB2 file. Source: Deutscher Wetterdienst (DWD), licensed under
// CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/).
//
// Both parts come from the same cycle (00 or 12 UTC) and cover exactly the
// same forecast hours, so the file has no time step where only one of the
// models has data. The cycle is the newest one whose last common step is
// published for both models; the waves are then downloaded with
// DwdWaveProvider, the atmosphere with DwdIconProvider, and the two results
// are concatenated.
class DwdComboProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit DwdComboProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~DwdComboProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    // True for ICON-EU together with GWAM or EWAM.
    static bool handles(const QString &atmModel, const QString &wvModel);
    // Forecast hours served by both ICON-EU and the wave model.
    static QVector<int> commonHours(const QString &wvModel, int days, int interval);

private slots:
    void slotProbeFinished();
    void slotWaveData(QByteArray *content, QString fileName);
    void slotIconData(QByteArray *content, QString fileName);

private:
    void sendProbe();
    void startWaves();
    void startIcon();
    void forwardSignals(AbstractGribProvider *child);
    GribRequestParams childParams() const;

    GribRequestParams requestParams;
    QVector<int> hours;
    QString cycleDate;      // YYYYMMDD
    QString cycleHour;      // 00 or 12
    QList<QPair<QString,QString>> probeCandidates; // (date, hour)
    int probeStage;         // 0: wave file, 1: ICON-EU file
    QNetworkReply *probeReply;
    DwdWaveProvider *waveProvider;
    DwdIconProvider *iconProvider;
    QByteArray waveData;
    QByteArray accumulatedGribData;
};

#endif // DWD_COMBO_PROVIDER_H
