/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef DWD_ICON_PROVIDER_H
#define DWD_ICON_PROVIDER_H

#include "AbstractGribProvider.h"
#include "IconRegridder.h"
#include <QVector>
#include <QStringList>
#include <QPair>

class DwdIconProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit DwdIconProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~DwdIconProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    static QByteArray decompressBz2(const QByteArray &compressedData);
    // Forecast hours published by ICON-EU for a request: hourly up to +78 h,
    // then 3-hourly up to +120 h when the interval allows it.
    static QVector<int> forecastHoursFor(int days, int interval);
    // URL of one ICON-EU single-level field in DWD's open-data "v1" tree
    // (native grid, plain GRIB2), e.g. .../icon-eu/p/PMSL/r/2026-12-07T03%3A00/s/PT006H00M.grib2
    static QString urlFor(const QString &cycleDate, const QString &cycleHour,
                          const QString &param, int hour);
    // Bytes of one forecast step in the saved file (whole European domain),
    // from measured sizes; same parameter choice as the download.
    static qint64 bytesPerStep(bool pressure, bool wind, bool temp, bool humid,
                               bool rain, bool cloud, bool gust, bool snowDepth);

private slots:
    void slotFileFinished();
    void slotProbeFinished();
    void slotGridFinished();

private:
    void processNextFile();
    QStringList buildParamList();

    void probeForLatestCycle();
    void probeNextCandidate();
    void buildForecastHoursAndStart();
    void fetchGrid();

    GribRequestParams requestParams;
    QString cycleDate; // YYYYMMDD
    QString cycleHour; // 00, 03, 06, 09, 12, 15, 18, 21
    int currentStepIndex;
    int currentParamIndex;
    QVector<int> forecastHours;
    QStringList requestedParams;

    QByteArray accumulatedGribData;
    QNetworkReply *currentReply;
    QNetworkReply *probeReply;
    QNetworkReply *gridReply;

    // Native grid -> regular 0.0625 deg grid (cell centres: CLAT, CLON)
    IconRegridder regridder;
    QByteArray clatMsg;

    // For probing latest available cycle
    QList<QPair<QString,QString>> probeCandidates; // (date, hour)
    QPair<QString,QString> probing;                // candidate being probed
};

#endif // DWD_ICON_PROVIDER_H
