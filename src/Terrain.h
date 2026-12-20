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

#ifndef TERRAIN_H
#define TERRAIN_H
#include <memory>
#include <thread>

#include <QWidget>
#include <QToolBar>
#include <QBitmap>
#include <QTimer>
#include <QElapsedTimer>
#include <QImage>
#include <QTransform>
#include "MapLines.h"
#include <QPen>

#include "GshhsReader.h"
#include "GisReader.h"
#include "Projection.h"
#include "POI.h"

#include "MapDrawer.h"
#include "GribPlot.h"
#include "LongTaskProgress.h"


//==============================================================================
class Terrain : public QWidget
{
    Q_OBJECT

public:
    Terrain (QWidget *parent, Projection *proj, std::shared_ptr<GshhsReader> gshhsReader);
    ~Terrain ();

	void    setCurrentDate (time_t t);
	time_t  getCurrentDate ();
    
    MapDrawer   *getDrawer()      {return drawer;}
    Projection  *getProjection()  {return proj;}
    
    FileDataType  loadMeteoDataFile (const QString& fileName, bool zoom);
	FileDataType  getMeteoFileType()  {return currentFileType;}

	void  closeMeteoDataFile();

	//--------------------------------------------------------
	GriddedPlotter  *getGriddedPlotter ();
	// A map image drawn for an earlier view is shown moved/zoomed, a
	// newer one is being drawn
	bool  isPreviewing () const;
	int   fullDrawCount () const { return nbFullDraws; }	// full map redraws so far
	double lastDrawMs () const { return lastFullDrawMs; }	// time of the last one
	// paints that had to fill part of the view with the sea colour (the
	// image did not reach that far yet), and the largest part filled
	int   uncoveredPaintCount () const { return nbUncoveredPaints; }
	double uncoveredMaxFraction () const { return uncoveredMax; }
	void  resetUncovered () { nbUncoveredPaints = 0; uncoveredMax = 0;
	                          nbOverviewPaints = 0; }
	// paints where the overview filled what the map image did not reach
	int   overviewPaintCount () const { return nbOverviewPaints; }
	int   overviewDrawCount () const { return nbOverviewDraws; }
	bool  hasOverview () const { return overview.valid; }
	double overviewDrawMs () const { return overview.ms; }
	bool  overviewUpToDate () const { return overview.valid && !overviewDue(); }
	bool  isFullRedrawDue () const { return false; }	// redraws are not waited for
	// Background map drawing: wait for the one running; wait until the map
	// shown is the one for the current view; none while held (animation
	// frames drawn with the same data and coastlines)
	void  waitForRender ();
	void  finishRendering ();
	void  holdRendering (bool hold);
	int   getMapQuality () const { return quality; }	// user's coastline detail level
	//--------------------------------------------------------
	
    void  indicateWaitingMap();    // Affiche un message d'attente
    
    bool  isSelectingZone()      {return isSelectionZoneEnCours;}
    
    void  getLastMousePosition (int *x, int *y) { *x = lastMouseX;
												  *y = lastMouseY; }

    void  setMouseLeftSelect(bool isSelect);
	
    void  zoomOnZone      (double x0, double y0, double x1, double y1);
    void  setSpecialZone  (double x0, double y0, double x1, double y1);
	void  showSpecialZone (bool b);
    
    
    bool  getSelectedRectangle (double *x0, double *y0, double *x1, double *y1);
    bool  getSelectedLine      (double *x0, double *y0, double *x1, double *y1);
    bool  getGribFileRectangle (double *x0, double *y0, double *x1, double *y1);
    
	QList<POI*> getListPOIs() { return findChildren <POI*>(); }
	
	void     setColorMapData (const DataCode &dtc);
	DataCode getColorMapData ();
					
	QPixmap * createPixmap (time_t date, int width, int height);
    
public slots :
    // Map
    void setProjection (Projection *);
    void setDrawRivers (bool);
    void setDrawLonLatGrid (bool);
    void setDrawCountriesBorders (bool);
    void setDrawOrthodromie (bool);
    void setCountriesNames  (bool);
    void slotTemperatureLabels (bool);
    void setMapQuality (int q);
	
