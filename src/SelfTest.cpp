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

#include "SelfTest.h"
#include <QSet>
#include "LonLatGrid.h"
#include <climits>

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibraryInfo>
#include <QNetworkAccessManager>
#include <QPixmap>
#include <QSslSocket>
#include <QStyle>
#include <QSysInfo>
#include <QTimer>
#include <QTimeZone>
#include <QTranslator>
#include <QCheckBox>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPushButton>
#include <QWindow>

#include "MainWindow.h"
#include "Terrain.h"
#include "GriddedPlotter.h"
#include "GribReader.h"
#include "DataQString.h"
#include "MeteoTable.h"
#include "FileLoaderGRIB.h"
#include "SylkFile.h"
#include "Util.h"
#include "DialogBoxBase.h"
#include "WaylandDialogs.h"

// Points where the GRIB values are compared (lon, lat): Berlin, Paris, Madrid
static const double kPoints[][2] = { {13.40, 52.52}, {2.35, 48.86}, {-3.70, 40.42} };

static void log (const QString &msg)
{
    fprintf(stderr, "selftest: %s\n", qPrintable(msg));
    fflush(stderr);
}

static QJsonArray toArray (const QList<QByteArray> &list)
{
    QJsonArray a;
    for (const QByteArray &b : list)
        a.append(QString::fromLatin1(b));
    return a;
}

//---------------------------------------------------------------------
// Test modes from the command line
static QString gSelfTestDir, gSelfTestGrib;
static bool gSelfTestOnline = false, gCheckWaylandDialog = false, gCheckMenuKeys = false;
static QSize gSelfTestSize;	// -selftest-size:WxH, the window's size (default: as saved)

bool SelfTest::parseOption (const QString &arg)
{
    if (arg.startsWith("-selftest:"))
        gSelfTestDir = arg.mid(QString("-selftest:").size());
    else if (arg.startsWith("-selftest-grib:"))
        gSelfTestGrib = arg.mid(QString("-selftest-grib:").size());
    else if (arg == "-selftest-online")
        gSelfTestOnline = true;
    else if (arg.startsWith("-selftest-size:")) {
        const QStringList wh = arg.mid(QString("-selftest-size:").size()).split('x');
        if (wh.size() == 2)
            gSelfTestSize = QSize(wh[0].toInt(), wh[1].toInt());
    }
    else if (arg == "-check-wayland-dialog")
        gCheckWaylandDialog = true;
    else if (arg == "-check-menu-keys")
        gCheckMenuKeys = true;
    else
        return false;
    return true;
}

bool SelfTest::active ()
{
    return !gSelfTestDir.isEmpty() || gCheckWaylandDialog || gCheckMenuKeys;
}

static void startMenuKeyCheck (MainWindow *win);
static void startWaylandDialogCheck (MainWindow *win);

void SelfTest::start (MainWindow *win)
{
    if (!gSelfTestDir.isEmpty()) {
        if (gSelfTestSize.isValid())
            win->resize(gSelfTestSize);
        QTimer::singleShot(1000, win, [win]() {
            SelfTest test(win, gSelfTestDir, gSelfTestGrib, gSelfTestOnline);
            QApplication::exit(test.run());
        });
    }
    if (gCheckMenuKeys)
        startMenuKeyCheck(win);
    if (gCheckWaylandDialog)
        startWaylandDialogCheck(win);
}

//---------------------------------------------------------------------
SelfTest::SelfTest (MainWindow *win, const QString &outDir, const QString &gribFile,
                    bool online)
    : win(win), outDir(outDir), gribFile(gribFile), online(online)
{
}

int SelfTest::run ()
{
    QDir().mkpath(outDir);
    log("output " + outDir);
    checkEnvironment();
    checkData();
    checkTls();
    checkGrib();
    checkRender();
    checkPan();
    checkFastDrag();
    checkPanMatch();
    checkGridSpacing();
    checkZoomMatch();
    checkMeteotable();
    if (online)
        checkDownloads();
    evaluate();

    QFile f(outDir + "/report.json");
    if (!f.open(QIODevice::WriteOnly)) {
        log("cannot write report.json");
        return 2;
    }
    f.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    log("report written");
    if (!failures.isEmpty()) {
        log(QString("FAILED: %1 check(s)").arg(failures.size()));
        return 1;
    }
    log("all checks passed");
    return 0;
}

void SelfTest::fail (const QString &what)
{
    failures << what;
    log("FAIL " + what);
}

// What must hold on any platform, without comparing with other platforms
// (comparing the values and maps between platforms is done outside).
void SelfTest::evaluate ()
{
    const QJsonObject data = report.value("data").toObject();
    if (!data["dataDirExists"].toBool())
        fail("data folder not found: " + data["dataDir"].toString());
    const QJsonObject files = data["files"].toObject();
    for (auto it = files.begin(); it != files.end(); ++it)
        if (!it.value().toBool())
            fail("data file missing: " + it.key());
    const QJsonObject tr = data["xygribTranslations"].toObject();
    for (auto it = tr.begin(); it != tr.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        if (!o["loaded"].toBool() || o["empty"].toBool())
            fail("XyGrib translation does not load: " + it.key());
    }
    const QJsonObject qtTr = data["qtTranslations"].toObject();
    for (const char *lang : {"ru", "fr", "de"})
        if (!qtTr[lang].toBool())
            fail(QString("Qt translation not found: ") + lang);
    const QJsonArray formats = data["imageFormats"].toObject()["write"].toArray();
    for (const char *fmt : {"png", "jpg", "bmp"})
        if (!formats.contains(QString(fmt)))
            fail(QString("cannot save images as ") + fmt);
    if (!report.value("tls").toObject()["supportsSsl"].toBool())
        fail("no TLS (https downloads impossible)");
    const QJsonObject g = report.value("grib").toObject();
    if (!g["ok"].toBool() || !g["openedInWindow"].toBool())
        fail("test GRIB file not decoded or not shown");
    if (!report.value("render").toObject()["ok"].toBool())
        fail("map not rendered");
    if (!report.value("fastDrag").toObject()["ok"].toBool())
        fail("map fast drag: " + report.value("fastDrag").toObject()["error"].toString());
    if (!report.value("pan").toObject()["ok"].toBool())
        fail("map drag: " + report.value("pan").toObject()["error"].toString());
    if (!report.value("panMatch").toObject()["ok"].toBool())
        fail("map drag: " + report.value("panMatch").toObject()["error"].toString());
    if (!report.value("gridSpacing").toObject()["ok"].toBool())
        fail("lon/lat grid: " + report.value("gridSpacing").toObject()["error"].toString());
    if (!report.value("zoomMatch").toObject()["ok"].toBool())
        fail("wheel zoom: " + report.value("zoomMatch").toObject()["error"].toString());
    if (!report.value("meteotable").toObject()["ok"].toBool())
        fail("meteotable empty or not exported");
    const QJsonObject dl = report.value("downloads").toObject();
    for (auto it = dl.begin(); it != dl.end(); ++it)
        if (!it.value().toObject()["ok"].toBool())
            fail("download " + it.key() + ": " + it.value().toObject()["error"].toString());
    report["failures"] = QJsonArray::fromStringList(failures);
}

