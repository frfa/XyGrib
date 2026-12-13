/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef ECMWF_PROVIDER_H
#define ECMWF_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QDateTime>
#include <QPointer>
#include <QSet>
#include <QVector>

// ECMWF IFS open data (https://data.ecmwf.int/forecasts, CC BY 4.0).
//
// Each forecast step is one GRIB2 file of global fields (0.25 deg; at 0.1 deg
// one file for the surface and one for the pressure levels) with a JSON-lines
// .index giving the byte offset and length of every field. Only the fields
// that are needed are fetched, with HTTP range requests, and every step is
// cropped to the requested area (GribCropper) before the next one starts.
// Waves are in a separate file of each step (wave/ directory, 0.25 deg only).
class EcmwfProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit EcmwfProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~EcmwfProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    // Forecast hours published for a run: every 3 h to +144 h, then every
    // 6 h to +360 h (00 and 12 UTC runs; the 06 and 18 UTC runs end at +144 h)
    static QVector<int> forecastHoursFor(int days, int interval, bool longRun = true);
    // Levels of the Skew-T diagram that IFS open data has
    static QVector<int> skewTLevels();

private slots:
    void slotProbeFinished();
    void slotIndexFinished();
    void slotRangeFinished();

private:
    struct Range { qint64 offset; qint64 length; int slot; };

    QSet<QString> buildFieldList() const;
    QString fileUrl(const QDateTime &run, int hour, const QString &levtype,
                    const QString &ext) const;
    QStringList filesOfStep() const;           // "" (0.25 deg) or "sfc" / "pl", "wave"
    void probeNextRun();
    void startStep();
    void fetchNextIndex();
    void startRanges();
    void finishStep();
    void finishDownload();
    void fail(const QString &msg);

    GribRequestParams requestParams;
    QString baseUrl;                   // .../forecasts
    QString resolDir;                  // 0p25 or 0p1
    QSet<QString> fields;              // "param/levtype/level" ("wave": wave file)
    QVector<int> wantedHours;
    QVector<QDateTime> candidates;     // runs to try, newest first
    int candidateIndex;
    QDateTime run;
    QVector<int> forecastHours;        // of the chosen run
    QString note;

    int stepIndex;
    QStringList stepFiles;             // files of the current step still to index
    QString currentFile;               // levtype part of the file being indexed
    QVector<QPair<QString, Range>> pending;   // (file levtype, range) to fetch
    int nextPending;
    int inFlight;
    QVector<QByteArray> stepParts;     // fetched ranges of the step, in order
    int fieldsInStep;
    QSet<QString> missing;             // requested fields absent from a file

    qint64 bytesDownloaded;
    QByteArray accumulatedGribData;
    QPointer<QNetworkReply> probeReply;
    QPointer<QNetworkReply> indexReply;
    QList<QPointer<QNetworkReply>> rangeReplies;
};

#endif // ECMWF_PROVIDER_H