    void slot_Zoom_In  ();
    void slot_Zoom_Out ();
    void slot_Zoom_Sel ();
    void slot_Zoom_All ();
    void slot_Go_Left  ();
    void slot_Go_Right ();
    void slot_Go_Up   ();
    void slot_Go_Down ();
    
    void setShowPOIs (bool);
    void updateGraphicsParameters ();
    
    void setColorMapSmooth 	  (bool);
    void setInterpolateMissingRecords(bool);
    void setDuplicateFirstCumulativeRecord 	  (bool);
    void setDuplicateMissingWaveRecords 	  (bool);
    void setInterpolateValues 	  (bool);
    void setWindArrowsOnGribGrid  (bool);
    void setDrawWindArrows    (bool);
    void setCurrentArrowsOnGribGrid  (bool);
    void setDrawCurrentArrows    (bool);
    void setBarbules          (bool);
    void setThinArrows        (bool);

    void setGribGrid          (bool);
    void setCitiesNamesLevel  (int level);
	void setWaveArrowsType    (int type);
    
    void setDrawIsobars       (bool);
    void setDrawIsobarsLabels (bool);    
    void setIsobarsStep		  (double step);
    void setPressureMinMax    (bool);

	void setGeopotentialData	   (const DataCode &dtc);
    void setDrawGeopotential       (bool);
    void setDrawGeopotentialLabels (bool);    
    void setGeopotentialStep       (int);    
	
    void setDrawIsotherms0       (bool);
    void setDrawIsotherms0Labels (bool);
    void setIsotherms0Step	     (double step);
    
    void setDrawIsotherms       (bool);
    void setDrawIsotherms_Labels (bool);
    void setIsotherms_Step	      (double step);
    void setIsotherms_Altitude   (Altitude alt);
    
    void setDrawLinesThetaE       (bool);
    void setDrawLinesThetaE_Labels (bool);
    void setLinesThetaE_Step	    (double step);
    void setLinesThetaE_Altitude   (Altitude alt);
	
    void slotTimerResize();
    void slotTimerZoomWheel();
    void slotMustRedraw();
    
signals:
    void selectionOK  (double x0, double y0, double x1, double y1);
    void mouseClicked (QMouseEvent * e);
    void mouseMoved   (QMouseEvent * e);
    void mouseLeave   (QEvent * e);


private:
	MapDrawer *drawer;
	FileDataType  currentFileType;

	//-----------------------------------------------
    Projection  *proj;
    GisReader   *gisReader;

    GriddedPlotter  *griddedPlot;
    
    bool        isEarthMapValid;
    bool        mustRedraw;
    bool    	isResizing;
    bool    	firstDrawingIsDone;
	int 		lastMouseX, lastMouseY;
	
	LongTaskProgress *taskProgress;

    QTimer      *timerResize;
    QTimer      *timerZoomWheel;