//---------------------------------------------------------------------
void SelfTest::checkEnvironment ()
{
    QJsonObject env;
    env["os"] = QSysInfo::prettyProductName();
    env["kernel"] = QSysInfo::kernelType() + " " + QSysInfo::kernelVersion();
    env["cpu"] = QSysInfo::currentCpuArchitecture();
    env["qtRuntime"] = QString(qVersion());
    env["qtBuild"] = QString(QT_VERSION_STR);
    env["qpaPlatform"] = QGuiApplication::platformName();
    env["style"] = QApplication::style() ? QApplication::style()->name() : QString();
    env["devicePixelRatio"] = qApp->devicePixelRatio();
    env["applicationDir"] = QCoreApplication::applicationDirPath();
    report["environment"] = env;
}

//---------------------------------------------------------------------
void SelfTest::checkData ()
{
    QJsonObject data;
    const QString dir = Util::pathData();
    data["dataDir"] = dir;
    data["dataDirExists"] = QDir(dir + "data").exists();
    // Files every installation needs
    QJsonObject files;
    for (const char *f : {"data/img/xyGrib_32.xpm", "data/img/xyGrib_sun.png",
                          "data/img/checkmark.png", "data/gis/cities_10k-more.txt.gz",
                          "data/gis/countries_en.txt.gz", "data/maps/gshhs/gshhs_2.rim",
                          "data/colors/colors_deltatemp_celcius.txt", "data/fonts/liberation-fonts/LiberationMono-Bold.ttf"})
        files[f] = QFile::exists(dir + f);
    data["files"] = files;

    // XyGrib's own translations: every language must load and translate a
    // menu title (the same .qm files are shipped on all platforms)
    QJsonObject tr;
    for (const char *lang : {"fr", "de", "ru", "it", "es", "nl", "fi", "cz", "pt", "gr", "ar", "cn", "he"}) {
        QTranslator t;
        const bool ok = t.load(Util::pathTr(lang));
        QJsonObject o;
        o["loaded"] = ok;
        o["empty"] = t.isEmpty();
        tr[lang] = o;
    }
    data["xygribTranslations"] = tr;

    // Qt's own translations (standard dialogs: file dialog, message boxes)
    const QString qtTrPath = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    QJsonObject qtTr;
    qtTr["path"] = qtTrPath;
    for (const char *lang : {"ru", "fr", "de"}) {
        QTranslator t;
        const QString file = Util::loadQtTranslation(t, lang);   // as main() does
        qtTr[lang] = !file.isEmpty();
        qtTr[QString(lang) + "File"] = file;
    }
    data["qtTranslations"] = qtTr;

    QJsonObject img;
    img["read"] = toArray(QImageReader::supportedImageFormats());
    img["write"] = toArray(QImageWriter::supportedImageFormats());
    data["imageFormats"] = img;
    report["data"] = data;
}

//---------------------------------------------------------------------
void SelfTest::checkTls ()
{
    QJsonObject tls;
    tls["supportsSsl"] = QSslSocket::supportsSsl();
    tls["activeBackend"] = QSslSocket::activeBackend();
    QJsonArray backends;
    for (const QString &b : QSslSocket::availableBackends())
        backends.append(b);
    tls["availableBackends"] = backends;
    tls["libraryVersion"] = QSslSocket::sslLibraryVersionString();
    // Which libssl file is loaded (Linux): the package's own or the system's
    QFile maps("/proc/self/maps");
    if (maps.open(QIODevice::ReadOnly)) {
        for (const QByteArray &line : maps.readAll().split('\n')) {
            const int i = line.indexOf('/');
            if (i >= 0 && line.contains("/libssl.so")) {
                tls["libraryFile"] = QString::fromLocal8Bit(line.mid(i));
                break;
            }
        }
    }
    report["tls"] = tls;
}

//---------------------------------------------------------------------
QJsonObject SelfTest::describeGrib (const QString &file, bool withValues)
{
    QJsonObject g;
    GribReader reader;
    reader.openFile(file, 1 << 20);   // record count: only for progress, must be > 0
    g["ok"] = reader.isOk();
    if (!reader.isOk())
        return g;
    g["records"] = reader.getTotalNumberOfGribRecords();
    QJsonArray dates;
    for (time_t d : reader.getListDates())
        dates.append(QDateTime::fromSecsSinceEpoch(d, QTimeZone::utc()).toString(Qt::ISODate));
    g["dates"] = dates;
    g["area"] = QString("%1..%2 E, %3..%4 N").arg(reader.getXmin()).arg(reader.getXmax())
                                             .arg(reader.getYmin()).arg(reader.getYmax());
    QJsonArray codes;
    QJsonObject values;
    for (const DataCode &dtc : reader.getAllDataCode()) {
        const QString name = DataCodeStr::toString(dtc);
        codes.append(name);
        if (!withValues)
            continue;
        QJsonArray perDate;
        for (time_t d : reader.getListDates()) {
            QJsonArray perPoint;
            for (const auto &p : kPoints) {
                const double v = reader.getDateInterpolatedValue(dtc, p[0], p[1], d);
                // rounded: the comparison is about decoding and interpolation,
                // not the last bits of floating point
                perPoint.append(GribDataIsDef(v) ? QJsonValue(QString::number(v, 'g', 7))
                                                 : QJsonValue("undef"));
            }
            perDate.append(perPoint);
        }
        values[name] = perDate;
    }
    g["fields"] = codes;
    if (withValues)
        g["values"] = values;
    return g;
}

void SelfTest::checkGrib ()
{
    log("opening " + gribFile);
    win->openMeteoDataFile(gribFile);
    QJsonObject g = describeGrib(gribFile, true);
    GriddedPlotter *plotter = win->terre->getGriddedPlotter();
    g["openedInWindow"] = plotter && plotter->isReaderOk();
    report["grib"] = g;
}

