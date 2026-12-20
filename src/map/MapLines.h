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

#ifndef MAPLINES_H
#define MAPLINES_H

#include <vector>

#include <QLineF>
#include <QPaintDevice>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QFont>
#include <QString>
#include <QRect>
#include <QTransform>

//===================================================================
// The lines of a map (coasts, borders, rivers, isolines), kept as segments
// grouped by pen. Drawn over the map image scaled while zooming, with
// pens of a fixed width on the screen: thin and sharp at any zoom, where
// the scaled image's lines would be thick and blurred. A few drawLines()
// calls: fast enough for each frame of a zoom.
//===================================================================
class MapLines
{
    public:
        struct Group {
            QPen pen;
            std::vector<QLineF> lines;
        };
        std::vector<Group> groups;

        bool isEmpty () const { return groups.empty(); }

        // dpr: the screen's device pixels per map pixel (lines as wide as
        // on the map image shown unscaled, where a width of 0 is 1 pixel)
        void draw (QPainter &pnt, double dpr) const {
            for (const Group &g : groups) {
                QPen pen (g.pen);
                pen.setCosmetic(true);	// as wide on the screen whatever the zoom
                pen.setWidthF(qMax(g.pen.widthF(), 1.0) * dpr);
                pnt.setPen(pen);
                pnt.drawLines(g.lines.data(), int(g.lines.size()));
            }
        }
};

//===================================================================
// The city names of a map: drawn over the map image scaled while
// zooming, at their places but with the text unscaled. Names that would
// overlap (zooming out) are left out, the larger cities first as on the
// map.
//===================================================================
class MapLabels
{
    public:
        struct Label {
            QPointF at;     // the city, in the map image
            QRect   rect;   // the name, from the city
            int     font;   // in fonts
            QString text;
        };
        std::vector<Label> labels;	// the larger cities first
        QFont fonts[5];

        bool isEmpty () const { return labels.empty(); }

        // t: map image -> widget; area: the widget's rectangle
        void draw (QPainter &pnt, const QTransform &t, const QRect &area) const {
            if (labels.empty())
                return;
            const QTransform saved = pnt.transform();
            pnt.resetTransform();
            pnt.setPen(QColor(40,40,40));
            pnt.setBrush(QColor(0,0,0));
            std::vector<QRect> taken;
            int fontSet = -1;
            for (const Label &l : labels) {
                const QPoint p = t.map(l.at).toPoint();
                const QRect r = l.rect.translated(p);
                if (!r.intersects(area))
                    continue;
                bool free = true;
                for (const QRect &o : taken)
                    if (r.intersects(o)) {
                        free = false;
                        break;
                    }
                if (!free)
                    continue;
                taken.push_back(r);
                if (fontSet != l.font) {
                    pnt.setFont(fonts[l.font]);
                    fontSet = l.font;
                }
                pnt.drawEllipse(p.x()-2, p.y()-2, 5, 5);
                pnt.drawText(r, Qt::AlignCenter, l.text);
            }
            pnt.setTransform(saved);
        }
};

//===================================================================
// A paint device that keeps the lines drawn into it (MapLines); text,
// images and fills are left out.
//===================================================================
class MapLinesRecorder : public QPaintDevice
{
    public:
        MapLinesRecorder (MapLines *out, int w, int h)
            : engine(out), w(w), h(h) {}
        QPaintEngine *paintEngine () const override {
            return const_cast<Engine*>(&engine);
        }
    protected:
        int metric (PaintDeviceMetric m) const override {
            switch (m) {
                case PdmWidth: return w;
                case PdmHeight: return h;
                case PdmWidthMM: return w * 254 / 960;
                case PdmHeightMM: return h * 254 / 960;
                case PdmNumColors: return 0x7fffffff;
                case PdmDepth: return 32;
                case PdmDpiX: case PdmDpiY:
                case PdmPhysicalDpiX: case PdmPhysicalDpiY: return 96;
                case PdmDevicePixelRatio: return 1;
                case PdmDevicePixelRatioScaled: return int(devicePixelRatioFScale());
                default: return 0;
            }
        }
    private:
        class Engine : public QPaintEngine
        {
            public:
                explicit Engine (MapLines *out)
                    : QPaintEngine(QPaintEngine::AllFeatures), out(out) {}
                bool begin (QPaintDevice *) override { return true; }
                bool end () override { return true; }
                Type type () const override { return QPaintEngine::User; }
                void updateState (const QPaintEngineState &st) override {
                    if (st.state() & QPaintEngine::DirtyPen)
                        pen = st.pen();
                    if (st.state() & QPaintEngine::DirtyTransform)
                        transform = st.transform();
                }
                void drawLines (const QLineF *lines, int n) override {
                    for (int i = 0; i < n; i++)
                        add(lines[i].p1(), lines[i].p2());
                }
                void drawLines (const QLine *lines, int n) override {
                    for (int i = 0; i < n; i++)
                        add(lines[i].p1(), lines[i].p2());
                }
                void drawPolygon (const QPointF *p, int n, PolygonDrawMode mode) override {
                    for (int i = 1; i < n; i++)
                        add(p[i-1], p[i]);
                    if (mode != PolylineMode && n > 2)
                        add(p[n-1], p[0]);
                }
                void drawPolygon (const QPoint *p, int n, PolygonDrawMode mode) override {
                    for (int i = 1; i < n; i++)
                        add(p[i-1], p[i]);
                    if (mode != PolylineMode && n > 2)
                        add(p[n-1], p[0]);
                }
                void drawPath (const QPainterPath &path) override {
                    for (const QPolygonF &poly : path.toSubpathPolygons())
                        drawPolygon(poly.constData(), int(poly.size()), PolylineMode);
                }
                void drawPixmap (const QRectF &, const QPixmap &, const QRectF &) override {}
                void drawImage (const QRectF &, const QImage &, const QRectF &,
                                Qt::ImageConversionFlags) override {}
                void drawTiledPixmap (const QRectF &, const QPixmap &, const QPointF &) override {}
                void drawTextItem (const QPointF &, const QTextItem &) override {}
                void drawRects (const QRectF *, int) override {}
                void drawRects (const QRect *, int) override {}
                void drawEllipse (const QRectF &) override {}
                void drawEllipse (const QRect &) override {}
                void drawPoints (const QPointF *, int) override {}
                void drawPoints (const QPoint *, int) override {}
            private:
                void add (const QPointF &a, const QPointF &b) {
                    if (pen.style() == Qt::NoPen || pen.color().alpha() == 0)
                        return;
                    if (out->groups.empty() || !(out->groups.back().pen == pen))
                        out->groups.push_back(MapLines::Group{pen, {}});
                    out->groups.back().lines.emplace_back(transform.map(a), transform.map(b));
                }
                MapLines *out;
                QPen pen;
                QTransform transform;
        };
        Engine engine;
        int w, h;
};

#endif
