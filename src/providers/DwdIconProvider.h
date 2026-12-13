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
#include <functional>

// DWD ICON-EU ("ICON-EU") and ICON global ("ICON") from DWD's open-data
// "v1" tree. The fields are on the model's native grid and are interpolated
// onto a regular lat/lon grid (IconRegridder): 0.0625 deg over the former
// ICON-EU domain, 0.125 deg worldwide for ICON.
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
    // Forecast hours published for a request: hourly up to +78 h, then
    // 3-hourly up to +120 h (ICON-EU) or +180 h (ICON); every interval-th
    // hour of these.
    static QVector<int> forecastHoursFor(int days, int interval, bool global = false);
    // URL of one field in DWD's open-data "v1" tree (native grid, plain
    // GRIB2), e.g. .../icon-eu/p/PMSL/r/2026-12-07T03%3A00/s/PT006H00M.grib2;
    // param "VAR@hPa" is a pressure level.
    static QString urlFor(const QString &cycleDate, const QString &cycleHour,
                          const QString &param, int hour, bool global = false);
    // Pressure levels (hPa) downloaded for the Skew-T diagram.
    static QVector<int> skewTLevels(bool global = false);
    // Bytes of one forecast step in the saved file (whole European domain),
    // from measured sizes; same parameter choice as the download.
    // extraFields: other fields (CAPE, CIN, pressure levels) of the same size.
    static qint64 bytesPerStep(bool pressure, bool wind, bool temp, bool humid,
                               bool rain, bool cloud, bool gust, bool snowDepth,
                               int extraFields = 0);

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
    QString modelName() const { return global ? "ICON" : "ICON-EU"; }

    GribRequestParams requestParams;
    bool global;       // ICON global, else ICON-EU
    QString cycleDate; // YYYYMMDD
    QString cycleHour; // ICON-EU: every 3 h; ICON: 00, 06, 12, 18
    int currentStepIndex;
    int currentParamIndex;
    QVector<int> forecastHours;
    QStringList requestedParams;

    QByteArray accumulatedGribData;
    qint64 bytesDownloaded;   // native files, for the progress message
    QNetworkReply *currentReply;
    QNetworkReply *probeReply;
    QNetworkReply *gridReply;
    int retries = 0;   // of the current grid or field request
    static constexpr int kTransferTimeoutMs = 30000;
    static constexpr int kMaxRetries = 3;
    static bool isTransient (QNetworkReply *reply);
    void retryLater (std::function<void()> again);

    // Native grid -> regular lat/lon grid (cell centres: CLAT, CLON)
    IconRegridder regridder;
    QByteArray clatMsg;

    // For probing latest available cycle
    QList<QPair<QString,QString>> probeCandidates; // (date, hour)
    QPair<QString,QString> probing;                // candidate being probed
};

#endif // DWD_ICON_PROVIDER_H