//---------------------------------------------------------------------
void SelfTest::checkRender ()
{
    QJsonObject r;
    GriddedPlotter *plotter = win->terre->getGriddedPlotter();
    if (!plotter || !plotter->isReaderOk()) {
        r["ok"] = false;
        report["render"] = r;
        return;
    }
    // Same view and layers everywhere, whatever the saved settings. The
    // projection fits the area to its screen size, which is the main
    // window's and differs between systems: give it the image size first.
    win->proj->setScreenSize(900, 600);
    win->proj->setVisibleArea(-12, 36, 30, 66);
    win->terre->setColorMapData(DataCode(GRB_TEMP, LV_ABOV_GND, 2));
    win->terre->setDrawIsobars(true);
    win->terre->setDrawWindArrows(true);
    const time_t date = plotter->getReader()->getFirstDate();

    auto save = [&](const QString &name) {
        QPixmap *pm = win->terre->createPixmap(date, 900, 600);
        const bool ok = pm && !pm->isNull() && pm->save(outDir + "/" + name);
        delete pm;
        return ok;
    };
    // With labels (cities, isobar values): for looking at side by side;
    // fonts differ between systems, so this one is not compared by pixels.
    win->terre->setDrawIsobarsLabels(true);
    win->terre->setCitiesNamesLevel(2);
    r["full"] = save("map_full.png");
    // Without any text: compared pixel by pixel between platforms
    win->terre->setDrawIsobarsLabels(false);
    win->terre->setCitiesNamesLevel(0);
    r["noText"] = save("map_notext.png");
    r["ok"] = r["full"].toBool() && r["noText"].toBool();
    report["render"] = r;
}

