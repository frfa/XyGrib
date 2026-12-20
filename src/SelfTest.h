/**********************************************************************
XyGrib: meteorological GRIB file viewer
Copyright (C) 2008-2012 - Jacques Zaninetti - http://www.zygrib.org

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
***********************************************************************/

#ifndef SELFTEST_H
#define SELFTEST_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

class MainWindow;

//======================================================================
// xygrib -selftest:<output dir> -selftest-grib:<test.grib2> [-selftest-online]
//        [-selftest-size:<width>x<height>]   (the window's size)
//
// Runs the same checks on every platform and writes report.json plus a
// few files (rendered maps, meteotable export, downloaded GRIBs) to the
// output directory, then quits with exit code 0 when every check passed
// and 1 when one failed (listed under "failures" in the report). CI runs
// it on every build.
//
//  - environment: Qt version, platform plugin, style, paths
//  - data directory, XyGrib and Qt translations, image formats, TLS
//  - a known GRIB file: fields, dates, values at fixed points
//  - the map drawn to an image (with and without text) and a meteotable
//  - with -selftest-online only: real downloads from GFS, ICON-EU, ICON
//    and ECMWF through the app's own loader (needs the servers to answer)
//======================================================================
class SelfTest
{
    public:
        // Command line: -selftest:<dir>, -selftest-grib:<file>,
        // -selftest-online, -check-wayland-dialog, -check-menu-keys.
        // True if arg was one.
        static bool parseOption (const QString &arg);
        // Starts the requested test mode once the main window is up
        static void start (MainWindow *win);
        // A test mode is running (no update check, no file opened at start)
        static bool active ();

        SelfTest (MainWindow *win, const QString &outDir, const QString &gribFile,
                  bool online);
        // Runs everything (nested event loops for the downloads) and
        // returns the process exit code: 0 all checks passed, 1 a check
        // failed, 2 the report could not be written.
        int run ();

    private:
        MainWindow *win;
        QString outDir, gribFile;
        bool online;
        QJsonObject report;
        QStringList failures;

        void fail (const QString &what);
        void evaluate ();

        void checkEnvironment ();
        void checkData ();
        void checkTls ();
        void checkGrib ();
        void checkRender ();
        void checkPan ();
        void checkFastDrag ();
        void checkPanMatch ();
        void checkGridSpacing ();
        void checkZoomMatch ();
        void checkMeteotable ();
        void checkDownloads ();
        QJsonObject download (const QString &model, float resolution);
        static QJsonObject describeGrib (const QString &file, bool withValues);
};

#endif
