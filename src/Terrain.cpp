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

#include <iostream>
#include <cassert>

#include <QApplication>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QMessageBox>

#include "Terrain.h"
#include "LonLatGrid.h"
#include "Orthodromie.h"
#include "Font.h"
#include "DataQString.h"
#include <cmath>
#if defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#endif

//---------------------------------------------------------
// Constructeur
//---------------------------------------------------------
Terrain::Terrain (QWidget *parent, Projection *proj, std::shared_ptr<GshhsReader> gshhsReader)
    : QWidget(parent)
{
	setSizePolicy (QSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding));
    this->proj = proj;
	
    quality = 0;
    selX0 = selY0 = 0;
    selX1 = selY1 = 0;
	lastMouseX = -1;
	lastMouseY = -1;
    setAutoFillBackground (false);
	drawCartouche = true;
	
    timerResize = new QTimer(this);
    assert(timerResize);
    timerResize->setSingleShot(true);
    connect(timerResize, SIGNAL(timeout()), this, SLOT(slotTimerResize()));
    
    timerZoomWheel = new QTimer(this);
    assert(timerZoomWheel);
    timerZoomWheel->setSingleShot(true);
    connect(timerZoomWheel, SIGNAL(timeout()), this, SLOT(slotTimerZoomWheel()));
    deltaZoomWheel = 1.0;

    // once the map is drawn without a margin (data, date...) and left
    // alone: draw it again with the margin, ready for a drag
    timerMarginRender = new QTimer(this);
    timerMarginRender->setSingleShot(true);
    connect(timerMarginRender, &QTimer::timeout, this, [this]() {
        if (shown.valid && shown.margin.isNull() && !mustRedraw) {
            viewDirty = true;
            startRender();
        }
    });
    viewDirty = false;
    renderRunning = false;
    renderGen = 0;
    renderHold = 0;
    lastPaintRendered = false;
    for (double &k : earthKey)
        k = 0;
    lastFullDrawMs = 30;
    nbFullDraws = 0;
    nbUncoveredPaints = 0;
    uncoveredMax = 0;
    lastRenderOverview = false;
    plainShown = false;
    sinceContentChange.start();
    // the overview once the map is left alone for a moment: changes made
    // one after the other (dates...) do not wait for it
    timerOverview = new QTimer(this);
    timerOverview->setSingleShot(true);
    connect(timerOverview, &QTimer::timeout, this, [this]() { startRender(); });
    nbOverviewDraws = 0;
    nbOverviewPaints = 0;
    dragClock.start();
    lastDragMs = 0;
    dragVX = dragVY = 0;
    
	//---------------------------------------------------
	drawer = new MapDrawer(gshhsReader);
	assert(drawer);
	currentFileType = DATATYPE_NONE;
    
    //----------------------------------------------------------------------------
    showOrthodromie   = Util::getSetting("showOrthodromie", false).toBool();
    duplicateFirstCumulativeRecord = Util::getSetting("duplicateFirstCumulativeRecord", true).toBool();
    interpolateMissingRecords = Util::getSetting("interpolateMissingRecords", true).toBool();
    duplicateMissingWaveRecords = Util::getSetting("duplicateMissingWaveRecords", true).toBool();
    interpolateValues = Util::getSetting("interpolateValues", true).toBool();
    windArrowsOnGribGrid = Util::getSetting("windArrowsOnGribGrid", false).toBool();
    currentArrowsOnGribGrid = Util::getSetting("currentArrowsOnGribGrid", false).toBool();
    
    isEarthMapValid = false;
    mustRedraw = true;
 	mustShowSpecialZone = false;
	firstDrawingIsDone = false;
    isResizing = false;
	pleaseWait = false;
	
    //---------------------------------------------------------------
    griddedPlot = nullptr;
    taskProgress = nullptr;

    //---------------------------------------------------------------
	updateGraphicsParameters();
    setIsobarsStep(drawer->isobarsStep);
    
    isSelectionZoneEnCours = false;
	isDraggingMapEnCours = false;

    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
	
	createCrossCursor ();

    setMouseLeftSelect(true);
}
//-------------------------------------------
void Terrain::updateGraphicsParameters()
{
    waitForRender();
    drawer->updateGraphicsParameters();
	if (griddedPlot)
		griddedPlot->updateGraphicsParameters();
	isEarthMapValid = false;
	mustRedraw = true;
    update();
}
//-------------------------------------------------------
void Terrain::createCrossCursor ()
{
	//---------------------------------------------------
	// Cross cursor with a transparent background.
	// The 2021 Wayland workaround filled a QPixmap with Qt::color0 (black)
	// and relied on a mask. On Wayland the mask is often ignored, so the
	// whole 32x32 square showed as a black background behind the cross.
	// Draw into an ARGB pixmap instead: transparent everywhere except the
	// cross, with a white halo so it stays visible on any map colour.
	//---------------------------------------------------
    QPixmap cross(32, 32);
    cross.fill(Qt::transparent);
    QPainter p(&cross);
    p.setRenderHint(QPainter::Antialiasing, false);
    // white halo
    p.setPen(QPen(Qt::white, 3));
    p.drawLine(6, 16, 26, 16);
    p.drawLine(16, 6, 16, 26);
    // black cross
    p.setPen(QPen(Qt::black, 1));
    p.drawLine(6, 16, 26, 16);
    p.drawLine(16, 6, 16, 26);
    p.end();

    myCrossCursor = QCursor(cross, 16, 16);

    int v = 180;
    selectColor = QColor(v, v, v);
    setCursor(myCrossCursor);
}

//-------------------------------------------------------
// Tracé récursif de la route orthodromique
void Terrain::draw_OrthodromieSegment(QPainter &pnt,
                            double x0,double y0, double x1,double y1,
                            int recurs
                            )
{
    if (recurs > 100)
        return;
    Orthodromie *ortho;
    int i0,j0, i1,j1, im,jm;
    double eps = 0.5;
    if (y0 > 90-eps) y0 = 90-eps;
    if (y0 <-90+eps) y0 =-90+eps;
    if (y1 > 90-eps) y1 = 90-eps;
    if (y1 <-90+eps) y1 =-90+eps;
    
    if (fabs(x0-x1)>180)  // il faut faire le tour du monde par derrière
    {
        if (x0 < x1) {
            draw_OrthodromieSegment(pnt, x1-360,y1, x0,y0, recurs+1);
            draw_OrthodromieSegment(pnt, x0+360,y0, x1,y1, recurs+1);
        }
        else {
            draw_OrthodromieSegment(pnt, x0-360,y0, x1,y1, recurs+1);
            draw_OrthodromieSegment(pnt, x1+360,y1, x0,y0, recurs+1);
        }
    }
    else
    {
        proj->map2screen(x0, y0, &i0, &j0);
        proj->map2screen(x1, y1, &i1, &j1);
        if (abs(i0-i1) > 10)
        {
            double xm, ym;
            
            ortho = new Orthodromie(x0, y0, x1, y1);
            ortho->getMidPoint(&xm, &ym);
            delete ortho;
            ortho = nullptr;
            
            xm *= 180.0/M_PI;
            ym *= 180.0/M_PI;
            while (ym > 90)
                ym -= 180;
            while (ym < -90)
                ym += 180;
            proj->map2screen(xm, ym, &im, &jm);
            //printf("%5d: (%5d %5d) (%5d %5d) (%5d %5d)      %f %f   %f %f\n",recurs,i0,j0, im,jm, i1,j1,x0,y0,x1,y1);
            draw_OrthodromieSegment(pnt, x0,y0, xm,ym, recurs+1);
            draw_OrthodromieSegment(pnt, xm,ym, x1,y1, recurs+1);
        }
        else {
                pnt.drawLine(i0,j0, i1,j1);
        }
    }
}

