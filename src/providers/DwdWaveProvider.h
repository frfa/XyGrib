/**********************************************************************
XyGrib: meteorological GRIB file viewer
***********************************************************************/

#ifndef DWD_WAVE_PROVIDER_H
#define DWD_WAVE_PROVIDER_H

#include "AbstractGribProvider.h"
#include <QVector>
#include <QStringList>
#include <QPair>

// Direct download of the DWD wave models (GWAM global, EWAM Europe) from
// DWD Open Data (https://opendata.dwd.de/weather/maritime/wave_models/).
// Source: Deutscher Wetterdienst (DWD), licensed under CC BY 4.0
// (https://creativecommons.org/licenses/by/4.0/). The data values are not
// altered: the files are only decompressed and concatenated.
//
// Each (variable, forecast hour) is a separate bzip2-compressed GRIB2 file.
// The provider fetches them one at a time, decompresses them and concatenates
// the messages into a single GRIB2 file, one forecast step after another.
// Used for wave-only requests (atmospheric model "None") and by
// DwdComboProvider together with ICON-EU.
class DwdWaveProvider : public AbstractGribProvider
{
    Q_OBJECT
public:
    explicit DwdWaveProvider(QNetworkAccessManager *manager, QObject *parent = nullptr);
    ~DwdWaveProvider();

    void startDownload(const GribRequestParams &params) override;
    void stop() override;
    void abort() override;

    // True for wave-only requests of a DWD model (atmospheric model "None").
    static bool handles(const QString &atmModel, const QString &wvModel);
    // Last forecast hour published by the model (GWAM 174, EWAM 78).
    static int horizonHours(const QString &wvModel);
    // Estimated size of the resulting GRIB file, from measured file sizes.
    static qint64 estimateBytes(const QString &wvModel, bool sgwh, bool swell,
                                bool wwav, bool wtot, bool wvwind, int days, int interval);
    // Bytes of one forecast step in the saved file, from measured sizes.
    static qint64 bytesPerStep(const QString &wvModel, bool sgwh, bool swell,
                               bool wwav, bool wtot, bool wvwind);
    // URL of one DWD wave file.
    // Share (0..1) of the model grid covered by the area plus one node on
    // each side. The downloads are cropped to the area on the client, so the
    // whole-file sizes of estimateBytes() and bytesPerStep() scale by it.
    static double areaShare(const QString &wvModel, double xmin, double xmax,
                            double ymin, double ymax);
    static QString urlFor(const QString &model, const QString &cycleDate,
                          const QString &cycleHour, const QString &variable, int hour);

private slots:
    void slotProbeFinished();
    void slotFileFinished();

private:
    void probeNextCandidate();
    void startSteps();
    void scheduleFetch(int delayMs);
    void fetchNext();
    void failCurrent(const QString &reason);
    void finishStep();
    void finishDownload();
    QString fileUrl(const QString &variable, int hour) const;

    GribRequestParams requestParams;
    QString model;          // "GWAM" or "EWAM"
    QString cycleDate;      // YYYYMMDD
    QString cycleHour;      // 00 or 12
    QVector<int> forecastHours;
    QStringList variables;  // DWD variable directories, in file order
    int stepIndex;
    int varIndex;
    int attempt;

    QByteArray accumulatedGribData;
    QByteArray stepBuffer;
    QString note;

    QNetworkReply *currentReply;
    QNetworkReply *probeReply;
    QList<QPair<QString,QString>> probeCandidates; // (date, hour)
    int downloadGeneration;
};

#endif // DWD_WAVE_PROVIDER_H
