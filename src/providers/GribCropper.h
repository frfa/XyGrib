#ifndef GRIBCROPPER_H
#define GRIBCROPPER_H

#include <QByteArray>
#include <QVector>

// Client-side crop of GRIB2 data to the requested area.
//
// Each message on a regular lat/lon grid (template 3.0, scanning mode 0 or 64)
// with simple (5.0) or CCSDS (5.42) packing is cut to the area plus one grid
// node of margin on every side. The packed integers are copied as they are
// (same reference value, scale factors and bits per value), so the crop adds
// no loss of precision. Any other message is copied unchanged.
namespace GribCropper {

QByteArray cropToArea(const QByteArray &data,
                      double west, double east, double south, double north);

// Point-by-point maximum of statistical GRIB2 messages (template 4.8) with
// simple (5.0) or CCSDS (5.42) packing. Updates the statistical period in
// section 4 to span from the first message's start to the last message's end.
// Returns an empty QByteArray on error.
QByteArray mergeMax(const QVector<QByteArray> &messages);

}

#endif