//-------------------------------------------------------
void Terrain::draw_Orthodromie(QPainter &pnt)
{
    draw_OrthodromieSegment(pnt, selX0, selY0, selX1, selY1);
}

//---------------------------------------------------------
// Map drawn in the background while dragging / wheel-zooming
//---------------------------------------------------------
Terrain::~Terrain()
{
    if (renderThread.joinable())
        renderThread.join();
}
//---------------------------------------------------------
// Margin drawn around the view: what a fast drag uncovers while the next
// image is being drawn.
int Terrain::renderMargin() const
{
    return qBound(32, qMin(width(), height()) / 6, 256) & ~1;
}
//---------------------------------------------------------
// Extra margin on the side a drag is uncovering: how far the drag goes at
// its current speed while the next image is drawn and then shown (until
// the one after it is ready), about two drawing times. Even, so that the
// image's centre stays on a whole pixel. Zero when not dragging.
QPoint Terrain::dragAhead() const
{
    if (!isDraggingMapEnCours || dragClock.elapsed() - lastDragMs > 100)
        return QPoint();
    const double ms = 2 * lastFullDrawMs + 16;
    const int maxX = width() / 2, maxY = height() / 2;
    const int ax = qBound(-maxX, int(std::lround(dragVX * ms)), maxX) & ~1;
    const int ay = qBound(-maxY, int(std::lround(dragVY * ms)), maxY) & ~1;
    return QPoint(ax, ay);
}
//---------------------------------------------------------
// Draws the map for rproj (the view vproj, with margins around it; the
// view's top left corner is at margin in the image) into out. Runs in the
// render thread, or in the interface thread when none is running: the
// drawer, the plotter and the coastlines are used by one at a time.
void Terrain::renderMap (Projection *rproj, Projection *vproj,
                         QPoint margin, bool earthValid,
                         const QTransform &frame, MapImage *out)
{
    QElapsedTimer t;
    t.start();
    // the earth image kept in the drawer is for the last view drawn
    const double key[5] = { rproj->getCX(), rproj->getCY(), rproj->getScale(),
                            double(rproj->getW()), double(rproj->getH()) };
    if (!std::equal(key, key + 5, earthKey))
        earthValid = false;
    std::copy(key, key + 5, earthKey);

    out->map = QImage(rproj->getW(), rproj->getH(), QImage::Format_RGB32);
    out->margin = margin;
    out->place = QTransform::fromTranslate(-margin.x(), -margin.y());
    out->isOverview = false;
    out->frame = frame;
    out->cartouche = QImage();
    out->cartoucheRect = QRect();
    const bool grib = currentFileType == DATATYPE_GRIB && griddedPlot != nullptr;
    out->plain = QImage();
    drawer->plainOut = &out->plain;
    out->lines = MapLines();
    drawer->linesOut = &out->lines;
    out->labels = MapLabels();
    drawer->labelsOut = &out->labels;
    {
        QPainter pnt (&out->map);
        // the plotter is not set while a file is being loaded: draw only the map
        if (grib) {
            // labels spaced for the view, whatever the margins
            griddedPlot->setLabelViewPixels (vproj->getW() * vproj->getH());
            drawer->draw_GSHHS_and_GriddedData (pnt, true, earthValid, rproj, griddedPlot, false);
            griddedPlot->setLabelViewPixels (0);
        }
        else
            drawer->draw_GSHHS (pnt, true, earthValid, rproj);
    }
    drawer->plainOut = nullptr;
    drawer->linesOut = nullptr;
    drawer->labelsOut = nullptr;
    // The cartouche (date, data, layers) has its own image of the view's
    // size: it stays in its corner while the map image is moved.
    if (grib && drawCartouche && griddedPlot->isReaderOk()) {
        const int visW = vproj->getW(), visH = vproj->getH();
        QImage img (visW, visH, QImage::Format_ARGB32_Premultiplied);
        img.fill (Qt::transparent);
        {
            QPainter pnt (&img);
            drawer->draw_Cartouche_Gridded (pnt, vproj, griddedPlot);
        }
        // only the part drawn is copied to the screen
        int x0 = visW, y0 = visH, x1 = -1, y1 = -1;
        for (int y = 0; y < visH; y++) {
            const QRgb *line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < visW; x++)
                if (qAlpha(line[x])) {
                    x0 = qMin(x0, x); x1 = qMax(x1, x);
                    y0 = qMin(y0, y); y1 = qMax(y1, y);
                }
        }
        if (x1 >= 0) {
            out->cartouche = img;
            out->cartoucheRect = QRect(QPoint(x0, y0), QPoint(x1, y1));
        }
    }
    out->ms = t.nsecsElapsed() / 1e6;
    out->valid = true;
}
static void lowerThreadPriority();
//---------------------------------------------------------
// Draws the overview for oproj into out (render thread, as renderMap).
void Terrain::renderOverview (Projection *oproj, Projection *detail,
                              QTransform place, const QTransform &frame,
                              MapImage *out)
{
    const double k = std::sqrt(std::abs(place.determinant()));
    QElapsedTimer t;
    t.start();
    out->map = QImage(oproj->getW(), oproj->getH(), QImage::Format_RGB32);
    out->map.fill (drawer->seaColor);
    {
        QPainter pnt (&out->map);
        const bool grib = currentFileType == DATATYPE_GRIB && griddedPlot != nullptr;
        drawer->draw_Overview (pnt, oproj, detail, grib ? griddedPlot : nullptr,
                               k > 0 ? 1 / k : 1);
    }
    out->margin = QPoint();
    out->place = place;
    out->isOverview = true;
    out->frame = frame;
    out->cartouche = QImage();
    out->cartoucheRect = QRect();
    out->ms = t.nsecsElapsed() / 1e6;
    out->valid = true;
}
//---------------------------------------------------------
// The overview is drawn again when there is none (changed data, date,
// layers...), when the view is less than half a view from its edge, or
// zoomed in more than 1.5 times since (too blurred).
bool Terrain::overviewDue() const
{
    if (!overview.valid)
        return true;
    if (overview.frame == viewTransform)	// drawn for this view: as good as it gets
        return false;
    const QTransform t = overview.place * overview.frame.inverted() * viewTransform;
    const double k = std::sqrt(std::abs(overview.place.determinant()));
    if (std::sqrt(std::abs(t.determinant())) > 1.5 * k)
        return true;
    const int W = width(), H = height();
    const QRectF need = QRectF(rect()).adjusted(-W/2, -H/2, W/2, H/2);
    return !t.mapRect(QRectF(overview.map.rect())).contains(need);
}
//---------------------------------------------------------
void Terrain::startOverviewRender()
{
    const int W = width(), H = height();
    if (W < 4 || H < 4)
        return;
    Projection *detail = proj->clone();
    Projection *oproj = proj->clone();
    // same size as the view, a third of the scale: 3x3 views around it
    oproj->setScale (proj->getScale() / 3);
    const double k = proj->getScale() / oproj->getScale();
    // around the view's centre (lines are drawn at the pixels' corners:
    // position i of a projection is at i in both images)
    const QTransform place = QTransform::fromTranslate(-(W/2), -(H/2))
                           * QTransform::fromScale(k, k)
                           * QTransform::fromTranslate(W/2, H/2);
    const QTransform frame = viewTransform;
    renderRunning = true;
    lastRenderOverview = true;
    plainShown = false;
    const quint64 gen = ++renderGen;
    renderThread = std::thread([this, oproj, detail, place, frame, gen]() {
        lowerThreadPriority();
        renderOverview (oproj, detail, place, frame, &rendered);
        delete oproj;
        delete detail;
        QMetaObject::invokeMethod (this, [this, gen]() {
            if (gen == renderGen)
                waitForRender();
            startRender();
        }, Qt::QueuedConnection);
    });
}
//---------------------------------------------------------
// The interface thread first: on a slow or busy machine, moves are shown
// at once and the drawing takes what is left. Threads started by this one
// (colour map) inherit it on Linux and Android.
static void lowerThreadPriority()
{
#if defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
    setpriority(PRIO_PROCESS, (id_t) syscall(SYS_gettid), 10);
#elif defined(Q_OS_WIN)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}
//---------------------------------------------------------
// Starts drawing the current view in the background, if it has moved and
// nothing is being drawn. A change that needs drawing in the interface
// thread (mustRedraw) is left to paintEvent.
void Terrain::startRender()
{
    if (renderRunning || renderHold > 0)
        return;
    if (mustRedraw || !shown.valid) {
        if (viewDirty)
            update();
        return;
    }
    // The overview: when the map is left alone, or during a drag that
    // went past the margin and the overview (every other drawing then, the
    // map image first; a slower drag, within the margin, needs none; an
    // image without margin, just after a change, is followed by one with)
    if (overviewDue()) {
        if (isDraggingMapEnCours && viewDirty && !lastRenderOverview && plainShown
                && !shown.margin.isNull()) {
            startOverviewRender();
            return;
        }
        if (!viewDirty && !isDraggingMapEnCours && !timerZoomWheel->isActive()) {
            const qint64 quiet = 500 - sinceContentChange.elapsed();
            if (quiet > 0)
                timerOverview->start(int(quiet));
            else
                startOverviewRender();
            return;
        }
    }
    if (!viewDirty)
        return;
    lastRenderOverview = false;
    const int M = renderMargin();
    const int W = width(), H = height();
    // wider on the side a drag is uncovering
    const QPoint ahead = dragAhead();
    const QPoint margin (M + qMax(ahead.x(), 0), M + qMax(ahead.y(), 0));
    const int extraW = 2*M + qAbs(ahead.x()), extraH = 2*M + qAbs(ahead.y());
    Projection *vproj = proj->clone();
    Projection *rproj = proj->clone();
    rproj->setScreenSize (W + extraW, H + extraH);	// same centre
    // the view's centre where the view goes in the image (whole pixels)
    rproj->translateScreen (ahead.x() / 2, ahead.y() / 2);
    const bool earthValid = isEarthMapValid;
    isEarthMapValid = true;
    viewDirty = false;
    const QTransform frame = viewTransform;
    renderRunning = true;
    const quint64 gen = ++renderGen;
    renderThread = std::thread([this, rproj, vproj, margin, earthValid, frame, gen]() {
        lowerThreadPriority();
        renderMap (rproj, vproj, margin, earthValid, frame, &rendered);
        delete rproj;
        delete vproj;
        // back in the interface thread: show it, draw the next view
        QMetaObject::invokeMethod (this, [this, gen]() {
            if (gen == renderGen)	// not a newer drawing started since
                waitForRender();
            startRender();
        }, Qt::QueuedConnection);
    });
}
//---------------------------------------------------------
// Waits for the background drawing (if any) and shows its image. Called
// before changing what the drawing uses (drawer, plotter, file...).
void Terrain::waitForRender()
{
    if (!renderRunning)
        return;
    renderThread.join();
    renderRunning = false;
    adoptRender();
}
//---------------------------------------------------------
void Terrain::adoptRender()
{
    if (rendered.isOverview) {
        overview = rendered;
        rendered = MapImage();
        nbOverviewDraws ++;
        update();
        return;
    }
    shown = rendered;
    rendered = MapImage();
    plainShown = false;	// judged again with this image
    nbFullDraws ++;
    lastFullDrawMs = shown.ms;
    if (!viewDirty && shown.frame == viewTransform) {
        // up to date: back to the identity, no rounding piling up; the
        // overview stays where it is on the screen
        if (overview.valid)
            overview.frame = (overview.frame.inverted() * viewTransform).inverted();
        viewTransform = QTransform();
        shown.frame = QTransform();
    }
    update();
}
//---------------------------------------------------------
void Terrain::finishRendering()
{
    waitForRender();
    if (viewDirty) {
        startRender();
        waitForRender();
    }
    if (mustRedraw || !shown.valid)
        repaint();
}
//---------------------------------------------------------
void Terrain::holdRendering(bool hold)
{
    if (hold) {
        waitForRender();
        renderHold ++;
    }
    else if (renderHold > 0) {
        renderHold --;
        startRender();
    }
}
//---------------------------------------------------------
bool Terrain::isPreviewing() const
{
    return !lastPaintRendered && shown.valid
            && (viewDirty || renderRunning || !(shown.frame == viewTransform));
}
//---------------------------------------------------------
void Terrain::movePOIs()
{
	QList<POI*> lpois = getListPOIs();
	for (auto lpoi : lpois) {
		lpoi->setProjection(proj);
	}
}
//---------------------------------------------------------
// After a drag or wheel step (proj already moved, viewTransform too)
void Terrain::viewMoved()
{
    viewDirty = true;
    movePOIs();
    update();
    startRender();
}
//---------------------------------------------------------
// End of a drag / of wheel-zooming: keep the view
void Terrain::commitView()
{
    Util::setSetting("projectionCX", proj->getCX(), false);
    Util::setSetting("projectionCY", proj->getCY(), false);
    Util::setSetting("projectionScale",  proj->getScale());
    movePOIs();
    startRender();
}

//---------------------------------------------------------
void Terrain::indicateWaitingMap()
{
    pleaseWait = true;   // Affiche un message d'attente
}

//-------------------------------------------------------
void Terrain::setProjection(Projection *proj)
{ 
    waitForRender();
    timerZoomWheel->stop();
    indicateWaitingMap();
    this->proj = proj;
    proj->setScreenSize( width(), height());
	
    Util::setSetting("projectionCX", proj->getCX(), false);
    Util::setSetting("projectionCY", proj->getCY(), false);
    Util::setSetting("projectionScale",  proj->getScale());	
	
	QList<POI*> lpois = getListPOIs();
	for (auto lpoi : lpois) {
		lpoi->setProjection(proj);
	}
    isEarthMapValid = false;
	mustRedraw = true;
    update();
}

//=========================================================
void Terrain::setDrawRivers(bool b) {
    waitForRender();
    if (drawer->showRivers != b) {
        drawer->showRivers = b;
        Util::setSetting("showRivers", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLonLatGrid(bool b) {
    waitForRender();
    if (drawer->showLonLatGrid != b) {
        drawer->showLonLatGrid = b;
        Util::setSetting("showLonLatGrid", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::slotTemperatureLabels(bool b) {
    waitForRender();
    if (drawer->showTemperatureLabels != b) {
        drawer->showTemperatureLabels = b;
        Util::setSetting("showTemperatureLabels", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawOrthodromie(bool b) {
    if (showOrthodromie != b) {
        showOrthodromie = b;
        Util::setSetting("showOrthodromie", b);
        mustRedraw = false;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawCountriesBorders(bool b) {
    waitForRender();
    if (drawer->showCountriesBorders != b) {
        drawer->showCountriesBorders = b;
        Util::setSetting("showCountriesBorders", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCountriesNames(bool b) {
    waitForRender();
    if (drawer->showCountriesNames != b) {
        drawer->showCountriesNames = b;
        Util::setSetting("showCountriesNames", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCitiesNamesLevel  (int level) {
    waitForRender();
    if (drawer->showCitiesNamesLevel != level) {
        drawer->showCitiesNamesLevel = level;
        Util::setSetting("showCitiesNamesLevel", level);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setWaveArrowsType  (int type) {
    waitForRender();
    if (drawer->showWaveArrowsType != type) {
        drawer->showWaveArrowsType = type;
        Util::setSetting("waveArrowsType", type);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setMapQuality (int q) {
    waitForRender();
    indicateWaitingMap();
    if (quality != q) {
        if (drawer->gshhsReader.get() == nullptr)
            return;
        quality = q;
        pleaseWait = true;
        //update();
        QCursor oldcursor = cursor();
        setCursor(Qt::WaitCursor);
            drawer->gshhsReader.get()->setUserPreferredQuality(q);
            isEarthMapValid = false;
            update();
        setCursor(oldcursor);
        pleaseWait = false;
    }
}
//-------------------------------------------------------
void Terrain::setDuplicateMissingWaveRecords (bool b) {
    waitForRender();
    if (duplicateMissingWaveRecords != b) {
        duplicateMissingWaveRecords = b;
        Util::setSetting("duplicateMissingWaveRecords", b);
	    griddedPlot->duplicateMissingWaveRecords (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDuplicateFirstCumulativeRecord (bool b) {
    waitForRender();
    if (duplicateFirstCumulativeRecord != b) {
        duplicateFirstCumulativeRecord = b;
        Util::setSetting("duplicateFirstCumulativeRecord", b);
	    griddedPlot->duplicateFirstCumulativeRecord (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setInterpolateMissingRecords (bool b) {
    waitForRender();
    if (interpolateMissingRecords != b) {
        interpolateMissingRecords = b;
        Util::setSetting("interpolateMissingRecords", b);
	    griddedPlot->interpolateMissingRecords (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setInterpolateValues (bool b) {
    waitForRender();
    if (interpolateValues != b) {
        interpolateValues = b;
        Util::setSetting("interpolateValues", b);
	    griddedPlot->setInterpolateValues (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setWindArrowsOnGribGrid (bool b) {
    waitForRender();
    if (windArrowsOnGribGrid != b) {
        windArrowsOnGribGrid = b;
        Util::setSetting("windArrowsOnGribGrid", b);
	    griddedPlot->setWindArrowsOnGrid (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setColorMapData (const DataCode &dtc)
{
    waitForRender();
	//DBGQS (DataCodeStr::toString (dtc));
    if (drawer)
    {
		Util::setSetting ("colorMapData", DataCodeStr::serialize(dtc));
        drawer->setColorMapData (dtc);
        if (griddedPlot!=nullptr && griddedPlot->isReaderOk()) {
			griddedPlot->setUseJetStreamColorMap (
						Util::getSetting("useJetStreamColorMap", false).toBool());
			griddedPlot->setUseGustColorAbsolute (
						Util::getSetting("useAbsoluteGustSpeed", false).toBool());
		}
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setCurrentArrowsOnGribGrid (bool b) {
    waitForRender();
    if (currentArrowsOnGribGrid != b) {
        currentArrowsOnGribGrid = b;
        Util::setSetting("currentArrowsOnGribGrid", b);
	    griddedPlot->setCurrentArrowsOnGrid (b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setColorMapSmooth (bool b) {
    waitForRender();
    if (drawer->colorMapSmooth != b) {
        drawer->colorMapSmooth = b;
        Util::setSetting("colorMapSmooth", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawCurrentArrows (bool b) {
    waitForRender();
    if (drawer->showCurrentArrows != b) {
        drawer->showCurrentArrows = b;
        Util::setSetting("showCurrentArrows", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawWindArrows (bool b) {
    waitForRender();
    if (drawer->showWindArrows != b) {
        drawer->showWindArrows = b;
        Util::setSetting("showWindArrows", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setBarbules (bool b) {
    waitForRender();
    if (drawer->showBarbules != b) {
        drawer->showBarbules = b;
        Util::setSetting("showBarbules", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setThinArrows (bool b) {
    waitForRender();
	bool actual = Util::getSetting("thinWindArrows", false).toBool();
    if (actual != b) {
        Util::setSetting("thinWindArrows", b);
		if (griddedPlot) {
			griddedPlot->updateGraphicsParameters ();
		}
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setGribGrid (bool b) {
    waitForRender();
    if (drawer->showGribGrid != b) {
        drawer->showGribGrid = b;
        Util::setSetting("showGribGrid", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setPressureMinMax (bool b) {
    waitForRender();
    if (drawer->showPressureMinMax != b) {
        drawer->showPressureMinMax = b;
        Util::setSetting("showPressureMinMax", b);
        mustRedraw = true;
        update();
    }
}

//-------------------------------------------------------
void Terrain::setDrawIsobars (bool b) {
    waitForRender();
    if (drawer->showIsobars != b) {
        drawer->showIsobars = b;
        Util::setSetting("showIsobars", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsobarsStep (double step)
{
    waitForRender();
    if (drawer->isobarsStep != step) {
        Util::setSetting("isobarsStep", step);
        drawer->isobarsStep = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsobarsLabels (bool b) {
    waitForRender();
    if (drawer->showIsobarsLabels != b) {
        drawer->showIsobarsLabels = b;
        Util::setSetting("showIsobarsLabels", b);
        mustRedraw = true;
        update();
    }
}
//=============================================================
void Terrain::setDrawIsotherms0 (bool b) {
    waitForRender();
    if (drawer->showIsotherms0 != b) {
        drawer->showIsotherms0 = b;
        Util::setSetting("showIsotherms0", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsotherms0Step (double step)
{
    waitForRender();
    if (drawer->isotherms0Step != step) {
        Util::setSetting("isotherms0Step", step);
        drawer->isotherms0Step = step;
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms0Labels (bool b) {
    waitForRender();
    if (drawer->showIsotherms0Labels != b) {
        drawer->showIsotherms0Labels = b;
        Util::setSetting("showIsotherms0Labels", b);
        mustRedraw = true;
        update();
    }
}
//=================================================================
void Terrain::setIsotherms_Altitude (Altitude alt)
{
    waitForRender();
    if (drawer->isothermsAltitude != alt) {
        drawer->isothermsAltitude = alt;
		//DBGQS (AltitudeStr::toString (alt));
        Util::setSetting ("isothermsAltitude", AltitudeStr::serialize(alt));
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms (bool b) {
    waitForRender();
    if (drawer->showIsotherms != b) {
        drawer->showIsotherms = b;
        Util::setSetting("showIsotherms", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setIsotherms_Step (double step)
{
    waitForRender();
    if (drawer->isotherms_Step != step) {
		Util::setSetting("isotherms_Step", step);
		drawer->isotherms_Step = step;
		mustRedraw = true;
		update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawIsotherms_Labels (bool b) {
    waitForRender();
    if (drawer->showIsotherms_Labels != b) {
        drawer->showIsotherms_Labels = b;
        Util::setSetting("showIsotherms_Labels", b);
        mustRedraw = true;
        update();
    }
}
//=================================================================
void Terrain::setLinesThetaE_Altitude (Altitude alt)
{
    waitForRender();
    if (drawer->linesThetaEAltitude != alt) {
        drawer->linesThetaEAltitude = alt;
		DBGQS (AltitudeStr::toString (alt));
        Util::setSetting ("linesThetaEAltitude", AltitudeStr::serialize(alt));
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLinesThetaE (bool b) {
    waitForRender();
    if (drawer->showLinesThetaE != b) {
        drawer->showLinesThetaE = b;
        Util::setSetting("showLinesThetaE", b);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setLinesThetaE_Step (double step) {
    waitForRender();
    if (drawer->linesThetaE_Step != step) {
		Util::setSetting("linesThetaE_Step", step);
		drawer->linesThetaE_Step = step;
		mustRedraw = true;
		update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawLinesThetaE_Labels (bool b) {
    waitForRender();
    if (drawer->showLinesThetaE_Labels != b) {
        drawer->showLinesThetaE_Labels = b;
        Util::setSetting("showLinesThetaE_Labels", b);
        mustRedraw = true;
        update();
    }
}

//=================================================================
bool  Terrain::getSelectedRectangle(double *x0, double *y0, double *x1, double *y1)
{
    if (selX0!=selX1 && selY0!=selY1)
    {   // Si nécessaire, réoriente le rectangle sélectionné
        if (selX0 > selX1) {
            *x0 = selX1;
            *x1 = selX0;
        }
        else {
            *x0 = selX0;
            *x1 = selX1;
        }
        if (selY0 < selY1) {
            *y0 = selY0;
            *y1 = selY1;
        }
        else {
            *y0 = selY1;
            *y1 = selY0;
        }
        return true;
    }
    else {
        return false;
    }
}
//---------------------------------------------------------
bool  Terrain::getSelectedLine(double *x0, double *y0, double *x1, double *y1)
{
    *x0 = selX0;
    *x1 = selX1;
    *y0 = selY0;
    *y1 = selY1;
    return true;
}
//---------------------------------------------------------
bool  Terrain::getGribFileRectangle(double *x0, double *y0, double *x1, double *y1)
{
	if (griddedPlot) {
		if (griddedPlot->isReaderOk()) {
			return griddedPlot->getReader()->getZoneExtension (x0,y0, x1,y1);
		}
	}
    return false;
}

//---------------------------------------------------------
// Grib files or ...
//---------------------------------------------------------
FileDataType Terrain::loadMeteoDataFile (const QString& fileName, bool zoom)
{
    waitForRender();
    indicateWaitingMap();
	currentFileType = DATATYPE_NONE;
	bool ok = false;
	
	taskProgress = new LongTaskProgress (this);
	assert (taskProgress);
	taskProgress->continueDownload = true;
	
    if (griddedPlot != nullptr) {
		delete griddedPlot;
        griddedPlot = nullptr;
	}
	taskProgress->setMessage (LongTaskMessage::LTASK_OPEN_FILE);
	taskProgress->setValue (0);
    //--------------------------------------------------------
    // Ouverture du fichier
    //--------------------------------------------------------
    int nbrecs;
    {
	    ZUFILE *file = zu_open (qPrintable(fileName), "rb", ZU_COMPRESS_AUTO);
        if (file == nullptr) {
        	erreur("Can't open file: %s", qPrintable(fileName));
			taskProgress->setVisible (false);
			delete taskProgress;
            taskProgress = nullptr;
	        return DATATYPE_NONE;
		}
		GribReader r;
	    QObject::connect(taskProgress, &LongTaskProgress::canceled, &r, &LongTaskMessage::cancel);
		nbrecs = r.countGribRecords (file);
		zu_close(file);
	}

    //----------------------------------------------
    GriddedPlotter  *griddedPlot_Temp = nullptr;
	if (nbrecs>0 && !ok && taskProgress->continueDownload) {	// try to load a GRIB file
		//DBGQS("try to load a GRIB file: "+fileName);
		taskProgress->setWindowTitle (tr("Open file")+" GRIB");
		taskProgress->setVisible (true);
		taskProgress->setValue (0);
		griddedPlot_Temp = new GribPlot ();
		assert(griddedPlot_Temp);
		griddedPlot_Temp->loadFile (fileName, taskProgress, nbrecs);    // GRIB file ?
		if (griddedPlot_Temp->isReaderOk()) {
			currentFileType = DATATYPE_GRIB;
			ok = true;
		}
		else {
			delete griddedPlot_Temp;
            griddedPlot_Temp = nullptr;
		}
	}
	taskProgress->setVisible (false);
	
	griddedPlot = griddedPlot_Temp;
	if (ok) {	// initializes data plotter
		switch (currentFileType) {
			case DATATYPE_GRIB :
				griddedPlot_Temp->setInterpolateValues (interpolateValues);
				griddedPlot_Temp->setWindArrowsOnGrid  (windArrowsOnGribGrid);
				griddedPlot_Temp->setCurrentArrowsOnGrid  (currentArrowsOnGribGrid);
				griddedPlot_Temp->interpolateMissingRecords (interpolateMissingRecords);
				griddedPlot_Temp->duplicateFirstCumulativeRecord (duplicateFirstCumulativeRecord);
				griddedPlot_Temp->duplicateMissingWaveRecords (duplicateMissingWaveRecords);
				griddedPlot_Temp->setCurrentDateClosestFromNow ();
				griddedPlot_Temp->setUseJetStreamColorMap (
								Util::getSetting("useJetStreamColorMap", false).toBool());
				griddedPlot_Temp->setUseGustColorAbsolute (
								Util::getSetting("useAbsoluteGustSpeed", false).toBool());

				break;
			default :
				break;
		}
	}
	else {
		//DBG("ERROR: unknown file type");
	}
	
	isSelectionZoneEnCours = false;
	isDraggingMapEnCours = false;
    selX0 = selY0 = 0;
    selX1 = selY1 = 0;
    isEarthMapValid = false;
	mustRedraw = true;
    if (zoom) {
        zoomOnFileZone();    // Zoom sur la zone couverte par le fichier GRIB
    }

    drawer -> initGraphicsParameters(); // reset the map drawer to app settings

    update();

	bool cancelled = ! taskProgress->continueDownload;
	delete taskProgress;
    taskProgress = nullptr;
	
	if (cancelled)
		return DATATYPE_CANCELLED;

    return currentFileType;
}

//---------------------------------------------------------
GriddedPlotter *Terrain::getGriddedPlotter ()
{
    if (currentFileType == DATATYPE_GRIB) {
		return griddedPlot;
    }
    return nullptr;
}

//---------------------------------------------------------
void   Terrain::closeMeteoDataFile()
{
    waitForRender();
    if (griddedPlot != nullptr) {
		delete griddedPlot;
        griddedPlot = nullptr;
	}
	currentFileType = DATATYPE_NONE;
	mustRedraw = true;
    update();
}

//---------------------------------------------------------
void Terrain::zoomOnFileZone ()
{
	double x0,y0, x1,y1;
	bool ok = false;
    if (currentFileType == DATATYPE_GRIB) {
        if (griddedPlot!=nullptr && griddedPlot->isReaderOk()) {
			ok = griddedPlot->getReader()->getZoneExtension(&x0,&y0, &x1,&y1);
		}
    }

	if (ok)	{
		this->zoomOnZone (x0, y0, x1, y1);
	}
}
//---------------------------------------------------------
void  Terrain::setSpecialZone  (double x0, double y0, double x1, double y1)
{
	double tmp;
	if (x0 > y0) {
		tmp=x0; x0=x1; x1=tmp;
	}
	if (y0 > y0) {
		tmp=y0; y0=y1; y1=tmp;
	}
	specialZoneX0 = x0;
	specialZoneY0 = y0;
	specialZoneX1 = x1;
	specialZoneY1 = y1;

    // we need to show the special zone after selecting it
    zoomOnZone(x0, y0, x1, y1);
}

//---------------------------------------------------------
void  Terrain::showSpecialZone (bool b)
{
 	mustShowSpecialZone = b;
}

//---------------------------------------------------------
void Terrain::zoomOnZone (double x0, double y0, double x1, double y1)
{
	DBG("zoom on x0 %f x1 %f\n", x0, x1);
	double mh, mv;
	if (x0 > x1) {
		x0 -= 360.;
		DBG("NEW zoom on x0 %f x1 %f\n", x0, x1);
	}
	mh = fabs(x0-x1)*0.05;
	mv = fabs(y0-y1)*0.05;
	proj->setVisibleArea (x0-mh,y0-mv, x1+mh,y1+mv);
	setProjection (proj);
}

//---------------------------------------------------------
void Terrain::slotMustRedraw()
{
    waitForRender();
    indicateWaitingMap();
    isEarthMapValid = false;
	mustRedraw = true;
    update();
}
//---------------------------------------------------------
void Terrain::setCurrentDate(time_t t)
{
    waitForRender();
    if (griddedPlot->getCurrentDate() != t)
    {
        indicateWaitingMap();
        griddedPlot->setCurrentDate(t);
		mustRedraw = true;
        update();
    }
}


//---------------------------------------------------------
// Events
//---------------------------------------------------------
//---------------------------------------------------------
void Terrain::enterEvent (QEvent * /*e*/) {
//printf("enter\n");
    enterCursor = cursor();
    setCursor(primaryCursor);
}
//---------------------------------------------------------
void Terrain::leaveEvent (QEvent * e) {
//printf("leave\n");
	emit mouseLeave (e);
    setCursor(enterCursor);
}

//---------------------------------------------------------
void  Terrain::keyPressEvent (QKeyEvent *e)
{
//printf("Terrain::keyPressEvent\n");
	keyModifiers = e->modifiers();
    if (keyModifiers == Qt::ControlModifier) {
        setCursor(controlCursor);
    }
    else if (keyModifiers == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    }
    else {
        setCursor(primaryCursor);
    }
}
//---------------------------------------------------------
void  Terrain::keyReleaseEvent (QKeyEvent *e)
{
//printf("keyReleaseEvent\n");
	keyModifiers = e->modifiers();
    if (keyModifiers == Qt::ControlModifier) {
        setCursor(controlCursor);
    }
    else if (keyModifiers == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    }
    else {
        setCursor(primaryCursor);
    }
}
//---------------------------------------------------------
void  Terrain::wheelEvent(QWheelEvent * e)
{
    // 1.24 per notch (120 units), as before for zooming in. Not linear
    // (1 + .002*delta): one event can carry several notches (fast wheel,
    // Android, trackpads), and from -500 on the factor was <= 0, which
    // reset the map to the whole earth.
    double k = std::pow(1.24, e->angleDelta().y() / 120.0);
	
    if (e->angleDelta().y() == 0) {
        e->ignore();
        return;
    }
    // Zoomed at once, around the centre (proj->zoom keeps the centre):
    // the last map image is shown scaled until the new one is drawn.
    const double before = proj->getScale();
    proj->zoom(k);
    const double kk = proj->getScale() / before;	// scale limits
    if (shown.valid && !mustRedraw) {
        const double cx = width()/2, cy = height()/2;	// as map2screen
        viewTransform *= QTransform::fromTranslate(-cx, -cy)
                       * QTransform::fromScale(kk, kk)
                       * QTransform::fromTranslate(cx, cy);
        viewMoved();
        timerZoomWheel->start(300);	// then keep the view
    }
    else {
        setProjection(proj);
    }
}
//---------------------------------------------------------
void Terrain::slotTimerZoomWheel () {
    commitView();
}


//---------------------------------------------------------
void Terrain::mousePressEvent (QMouseEvent * e) {
//printf("press\n");
    if (e->button() == Qt::LeftButton)
    {
        // Début de sélection de zone rectangulaire
		if (e->modifiers() == Qt::ControlModifier) {
		// TODO use  tiles to drag map
            setCursor(controlCursorClick);

            if (isMouseLeftSelect) {
                isDraggingMapEnCours = true;
            } else {
                isSelectionZoneEnCours = true;
            }

        } else if (e->modifiers() == Qt::ShiftModifier) {
            setCursor(shiftCursorClick);

            isSelectionZoneEnCours = true;
        } else {
            setCursor(primaryCursorClick);

            if (isMouseLeftSelect) {
                isSelectionZoneEnCours = true;
            } else {
                isDraggingMapEnCours = true;
            }
		}
        proj->screen2map(e->x(),e->y(), &selX1, &selY1);
        selX0 = selX1;
        selY0 = selY1;
		globalX0 = e->globalX();
		globalY0 = e->globalY();
        lastMouseX = e->x();
        lastMouseY = e->y();
        lastDragMs = dragClock.elapsed();
        dragVX = dragVY = 0;
        update();
    }
}
//---------------------------------------------------------
void Terrain::mouseReleaseEvent (QMouseEvent * e) {
    double x0, y0, x1, y1;
    
    globalX0 = 0;
    globalY0 = 0;

    if (e->modifiers() == Qt::ControlModifier) {
        setCursor(controlCursor);
    } else if (e->modifiers() == Qt::ShiftModifier) {
        setCursor(shiftCursor);
    } else {
        setCursor(primaryCursor);
    }
	
    if (isDraggingMapEnCours)
    {
        isDraggingMapEnCours = false;
        commitView();	// the drawing of the last view goes on
    }
    if (isSelectionZoneEnCours)
    {
        isSelectionZoneEnCours = false;
        proj->screen2map(e->x(),e->y(), &selX1, &selY1);
        if (getSelectedRectangle(&x0,&y0, &x1,&y1))
        {
            emit selectionOK(x0, y0, x1, y1);
            // Zoom sur la sélection si Shift appuyé
            if (e->modifiers() == Qt::ShiftModifier) {
                this->slot_Zoom_Sel();
            }
        }
        else {
            emit mouseClicked(e);
        }
    }
    else {
        emit mouseClicked(e);
    }
}

//---------------------------------------------------------
void Terrain::mouseMoveEvent (QMouseEvent * e) 
{
    if (isDraggingMapEnCours)
    {
		// TODO use  tiles to drag map
		// Keep the map point that was under the cursor under the cursor.
		// Pure translation at constant scale: works for every projection.
		// (Going through setVisibleArea() re-fitted the scale and, for
		// libproj projections, anchored the mean latitude at mid-screen,
		// which is wrong in Mercator and made the map drift north.)
		// Exact pixel shift (setMapPointInScreen searched for the new
		// centre to 1e-4 deg only: 1 px wobbles when zoomed in).
		const int dx = e->x() - lastMouseX, dy = e->y() - lastMouseY;
		proj->translateScreen (dx, dy);
		// drag speed, smoothed over ~50 ms
		const qint64 now = dragClock.elapsed();
		const double dt = qMax<qint64>(now - lastDragMs, 1);
		const double keep = std::exp(-dt / 50.0);
		dragVX = keep * dragVX + (1 - keep) * dx / dt;
		dragVY = keep * dragVY + (1 - keep) * dy / dt;
		lastDragMs = now;
		// The last map image is shown shifted; the current view is drawn
		// in the background meanwhile.
		if (shown.valid && !mustRedraw) {
			if (dx != 0 || dy != 0) {
				viewTransform *= QTransform::fromTranslate(dx, dy);
				viewMoved();
			}
		}
		else {
			setProjection (proj);
		}
    }
    else if (isSelectionZoneEnCours)
    {
		proj->screen2map (e->x(),e->y(), &selX1, &selY1);
		update();	// draw selection rectangle
    }
    
	lastMouseX = e->x();
	lastMouseY = e->y();
	emit mouseMoved(e);
}
//---------------------------------------------------------
void Terrain::setMouseLeftSelect(bool isSelect)
{
    // sets whether the primary (unmodified) left mouse click is select [true] or pan (drag) [false]
    // also sets the appropriate cursors according to the isSelect value
    // sets up shift cursor, so that all cursor setting is in one place

    primaryCursor = (isSelect) ? myCrossCursor : Qt::OpenHandCursor;
    primaryCursorClick = (isSelect) ? myCrossCursor : Qt::ClosedHandCursor;
    controlCursor = (isSelect) ? Qt::OpenHandCursor : myCrossCursor;
    controlCursorClick = (isSelect)? Qt::ClosedHandCursor : myCrossCursor;

    shiftCursor = Qt::UpArrowCursor;
    shiftCursorClick = Qt::UpArrowCursor;

    isMouseLeftSelect = isSelect;
}

//---------------------------------------------------------
void Terrain::resizeEvent (QResizeEvent * /*e*/)
{
	static int cpt = 0;
	cpt ++;
	
    indicateWaitingMap();

	int W = width();
	int H = height();
	double x, y;
	proj->screen2map(0, 0, &x, &y);	// position du coin haut-gauche
    proj->setScreenSize(W, H);
	
    if (cpt > 1) {   // pas de repositionnement lors de l'ouverture (1er resize)
    	proj->setMapPointInScreen(x,y, 0,0); // coin haut-gauche fixe
    }
    isResizing = true;
	
	// Le timer évite les multiples update() pendant les changements de taille
    timerResize->stop();	 // pas d'update() tout de suite
	timerResize->start(100); // update() seulement après une petite inactivité
}
//---------------------------------------------------------
void Terrain::slotTimerResize () {
    if (isResizing) {
		isEarthMapValid = false;
		mustRedraw = true;
        isResizing = false;
        update();
    }
}

//---------------------------------------------------------
// paintEvent
//---------------------------------------------------------
void Terrain::paintEvent(QPaintEvent *)
{
    QPainter pnt (this);
    QColor transp;
    int r = 100;
    lastPaintRendered = false;
    // Changes other than drags and zooms are drawn now, without a margin
    // (as fast as before: date, layers...); while resizing, the last image
    // is shown until the size settles.
    const bool resizingNow = isResizing && firstDrawingIsDone;
    if ((mustRedraw || !shown.valid) && renderHold == 0 && !resizingNow)
    {
		firstDrawingIsDone = true;
        waitForRender();
        QCursor oldcursor = cursor();
        setCursor(Qt::WaitCursor);
        std::unique_ptr<Projection> rproj (proj->clone());
        const bool earthValid = isEarthMapValid;
        isEarthMapValid = true;
        mustRedraw = false;
        viewDirty = false;
        viewTransform = QTransform();
        MapImage img;
        renderMap (rproj.get(), rproj.get(), QPoint(), earthValid, viewTransform, &img);
        shown = img;
        overview = MapImage();	// for other data, date, layers: drawn again
        sinceContentChange.restart();
        nbFullDraws ++;
        lastFullDrawMs = shown.ms;
        lastPaintRendered = true;
        setCursor(oldcursor);
		pleaseWait = false;
        timerMarginRender->start(250);
    }
    // The last image, moved and zoomed to the current view
    if (shown.valid) {
        QTransform t = shown.place * shown.frame.inverted() * viewTransform;
        if (t.type() <= QTransform::TxTranslate)	// exact pixels
            t = QTransform::fromTranslate(qRound(t.dx()), qRound(t.dy()));
        const QRectF covered = t.mapRect(QRectF(shown.map.rect()));
        if (!covered.contains(QRectF(rect()))) {
            pnt.fillRect(rect(), drawer->seaColor);
            QRectF in = covered.intersected(QRectF(rect()));
            if (overview.valid) {
                const QTransform to = overview.place * overview.frame.inverted()
                                    * viewTransform;
                pnt.setTransform(to);
                pnt.setRenderHint(QPainter::SmoothPixmapTransform, true);
                pnt.drawImage(0, 0, overview.map);
                pnt.resetTransform();
                pnt.setRenderHint(QPainter::SmoothPixmapTransform, false);
                nbOverviewPaints ++;
                const QRectF oin = to.mapRect(QRectF(overview.map.rect()))
                                     .intersected(QRectF(rect()));
                if (oin.width() * oin.height() > in.width() * in.height())
                    in = oin;
            }
            // what is left with the plain colour
            const double area = double(width()) * height();
            const double left = area > 0 ? 1.0 - in.width() * in.height() / area : 0;
            if (left > 0.001) {
                plainShown = true;
                nbUncoveredPaints ++;
                uncoveredMax = qMax(uncoveredMax, left);
            }
        }
        pnt.setTransform(t);
        // zoomed: without its lines and labels, which would be scaled too
        const bool scaled = t.type() > QTransform::TxTranslate;
        if (scaled)
            pnt.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (scaled && !shown.plain.isNull()) {
            pnt.drawImage(0, 0, shown.plain);
            pnt.setRenderHint(QPainter::Antialiasing, true);
            shown.lines.draw(pnt, devicePixelRatioF());
            if (drawer->showLonLatGrid) {
                // for the current view, over all of it (a few lines)
                pnt.resetTransform();
                LonLatGrid grid;
                grid.drawLonLatGrid(pnt, proj);
                pnt.setTransform(t);
            }
            shown.labels.draw(pnt, t, rect());
            pnt.setRenderHint(QPainter::Antialiasing, false);
            pnt.setRenderHint(QPainter::Antialiasing, false);
        }
        else
            pnt.drawImage(0, 0, shown.map);
        pnt.resetTransform();
        pnt.setRenderHint(QPainter::SmoothPixmapTransform, false);
        if (!shown.cartouche.isNull())
            pnt.drawImage(shown.cartoucheRect.topLeft(), shown.cartouche, shown.cartoucheRect);
    }
    else {
        pnt.fillRect(rect(), drawer->seaColor);
    }

    if (selX0!=selX1 && selY0!=selY1) {
        // Draw the rectangle of the selected zone
        pnt.setPen(selectColor);
        transp = QColor(r,r,r, 80);
        pnt.setBrush(transp);
        int x0,y0, x1,y1;
        proj->map2screen(selX0, selY0, &x0, &y0);
        proj->map2screen(selX1, selY1, &x1, &y1);
        pnt.drawRect(x0, y0, x1-x0, y1-y0);

        if (showOrthodromie)
        {
            QPen penLine(Qt::white);
            penLine.setWidthF(1.6);
            pnt.setPen(penLine);
            draw_Orthodromie(pnt);
        }
    }
    
    if (mustShowSpecialZone) {
		if (specialZoneX0!=specialZoneX1 && specialZoneY0!=specialZoneY1) {
			pnt.setPen(QColor(Qt::white));
			r = 80;
			transp = QColor(r,r,r, 50);
			pnt.setBrush(transp);
			int x0,y0, x1,y1;
			proj->map2screen(specialZoneX0, specialZoneY0, &x0, &y0);
			proj->map2screen(specialZoneX1, specialZoneY1, &x1, &y1);
			pnt.drawRect(x0, y0, x1-x0, y1-y0);
		}
    }
    
    if (pleaseWait) {
        // Write the message "please wait..." on the map
        QFont fontWait = Font::getFont(FONT_MapWait);
        QFontMetrics fmet(fontWait);
        pnt.setPen(QColor(Qt::white));
        r = 80;
        transp = QColor(r,r,r, 80);
        pnt.setFont(fontWait);
        pnt.setBrush(transp);
        QString txt = tr("  Please wait...  ");
        QRect rect = fmet.boundingRect(txt);

        rect.moveTo(20,20);
        pnt.drawRect(rect);
        pnt.drawText(rect, Qt::AlignHCenter|Qt::AlignVCenter , txt);
    }
}
//------------------------------------------------------------------
time_t Terrain::getCurrentDate()
{
	switch (currentFileType) {
		case DATATYPE_GRIB :
			if (griddedPlot && griddedPlot->isReaderOk() )
				return griddedPlot->getCurrentDate();
			break;
		default :
			return 0;
	}
	return 0;
}
//------------------------------------------------------------------------
QPixmap * Terrain::createPixmap (time_t date, int width, int height)
{
    waitForRender();	// same drawer data, coastlines and plotter
	Projection *scaledproj = proj->clone(); 
	MapDrawer  *scaleddrawer = new MapDrawer (*drawer);
    QPixmap *pixmap = nullptr;
	
	if (scaledproj && scaleddrawer)
	{
		double x0,y0, x1,y1;
		scaledproj->getVisibleArea (&x0,&y0, &x1,&y1);
		scaledproj->setScreenSize  (width, height);
		scaledproj->setVisibleArea (x0,y0, x1,y1);
		switch (currentFileType) {
			case DATATYPE_GRIB :
				if (griddedPlot && griddedPlot->isReaderOk() )
				{
					pixmap = scaleddrawer->createPixmap_GriddedData ( 
										date, 
										false, 
										griddedPlot, 
										scaledproj, 
										getListPOIs() );
				}
				break;
			default :	// draw only map
				pixmap = scaleddrawer->createPixmap_GriddedData ( 
									date, 
									false, 
                                    nullptr,
									scaledproj, 
									getListPOIs() );
		}
	}
	else {
		DBG("Memory problem... ");
	}
	delete scaledproj;
	delete scaleddrawer;
	return pixmap;
}

//---------------------------------------------------------
void Terrain::slot_Zoom_In()
{
    proj->zoom(1.3);
    setProjection(proj);
}
void Terrain::slot_Zoom_Out()
{
    proj->zoom(0.7);
    setProjection(proj);
}
//---------------------------------------------------------
void Terrain::slot_Zoom_Sel()
{
    waitForRender();
    double x0, y0, x1, y1;
    if (getSelectedRectangle(&x0,&y0, &x1,&y1))
    {
        // zoom sur la zone sélectionnée
        proj->setVisibleArea(x0,y0, x1,y1);
        isSelectionZoneEnCours = false;
        selX0 = selY0 = 0;
        selX1 = selY1 = 0;
    }
    else {
        indicateWaitingMap();
        selX0 = selY0 = 0;
        selX1 = selY1 = 0;
        isSelectionZoneEnCours = false;
        isEarthMapValid = false;
		mustRedraw = true;
        zoomOnFileZone();
        update();
    }
	setProjection(proj);
}
//---------------------------------------------------------
void Terrain::slot_Zoom_All()
{
	proj->setVisibleAreaEarth();
    setProjection(proj);
}
//------------------------------------------------
void Terrain::slot_Go_Left()
{
    proj->move( 0.25, 0);
    setProjection(proj);
}
void Terrain::slot_Go_Right()
{
    proj->move(-0.25, 0);
    setProjection(proj);
}
void Terrain::slot_Go_Up()
{
    proj->move(0,  -0.25);
    setProjection(proj);
}
void Terrain::slot_Go_Down()
{
    proj->move(0,  0.25);
    setProjection(proj);
}

//---------------------------------------------------------
void Terrain::setShowPOIs(bool show)
{
	Util::setSetting("showPOIs", show);
	// list of all the POI's
	QList<POI*> lpois = getListPOIs();
	for (auto lpoi : lpois)
	{
		if (show)
			lpoi->setVisible(true);
		else
			lpoi->setVisible(false);
	}
}

//-------------------------------------------------------
void Terrain::setGeopotentialData (const DataCode &dtc)
{
    waitForRender();
//	griddedPlot->getReader()->hasData (dtc);
    if (drawer->getGeopotentialData() != dtc) {
		Util::setSetting ("geopotentialLinesData", DataCodeStr::serialize(dtc));
        drawer->setGeopotentialData (dtc);
        mustRedraw = true;
        update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawGeopotential (bool b)
{
    waitForRender();
    if (drawer->showGeopotential != b) {
		drawer->showGeopotential = b;
		Util::setSetting ("drawGeopotentialLines", b);
		mustRedraw = true;
		update();
    }
}
//-------------------------------------------------------
void Terrain::setDrawGeopotentialLabels (bool b)
{
    waitForRender();
    if (drawer->showGeopotentialLabels != b) {
		drawer->showGeopotentialLabels = b;
		Util::setSetting ("drawGeopotentialLinesLabels", b);
		mustRedraw = true;
		update(); 
    }
}
//-------------------------------------------------------
void Terrain::setGeopotentialStep (int step)
{
    waitForRender();
    if (drawer->geopotentialStep != step)  {
		drawer->geopotentialStep = step;
		Util::setSetting ("drawGeopotentialLinesStep", step);
		mustRedraw = true;
		update();
    }
}
//-------------------------------------------------------
DataCode Terrain::getColorMapData ()
{ 
	DataCode dtc = drawer->getColorMapData();
	if (dtc.dataType == GRB_PRV_WIND_XY2D) {
		if (Util::getSetting("useJetStreamColorMap", false).toBool()) {
			dtc.dataType = GRB_PRV_WIND_JET;
		}
	}
	return dtc; 
}