//---------------------------------------------------------------------
// Drags the map with the mouse, as a user does (a move every 8 ms), and
// times each frame. Each move shows the last drawn map shifted (fast); the
// map is drawn again in the background meanwhile, for the view of the
// moment, and after the release. Checks that the map point grabbed stays
// under the cursor, that the map was redrawn fully during the drag, and
// not left as a preview after it. The timings are reported, not checked:
// they depend on the machine.
// Waits as the application does between a user's moves: in the event
// loop, idle (a loop calling processEvents() would keep a core busy, and
// the map drawn in the background, at a lower priority, would wait).
static void idleWait (int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

void SelfTest::checkPan ()
{
    QJsonObject r;
    Terrain *terre = win->terre;
    auto fail = [&](const QString &why) {
        r["ok"] = false;
        r["error"] = why;
        report["pan"] = r;
    };
    if (!terre->isVisible()) {
        fail("map widget not visible");
        return;
    }
    terre->setMouseLeftSelect(false);	// plain left drag pans
    terre->setProjection(win->proj);	// back to the widget's size
    QElapsedTimer t;
    t.start();
    terre->repaint();
    r["fullRedrawMs"] = t.nsecsElapsed() / 1e6;

    const QPoint start(terre->width() / 2, terre->height() / 2);
    double lon0, lat0;
    win->proj->screen2map(start.x(), start.y(), &lon0, &lat0);
    auto mouse = [&](QEvent::Type type, QPoint pos, Qt::MouseButtons buttons) {
        QMouseEvent e(type, QPointF(pos), QPointF(terre->mapToGlobal(pos)),
                      Qt::LeftButton, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(terre, &e);
    };
    mouse(QEvent::MouseButtonPress, start, Qt::LeftButton);
    terre->repaint();

    const int moves = 60;
    const QPoint step(6, 3);
    QPoint pos = start;
    double total = 0, worst = 0, staleMax = 0;
    bool previewed = true;
    const int drawsBefore = terre->fullDrawCount();
    QElapsedTimer sinceFull, drag;
    sinceFull.start();
    drag.start();
    int lastCount = drawsBefore;
    for (int i = 0; i < moves; i++) {
        pos += step;
        // the move and everything it triggers until the screen shows it
        t.restart();
        mouse(QEvent::MouseMove, pos, Qt::LeftButton);
        terre->repaint();
        const double ms = t.nsecsElapsed() / 1e6;
        total += ms;
        worst = qMax(worst, ms);
        previewed = previewed && terre->isPreviewing();
        // the user's hand: next move 8 ms later, events handled meanwhile
        idleWait(8);
        if (terre->fullDrawCount() != lastCount) {
            lastCount = terre->fullDrawCount();
            sinceFull.restart();
        }
        staleMax = qMax(staleMax, double(sinceFull.elapsed()));
    }
    const int drawsDuring = terre->fullDrawCount() - drawsBefore;
    r["dragMs"] = double(drag.elapsed());
    r["fullRedrawsDuringDrag"] = drawsDuring;
    r["maxMsWithoutFullRedraw"] = staleMax;
    double lon1, lat1;
    win->proj->screen2map(pos.x(), pos.y(), &lon1, &lat1);
    mouse(QEvent::MouseButtonRelease, pos, Qt::NoButton);
    t.restart();
    terre->repaint();
    r["releaseFrameMs"] = t.nsecsElapsed() / 1e6;
    // the drawing of the last view goes on in the background
    t.restart();
    terre->finishRendering();
    terre->repaint();
    r["releaseRedrawMs"] = t.nsecsElapsed() / 1e6;
    r["dragFrameMsAvg"] = total / moves;
    r["dragFrameMsMax"] = worst;
    r["moves"] = moves;
    r["previewedEveryMove"] = previewed;
    terre->setMouseLeftSelect(true);

    // Grabbed point under the cursor: within a screen pixel or so
    int x0, y0, x1, y1;
    win->proj->map2screen(lon0, lat0, &x0, &y0);
    win->proj->map2screen(lon1, lat1, &x1, &y1);
    const int drift = qMax(qAbs(x0 - pos.x()), qAbs(y0 - pos.y()));
    r["grabbedPointDriftPx"] = drift;
    if (!previewed)
        return fail("a drag move redrew the whole map instead of shifting it");
    if (drawsDuring < 2)
        return fail(QString("map redrawn fully only %1 time(s) during a %2 ms drag")
                    .arg(drawsDuring).arg(r["dragMs"].toDouble()));
    if (terre->isPreviewing())
        return fail("still previewing after the release");
    if (drift > 2)
        return fail(QString("grabbed point drifted %1 px from the cursor").arg(drift));
    r["ok"] = true;
    report["pan"] = r;
}

//---------------------------------------------------------------------
// A fast drag (about 2.5 px/ms, a quick flick of the hand) may outrun the
// background drawing. The image is drawn wider on the side the drag
// uncovers, and what it does not reach yet shows the overview (3x3 views,
// lower resolution). Measured only (it depends on the machine's speed):
// paints that still showed a plain colour, the largest part of the view
// left so, and paints that showed the overview.
void SelfTest::checkFastDrag ()
{
    QJsonObject r;
    Terrain *terre = win->terre;
    if (!terre->isVisible()) {
        r["ok"] = false;
        r["error"] = "map widget not visible";
        report["fastDrag"] = r;
        return;
    }
    terre->setMouseLeftSelect(false);
    terre->setProjection(win->proj);
    terre->repaint();
    // as when the user starts a drag: the image with its margin is drawn
    // a moment after the view is shown
    idleWait(400);
    terre->finishRendering();
    terre->repaint();
    // then the overview, in the background
    for (int i = 0; i < 100 && !terre->hasOverview(); i++)
        idleWait(30);
    r["overviewReady"] = terre->hasOverview();
    r["overviewDrawMs"] = terre->overviewDrawMs();
    const int overviewsBefore = terre->overviewDrawCount();
    auto mouse = [&](QEvent::Type type, QPoint pos, Qt::MouseButtons buttons) {
        QMouseEvent e(type, QPointF(pos), QPointF(terre->mapToGlobal(pos)),
                      Qt::LeftButton, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(terre, &e);
    };
    QPoint pos (terre->width() / 8, terre->height() / 2);
    mouse(QEvent::MouseButtonPress, pos, Qt::LeftButton);
    terre->repaint();
    terre->resetUncovered();
    const int moves = 40;
    const QPoint step (20, 2);
    QElapsedTimer drag;
    drag.start();
    bool saved = false;
    for (int i = 0; i < moves; i++) {
        pos += step;
        mouse(QEvent::MouseMove, pos, Qt::LeftButton);
        terre->repaint();
        // the first frame with the overview at the edge, to look at
        if (!saved && terre->overviewPaintCount() > 0) {
            terre->grab().save(outDir + "/fastdrag_overview.png");
            saved = true;
        }
        idleWait(8);
    }
    r["dragMs"] = double(drag.elapsed());
    r["dragPx"] = moves * step.x();
    r["paints"] = moves;
    r["uncoveredPaints"] = terre->uncoveredPaintCount();
    r["uncoveredMaxPercent"] = qRound(terre->uncoveredMaxFraction() * 1000) / 10.0;
    r["overviewPaints"] = terre->overviewPaintCount();
    r["overviewDrawsDuringDrag"] = terre->overviewDrawCount() - overviewsBefore;
    r["lastDrawMs"] = terre->lastDrawMs();
    mouse(QEvent::MouseButtonRelease, pos, Qt::NoButton);
    terre->finishRendering();
    terre->repaint();
    if (saved)
        terre->grab().save(outDir + "/fastdrag_after.png");

    // A flick, faster than any drawing: most of the uncovered part shows
    // the overview. It must be where the map is: compared with the map
    // drawn after the release at the same place, over a zone covered by
    // the overview only, the best shift is (0,0) (coastlines, colours;
    // the overview has a third of the resolution: 1 px tolerated).
    // over the Atlantic and the data (colour map)
    win->proj->setVisibleArea(-30, 35, 10, 58);
    terre->setProjection(win->proj);
    terre->repaint();
    idleWait(400);
    terre->finishRendering();
    for (int i = 0; i < 100 && !terre->overviewUpToDate(); i++)
        idleWait(30);
    const int W = terre->width(), H = terre->height();
    // towards the west: the data, east of the view, comes in
    pos = QPoint(W * 7 / 8, H / 2);
    mouse(QEvent::MouseButtonPress, pos, Qt::LeftButton);
    terre->repaint();
    terre->resetUncovered();
    const int flick = qMin(300, W / 2);
    for (int i = 0; i < 6; i++) {
        pos -= QPoint(flick / 6, 0);
        mouse(QEvent::MouseMove, pos, Qt::LeftButton);
    }
    terre->repaint();
    const QImage pv = terre->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const bool shownOverview = terre->overviewPaintCount() > 0;
    mouse(QEvent::MouseButtonRelease, pos, Qt::NoButton);
    terre->finishRendering();
    terre->repaint();
    const QImage fu = terre->grab().toImage().convertToFormat(QImage::Format_RGB32);
    pv.save(outDir + "/flick_overview.png");
    fu.save(outDir + "/flick_after.png");
    // the zone: right of what the map image covered (its margin is at
    // most a sixth of the view); in image pixels
    const double dpr = pv.width() / double(qMax(1, W));
    const int sm = 6;
    const int zw = flick - W / 6 - 2 * sm - 8;
    const QRect zone (int((W - sm - 4 - zw) * dpr), int(H * 0.2 * dpr),
                      int(zw * dpr), int(H * 0.6 * dpr));
    auto diff = [&](int dx, int dy) {
        qint64 sum = 0, n = 0;
        for (int y = zone.top(); y <= zone.bottom(); y++) {
            const QRgb *la = reinterpret_cast<const QRgb*>(pv.constScanLine(y + dy));
            const QRgb *lb = reinterpret_cast<const QRgb*>(fu.constScanLine(y));
            for (int x = zone.left(); x <= zone.right(); x++) {
                const QRgb p = la[x + dx], q = lb[x];
                sum += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q))
                       + qAbs(qBlue(p) - qBlue(q));
                n ++;
            }
        }
        return n ? double(sum) / n : 0.0;
    };
    int bx = 0, by = 0;
    const bool zoneOk = zone.width() > 20 && zone.height() > 20
                        && pv.size() == fu.size();
    double best = zoneOk ? diff(0, 0) : 0;	// (0,0) unless clearly better
    if (zoneOk)
        for (int dy = -sm; dy <= sm; dy++)
            for (int dx = -sm; dx <= sm; dx++) {
                const double d = diff(dx, dy);
                if (d < best * 0.98 - 0.01) { best = d; bx = dx; by = dy; }
            }
    QJsonObject f;
    f["overviewShown"] = shownOverview;
    f["uncoveredPaints"] = terre->uncoveredPaintCount();
    f["zoneOk"] = zoneOk;
    f["bestShiftX"] = bx;
    f["bestShiftY"] = by;
    f["diffAtBest"] = qRound(best * 100) / 100.0;
    f["diffAtZero"] = zoneOk ? qRound(diff(0, 0) * 100) / 100.0 : 0;
    r["flick"] = f;
    terre->setMouseLeftSelect(true);
    r["ok"] = true;
    if (!shownOverview)
        r["ok"] = false, r["error"] = "flick: the overview was not shown";
    else if (zoneOk && (qAbs(bx) > 1 || qAbs(by) > 1))
        r["ok"] = false, r["error"] = QString("flick: the overview is %1,%2 px away from the map")
                                      .arg(bx).arg(by);
    report["fastDrag"] = r;
}

//---------------------------------------------------------------------
// The shifted map shown while dragging must be where the full redraw puts
// it: otherwise the map jumps at each full redraw. For each projection and
// view (Europe, Atlantic, Atlantic zoomed in; wind arrows, cities, isobar
// labels on): drag, take the preview image, release (full redraw at the
// same place), and find the shift that best lines the two images up:
// (0,0) expected, and then nearly no difference (antialiasing only).
// Both images in QImage::Format_RGB32 (read straight from memory: on a
// slow machine without hardware acceleration, QImage::pixel() in a shift
// search took longer than the whole self-test may)
static int meanDiff (const QImage &a, const QImage &b, int dx, int dy, QRect zone)
{
    qint64 sum = 0, n = 0;
    for (int y = zone.top(); y <= zone.bottom(); y += 2) {
        const QRgb *la = reinterpret_cast<const QRgb*>(a.constScanLine(y + dy));
        const QRgb *lb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = zone.left(); x <= zone.right(); x += 2) {
            const QRgb p = la[x + dx], q = lb[x];
            sum += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q))
                   + qAbs(qBlue(p) - qBlue(q));
            n ++;
        }
    }
    return n ? int(sum * 100 / n) : 0;	// x100: mean difference per pixel
}

