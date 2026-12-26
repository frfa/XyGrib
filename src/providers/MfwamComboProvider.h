/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef MFWAM_COMBO_PROVIDER_H
#define MFWAM_COMBO_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QPointer>
#include <QStringList>
#include <QVector>

class MfwamProvider;
class MeteoFranceProvider;

// AROME (atmosphere) together with MFWAM 0.025 deg (waves) in a single GRIB2
// file. Source: Météo-France open data.
//
// Both parts come from the same run and cover the same forecast hours, up to
// +48 h. The run is the newest one whose AROME files and last MFWAM step are
// both published; the waves are then downloaded with MfwamProvider, the
// atmosphere with MeteoFranceProvider, and the two results are concatenated.
class MfwamComboProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit MfwamComboProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~MfwamComboProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    // True for AROME together with MFWAM.
    static bool handles(const QString &atmModel, const QString &wvModel);
    // Forecast hours served by both models.
    static QVector<int> commonHours(int days, int interval);

private slots:
    void slotProbeFinished();
    void slotWaveData(QByteArray *content, QString fileName);
    void slotAtmData(QByteArray *content, QString fileName);

private:
    void sendProbe();
    void nextCandidate();
    void startWaves();
    void startAtmosphere();
    void forwardSignals(AbstractGribProvider *child);
    GribRequestParams childParams() const;

    GribRequestParams requestParams;
    QVector<int> hours;
    QString baseUrl;
    QStringList candidates;     // YYYY-MM-DDTHH:00:00Z, newest first
    QString skippedRun;         // newer AROME run without common data
    int probeStage;             // 0: AROME listing, 1: last MFWAM file
    int attempt;
    int generation;
    QPointer<QNetworkReply> probeReply;
    MfwamProvider *waveProvider;
    MeteoFranceProvider *atmProvider;
    QByteArray waveData;
    QByteArray accumulatedGribData;
};

#endif // MFWAM_COMBO_PROVIDER_H
