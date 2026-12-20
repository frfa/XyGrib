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

#include <algorithm>

#include "GisReader.h"

GisCity::GisCity (const QString &country, const QString &name, int pop, float lon, float lat)
	: GisPoint(lon, lat)
{
	this->country = country;
	this->name = name;
	this->population = pop;
	if (population >= 1000000) {
		level = 1;
		fontCode = FONT_MapCity_1;
	}
	else if (population >= 100000) {
		level = 2;
		fontCode = FONT_MapCity_2;
	}
	else if (population >= 10000) {
		level = 3;
		fontCode = FONT_MapCity_3;
	}
	else if (population >= 1000) {
		level = 4;
		fontCode = FONT_MapCity_4;
	}
	else {
		//DBGQS(country+" "+name);
		level = 5;
		fontCode = FONT_MapCity_5;
	}
}

//==========================================================
// GisReader
//==========================================================
GisReader::GisReader()
{
    QString lang = Util::getSetting("appLanguage", "none").toString();
    
    QString fname;
    bool ok1, ok2, ok3;
    char *buf;
    GisCountry *country;
    GisCity    *city;
    long szmax = 32000000;
    buf = new char[szmax];
    assert(buf);
    ZUFILE *f;
    
    //------------------------------------
    // Read countries file
    //------------------------------------
    fname = (lang == "fr") ?
             Util::pathGis()+"countries_fr.txt.gz" : Util::pathGis()+"countries_en.txt.gz";
			
    f = zu_open (qPrintable(fname), "rb");
    if (f != nullptr) {
        long sz = zu_read(f, buf, szmax);
        QByteArray barr(buf, sz);
        QList<QByteArray> blist = barr.split('\n');
        for (const auto & bline : blist)
        {
            QList<QByteArray> bwords = bline.split(';');
            if (bwords.size() == 4) {
                country = new GisCountry(
                            bwords.at(0).trimmed(),
                            bwords.at(1).trimmed(),
                            bwords.at(3).toFloat(&ok1),
                            bwords.at(2).toFloat(&ok2)
                        );
                if (ok1 && ok2) {
                    assert(country);
                    lsCountries.push_back(country);
                }
                else
                	delete country;
            }
        }
        zu_close(f);
    }
    //------------------------------------
    // Read cities files
    //------------------------------------
    QDir dir (Util::pathGis());
	dir.setFilter(QDir::Files | QDir::Hidden | QDir::NoSymLinks);
	QFileInfoList list = dir.entryInfoList();
    for (const auto & fileInfo : list) {
        fname = fileInfo.fileName();
		if (fname.indexOf ("cities",0,Qt::CaseInsensitive) == 0) {
			// DBGQS(fname);
			f = zu_open( qPrintable(Util::pathGis()+fname), "rb");
            if (f != nullptr) {
				long sz = zu_read(f, buf, szmax);
				QByteArray barr(buf, sz);
				// barr.replace("\n","\r\n");
				QList<QByteArray> blist = barr.split('\n');
				//DBG("%d", blist.size());
				for (const auto & bline : blist)
				{
						QList<QByteArray> bwords = bline.split(';');
					if (bwords.size() >= 5) {
						city = new GisCity(
									bwords.at(0).trimmed(),
									bwords.at(1).trimmed(),
									bwords.at(2).trimmed().toInt(&ok3),
									bwords.at(4).trimmed().toFloat(&ok1),
									bwords.at(3).trimmed().toFloat(&ok2)
								);
						if (ok1 && ok2 && ok3) {
							assert(city);
							lsCities.push_back(city);
						}
						else
							delete city;
					}
				}
				zu_close(f);
				//DBG("%d", lsCities.size());
			}
		}
	}
	
    delete [] buf;
}

//-----------------------------------------------------------------------
// Destructeur
GisReader::~GisReader() {
    clearLists();
}

//------------------------------------------------------
void GisReader::clearLists() {
    for (auto & lsCountrie : lsCountries) {
        delete lsCountrie;
    }
    lsCountries.clear();
    
    for (auto & lsCitie : lsCities) {
        delete lsCitie;
    }
    lsCities.clear();
}


//-----------------------------------------------------------------------
void GisPoint::draw(QPainter */*img*/, Projection */*proj*/)
{
}
//-----------------------------------------------------------------------
void GisCountry::draw(QPainter *pnt, Projection *proj)
{
    int x0, y0;
    if (proj->isPointVisible(x,y)) {
        proj->map2screen(x, y, &x0, &y0);
        pnt->drawText(QRect(x0,y0,1,1), Qt::AlignCenter|Qt::TextDontClip, name);
    }
}

//-----------------------------------------------------------------------
void GisReader::drawCountriesNames(QPainter &pnt, Projection *proj)
{
    pnt.setPen(QColor(120,100,60));
    pnt.setFont(Font::getFont(FONT_MapCountry));
    for (auto & lsCountrie : lsCountries) {
        lsCountrie->draw(&pnt, proj);
    }
}