    // The map is drawn into an image (wider than the widget by a margin on
    // each side), in a background thread while dragging or wheel-zooming.
    // The widget only shows the last finished image, moved/zoomed to the
    // current view: moves stay as fast as the screen, the drawing follows
    // as fast as it can, and the margin fills the edges meanwhile.
    // Other changes (data, date, layers, projection, size) are drawn at
    // once in the interface thread, as before.
    struct MapImage {
        QImage     map;          // margin + view + margin
        QImage     plain;        // the same without lines and labels (zooming)
        MapLines   lines;        // its lines, drawn over plain (zooming)
        MapLabels  labels;       // its city names, drawn over them (zooming)
        QPoint     margin;       // left and top margins (the view's place)
        QTransform place;        // image -> view (as it was at frame)
        bool       isOverview = false;
        QImage     cartouche;    // view size, transparent around the cartouche
        QRect      cartoucheRect;
        QTransform frame;        // viewTransform when drawing started
        double     ms = 0;
        bool       valid = false;
    };
    MapImage    shown;          // in the widget
    // Behind it, where it does not reach: 3x3 views at a third of the
    // resolution, drawn when the map is left alone (sea, land, colour map,
    // coastlines). Fast drags and zooming out show it at the edges
    // instead of a plain colour, until the map image follows.
    MapImage    overview;
    QElapsedTimer sinceContentChange;
    QTimer      *timerOverview;
    bool        lastRenderOverview;
    bool        plainShown;     // a paint showed the plain colour (no image there)
    int         nbOverviewDraws;
    int         nbOverviewPaints;
    bool        overviewDue () const;
    void        startOverviewRender ();
    void        renderOverview (Projection *oproj, Projection *detail,
                                QTransform place, const QTransform &frame,
                                MapImage *out);
    MapImage    rendered;       // being drawn by renderThread
    // Reference frame -> screen; follows the drags and zooms since then.
    // An image drawn at frame F is shown with inverse(F) * viewTransform.
    QTransform  viewTransform;
    bool        viewDirty;      // moved since the last drawing started
    std::thread renderThread;
    bool        renderRunning;
    quint64     renderGen;      // number of the drawing started last
    int         renderHold;
    bool        lastPaintRendered;
    double      earthKey[5];    // view of drawer->imgEarth (render thread)
    QTimer      *timerMarginRender;
    int         renderMargin () const;
    QPoint      dragAhead () const;
    void        renderMap (Projection *rproj, Projection *vproj,
                           QPoint margin, bool earthValid,
                           const QTransform &frame, MapImage *out);
    void        startRender ();
    void        adoptRender ();
    void        viewMoved ();
    void        commitView ();
    void        movePOIs ();
    double      lastFullDrawMs;
    int         nbFullDraws;
    int         nbUncoveredPaints;
    double      uncoveredMax;
    // drag speed (px/ms, smoothed), to draw ahead of the drag
    QElapsedTimer dragClock;
    qint64      lastDragMs;
    double      dragVX, dragVY;
    QCursor		myCrossCursor;
    QCursor     enterCursor;

    QCursor     primaryCursor;
    QCursor     primaryCursorClick;
    QCursor     controlCursor;
    QCursor     controlCursorClick;
    QCursor     shiftCursor;
    QCursor     shiftCursorClick;

	double 		deltaZoomWheel;
        
    void  draw_OrthodromieSegment
            (QPainter &pnt, double x0,double y0, double x1,double y1, int recurs=0);
    
    //-----------------------------------------------
    void  paintEvent(QPaintEvent *e);
    void  resizeEvent (QResizeEvent *e);
    
    void  keyPressEvent (QKeyEvent *e);
    void  keyReleaseEvent (QKeyEvent *e);
    
    void  mousePressEvent (QMouseEvent * e);
    void  mouseReleaseEvent (QMouseEvent * e);
    void  mouseMoveEvent (QMouseEvent * e);
    void  enterEvent (QEvent * e);
    void  leaveEvent (QEvent * e);
    void  wheelEvent(QWheelEvent * e) ;
    void  zoomOnFileZone();


	//-----------------------------------------------
    bool     isMouseLeftSelect; // true -> mouseleft=select, mouseleft+control=pan, false -> mouseleft=pan, mouselef+control=select
    bool     isSelectionZoneEnCours;
    bool     isDraggingMapEnCours;
    double   selX0, selY0, selX1, selY1;   // sélection de zone (repère carte)
    double   globalX0, globalY0;		// global position of the mouse
    double   specialZoneX0, specialZoneY0, specialZoneX1, specialZoneY1;   // special zone
    bool     mustShowSpecialZone;
    
	QColor  selectColor;
	Qt::KeyboardModifiers keyModifiers;

    int     quality;
    
    //-----------------------------------------------
    // Flags indiquant les éléments à dessiner
    //-----------------------------------------------
    bool  showOrthodromie;
    bool  interpolateMissingRecords;
    bool  duplicateFirstCumulativeRecord;
	bool  duplicateMissingWaveRecords;
    bool  interpolateValues;
    bool  windArrowsOnGribGrid;
    bool  currentArrowsOnGribGrid;
	bool  drawCartouche;
    
    //-----------------------------------------------
    void  draw_Orthodromie(QPainter &painter);
	void createCrossCursor ();
    bool pleaseWait;     // long task in progress

};

#endif
