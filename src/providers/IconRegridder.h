#ifndef ICONREGRIDDER_H
#define ICONREGRIDDER_H

#include <QByteArray>
#include <QString>
#include <cstdint>
#include <vector>

// Interpolation of DWD ICON fields from the model's native (icosahedral,
// GRIB2 grid template 3.101) grid onto a regular lat/lon grid.
//
// Since the 2026-12-03 06 UTC run, DWD publishes ICON-EU only on the native
// grid (opendata.dwd.de/weather/nwp/v1/...); the regular lat/lon files that
// XyGrib used to read are gone. The cell centres come from the CLAT and CLON
// fields of the same tree. For smooth state fields (temperature, dew point,
// relative humidity, wind components, pressure, geopotential) each target
// node gets the inverse-distance weighted mean (power 2, on the sphere) of
// its 4 nearest cell centres; every other field takes the nearest cell, so
// gusts, precipitation, CAPE and the like keep the model's values and peaks.
// DWD's "undefined" markers (CIN_ML -999.9, HZEROCL -999) become missing.
// Nodes farther than 0.25 degrees from any cell (outside the model domain)
// are missing.
//
// Each output message keeps sections 0, 1, 2 and 4 of the native message
// (centre, model, parameter, level and times are unchanged) and gets a new
// section 3 (template 3.0, scanning mode 64) and simple packing (5.0) with
// the reference value, scale factors and bits per value of the native
// message, so the precision is the one DWD chose.
//
// Geopotential (DWD's FI, m2/s2) is written as geopotential height (gpm,
// FI / 9.80665), which is what XyGrib reads for altitude charts.
class IconRegridder
{
public:
    IconRegridder();

    // Cell centres from one CLAT and one CLON GRIB2 message (degrees).
    bool setGrid(const QByteArray &clatMsg, const QByteArray &clonMsg,
                 QString *error = nullptr);
    bool hasGrid() const { return nCells > 0; }
    int cellCount() const { return nCells; }

    // Regular target grid: nodes lat0 + j*dlat, lon0 + i*dlon
    // (j < nj, i < ni), limited to the area plus one node of margin.
    // Returns false when the area does not meet the grid.
    bool setTarget(double lat0, double lon0, double dlat, double dlon,
                   int nj, int ni,
                   double west, double east, double south, double north);
    int targetNi() const { return tNi; }
    int targetNj() const { return tNj; }

    // Every native-grid message with as many points as the grid is
    // interpolated; any other message is copied unchanged.
    QByteArray regrid(const QByteArray &data) const;

    // ICON-EU domain of the former regular files (0.0625 deg, 1377 x 657).
    static const double EU_LAT0, EU_LON0, EU_D;
    static const int EU_NJ, EU_NI;
    // Global grid for ICON (0.125 deg as DWD's former regular files,
    // 2880 x 1441). A grid that spans 360 degrees wraps in longitude.
    static const double GL_LAT0, GL_LON0, GL_D;
    static const int GL_NJ, GL_NI;

    // Decodes the values of one GRIB2 message (simple or CCSDS packing,
    // optional bitmap; NaN where missing). Returns false if unsupported.
    static bool decodeValues(const unsigned char *msg, size_t len,
                             std::vector<double> &values, int *gridTemplate);

private:
    void buildNeighbours();

    int nCells;
    std::vector<double> cx, cy, cz;       // unit vectors of the cell centres
    std::vector<float> clat, clon;        // degrees (search buckets only)

    double tLat0, tLon0, tDlat, tDlon;    // first node of the target
    int tNi, tNj;
    std::vector<int32_t> nbIdx;           // 4 per node, -1 = none
    std::vector<float> nbW;               // 4 per node
};

#endif