void SelfTest::checkPanMatch ()
{
    QJsonObject r;
    Terrain *terre = win->terre;
    const QList<QPair<QString, QAction*>> projections = {
        {"zygrib", win->menuBar->acMap_PROJ_ZYGRIB},
        {"mercator", win->menuBar->acMap_PROJ_MERCATOR},
        {"miller", win->menuBar->acMap_PROJ_MILLER},
        {"centralCyl", win->menuBar->acMap_PROJ_CENTRAL_CYL},
        {"equCyl", win->menuBar->acMap_PROJ_EQU_CYL},
    };
    auto mouse = [&](QEvent::Type type, QPoint pos, Qt::MouseButtons buttons) {
        QMouseEvent e(type, QPointF(pos), QPointF(terre->mapToGlobal(pos)),
                      Qt::LeftButton, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(terre, &e);
    };
    struct View { const char *name; double x0, y0, x1, y1; };
    const View views[] = {
        {"europe",   -5, 42, 15, 55},
        {"atlantic", -45, 25, -5, 55},	// test.grib2 has data east of 15W only
        {"atlanticZoom", -30, 40, -28, 41.5},
    };
    QString errors;
    terre->setMouseLeftSelect(false);
    terre->setDrawWindArrows(true);
    terre->setCitiesNamesLevel(2);
    terre->setDrawIsobarsLabels(true);
    // Coastline detail fixed: it is chosen from the visible area at each
    // redraw and may change during a drag (as before smooth panning); here
    // only the positions are compared.
    const int userQuality = terre->getMapQuality();
    terre->setMapQuality(0);
    for (const auto &p : projections) {
      QJsonObject byView;
      for (const View &v : views) {
        QJsonObject o;
        const QString name = p.first + "_" + v.name;
        p.second->trigger();
        win->proj->setVisibleArea(v.x0, v.y0, v.x1, v.y1);
        terre->setProjection(win->proj);
        terre->repaint();

        QPoint pos(terre->width() / 3, terre->height() / 3);
        mouse(QEvent::MouseButtonPress, pos, Qt::LeftButton);
        for (int i = 0; i < 60; i++) {	// as in checkPan: hand speed
            pos += QPoint(5, 3);
            mouse(QEvent::MouseMove, pos, Qt::LeftButton);
            terre->repaint();
            idleWait(8);
        }
        // One more move, shown as a preview: if that move made a full
        // redraw due (slow machines: the last one is long past), let it be
        // done and move again, right after it.
        QImage preview;
        bool wasPreview = false;
        for (int tries = 0; tries < 10 && !wasPreview; tries++) {
            terre->repaint();	// does the full redraw if one is due
            pos += QPoint(7, 4);
            mouse(QEvent::MouseMove, pos, Qt::LeftButton);
            if (terre->isPreviewing() && !terre->isFullRedrawDue()) {
                const int before = terre->fullDrawCount();
                preview = terre->grab().toImage();
                wasPreview = terre->fullDrawCount() == before;
            }
        }
        const int drawsAtPreview = terre->fullDrawCount();
        mouse(QEvent::MouseButtonRelease, pos, Qt::NoButton);
        terre->finishRendering();	// drawn in the background
        const QImage full = terre->grab().toImage();
        // a new image, drawn for the view after the last move
        const bool redrawn = terre->fullDrawCount() > drawsAtPreview;

        // Inner zone, at most 240x240 px around the centre: away from the
        // preview's empty edges and the cartouche, with room for the shifts
        const int m = 20;
        // in the image's pixels: device pixels (2 per widget pixel on a
        // phone), the widget's would not be its centre
        const int iw = full.width(), ih = full.height();
        const int zw = qMin(240, iw / 2 - 2 * m);
        const int zh = qMin(240, ih / 2 - 2 * m);
        const QRect zone(iw / 2 - zw / 2, ih / 2 - zh / 2, zw, zh);
        const QImage pv = preview.convertToFormat(QImage::Format_RGB32);
        const QImage fu = full.convertToFormat(QImage::Format_RGB32);
        // Lined up is the expected case: search the shift only otherwise
        int best = meanDiff(pv, fu, 0, 0, zone), bx = 0, by = 0;
        if (best > 300)
            for (int dy = -m; dy <= m; dy++)
                for (int dx = -m; dx <= m; dx++) {
                    const int d = meanDiff(pv, fu, dx, dy, zone);
                    if (d < best) { best = d; bx = dx; by = dy; }
                }
        o["previewGrabbed"] = wasPreview;
        o["redrawnAfterPreview"] = redrawn;
        o["bestShiftX"] = bx;
        o["bestShiftY"] = by;
        o["diffAtBest"] = best / 100.0;
        o["diffAtZero"] = meanDiff(pv, fu, 0, 0, zone) / 100.0;
        preview.save(outDir + "/pan_" + name + "_preview.png");
        full.save(outDir + "/pan_" + name + "_full.png");
        if (!wasPreview)
            errors += name + ": preview not grabbed; ";
        else if (!redrawn)
            errors += name + ": map not redrawn after the preview; ";
        else if (bx != 0 || by != 0)
            errors += QString("%1: full redraw %2,%3 px away from the preview; ")
                      .arg(name).arg(bx).arg(by);
        // jumps measured before the fixes: 6.8 (cartouche, rounding) to 22
        // (wind arrows on a screen grid); a colour-map edge exactly between
        // two pixel rows can still flip a row: about 2
        else if (o["diffAtZero"].toDouble() > 3.0)
            errors += QString("%1: full redraw differs from the preview (%2); ")
                      .arg(name).arg(o["diffAtZero"].toDouble());
        byView[v.name] = o;
      }
      r[p.first] = byView;
    }
    terre->setMouseLeftSelect(true);
    terre->setMapQuality(userQuality);
    win->menuBar->acMap_PROJ_ZYGRIB->trigger();
    r["ok"] = errors.isEmpty();
    if (!errors.isEmpty())
        r["error"] = errors;
    report["panMatch"] = r;
}

//---------------------------------------------------------------------
// Wheel zoom: the last image is shown scaled around the centre until the
// new one is drawn. It must be where the new one puts the map (lines,
// coasts); the scaled text and line widths differ, so the difference is
// only reported, and the best shift must be (0,0).
void SelfTest::checkZoomMatch ()
{
    QJsonObject r;
    Terrain *terre = win->terre;
    QString errors;
    const QList<QPair<QString, QAction*>> projections = {
        {"zygrib", win->menuBar->acMap_PROJ_ZYGRIB},
        {"mercator", win->menuBar->acMap_PROJ_MERCATOR},
    };
    const int userQuality = terre->getMapQuality();
    terre->setMapQuality(0);
    terre->setCitiesNamesLevel(0);	// text is not scaled with the map
    terre->setDrawIsobarsLabels(false);
    terre->setDrawWindArrows(false);
    for (const auto &p : projections) {
        QJsonObject o;
        p.second->trigger();
        win->proj->setVisibleArea(-30, 35, 10, 58);
        terre->setProjection(win->proj);
        terre->repaint();
        terre->finishRendering();
        const QPoint c(terre->width() / 2, terre->height() / 2);
        // one notch in: x1.24 around the centre
        QWheelEvent e(QPointF(c), QPointF(terre->mapToGlobal(c)), QPoint(), QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        const int drawsBefore = terre->fullDrawCount();
        QCoreApplication::sendEvent(terre, &e);
        // Compared in the map image's pixels (the widget's): on a screen
        // with 2 device pixels per widget pixel, the preview's lines are
        // drawn sharp at the screen's resolution and the new map's are its
        // image enlarged, wider and blurred; the difference would decide
        // the shift there, not the places.
        auto grabMap = [terre]() {
            QImage img = terre->grab().toImage().convertToFormat(QImage::Format_RGB32);
            if (img.size() != terre->size())
                img = img.scaled(terre->size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            return img;
        };
        const QImage preview = grabMap();
        const bool wasPreview = terre->fullDrawCount() == drawsBefore && terre->isPreviewing();
        terre->finishRendering();
        const QImage full = grabMap();
        const int m = 6;
        // the zoom's centre
        const int iw = full.width(), ih = full.height();
        const int zw = qMin(240, iw / 2 - 2 * m);
        const int zh = qMin(240, ih / 2 - 2 * m);
        const QRect zone(iw / 2 - zw / 2, ih / 2 - zh / 2, zw, zh);
        int best = INT_MAX, bx = 0, by = 0;
        for (int dy = -m; dy <= m; dy++)
            for (int dx = -m; dx <= m; dx++) {
                const int d = meanDiff(preview, full, dx, dy, zone);
                if (d < best) { best = d; bx = dx; by = dy; }
            }
        const int tolerance = 0;	// map pixels
        o["previewGrabbed"] = wasPreview;
        o["bestShiftX"] = bx;
        o["bestShiftY"] = by;
        o["toleranceMapPx"] = tolerance;
        o["diffAtBest"] = best / 100.0;
        preview.save(outDir + "/zoom_" + p.first + "_preview.png");
        full.save(outDir + "/zoom_" + p.first + "_full.png");
        if (!wasPreview)
            errors += p.first + ": wheel zoom redrew at once instead of scaling the last map; ";
        else if (qAbs(bx) > tolerance || qAbs(by) > tolerance)
            errors += QString("%1: redrawn map %2,%3 px away from the zoomed one; ")
                      .arg(p.first).arg(bx).arg(by);
        r[p.first] = o;
    }
    terre->setMapQuality(userQuality);
    win->menuBar->acMap_PROJ_ZYGRIB->trigger();
    r["ok"] = errors.isEmpty();
    if (!errors.isEmpty())
        r["error"] = errors;
    report["zoomMatch"] = r;
}

//---------------------------------------------------------------------
// The lon/lat grid's spacing must depend on the zoom only: dragging the
// map must not change it (it did when an edge crossed a whole degree, and
// with the latitude on Mercator/Miller). For each projection, several
// zooms, many positions reached with exact pixel shifts.
void SelfTest::checkGridSpacing ()
{
    QJsonObject r;
    QString errors;
    const QList<QPair<QString, QAction*>> projections = {
        {"zygrib", win->menuBar->acMap_PROJ_ZYGRIB},
        {"mercator", win->menuBar->acMap_PROJ_MERCATOR},
        {"miller", win->menuBar->acMap_PROJ_MILLER},
        {"centralCyl", win->menuBar->acMap_PROJ_CENTRAL_CYL},
        {"equCyl", win->menuBar->acMap_PROJ_EQU_CYL},
    };
    const double areas[][4] = { {-5, 42, 15, 55}, {-45, 25, -5, 55}, {-30, 40, -28, 41.5},
                                {-60, 0, 40, 70} };
    LonLatGrid grid;
    for (const auto &p : projections) {
        p.second->trigger();
        QJsonArray found;
        for (const auto &a : areas) {
            win->proj->setVisibleArea(a[0], a[1], a[2], a[3]);
            QSet<double> spacings;
            for (int k = 0; k < 400; k++) {	// a long diagonal drag, both ways
                win->proj->translateScreen(k < 200 ? 7 : -9, k < 200 ? 5 : -6);
                spacings.insert(grid.spacing(win->proj));
            }
            QJsonArray s;
            for (double v : spacings)
                s.append(v);
            found.append(s);
            if (spacings.size() != 1)
                errors += QString("%1 (area %2,%3): %4 different spacings while dragging; ")
                          .arg(p.first).arg(a[0]).arg(a[1]).arg(spacings.size());
        }
        r[p.first] = found;
    }
    win->menuBar->acMap_PROJ_ZYGRIB->trigger();
    r["ok"] = errors.isEmpty();
    if (!errors.isEmpty())
        r["error"] = errors;
    report["gridSpacing"] = r;
}

//---------------------------------------------------------------------
void SelfTest::checkMeteotable ()
{
    QJsonObject m;
    GriddedPlotter *plotter = win->terre->getGriddedPlotter();
    if (!plotter || !plotter->isReaderOk()) {
        m["ok"] = false;
        report["meteotable"] = m;
        return;
    }
    MeteoTableDialog *dlg = new MeteoTableDialog(plotter, kPoints[0][0], kPoints[0][1], "Berlin");
    QCoreApplication::processEvents();
    const QString file = outDir + "/meteotable.slk";
    {
        SylkFile slk(file, "XyGrib");
        m["written"] = slk.isOk();
        if (slk.isOk())
            dlg->saveFileSYLK(slk);     // closed when slk goes out of scope
    }
    QPixmap shot = dlg->grab();
    m["screenshot"] = shot.save(outDir + "/meteotable.png");
    dlg->close();
    dlg->deleteLater();

    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) {
        // Cell contents only (C records): what the table shows
        QJsonArray cells;
        for (const QByteArray &line : f.readAll().split('\n'))
            if (line.startsWith("C;"))
                cells.append(QString::fromUtf8(line.trimmed()));
        m["cells"] = cells;
    }
    m["ok"] = m["written"].toBool() && !m["cells"].toArray().isEmpty();
    report["meteotable"] = m;
}

//---------------------------------------------------------------------
QJsonObject SelfTest::download (const QString &model, float resolution)
{
    QJsonObject d;
    QElapsedTimer timer;
    timer.start();
    QNetworkAccessManager manager;
    FileLoaderGRIB loader(&manager, win);
    QEventLoop loop;
    QByteArray received;
    QString name, error;
    QObject::connect(&loader, &FileLoaderGRIB::signalGribDataReceived, &loop,
        [&](QByteArray *content, QString fileName) {
            received = *content;
            name = fileName;
            loop.quit();
        });
    QObject::connect(&loader, &FileLoaderGRIB::signalGribLoadError, &loop,
        [&](QString msg) { error = msg; loop.quit(); });
    QTimer::singleShot(240000, &loop, [&]() { error = "timeout (240 s)"; loop.quit(); });

    // A small area around Berlin, two steps, a few surface fields
    loader.getGribFile(model, 12.0f, 15.0f, 51.0f, 54.0f, resolution, 24, 1, "last",
                       true, true, false, false, true, false, false,   // wind pressure rain cloud temp humid isotherm0
                       false, false, false, false, false, false,       // snow, categories, CAPE CIN refl
                       false, false, false, false, false, false, false, false, false,  // altitude, skewT
                       false, "", false, false, false, false, false);  // gust, waves
    loop.exec();
    loader.stop();

    d["seconds"] = int(timer.elapsed() / 1000);
    d["bytes"] = int(received.size());
    if (!error.isEmpty() || received.isEmpty()) {
        d["ok"] = false;
        d["error"] = error.isEmpty() ? QString("no data") : error;
        return d;
    }
    const QString file = outDir + "/download_" + QString(model).replace(' ', '_') + ".grb2";
    QFile f(file);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(received);
        f.close();
    }
    d["name"] = name;
    QJsonObject g = describeGrib(file, false);
    d["grib"] = g;
    d["ok"] = g["ok"].toBool() && g["fields"].toArray().size() >= 3;
    return d;
}

void SelfTest::checkDownloads ()
{
    QJsonObject dl;
    struct { const char *model; float res; } models[] = {
        {"GFS", 0.25f}, {"ICON-EU", 0.06f}, {"ICON", 0.25f}, {"ECMWF", 0.25f},
    };
    for (const auto &m : models) {
        log(QString("downloading ") + m.model);
        QJsonObject r = download(m.model, m.res);
        if (!r["ok"].toBool()) {              // the servers can hiccup: retry once
            log(QString("retrying ") + m.model + ": " + r["error"].toString());
            r = download(m.model, m.res);
        }
        log(QString(m.model) + (r["ok"].toBool() ? " ok" : " FAILED " + r["error"].toString()));
        dl[m.model] = r;
    }
    report["downloads"] = dl;
}

//---------------------------------------------------------------------
// -check-menu-keys
static void startMenuKeyCheck (MainWindow *win)
{
    // Log which menus open while the compositor sends Down Right Right
    // Left: the first Down (a real key press, so a valid serial for the
    // popup grab) opens the first menu, as a click on it would.
    struct MenuKeyCheck : QObject {
        QMenuBar *bar = nullptr;
        bool opened = false;
        bool eventFilter(QObject *o, QEvent *e) override {
            if (!opened && bar && e->type() == QEvent::KeyPress && o->isWidgetType()
                    && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Down) {
                opened = true;
                bar->setActiveAction(bar->actions().value(0));
                return true;
            }
            return false;
        }
    };
    static MenuKeyCheck menuKeyCheck;
    QTimer::singleShot(1000, win, [win]() {
        QMenuBar *bar = win->findChild<QMenuBar *>();
        menuKeyCheck.bar = bar;
        for (QMenu *m : win->findChildren<QMenu *>()) {
            if (!bar->actions().contains(m->menuAction()))
                continue;
            QObject::connect(m, &QMenu::aboutToShow, m, [m]() {
                fprintf(stderr, "menu-check: shown \"%s\"\n", qPrintable(m->title()));
                fflush(stderr);
            });
            QObject::connect(m, &QMenu::aboutToHide, m, [m]() {
                fprintf(stderr, "menu-check: hidden \"%s\"\n", qPrintable(m->title()));
                fflush(stderr);
            });
        }
        qApp->installEventFilter(&menuKeyCheck);
    });
    QTimer::singleShot(14000, win, []() { QApplication::quit(); });
}

//---------------------------------------------------------------------
// -check-wayland-dialog
static void startWaylandDialogCheck (MainWindow *win)
{
    QTimer::singleShot(500, win, [win]() {
        DialogBoxBase dlg(win);
        dlg.setWindowTitle("wayland-check");
        dlg.resize(320, 200);
        QPushButton *button = new QPushButton("click me", &dlg);
        button->setGeometry(40, 40, 200, 60);
        QCheckBox *check = new QCheckBox("check me", &dlg);
        check->setGeometry(40, 120, 200, 30);
        QTimer::singleShot(1000, &dlg, [&dlg, win, button, check]() {
            QWindow *w = dlg.windowHandle();
            WaylandDialogs *wd = WaylandDialogs::instance();
            const bool transient = w && w->transientParent() == win->windowHandle();
            const bool nonModal = w && w->modality() == Qt::NonModal;
            const bool blocking = wd && wd->modalDialog() == &dlg
                                  && wd->blocks(win) && !wd->blocks(&dlg);
            // A click delivered the way the compositor's is, through the
            // platform windows: it must reach the dialog's button, and
            // must not reach the main window behind it.
            auto click = [](QWindow *target, QPointF pos) {
                QMouseEvent press(QEvent::MouseButtonPress, pos, target->mapToGlobal(pos),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, pos, target->mapToGlobal(pos),
                                    Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(target, &press);
                QCoreApplication::sendEvent(target, &release);
            };
            int dialogClicks = 0, mainPresses = 0;
            QObject::connect(button, &QPushButton::clicked, [&dialogClicks]() { dialogClicks++; });
            struct PressCounter : QObject {
                int *n;
                explicit PressCounter(int *c) : n(c) {}
                bool eventFilter(QObject *, QEvent *e) override {
                    if (e->type() == QEvent::MouseButtonPress) (*n)++;
                    return false;
                }
            } counter(&mainPresses);
            QWidget *behind = win->childAt(win->width() / 2, win->height() / 2);
            if (!behind) behind = win;
            behind->installEventFilter(&counter);
            if (w) {
                click(w, QPointF(button->geometry().center()));
                // the indicator, at the left of the checkbox
                click(w, QPointF(check->geometry().left() + 8, check->geometry().center().y()));
            }
            if (win->windowHandle())
                click(win->windowHandle(), QPointF(behind->mapTo(win, behind->rect().center())));
            behind->removeEventFilter(&counter);
            const bool checkmark = QFile::exists(":/img/checkmark.png");
            const bool input = dialogClicks == 1 && mainPresses == 0 && check->isChecked();
            fprintf(stderr, "wayland-dialog-check: transient=%d compositor-modal=%d input-blocked=%d "
                            "dialog-click=%d checkbox-checked=%d checkmark-image=%d main-window-presses=%d: %s\n",
                    transient, !nonModal, blocking, dialogClicks, check->isChecked(), checkmark, mainPresses,
                    transient && nonModal && blocking && input && checkmark ? "OK" : "FAIL");
            fflush(stderr);
        });
        // The save dialog as DialogLoadGRIB opens it, from inside its own
        // modal dialog: parentless, a suggested name, files that make the
        // completion popup appear while typing. Type a new name and Enter.
        QTimer::singleShot(2500, &dlg, [&dlg]() {
            const QString dir = QDir::tempPath() + "/xygrib-check-save";
            QDir().mkpath(dir);
            for (const char *f : {"typed_1.grb2", "typed_2.grb2", "typed_3.grb2"}) {
                QFile file(dir + "/" + f);
                file.open(QIODevice::WriteOnly);
            }
            QString prefilled = "?", typedText = "?";
            int popups = 0;
            QTimer::singleShot(1500, &dlg, [&prefilled, &typedText, &popups]() {
                QFileDialog *fd = nullptr;
                for (QWidget *w : QApplication::topLevelWidgets())
                    if (auto *f = qobject_cast<QFileDialog *>(w); f && f->isVisible())
                        fd = f;
                QLineEdit *edit = fd ? fd->findChild<QLineEdit *>("fileNameEdit") : nullptr;
                if (!fd || !edit || !fd->windowHandle()) {
                    fprintf(stderr, "wayland-save-check: no file dialog\n");
                    if (fd) fd->reject();
                    return;
                }
                prefilled = edit->text();
                edit->setFocus();
                edit->selectAll();
                QWindow *w = fd->windowHandle();
                auto key = [w](int k, const QString &text) {
                    QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier, text);
                    QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier, text);
                    QCoreApplication::sendEvent(w, &press);
                    QCoreApplication::sendEvent(w, &release);
                    QCoreApplication::processEvents();
                };
                for (QChar c : QString("typed_new.grb2")) {
                    key(c.isLetter() ? Qt::Key_A + (c.toLower().unicode() - 'a')
                                     : c.unicode(), QString(c));
                    for (QWidget *t : QApplication::topLevelWidgets())
                        if (t->isVisible() && t->windowType() == Qt::Popup)
                            popups++;
                }
                typedText = edit->text();
                // Enter closes the completion popup if one is open, then saves
                key(Qt::Key_Return, "\r");
                if (fd->isVisible())
                    key(Qt::Key_Return, "\r");
            });
            const QString result = QFileDialog::getSaveFileName(
                    nullptr, "Save GRIB file", dir + "/suggested.grb2", QString(),
                    nullptr, QFileDialog::DontUseNativeDialog);
            const bool ok = prefilled == "suggested.grb2" && typedText == "typed_new.grb2"
                            && result.endsWith("/typed_new.grb2");
            fprintf(stderr, "wayland-save-check: prefilled=\"%s\" typed=\"%s\" popups-seen=%d "
                            "result=\"%s\": %s\n", qPrintable(prefilled), qPrintable(typedText),
                    popups, qPrintable(result), ok ? "OK" : "FAIL");
            fflush(stderr);
            dlg.accept();
        });
        QTimer::singleShot(30000, &dlg, &QDialog::accept);
        dlg.exec();
        fprintf(stderr, "wayland-dialog-check: dialog closed, input-blocked=%d\n",
                WaylandDialogs::instance() && WaylandDialogs::instance()->blocks(win));
        QApplication::quit();
    });
}
