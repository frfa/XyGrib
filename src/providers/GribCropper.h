#ifndef GRIBCROPPER_H
#define GRIBCROPPER_H

#include <QByteArray>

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

}

#endif
