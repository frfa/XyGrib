/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef METEO_FRANCE_PROVIDER_H
#define METEO_FRANCE_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QDateTime>
#include <QPointer>
#include <QVector>

// Météo-France ARPEGE and AROME open data (anonymous S3 bucket).
//
// A run is split in "packages" (SP1: surface fields), each in several files
// of global or domain-wide fields, one file per range of forecast hours.
// There is no index file. Inside a file every parameter is one contiguous
// block of GRIB2 messages, one per forecast step. The provider reads the
// header of each message: wanted steps are fetched with HTTP range requests
// and cropped to the requested area (GribCropper); unwanted steps are skipped
// by their message length, and unwanted parameter blocks are skipped by
// jumping near their end. For gust (0/2/22, template 4.8) with interval > 1 h,
// the hourly steps in each interval are merged into their point-by-point max.
class MeteoFranceProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit MeteoFranceProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~MeteoFranceProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    static QString openDataUrl();
    static QString listingUrl(const QString &baseUrl, const QString &run,
                              const QString &modelDir);
    // True when the files of a run listing reach the given forecast hour
    static bool listingReaches(const QByteArray &xml, int hour);

private slots:
    void slotReplyFinished();

private:
    enum State { LIST_RUNS, LIST_FILES, HEADER, JUMP, MESSAGE };

    struct File {
        QString key;
        qint64 size;
        int firstHour, lastHour;
    };

    // What the sections 0 to 4 of a message tell
    struct Message {
        qint64 length;
        int param;                      // discipline, category, number
        int hour;                       // end of the forecast step
        bool gridKnown;                 // regular lat/lon grid
        double latMin, latMax, lonFirst, lonLast;
    };

    static bool parseHeader(const QByteArray &data, int at, Message &m);
    static int countSteps(int from, int to);
    static QVector<File> parseListing(const QByteArray &xml);

    void get(const QString &url, State next, qint64 from = -1, qint64 to = -1);
    void listRuns();
    void listNextRun();
    void readRunFiles(const QByteArray &xml);
    void startFile();
    void readAt(qint64 offset);
    void handleMessage(const Message &m, const QByteArray &headerData);
    bool isMessageWanted(const Message &m) const;
    void fetchMessage();
    void readMessage(const QByteArray &data);
    bool processMessage(const QByteArray &msg);
    void advanceMessage();
    bool flushGustBucket();
    void jump();
    void readJump(const QByteArray &data);
    void endBlock(qint64 nextOffset, const Message *nextMsg = nullptr,
                  const QByteArray *nextHeader = nullptr);
    void finishFile();
    void finishDownload();
    void fail(const QString &msg);
    bool overlapsArea(const Message &m) const;

    GribRequestParams requestParams;
    QString baseUrl;
    QString modelDir;                   // e.g. arpege/025
    QVector<int> wantedParams;
    int maxHour;
    int interval;

    QStringList runs;                   // candidate runs, newest first
    int runIndex;
    QString run;                        // 2026-12-15T12:00:00Z

    QVector<File> files;
    int fileIndex;

    qint64 offset;                      // first byte of the current message
    Message current;                    // current message
    QVector<int> pendingParams;         // not yet read in this file
    qint64 jumpFrom;                    // message the jump starts from
    double jumpFraction;
    qint64 requestFrom;

    QByteArray pendingHeader;           // header already fetched for current message
    bool inWantedBlock;
    QVector<QByteArray> gustBucket;     // cropped hourly gust messages in current interval
    int gustBucketEnd;
    bool gustPartial = false;           // some interval had missing hours
    QByteArray accumulatedGribData;
    qint64 bytesDownloaded;

    State state;
    int tries;
    QString lastUrl;
    qint64 lastFrom, lastTo;
    QPointer<QNetworkReply> currentReply;
};

#endif // METEO_FRANCE_PROVIDER_H
