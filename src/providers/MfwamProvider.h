/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef MFWAM_PROVIDER_H
#define MFWAM_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QVector>

// Direct download of Météo-France MFWAM wave model data from the anonymous
// Météo-France S3 bucket (SP1 packages).
//
// Each forecast hour is a separate GRIB2 file containing 18 regular lat/lon
// messages (CCSDS-packed). The provider scans message headers with HTTP Range
// requests, fetches only the requested parameters (merging strictly contiguous
// byte ranges), crops each forecast step client-side with GribCropper, and
// accumulates the cropped GRIB2 data.
class MfwamProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit MfwamProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~MfwamProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    static bool handles(const QString &atmModel, const QString &wvModel);
    static bool useRegional(float x0, float x1, float y0, float y1);
    static int horizonHours(bool regional);
    static QString fileUrl(const QString &baseUrl, const QString &runId,
                           const QString &resCode, int hour);
    static QList<int> stepsFor(int days, int interval, bool regional);
    static qint64 bytesPerStep(bool regional, bool sgwh, bool wtot,
                               bool swell, bool wwav, bool wvwind);
    static qint64 estimateBytes(float x0, float x1, float y0, float y1,
                                bool sgwh, bool wtot, bool swell, bool wwav,
                                bool wvwind, int days, int interval);

private slots:
    void slotReplyFinished();

private:
    enum State { LIST_RUNS, PROBE_RUN, SCAN_HEADER, FETCH_GROUP };

    struct MsgSpan {
        qint64 offset;
        qint64 length;
        int param;
    };

    struct RangeGroup {
        qint64 offset;
        qint64 totalLength;
        QVector<MsgSpan> msgs;
    };

    QString stepUrl(const QString &runId, int hour) const;
    void issueRequest(const QString &url, State nextState,
                      bool isHead = false, qint64 from = -1, qint64 to = -1);
    void retryLastRequest();
    void listRuns(const QString &continuationToken = QString());
    void probeNextRun();
    void startSteps();
    void startCurrentStep();
    void scanNextHeader();
    void buildRangeGroups();
    void fetchNextGroup();
    void finishStep();
    void handleStep404();
    void finishDownload();
    void fail(const QString &reason);

    GribRequestParams requestParams;
    QString baseUrl;
    bool regional;
    QString resCode;            // "0025" or "01"
    QVector<int> wantedParams;
    QList<int> forecastHours;

    QStringList candidateRuns;  // newest first, capped to 6
    int runIndex;
    QString selectedRun;        // YYYY-MM-DDTHH:00:00Z
    QString cycleDate;          // YYYYMMDD
    QString cycleHour;          // HH

    int stepIndex;
    qint64 fileOffset;
    qint64 fileSize;
    QVector<MsgSpan> foundMessages;
    QVector<int> foundParams;
    QVector<RangeGroup> rangeGroups;
    int groupIndex;

    QByteArray stepBuffer;
    QByteArray accumulatedGribData;
    QStringList notes;

    State state;
    QString lastUrl;
    bool lastIsHead;
    qint64 lastFrom;
    qint64 lastTo;
    int attempt;
    int downloadGeneration;
    QPointer<QNetworkReply> currentReply;
};

#endif // MFWAM_PROVIDER_H