//-----------------------------------------------------------------------
void GisCity::draw(QPainter *pnt, Projection *proj, int popmin)
{
    if (population < popmin)
        return;
    int x0, y0;
	if (proj->isPointVisible(x,y)) {
        proj->map2screen(x, y, &x0, &y0);
        pnt->drawEllipse(x0-2,y0-2, 5,5);
        pnt->drawText(QRect(x0,y0-7,1,1), Qt::AlignCenter|Qt::TextDontClip, name);
    }
}
//-----------------------------------------------------------------------
void GisCity::drawCityName (QPainter *pnt, QRect *rectName)
{
	// Warning: getRectName must be called first !!!
	pnt->drawEllipse(x0-2,y0-2, 5,5);
	pnt->drawText(*rectName, Qt::AlignCenter, name);
}
//-----------------------------------------------------------------------
void GisCity::getRectName (QPainter *pnt, Projection *proj, QRect *rectName)
{
	proj->map2screen(x, y, &x0, &y0);
	QFont font = Font::getFont(fontCode);
	pnt->setFont(font);
	QRect prect = QFontMetrics(font).boundingRect(name);
	int x1 = x0-prect.width()/2;
	int y1 = y0-prect.height();
	rectName->setX (x1);
	rectName->setY (y1);
	rectName->setWidth  (prect.width());
	rectName->setHeight (prect.height());
}
//-----------------------------------------------------------------------
bool compareCities_sup(GisCity *a, GisCity *b)
{
	return a->population > b->population;
}
//-----------------------------------------------------------------------
void GisReader::drawCitiesNames (QPainter &pnt, Projection *proj, int level,
                                 MapLabels *out)
{
    pnt.setPen(QColor(40,40,40));
    pnt.setBrush(QColor(0,0,0));

	// The names' sizes are measured once (measuring the text took most of
	// the map's drawing time with many cities), again when a font changes
	QFont fonts[5];
	bool fontsChanged = cityFontsGen == 0;
	for (int i = 0; i < 5; i++) {
		fonts[i] = Font::getFont(FontCode(FONT_MapCity_1 + i));
		if (!(fonts[i] == cityFonts[i])) {
			cityFonts[i] = fonts[i];
			fontsChanged = true;
		}
	}
	if (fontsChanged)
		cityFontsGen ++;
	if (out != nullptr)
		for (int i = 0; i < 5; i++)
			out->fonts[i] = fonts[i];

    std::vector <GisCity*> lsVisibleCities;

	// The cities around the visible area, half a screen width and height
	// on each side, take part too (their names are clipped): which names are
	// drawn must not depend on where the screen's edges are, otherwise a
	// city coming in at an edge while the map is dragged can, from name to
	// name, change the names in the middle of the screen.
	const double dx = (proj->getXmax() - proj->getXmin()) / 2;
	const double dy = (proj->getYmax() - proj->getYmin()) / 2;
	const double x0 = proj->getXmin() - dx, x1 = proj->getXmax() + dx;
	const double y0 = proj->getYmin() - dy, y1 = proj->getYmax() + dy;
	const QRect screen(0, 0, proj->getW(), proj->getH());
	for (auto p : lsCities) {
        if (  (p->level <= level)
			&&  p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 )
		{
			lsVisibleCities.push_back(p);
		}
    }

	// sort by population
	// stable: cities of the same population (London and City of London in
	// the data) keep the file's order. std::sort ordered them according to
	// the other cities in the list, so the name drawn changed while dragging.
	std::stable_sort (lsVisibleCities.begin(), lsVisibleCities.end(), compareCities_sup);

	// The places taken, by cells of a grid over the screen and around it
	// (a name is compared with the names in its cells only, not all)
	const int cell = 64;
	const int gx0 = -screen.width(), gy0 = -screen.height();
	const int gw = 3 * screen.width() / cell + 2, gh = 3 * screen.height() / cell + 2;
	std::vector <std::vector<int>> grid (size_t(gw) * gh);
	std::vector <QRect> taken;
	auto cellX = [&](int x) { return qBound(0, (x - gx0) / cell, gw - 1); };
	auto cellY = [&](int y) { return qBound(0, (y - gy0) / cell, gh - 1); };

	// draw if place is free
	const QFont *fontSet = nullptr;
    for (auto city : lsVisibleCities) {
		const int f = qBound(0, city->level - 1, 4);
		proj->map2screen(city->x, city->y, &city->x0, &city->y0);
		// the name is above the point, centred: when the point just above
		// is taken, so is the name's place (no need to measure it)
		const QPoint above (city->x0, city->y0 - 1);
		bool aboveTaken = false;
		if (!city->name.isEmpty())
		for (int k : grid[size_t(cellY(above.y())) * gw + cellX(above.x())])
			if (taken[k].contains(above)) {
				aboveTaken = true;
				break;
			}
		if (aboveTaken)
			continue;
		if (city->nameGen != cityFontsGen) {
			const QRect prect = QFontMetrics(fonts[f]).boundingRect(city->name);
			city->nameW = prect.width();
			city->nameH = prect.height();
			city->nameGen = cityFontsGen;
		}
		QRect rect;
		rect.setX (city->x0 - city->nameW/2);
		rect.setY (city->y0 - city->nameH);
		rect.setWidth  (city->nameW);
		rect.setHeight (city->nameH);
		const int cx0 = cellX(rect.left()), cx1 = cellX(rect.right());
		const int cy0 = cellY(rect.top()), cy1 = cellY(rect.bottom());
		bool freePlace = true;
		for (int cy = cy0; freePlace && cy <= cy1; cy++)
			for (int cx = cx0; freePlace && cx <= cx1; cx++)
				for (int k : grid[size_t(cy) * gw + cx])
					if (rect.intersects(taken[k])) {
						freePlace = false;
						break;
					}
		if (freePlace) {
			if (rect.intersects(screen)) {	// others only take the place
				if (fontSet != &fonts[f]) {
					pnt.setFont(fonts[f]);
					fontSet = &fonts[f];
				}
				city->drawCityName (&pnt, &rect);
				if (out != nullptr)
					out->labels.push_back(MapLabels::Label{QPointF(city->x0, city->y0),
						rect.translated(-city->x0, -city->y0), f, city->name});
			}
			const int k = int(taken.size());
			taken.push_back(rect);
			for (int cy = cy0; cy <= cy1; cy++)
				for (int cx = cx0; cx <= cx1; cx++)
					grid[size_t(cy) * gw + cx].push_back(k);
		}
    }
}

