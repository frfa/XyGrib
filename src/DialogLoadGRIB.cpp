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

#include <QListView>
#include <QStandardItemModel>
#include <cmath>
#include <cassert>

#include <QMessageBox>
#include <QTabWidget>

#include "DialogLoadGRIB.h"
#include "DialogServerStatus.h"
#include "DialogProxy.h"
#include "Util.h"
#include "DwdWaveProvider.h"
#include "DwdIconProvider.h"
#include "DwdComboProvider.h"
#include "MfwamComboProvider.h"
#include "EcmwfProvider.h"
#include "MfwamProvider.h"

DialogLoadGRIB *globalDial;

//-------------------------------------------------------------------------------
// Last saved download and the area it was requested for
static QString lastFile;
static double  lastX0, lastY0, lastX1, lastY1;

bool DialogLoadGRIB::getDownloadedArea (const QString& fileName,
                        double *x0, double *y0, double *x1, double *y1)
{
    if (lastFile.isEmpty() || fileName != lastFile)
        return false;
    *x0 = lastX0;   *y0 = lastY0;
    *x1 = lastX1;   *y1 = lastY1;
    return true;
}
//-------------------------------------------------------------------------------
QString DialogLoadGRIB::getFile (QNetworkAccessManager *netManager, QWidget *parent,
						double x0, double y0, double x1, double y1)
{
	if (!globalDial)
    {
        qDebug() << "creating first globalDial";
		globalDial = new DialogLoadGRIB(netManager,parent);
        globalDial->slotAtmModelSettings();
        globalDial->slotWaveModelSettings();
    }
	globalDial->setZone (x0, y0, x1, y1);
	globalDial->exec ();
	globalDial->saveParametersSettings ();
	return globalDial->savedFileName;
}

//-------------------------------------------------------------------------------
void DialogLoadGRIB::closeEvent (QCloseEvent *)
{
    if (loadgrib) {
        loadgrib->deleteLater ();
        loadgrib = nullptr;
	}
}
void DialogLoadGRIB::slotFinished (int)
{
    if (loadgrib) {
        loadgrib->deleteLater ();
        loadgrib = nullptr;
	}
}

//-------------------------------------------------------------------------------
DialogLoadGRIB::DialogLoadGRIB (QNetworkAccessManager *netManager, QWidget *parent)
	: DialogBoxBase (parent)
{
    oldcursor = cursor();
    loadgrib = nullptr;
	networkManager = netManager;
	savedFileName = "";
    setWindowTitle(tr("Download - GRIB"));
    loadInProgress = false;
    QFrame * frameButtonsZone = createFrameButtonsZone(this);

    rain  = true;
    cloud = true;
    pressure = true;
    wind  = true;
    temp  = true;
    humid = true;
    isotherm0 = true;
//    tempMin = true;
//    tempMax = true;
    snowDepth = true;
    snowCateg = true;
    CAPEsfc = true;
    CINsfc = true;
    reflectivity = true;
    GUSTsfc = true;
//    SUNSDsfc = false;

    QGridLayout  *lay = new QGridLayout(this);
    assert(lay);
    lay->addWidget( frameButtonsZone,1,0, Qt::AlignLeft);
    connect(this, SIGNAL(finished(int)), this, SLOT(slotFinished(int)));

    connect(btCancel, SIGNAL(clicked()), this, SLOT(slotBtCancel()));
    connect(btOK, SIGNAL(clicked()), this, SLOT(slotBtOK()));
    connect(btServerStatus, SIGNAL(clicked()), this, SLOT(slotBtServerStatus()));
    connect(btProxy, SIGNAL(clicked()), this, SLOT(slotBtProxy()));

    //------------------------------------------------------
    connect(sbNorth, SIGNAL(valueChanged(double)), this,  SLOT(slotParameterUpdated()));
    connect(sbSouth, SIGNAL(valueChanged(double)), this,  SLOT(slotParameterUpdated()));
    connect(sbWest, SIGNAL(valueChanged(double)), this,  SLOT(slotParameterUpdated()));
    connect(sbEast, SIGNAL(valueChanged(double)), this,  SLOT(slotParameterUpdated()));

    connect(cbModel, SIGNAL(activated(int)), this,  SLOT(slotAtmModelSettings()));
    connect(cbWvModel, SIGNAL(activated(int)), this,  SLOT(slotWaveModelSettings()));

    connect(cbResolution, SIGNAL(activated(int)), this,  SLOT(slotParameterUpdated()));
    connect(cbInterval, SIGNAL(activated(int)), this,  SLOT(slotParameterUpdated()));
    connect(cbDays, SIGNAL(activated(int)), this,  SLOT(slotParameterUpdated()));
    connect(cbRunCycle, SIGNAL(activated(int)), this,  SLOT(slotParameterUpdated()));
    
    connect(chkWind, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
    connect(chkPressure, SIGNAL(stateChanged(int)), this,  SLOT(slotParameterUpdated()));
    connect(chkRain, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
    connect(chkCloud, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
	// connect(chkCloudLayers, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
    connect(chkTemp, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
    connect(chkHumid, SIGNAL(stateChanged(int)), 	this,  SLOT(slotParameterUpdated()));
    connect(chkIsotherm0, SIGNAL(stateChanged(int)), this,  SLOT(slotParameterUpdated()));
                
//    connect(chkTempMin, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
//    connect(chkTempMax, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkSnowCateg, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkFrzRainCateg, SIGNAL(stateChanged(int)), this, SLOT(slotParameterUpdated()));
    connect(chkSnowDepth, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkCAPEsfc, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkCINsfc, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkReflectivity, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
    connect(chkGUSTsfc, SIGNAL(stateChanged(int)), 	this, SLOT(slotParameterUpdated()));
	
    connect(chkAltitude_All, SIGNAL(stateChanged(int)), this, SLOT(slotAltitude_All()));
    connect(chkAltitude200, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude300, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude400, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude500, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude600, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude700, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude850, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude925, SIGNAL(stateChanged(int)), this, SLOT(slotAltSelections()));
    connect(chkAltitude_SkewT, SIGNAL(stateChanged(int)), this, SLOT(slotAltSkew()));
	
    connect(chkWaveSig, SIGNAL(stateChanged(int)),this, SLOT(slotParameterUpdated()));
    connect(chkWaveSwell, SIGNAL(stateChanged(int)),this, SLOT(slotParameterUpdated()));
    connect(chkWaveWind, SIGNAL(stateChanged(int)),this, SLOT(slotParameterUpdated()));
    connect(chkWaveTotal, SIGNAL(stateChanged(int)),this, SLOT(slotParameterUpdated()));
    connect(chkWaveModelWind, SIGNAL(stateChanged(int)),this, SLOT(slotParameterUpdated()));
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotAltitude_All ()
{
	bool check = chkAltitude_All->isChecked ();
	chkAltitude200->setChecked (check);
	chkAltitude300->setChecked (check);
	chkAltitude400->setChecked (check);
	chkAltitude500->setChecked (check);
	chkAltitude600->setChecked (check);
	chkAltitude700->setChecked (check);
	chkAltitude850->setChecked (check);
	chkAltitude925->setChecked (check);
}
//-------------------------------------------------------------------------------
// Direct DWD ICON / ICON-EU download (DwdIconProvider): the Skew-T data and
// the altitude levels are sets of fields that can be combined; with the
// legacy proxy server they exclude each other.
static bool skewTCombinable(const QString &model)
{
    return (model == "ICON" || model == "ICON-EU")
           && !Util::getSetting("useLegacyProxyServer", false).toBool();
}

void DialogLoadGRIB::slotAltSelections()
// individual altitude selection boxes need to be mutually exclusive
// with skewt selection box (except for direct DWD ICON downloads)
{
     if (!skewTCombinable(cbModel->currentText()) && ( chkAltitude200->isChecked()
          || chkAltitude300->isChecked()
          || chkAltitude400->isChecked()
          || chkAltitude500->isChecked()
          || chkAltitude600->isChecked()
          || chkAltitude700->isChecked()
          || chkAltitude850->isChecked()
          || chkAltitude925->isChecked()
             ))
    {
        chkAltitude_SkewT->setChecked(false);
    }
     slotParameterUpdated();

}
void DialogLoadGRIB::slotAltSkew()
// individual altitude selection boxes need to be mutually exclusive
// with skewt selection box (except for direct DWD ICON downloads)
{
    if (chkAltitude_SkewT->isChecked() && !skewTCombinable(cbModel->currentText()))
    {
        chkAltitude200->setChecked(false);
        chkAltitude300->setChecked(false);
        chkAltitude400->setChecked(false);
        chkAltitude500->setChecked(false);
        chkAltitude600->setChecked(false);
        chkAltitude700->setChecked(false);
        chkAltitude850->setChecked(false);
        chkAltitude925->setChecked(false);
        chkAltitude_All->setChecked(false);
    }
    slotParameterUpdated();

}

//-------------------------------------------------------------------------------
DialogLoadGRIB::~DialogLoadGRIB() = default;

//----------------------------------------------------
void DialogLoadGRIB::slotGribMessage(const QString& msg)
{
    labelMsg->setText(msg);
}

//----------------------------------------------------
void DialogLoadGRIB::slotGribDataReceived (QByteArray *content, QString fileName)
{
	setCursor(oldcursor);
	QString path = Util::getSetting("gribFilePath", "").toString();
	if (path == "")
		path = "./";
	else
		path += "/";
	savedFileName = "";
//    QFileInfo fi (fileName + ".bz2");
    QFileInfo fi (fileName);
    fileName = Util::getSaveFileName (nullptr,
                 tr("Save GRIB file"), path+fi.fileName());
	if (fileName != "")
    {
        QFile saveFile (fileName);
        bool ok;
        qint64 nb = 0;
        ok = saveFile.open(QIODevice::WriteOnly);
        if (ok) {
            nb = saveFile.write(*content);
            if (nb > 0) {
            	QFileInfo info(saveFile);
				Util::setSetting("gribFilePath", info.absolutePath() );
                saveFile.close();
            }
        }
        if (ok && nb>0) {
            loadInProgress = false;
            btCancel->setText(tr("Cancel"));
            btOK->setEnabled(true);
			savedFileName = fileName;
			lastFile = fileName;
			lastX0 = xmin;   lastY0 = ymin;
			lastX1 = xmax;   lastY1 = ymax;
            accept();
        }
        else {
            QMessageBox::critical (this,
                    tr("Error"),
                    tr("Can't write file."));
        }
    }
    else {
        loadInProgress = false;
        btCancel->setText(tr("Cancel"));
        btOK->setEnabled(true);
        slotGribReadProgress(1,0,100);
    }
}

//----------------------------------------------------
void DialogLoadGRIB::slotGribLoadError (const QString& error)
{
	setCursor(oldcursor);
    if (! loadInProgress)
        return;
    QString s;
    QMessageBox::critical (this,
                    tr("Error"),
                    tr("Error: ") + error );
    
    loadInProgress = false;
    btCancel->setText(tr("Cancel"));
    btOK->setEnabled(true);
    labelMsg->setText("");
}

//----------------------------------------------------
void DialogLoadGRIB::slotGribStartLoadData()
{
    timeLoad.start();
}

//----------------------------------------------------
void DialogLoadGRIB::slotGribReadProgress(int step, int done, int total)
{
    if (step == 1 && total > 0) {
        // Progress as done / total: a percentage (NoaaGfsProvider, DWD waves:
        // total 100) or files / steps done (DWD ICON, ECMWF, Meteo-France)
        progressBar->setRange(0,total);
        progressBar->setValue(done);
    }
    else if (step < 2) {
        progressBar->setRange(0,1000);
        progressBar->setValue(step);
    }
    else {
        progressBar->setRange(0,total);
        progressBar->setValue(done);

        QString speedunit = tr("kb/s");
		double speed = done/1024/(timeLoad.elapsed()/1000.0);
		if (speed > 1024) {
			speed = speed/1024;
            speedunit = tr("Mb/s");
		}

        slotGribMessage(tr("Size: %1 kb      Done: %2 ko at %3 %4")
                .arg( total/1024, 5)
                .arg( done/1024, 5)
				.arg(speed,0,'f',1)
				.arg(speedunit)
			);
    }
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::saveParametersSettings ()
{
    QHash <QString, QVariant> h;

	h.insert("downloadIndModel", cbModel->currentIndex());
    h.insert("downloadIndWaveModel", cbWvModel->currentIndex());

    h.insert("downloadIndResolution", cbResolution->currentIndex());
    h.insert("downloadIndInterval",  cbInterval->currentIndex());
	h.insert("downloadIndNbDays",  cbDays->currentIndex());
    h.insert("downloadRunCycle",  cbRunCycle->itemData(cbRunCycle->currentIndex()));
	
	h.insert("downloadWind",  wind);
	h.insert("downloadPressure", pressure);
	h.insert("downloadRain",  rain);
	h.insert("downloadCloud", cloud);
	h.insert("downloadCloudLayers", cloudLayers);
	h.insert("downloadTemp",  temp);
	h.insert("downloadHumid", humid);
	h.insert("downloadIsotherm0", isotherm0);
	
//	Util::setSetting("downloadTempMin",  tempMin);
//	Util::setSetting("downloadTempMax",  tempMax);
	h.insert("downloadSnowDepth", snowDepth);
	h.insert("downloadSnowCateg", snowCateg);
	h.insert("downloadFrzRainCateg", frzRainCateg);
	h.insert("downloadCAPEsfc", CAPEsfc);
    h.insert("downloadCINsfc", CINsfc);
    h.insert("downloadReflectivity", reflectivity);
    h.insert("downloadGUSTsfc", GUSTsfc);
//	Util::setSetting("downloadSUNSDsfc", SUNSDsfc);
	
	h.insert("downloadAltitudeData200",  chkAltitude200->isChecked());
	h.insert("downloadAltitudeData300",  chkAltitude300->isChecked());
	h.insert("downloadAltitudeData400",  chkAltitude400->isChecked());
	h.insert("downloadAltitudeData500",  chkAltitude500->isChecked());
	h.insert("downloadAltitudeData600",  chkAltitude600->isChecked());
	h.insert("downloadAltitudeData700",  chkAltitude700->isChecked());
	h.insert("downloadAltitudeData850",  chkAltitude850->isChecked());
	h.insert("downloadAltitudeData925",  chkAltitude925->isChecked());
	h.insert("downloadSkewtData",  chkAltitude_SkewT->isChecked());
	
    h.insert("downoadWaveSig",  chkWaveSig->isChecked());
    h.insert("downloadWaveSwell",  chkWaveSwell->isChecked());
    h.insert("downloadWaveWind",  chkWaveWind->isChecked());
    h.insert("downloadWaveTotal",  chkWaveTotal->isChecked());
    h.insert("downloadWaveModelWind",  chkWaveModelWind->isChecked());
    Util::setSettings(h);
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::updateParameters ()
{
    double tmp, xm, ym;

    // use locale to extract values - helps deal with comma as decimal symbol
    QLocale l =  QLocale();
    ymax = l.toDouble(sbNorth->cleanText());
    ymin = l.toDouble(sbSouth->cleanText());
    xmin = l.toDouble(sbWest->cleanText());
    xmax = l.toDouble(sbEast->cleanText());

//    DBG("Language is: %d", l.language());
//    DBG("Dialog ymax etc are set to: %f,%f   %f,%f", xmin, ymin, xmax, ymax);

    if (cbModel->currentIndex() == 0)
        atmosphericModel = "None";
    else
        atmosphericModel = cbModel->currentText();

    if (cbWvModel->currentIndex() == 0)
        waveModel = "None";
    else
        waveModel = cbWvModel->currentText();

    resolution = cbResolution->currentText().toDouble();
//    DBG("Resolution is: %d", resolution);
    interval   = cbInterval->currentText().toInt();
    days       = cbDays->currentText().toInt();
    cycle      = cbRunCycle->currentData().toString();

    if (xmax < xmin)    // the area crosses 180 degrees
        xmax += 360;
    if (ymin > ymax) {    // inverted Y scale (90 = north) ???
        tmp = ymin;   ymin = ymax;   ymax = tmp;
    }
    // too big ?
    if (fabs(xmax-xmin) >=360)
        xmax = xmin+359.9;
    if (fabs(ymin-ymax) >=180)
        ymin = ymax+179.9;
    
    // too small ?
    if (fabs(xmax-xmin) < 2*resolution) {
        xm = (xmin+xmax)/2;
        xmin = xm - 2*resolution;
        xmax = xm + 2*resolution;
    }
    if (fabs(ymin-ymax) < 2*resolution) {
        ym = (ymin+ymax)/2;
        ymin = ym - 2*resolution;
        ymax = ym + 2*resolution;
    }
//    DBG("Dialog ymax etc after manipulations: %f,%f   %f,%f", xmin, ymin, xmax, ymax);

    wind     = chkWind->isChecked();
    pressure = chkPressure->isChecked();
    rain     = chkRain->isChecked();
    cloud    = chkCloud->isChecked();
    cloudLayers    = false;
//     cloudLayers    = chkCloudLayers->isChecked();
    temp     = chkTemp->isChecked();
    humid    = chkHumid->isChecked();
    isotherm0    = chkIsotherm0->isChecked();
	
//    tempMin     = chkTempMin->isChecked();
//    tempMax     = chkTempMax->isChecked();
    snowDepth   = chkSnowDepth->isChecked();
    snowCateg   = chkSnowCateg->isChecked();
    frzRainCateg = chkFrzRainCateg->isChecked();
    CAPEsfc      = chkCAPEsfc->isChecked();
    CINsfc      = chkCINsfc->isChecked();
    reflectivity      = chkReflectivity->isChecked();
    GUSTsfc      = chkGUSTsfc->isChecked();
//    SUNSDsfc     = chkSUNSDsfc->isChecked();
	
	
}

//-------------------------------------------------------------------------------
// sets allowed meta data values in dialog and activates relevent parameter choices
void DialogLoadGRIB::slotAtmModelSettings()
{
    QString amod = cbModel->currentText();
    int ind = 0;

    cbInterval->setEnabled(true);
    cbResolution->setEnabled(true);
    if (amod == "GFS")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.25"<< "0.5" << "1.0");
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8"<<"9"<<"10");
        ind = Util::getSetting("downloadIndNbDays", 9).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<< "3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24 || ind == 1) ind = 3;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkIsotherm0->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCINsfc->setEnabled(true);
        chkReflectivity->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);
        chkSnowCateg->setEnabled(true);
        chkSnowDepth->setEnabled(true);
        chkFrzRainCateg->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
    }
    else if (amod == "ICON")
    {
        cbResolution->clear();
        cbResolution->addItem("0.25");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8");
        ind = Util::getSetting("downloadIndNbDays", 7).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<< "3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24 || ind == 1) ind = 3;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");

        // activate what might have been off
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkIsotherm0->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);
        chkSnowDepth->setEnabled(true);

        chkAltitude300->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);


        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        // Straight from DWD (DwdIconProvider): native grid interpolated onto
        // 0.125 deg, hourly up to +78 h then 3-hourly up to +180 h, runs
        // every 6 hours, all pressure levels, CIN.
        if (!Util::getSetting("useLegacyProxyServer", false).toBool())
        {
            cbResolution->clear();
            cbResolution->addItem("0.125");
            cbDays->clear();
            cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7");
            ind = Util::getSetting("downloadIndNbDays", 6).toInt();
            ind = Util::inRange(ind, 0, cbDays->count()-1);
            cbDays->setCurrentIndex(ind);
            cbInterval->clear();
            cbInterval->addItems(QStringList()<<"1"<<"3"<<"6"<<"12");
            ind = Util::getSetting("downloadIndInterval", 0).toInt();
            if (ind == 24) ind = 1;
            ind = Util::inRange(ind, 0, cbInterval->count()-1);
            cbInterval->setCurrentIndex(ind);
            ind = 0;
            cbRunCycle->clear();
            cbRunCycle->insertItem (ind++, tr("Last"), "last");
            cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
            cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
            cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
            cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

            chkCINsfc->setEnabled(true);
            chkAltitude200->setEnabled(true);
            chkAltitude400->setEnabled(true);
            chkAltitude600->setEnabled(true);
            chkAltitude925->setEnabled(true);
        }
    }
    else if (amod == "Arpege")
    {
        cbResolution->clear();
        cbResolution->addItem("0.5");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3");
        ind = Util::getSetting("downloadIndNbDays", 3).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<< "3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24 || ind == 1) ind = 3;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");

        // reactivate what might have been off
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);

        // Direct Météo-France SP1 downloads (MeteoFranceProvider): ARPEGE
        // global is 0.25 deg and SP1 carries surface fields only (no CAPE,
        // no pressure levels).
        if (!Util::getSetting("useLegacyProxyServer", false).toBool())
        {
            cbResolution->clear();
            cbResolution->addItem("0.25");
            cbResolution->setEnabled(false);

            chkCAPEsfc->setEnabled(false); chkCAPEsfc->setChecked(false);

            chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
            chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
            chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
            chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
            chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
            chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
            chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
            chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

            chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
            chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);
        }

    }

    else if (amod == "ECMWF")
    {
        cbResolution->clear();
        cbResolution->addItem("0.5");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<<"1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8"<<"9"<<"10");
        ind = Util::getSetting("downloadIndNbDays", 9).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;

        cbInterval->clear();
        cbInterval->addItems(QStringList()<< "24");
//        cbInterval->setMinimumWidth (sizemin);
//        ind = Util::getSetting("downloadIndInterval", 0).toInt();
//        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(0);

//        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");

        // reactivate what might have been off
        chkPressure->setEnabled(true);

        chkAltitude200->setEnabled(false);
        chkAltitude300->setEnabled(false);
        chkAltitude400->setEnabled(false);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(false);
        chkAltitude700->setEnabled(false);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(false);

        chkAltitude_All->setEnabled(false);
        chkAltitude_SkewT->setEnabled(false);

        // deactivate unvalid parameters
        chkWind->setEnabled(false); chkWind->setChecked(false);
        chkGUSTsfc->setEnabled(false); chkGUSTsfc->setChecked(false);
        chkTemp->setEnabled(false); chkTemp->setChecked(false);
        chkCAPEsfc->setEnabled(false); chkCAPEsfc->setChecked(false);
        chkCloud->setEnabled(false); chkCloud->setChecked(false);
        chkHumid->setEnabled(false); chkHumid->setChecked(false);
        chkRain->setEnabled(false); chkRain->setChecked(false);
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);

        // Straight from ECMWF open data (EcmwfProvider): IFS at 0.25 or
        // 0.1 deg, every 3 h to +144 h then every 6 h to +360 h, runs every
        // 6 hours (06 and 18 UTC to +144 h), all pressure levels
        if (!Util::getSetting("useLegacyProxyServer", false).toBool())
        {
            cbResolution->clear();
            cbResolution->addItems(QStringList()<< "0.25" << "0.1");
            cbResolution->setEnabled(true);
            ind = Util::getSetting("downloadIndResolution", 0).toInt();
            cbResolution->setCurrentIndex(Util::inRange(ind, 0, cbResolution->count()-1));
            cbDays->clear();
            cbDays->addItems(QStringList()<<"1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8"
                                          <<"9"<<"10"<<"11"<<"12"<<"13"<<"14"<<"15");
            ind = Util::getSetting("downloadIndNbDays", 9).toInt();
            cbDays->setCurrentIndex(Util::inRange(ind, 0, cbDays->count()-1));
            cbInterval->clear();
            cbInterval->addItems(QStringList()<<"3"<<"6"<<"12"<<"24");
            cbInterval->setMinimumWidth (0);
            ind = Util::getSetting("downloadIndInterval", 1).toInt();
            cbInterval->setCurrentIndex(Util::inRange(ind, 0, cbInterval->count()-1));
            ind = 0;
            cbRunCycle->clear();
            cbRunCycle->insertItem (ind++, tr("Last"), "last");
            cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
            cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
            cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
            cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

            for (QCheckBox *c : { chkWind, chkGUSTsfc, chkPressure, chkTemp, chkCAPEsfc,
                                  chkCloud, chkHumid, chkRain,
                                  chkAltitude200, chkAltitude300, chkAltitude400, chkAltitude500,
                                  chkAltitude600, chkAltitude700, chkAltitude850, chkAltitude925,
                                  chkAltitude_All, chkAltitude_SkewT })
                c->setEnabled(true);

            // The legacy ECMWF branch above unchecked these boxes; give
            // back the saved state, or it is lost every time the dialog
            // is created.
            chkWind->setChecked    (Util::getSetting("downloadWind", true).toBool());
            chkGUSTsfc->setChecked (Util::getSetting("downloadGUSTsfc", true).toBool());
            chkTemp->setChecked    (Util::getSetting("downloadTemp", true).toBool());
            chkCAPEsfc->setChecked (Util::getSetting("downloadCAPEsfc", true).toBool());
            chkCloud->setChecked   (Util::getSetting("downloadCloud", true).toBool());
            chkHumid->setChecked   (Util::getSetting("downloadHumid", true).toBool());
            chkRain->setChecked    (Util::getSetting("downloadRain", true).toBool());
        }
    }
    else if (amod == "NAM CONUS")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.11");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2");
        ind = Util::getSetting("downloadIndNbDays", 1).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<<"1"<<"3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24) ind = 1;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCINsfc->setEnabled(true);
        chkReflectivity->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);
        chkSnowDepth->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);

        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
        chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
        chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);

    }
    else if (amod == "NAM CACBN" || amod == "NAM PACIFIC")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.11");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4");
        ind = Util::getSetting("downloadIndNbDays", 3).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<<"3");
        cbInterval->setEnabled(false);
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24) ind = 1;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCINsfc->setEnabled(true);
        chkReflectivity->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkGUSTsfc->setEnabled(false); chkGUSTsfc->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);

        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
        chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
        chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);

    }
    else if (amod == "ICON-EU")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.06");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5");
        ind = Util::getSetting("downloadIndNbDays", 4).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<<"1"<<"3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24) ind = 1;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCAPEsfc->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);
        chkSnowDepth->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);
        chkCINsfc->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);

        // Pressure levels, Skew-T, CIN and the 0 deg C isotherm come from
        // DWD's open data (DwdIconProvider), not from the legacy proxy server
        if (Util::getSetting("useLegacyProxyServer", false).toBool())
        {
            chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
            chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
            for (QCheckBox *c : { chkAltitude200, chkAltitude300, chkAltitude400, chkAltitude500,
                                  chkAltitude600, chkAltitude700, chkAltitude850, chkAltitude925,
                                  chkAltitude_All, chkAltitude_SkewT }) {
                c->setEnabled(false);
                c->setChecked(false);
            }
        }
        else
        {
            chkIsotherm0->setEnabled(true);
        }
    }
    else if (amod == "Arpege-EU")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.1");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3");
        ind = Util::getSetting("downloadIndNbDays", 2).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<<"1"<<"3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24) ind = 1;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);
        chkCAPEsfc->setEnabled(false); chkCAPEsfc->setChecked(false);

        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
        chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
        chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);


    }
    else if (amod == "Arome 0.025°")
    {
        // set res, days, cyc options

        cbResolution->clear();
        cbResolution->addItems(QStringList()<< "0.025");
        cbResolution->setEnabled(false);
        cbDays->clear();
        cbDays->addItems(QStringList()<< "1"<<"2");
        ind = Util::getSetting("downloadIndNbDays", 2).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbInterval->clear();
        cbInterval->addItems(QStringList()<<"1"<<"3"<<"6"<<"12");
        cbInterval->setMinimumWidth (0);
        ind = Util::getSetting("downloadIndInterval", 0).toInt();
        if (ind == 24) ind = 1;
        ind = Util::inRange(ind, 0, cbInterval->count()-1);
        cbInterval->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->clear();
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");

        // reactivate parameters that may have been disabled
        chkWind->setEnabled(true);
        chkGUSTsfc->setEnabled(true);
        chkPressure->setEnabled(true);
        chkTemp->setEnabled(true);
        chkCloud->setEnabled(true);
        chkHumid->setEnabled(true);
        chkRain->setEnabled(true);

        chkAltitude200->setEnabled(true);
        chkAltitude300->setEnabled(true);
        chkAltitude400->setEnabled(true);
        chkAltitude500->setEnabled(true);
        chkAltitude600->setEnabled(true);
        chkAltitude700->setEnabled(true);
        chkAltitude850->setEnabled(true);
        chkAltitude925->setEnabled(true);

        chkAltitude_All->setEnabled(true);
        chkAltitude_SkewT->setEnabled(true);

        // deactivate unvalid parameters
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);
        chkCAPEsfc->setEnabled(false); chkCAPEsfc->setChecked(false);

        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
        chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
        chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);


    }

    // check also for "None" by index (translatable text)
    else if (cbModel->currentIndex() == 0)
    {
        //set all atmos chkboxes off
        chkWind->setEnabled(false); chkWind->setChecked(false);
        chkGUSTsfc->setEnabled(false); chkGUSTsfc->setChecked(false);
        chkPressure->setEnabled(false); chkPressure->setChecked(false);
        chkTemp->setEnabled(false); chkTemp->setChecked(false);
        chkIsotherm0->setEnabled(false); chkIsotherm0->setChecked(false);
        chkCAPEsfc->setEnabled(false); chkCAPEsfc->setChecked(false);
        chkCINsfc->setEnabled(false); chkCINsfc->setChecked(false);
        chkReflectivity->setEnabled(false); chkReflectivity->setChecked(false);
        chkCloud->setEnabled(false); chkCloud->setChecked(false);
        chkHumid->setEnabled(false); chkHumid->setChecked(false);
        chkRain->setEnabled(false); chkRain->setChecked(false);
        chkSnowCateg->setEnabled(false); chkSnowCateg->setChecked(false);
        chkSnowDepth->setEnabled(false); chkSnowDepth->setChecked(false);
        chkFrzRainCateg->setEnabled(false); chkFrzRainCateg->setChecked(false);

        chkAltitude200->setEnabled(false); chkAltitude200->setChecked(false);
        chkAltitude300->setEnabled(false); chkAltitude300->setChecked(false);
        chkAltitude400->setEnabled(false); chkAltitude400->setChecked(false);
        chkAltitude500->setEnabled(false); chkAltitude500->setChecked(false);
        chkAltitude600->setEnabled(false); chkAltitude600->setChecked(false);
        chkAltitude700->setEnabled(false); chkAltitude700->setChecked(false);
        chkAltitude850->setEnabled(false); chkAltitude850->setChecked(false);
        chkAltitude925->setEnabled(false); chkAltitude925->setChecked(false);

        chkAltitude_All->setEnabled(false); chkAltitude_All->setChecked(false);
        chkAltitude_SkewT->setEnabled(false); chkAltitude_SkewT->setChecked(false);

        // set appropriate settings for wave mode if selected
        setWaveSelectors();
    }

    // propagate the change
    slotParameterUpdated ();

}

//-------------------------------------------------------------------------------
// activates or deactivates wave parameter options
void DialogLoadGRIB::slotWaveModelSettings()
{

    if (cbWvModel->currentIndex() == 0) // none
    {
        // deactivate the parameter check boxes
        chkWaveSig->setEnabled(false); chkWaveSig->setChecked(false);
        chkWaveSwell->setEnabled(false); chkWaveSwell->setChecked(false);
        chkWaveWind->setEnabled(false); chkWaveWind->setChecked(false);
        chkWaveTotal->setEnabled(false); chkWaveTotal->setChecked(false);
        chkWaveModelWind->setEnabled(false); chkWaveModelWind->setChecked(false);
    }
    else
    {
        // activate all of them
        chkWaveSig->setEnabled(true);
        chkWaveSwell->setEnabled(true);
        chkWaveWind->setEnabled(true);

	    // if we are wave only then set selectors according to wave models
	    if (cbModel->currentIndex() == 0) // none for atm model
	    {
	        // set appropriate settings for wave mode if selected
	        setWaveSelectors();
	    }
    }
    // propagate the change
    slotParameterUpdated ();
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::setWaveSelectors ()
{
    if (cbWvModel->currentIndex() == 0
            || cbWvModel->currentText() == "ECMWF") // none
    	return;

    int ind = 0;

    cbResolution->setEnabled(false);
    cbResolution->clear();
    cbDays->clear();
    cbRunCycle->clear();
    if (cbWvModel->currentText() == "GWAM" )
    {
        cbResolution->addItem("0.25");
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8");
        ind = Util::getSetting("downloadIndNbDays", 7).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
    }
    else if (cbWvModel->currentText() == "EWAM")
    {
        cbResolution->addItem("0.05");
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4");
        ind = Util::getSetting("downloadIndNbDays", 3).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
    }
    else if (cbWvModel->currentText() == "MFWAM")
    {
        // One 0.1 deg item, shown but not editable: the grid (0.025 or 0.1
        // deg) follows the area, see slotParameterUpdated()
        cbResolution->addItem("0.1");
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4");
        ind = Util::getSetting("downloadIndNbDays", 1).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        cbRunCycle->addItem(tr("Last"), "last");
    }
    else if (cbWvModel->currentText() == "WW3")
    {
        cbResolution->addItem("0.25");  // NOAA GFS-Wave global 0.25 deg
        cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8");
        ind = Util::getSetting("downloadIndNbDays", 7).toInt();
        ind = Util::inRange(ind, 0, cbDays->count()-1);
        cbDays->setCurrentIndex(ind);
        ind = 0;
        cbRunCycle->insertItem (ind++, tr("Last"), "last");
        cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
        cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
        cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
        cbRunCycle->insertItem (ind++, tr("18 hr"), "18");
    }
    cbInterval->clear();
    cbInterval->addItems(QStringList()<<"3"<<"6"<<"12");
    cbInterval->setMinimumWidth (0);
}
//-------------------------------------------------------------------------------
//-------------------------------------------------------------------------------
// ICON-EU together with GWAM or EWAM is downloaded by DwdComboProvider: both
// models only share the 00 and 12 UTC cycles, GWAM is 3-hourly and EWAM ends
// at +78 h. With ICON-EU alone, the usual ICON-EU choices are restored.
// The lists are rebuilt only when they change, keeping the current choice.
void DialogLoadGRIB::setComboSelectors ()
{
    if (cbModel->currentText() != "ICON-EU")
        return;
    QString wv = cbWvModel->currentText();
    bool combo = !Util::getSetting("useLegacyProxyServer", false).toBool()
                 && DwdComboProvider::handles("ICON-EU", wv);

    QStringList cycles = combo ? QStringList{"last", "00", "12"}
                               : QStringList{"last", "00", "06", "12", "18"};
    QStringList current;
    for (int i = 0; i < cbRunCycle->count(); i++)
        current << cbRunCycle->itemData(i).toString();
    if (current != cycles) {
        QString sel = cbRunCycle->currentData().toString();
        cbRunCycle->clear();
        for (const QString &c : cycles) {
            QString label = tr("Last");
            if (c == "00") label = tr("0 hr");
            if (c == "06") label = tr("6 hr");
            if (c == "12") label = tr("12 hr");
            if (c == "18") label = tr("18 hr");
            cbRunCycle->addItem(label, c);
        }
        int i = cbRunCycle->findData(sel);
        cbRunCycle->setCurrentIndex(i >= 0 ? i : 0);
    }

    auto setItems = [](QComboBox *cb, const QStringList &items, bool fallbackLast) {
        QStringList cur;
        for (int i = 0; i < cb->count(); i++)
            cur << cb->itemText(i);
        if (cur == items)
            return;
        QString sel = cb->currentText();
        cb->clear();
        cb->addItems(items);
        int i = cb->findText(sel);
        cb->setCurrentIndex(i >= 0 ? i : (fallbackLast ? cb->count() - 1 : 0));
    };
    setItems(cbInterval, (combo && wv == "GWAM") ? QStringList{"3", "6", "12"}
                                                 : QStringList{"1", "3", "6", "12"}, false);
    setItems(cbDays, (combo && wv == "EWAM") ? QStringList{"1", "2", "3", "4"}
                                             : QStringList{"1", "2", "3", "4", "5"}, true);
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotParameterUpdated ()
{
    // adapt the selectors to ICON-EU + GWAM/EWAM if needed
    setComboSelectors();
    // Each wave model is offered only where it can be downloaded: ECMWF waves
    // come with the direct ECMWF atmosphere and are its only wave model;
    // Arpege direct downloads carry no wave data; AROME pairs with MFWAM only
    const bool direct = !Util::getSetting("useLegacyProxyServer", false).toBool();
    const QString atm = cbModel->currentText();
    const bool ecmwfAtm = direct && atm == "ECMWF";
    const bool noWaves = direct && atm.startsWith("Arpege");
    const bool aromeAtm = direct && atm.startsWith("Arome");
    // Also hidden, since the theme does not grey out disabled entries
    auto *items = qobject_cast<QStandardItemModel *>(cbWvModel->model());
    auto *view = qobject_cast<QListView *>(cbWvModel->view());
    for (int i = 1; i < cbWvModel->count(); i++) {
        // MFWAM (Meteo-France): offered alone or together with AROME
        const QString wvName = cbWvModel->itemText(i);
        const bool offered = (wvName == "MFWAM")
                ? (direct && (cbModel->currentIndex() == 0 || aromeAtm))
                : (!aromeAtm && (wvName == "ECMWF") == ecmwfAtm);
        if (items) items->item(i)->setEnabled(offered);
        if (view) view->setRowHidden(i, !offered);
    }
    if (cbWvModel->currentIndex() != 0
            && (noWaves || (cbWvModel->currentText() == "ECMWF") != ecmwfAtm
                || (cbWvModel->currentText() == "MFWAM"
                    && !(direct && (cbModel->currentIndex() == 0 || aromeAtm)))
                || (aromeAtm && cbWvModel->currentText() != "MFWAM"))) {
        cbWvModel->setCurrentIndex(0);
        for (auto *chk : {chkWaveSig, chkWaveSwell, chkWaveWind,
                          chkWaveTotal, chkWaveModelWind}) {
            chk->setChecked(false);
            chk->setEnabled(false);
        }
    }
    // ECMWF open data has no swell or wind wave partitions
    if (cbWvModel->currentText() == "ECMWF") {
        for (auto *chk : {chkWaveSwell, chkWaveWind, chkWaveModelWind}) {
            chk->setChecked(false);
            chk->setEnabled(false);
        }
    }
    cbWvModel->setEnabled(!noWaves);
    // propage the change
    updateParameters();

    // then start to calculate the size of the request

    // number of points according to atmospheric resolution
	int npts = (int) (  ceil(fabs(xmax-xmin)/resolution)
                       * ceil(fabs(ymax-ymin)/resolution) );


    // Number of GribRecords
    int nbrec = (int) days*24/interval +1;
	
    int nbPress = pressure ?  nbrec   : 0;
    int nbWind  = wind     ?  2*nbrec : 0;
    int nbRain  = rain     ?  nbrec-1 : 0;
    int nbCloud = cloud    ?  nbrec-1 : 0;
    int nbCloudLayers = cloudLayers  ?  nbrec-1 : 0;
    int nbTemp  = temp     ?  nbrec   : 0;
    int nbHumid = humid    ?  nbrec   : 0;
    int nbIsotherm0 = isotherm0    ?  nbrec   : 0;
    
//    int nbTempMin  = tempMin ?  nbrec-1  : 0;
//    int nbTempMax  = tempMax ?  nbrec-1  : 0;
    int nbSnowDepth  = snowDepth ?  nbrec  : 0;
    int nbSnowCateg  = snowCateg ?  nbrec-1  : 0;
    int nbFrzRainCateg = frzRainCateg ?  nbrec-1  : 0;
    int nbCAPEsfc  = CAPEsfc ?  nbrec : 0;
    int nbCINsfc  = CINsfc ?  nbrec : 0;
    int nbReflectivity  = reflectivity ?  nbrec : 0;
    int nbGUSTsfc  = GUSTsfc ?  nbrec : 0;
//    int nbSUNSDsfc  = SUNSDsfc ?  nbrec : 0;
    
    int head = 179;
    int estimate = 0;
    int nbits;  // this can vary when c3 packing is used. Average numbers are used here
    
    nbits = 12;
    estimate += nbWind*(head+(nbits*npts)/8+2 );

    nbits = 9;
    estimate += nbTemp*(head+(nbits*npts)/8+2 );

//    estime += nbTempMin*(head+(nbits*npts)/8+2 );
//    estime += nbTempMax*(head+(nbits*npts)/8+2 );

    nbits = 9;
    estimate += nbRain*(head+24+(nbits*npts)/8+2 );

    nbits = 14;
    estimate += nbPress*(head+(nbits*npts)/8+2 );

    nbits = 7;
    estimate += nbCloud*(head+24+(nbits*npts)/8+2 );
    estimate += 9*nbCloudLayers*(head+(nbits*npts)/8+2 );

    nbits = 8;
    estimate += nbSnowDepth*(head+(nbits*npts)/8+2 );
    estimate += nbSnowCateg*(head+24+(nbits*npts)/8+2 );
    estimate += nbFrzRainCateg*(head+24+(nbits*npts)/8+2 );

    nbits = 10;
    estimate += nbHumid*(head+(nbits*npts)/8+2 );

    nbits = 14;
    estimate += nbIsotherm0*(head+(nbits*npts)/8+2 );

    nbits = 12;
    estimate += nbCAPEsfc*(head+(nbits*npts)/8+2 );

    nbits = 11;
    estimate += nbCINsfc*(head+(nbits*npts)/8+2 );
    estimate += nbReflectivity*(head+(nbits*npts)/8+2 );

    nbits = 9;
    estimate += nbGUSTsfc*(head+(nbits*npts)/8+2 );
//    estime += nbSUNSDsfc*(head+(nbits*npts)/8+2 );

	int nbalt = 0;
	if (chkAltitude200->isChecked()) nbalt++;
	if (chkAltitude300->isChecked()) nbalt++;
	if (chkAltitude400->isChecked()) nbalt++;
	if (chkAltitude500->isChecked()) nbalt++;
	if (chkAltitude600->isChecked()) nbalt++;
	if (chkAltitude700->isChecked()) nbalt++;
	if (chkAltitude850->isChecked()) nbalt++;
	if (chkAltitude925->isChecked()) nbalt++;

    nbits = 12;
    if (atmosphericModel == "ECMWF")
        estimate += nbrec*nbalt*2*(head+(nbits*npts)/8+2 );
    else
        estimate += nbrec*nbalt*5*(head+(nbits*npts)/8+2 );

    int nbskewt = 0;
    if (chkAltitude_SkewT->isChecked())
    {
        if (atmosphericModel == "GFS") nbskewt = 70;
        if (atmosphericModel == "ICON") nbskewt = 26;
        // straight from DWD: T, RH, U, V per level + 5 surface fields
        if (atmosphericModel == "ICON-EU" || (atmosphericModel == "ICON"
                && !Util::getSetting("useLegacyProxyServer", false).toBool()))
            nbskewt = DwdIconProvider::skewTLevels(atmosphericModel == "ICON").size() * 4 + 5;
        if (atmosphericModel == "Arpege") nbskewt = 66;
        estimate += nbrec*nbskewt*(head+(nbits*npts)/8+2 );
    }
    // keep a record of the atmosphere estimate. if 0 nothing was selected
    int atmEstimate = estimate;

    // and now the wave estimate
    // recalculate number of points based on which model is used
    if (waveModel == "WW3") // 0.25 deg (NOAA GFS-Wave)
    {
        npts = (int) (  ceil(fabs(xmax-xmin)/0.25)
                               * ceil(fabs(ymax-ymin)/0.25) );
        nbrec = (int) fmin(8,days)*24/interval +1;
    }
    if (waveModel == "GWAM") // 0.25 deg
    {
        npts = (int) (  ceil(fabs(xmax-xmin)/0.25)
                               * ceil(fabs(ymax-ymin)/0.25) );
        nbrec = (int) fmin(8,days)*24/interval +1;
    }
    if (waveModel == "EWAM") // 0.1 x 0.05 deg
    {
        npts = (int) (  ceil(fabs(xmax-xmin)/0.05)
                               * ceil(fabs(ymax-ymin)/0.1) );
        nbrec = (int) fmin(3,days)*24/interval +1;
    }


    if (chkWaveSig->isChecked())
    {
        nbits = 9;
        estimate += nbrec*(head+(nbits*npts)/8+2);
    }


    if (chkWaveSwell->isChecked())
    {
        nbits = 15;
        estimate += nbrec*(head+(nbits*npts)/8+2);
        nbits = 9;
        estimate += nbrec*(head+(nbits*npts)/8+2);
        nbits = 10;
        estimate += nbrec*(head+(nbits*npts)/8+2);

    }
    if (chkWaveWind->isChecked())
    {
        nbits = 15;
        estimate += nbrec*(head+(nbits*npts)/8+2);
        nbits = 8;
        estimate += nbrec*(head+(nbits*npts)/8+2);
        nbits = 10;
        estimate += nbrec*(head+(nbits*npts)/8+2);

    }

    // DWD wave-only requests are downloaded as whole files, so the size comes
    // from measured file sizes and the land/packing reductions do not apply.
    bool noProxy = !Util::getSetting("useLegacyProxyServer", false).toBool();
    bool dwdDirect = noProxy && DwdWaveProvider::handles(atmosphericModel, waveModel);
    // ICON-EU + GWAM/EWAM in a single file (DwdComboProvider), used when at
    // least one wave parameter is selected.
    bool comboModels = noProxy && DwdComboProvider::handles(atmosphericModel, waveModel);
    // Total waves (mwd + tm10): DWD Open Data, ECMWF and Meteo-France MFWAM.
    chkWaveTotal->setEnabled(dwdDirect || comboModels || waveModel == "ECMWF"
                             || waveModel == "MFWAM");
    // Wind from the wave model (dd_10m + sp_10m): wave-only DWD and MFWAM downloads.
    chkWaveModelWind->setEnabled(dwdDirect || (waveModel == "MFWAM"
            && !MfwamComboProvider::handles(atmosphericModel, waveModel)));
    bool dwdCombo = comboModels
                    && (chkWaveSig->isChecked() || chkWaveSwell->isChecked()
                        || chkWaveWind->isChecked() || chkWaveTotal->isChecked());
    // ICON-EU alone or ICON, straight from DWD (DwdIconProvider)
    bool iconGlobal = atmosphericModel == "ICON";
    bool iconDirect = noProxy && (atmosphericModel == "ICON-EU" || iconGlobal) && !dwdCombo;
    // ECMWF IFS open data, straight from ECMWF (EcmwfProvider)
    bool ecmwfDirect = noProxy && atmosphericModel == "ECMWF";
    // Météo-France open data SP1 packages (MeteoFranceProvider)
    bool mfDirect = noProxy && (atmosphericModel.startsWith("Arpege") || atmosphericModel.startsWith("Arome"));
    // Meteo-France MFWAM waves (MfwamProvider): wave-only, straight from Meteo-France
    bool mfwamDirect = noProxy && MfwamProvider::handles(atmosphericModel, waveModel);
    // AROME + MFWAM in a single file (MfwamComboProvider)
    bool aromeCombo = noProxy && MfwamComboProvider::handles(atmosphericModel, waveModel)
                      && (chkWaveSig->isChecked() || chkWaveSwell->isChecked()
                          || chkWaveWind->isChecked() || chkWaveTotal->isChecked());
    QString mfwamGrid;
    double ecmwfDownloadMB = 0;
    if (dwdDirect)
    {
        // The files are cropped to the area on the client: the whole-file
        // sizes are scaled by the share of the model grid that it covers
        qint64 bytes = DwdWaveProvider::estimateBytes(waveModel,
                            chkWaveSig->isChecked(), chkWaveSwell->isChecked(),
                            chkWaveWind->isChecked(), chkWaveTotal->isChecked(),
                            chkWaveModelWind->isChecked(), days, interval);
        bytes = qint64(bytes * DwdWaveProvider::areaShare(waveModel, xmin, xmax, ymin, ymax));
        estimate = (int) qMin<qint64>(bytes, 2000000000LL);
    }
    else if (dwdCombo)
    {
        // Both models are cropped to the area on the client (ICON-EU is
        // regridded to it): the whole-domain sizes are scaled by the share of
        // each grid that the area covers, for the forecast steps common to
        // the two of them.
        qint64 steps = DwdComboProvider::commonHours(waveModel, days, interval).size();
        // ICON-EU fields beyond the surface set: CAPE, CIN, pressure levels
        int extraFields = (CAPEsfc ? 1 : 0) + (CINsfc ? 1 : 0) + (isotherm0 ? 1 : 0)
                          + nbalt * (nbskewt > 0 ? 1 : 5) + nbskewt;
        // ICON-EU domain: 1377x657 nodes at 0.0625 deg (86 x 41 deg)
        double iconNx = qMin(double(int(qMin(fabs(xmax - xmin), 86.0) / 0.0625) + 4), 1377.0);
        double iconNy = qMin(double(int(qMin(fabs(ymax - ymin), 41.0) / 0.0625) + 4), 657.0);
        double iconShare = iconNx * iconNy / (1377.0 * 657.0);
        qint64 perStep = qint64(DwdIconProvider::bytesPerStep(pressure, wind, temp, humid,
                                                              rain, cloud, GUSTsfc, snowDepth,
                                                              extraFields) * iconShare)
                       + qint64(DwdWaveProvider::bytesPerStep(waveModel,
                            chkWaveSig->isChecked(), chkWaveSwell->isChecked(),
                            chkWaveWind->isChecked(), chkWaveTotal->isChecked(), false)
                            * DwdWaveProvider::areaShare(waveModel, xmin, xmax, ymin, ymax));
        estimate = (int) qMin<qint64>(steps * perStep, 2000000000LL);
    }
    else if (iconDirect)
    {
        // Every field is regridded to 0.0625 deg (ICON-EU) or 0.125 deg (ICON)
        // over the area (plus one node each side) at 16 bits per point; no
        // land or packing reduction.
        double d = iconGlobal ? 0.125 : 0.0625;
        double dx = qMin(fabs(xmax - xmin), iconGlobal ? 360.0 : 86.0);
        double dy = qMin(fabs(ymax - ymin), iconGlobal ? 180.0 : 41.0);
        qint64 nodes = qint64(ceil(dx / d) + 3) * qint64(ceil(dy / d) + 3);
        int nFields = (pressure ? 1 : 0) + (wind ? 2 : 0) + (temp ? 1 : 0) + (humid ? 1 : 0)
                    + (rain ? 1 : 0) + (cloud ? 1 : 0) + (GUSTsfc ? 1 : 0) + (snowDepth ? 1 : 0)
                    + (CAPEsfc ? 1 : 0) + (CINsfc ? 1 : 0) + (isotherm0 ? 1 : 0)
                    // with Skew-T, an altitude level adds only its
                    // geopotential (T, RH, U, V are in the Skew-T set)
                    + nbalt * (nbskewt > 0 ? 1 : 5) + nbskewt;
        if (nFields == 0) nFields = 3;    // default set of the provider
        qint64 steps = DwdIconProvider::forecastHoursFor(days, interval, iconGlobal).size();
        qint64 bytes = steps * nFields * (nodes * 2 + 200);
        estimate = (int) qMin<qint64>(bytes, 2000000000LL);
    }
    else if (ecmwfDirect)
    {
        // Every field is cropped to the area (plus one node each side) at
        // the IFS resolution; ECMWF packs most fields with 12 to 16 bits
        // (CCSDS), counted here as 16 bits per point.
        double d = cbResolution->currentText().toDouble();
        if (d <= 0) d = 0.25;
        double dx = qMin(fabs(xmax - xmin), 360.0);
        double dy = qMin(fabs(ymax - ymin), 180.0);
        qint64 nodes = qint64(ceil(dx / d) + 3) * qint64(ceil(dy / d) + 3);
        int nSkewT = chkAltitude_SkewT->isChecked()
                   ? EcmwfProvider::skewTLevels().size() * 4 + 4 : 0;
        int nFields = (pressure ? 1 : 0) + (wind ? 2 : 0) + ((temp || humid) ? 1 : 0)
                    + (humid ? 1 : 0) + (rain ? 1 : 0) + (cloud ? 1 : 0)
                    + (GUSTsfc ? 1 : 0) + (CAPEsfc ? 1 : 0)
                    + nbalt * (nSkewT > 0 ? 1 : 5) + nSkewT;
        // Waves: swh, and mwd + mwp, on the 0.25 deg wave grid
        int nWave = 0;
        if (waveModel == "ECMWF")
            nWave = (chkWaveSig->isChecked() ? 1 : 0)
                    + (chkWaveTotal->isChecked() ? 2 : 0);
        if (nFields == 0 && nWave == 0) nFields = 3;    // default set of the provider
        qint64 waveNodes = qint64(ceil(dx / 0.25) + 3) * qint64(ceil(dy / 0.25) + 3);
        qint64 steps = EcmwfProvider::forecastHoursFor(days, interval).size();
        qint64 bytes = steps * (nFields * (nodes * 2 + 200)
                                + nWave * (waveNodes * 2 + 200));
        estimate = (int) qMin<qint64>(bytes, 2000000000LL);
        // ECMWF publishes global fields only: every field is downloaded
        // whole and cropped here. About 0.7 MB per field at 0.25 deg and
        // 4.5 MB at 0.1 deg (CCSDS, 7 to 16 bits per value by parameter).
        ecmwfDownloadMB = steps * (nFields * (d < 0.2 ? 4.5 : 0.7) + nWave * 0.45);
    }
    else if (mfwamDirect)
    {
        // MFWAM files hold every parameter of a step: whole messages are
        // downloaded for the selected steps and cropped here, so the size
        // does not depend on the area; the grid (0.025 or 0.1 deg) does.
        const bool regionalGrid = MfwamProvider::useRegional(xmin, xmax, ymin, ymax);
        qint64 bytes = MfwamProvider::estimateBytes(xmin, xmax, ymin, ymax,
                            chkWaveSig->isChecked(), chkWaveTotal->isChecked(),
                            chkWaveSwell->isChecked(), chkWaveWind->isChecked(),
                            chkWaveModelWind->isChecked(), days, interval);
        estimate = (int) qMin<qint64>(bytes, 2000000000LL);
        mfwamEstimateMB = bytes / 1048576.0;
        mfwamGrid = regionalGrid ? "0.025" : "0.1";
        if (cbResolution->count() == 1 && cbResolution->itemText(0) != mfwamGrid) {
            QSignalBlocker blocker(cbResolution);
            cbResolution->setItemText(0, mfwamGrid);
        }
    }
    else if (mfDirect)
    {
        // Météo-France SP1 downloads full GRIB2 messages (cropped client-side)
        // for the selected steps, and all hourly gust steps when interval > 1.
        const bool isArome = atmosphericModel.startsWith("Arome");
        const bool isArpegeEu = (atmosphericModel == "Arpege-EU");
        const int maxHour = qMin(days * 24, isArome ? (aromeCombo ? 48 : 51) : 102);
        const int step = interval > 0 ? interval : 3;
        int regSteps = (step == 1)
                ? 1 + qMin(maxHour, 48) + qMax(0, (maxHour - 48) / 3)
                : 1 + maxHour / step;
        const int rainSteps = qMax(0, regSteps - 1);
        const int gustMax = (maxHour / step) * step;
        const int gustSteps = (step == 1)
                ? qMax(0, regSteps - 1)
                : qMin(gustMax, 48) + qMax(0, (gustMax - 48) / 3);
        if (aromeCombo)
            --regSteps;    // no +0 h in the combined file

        const bool anySelected = pressure || wind || temp || humid || cloud || rain || GUSTsfc;
        const bool usePressure = pressure || !anySelected;
        const bool useWind = wind || !anySelected;

        qint64 bytes = 0;
        if (isArome) {
            // Measured: AROME 1 day, 3 h, all surface params (86 msgs) = 76.9 MB.
            const int nMsgs = (usePressure ? regSteps : 0)
                            + (useWind ? 2 * regSteps : 0)
                            + (temp ? regSteps : 0)
                            + (humid ? regSteps : 0)
                            + (cloud ? regSteps : 0)
                            + (rain ? rainSteps : 0)
                            + (GUSTsfc ? gustSteps : 0);
            bytes = qint64(nMsgs) * 937600;
        } else {
            // Measured average GRIB2 message sizes in arpege/01/SP1 and arpege/025/SP1 (bytes)
            const qint64 szPrmsl = isArpegeEu ? 214146 : 497000;
            const qint64 szWind  = isArpegeEu ? (329837 + 325155) : (789000 + 838000);
            const qint64 szTemp  = isArpegeEu ? 239408 : 630000;
            const qint64 szHumid = isArpegeEu ? 349530 : 907000;
            const qint64 szCloud = isArpegeEu ? 191295 : 567000;
            const qint64 szRain  = isArpegeEu ? 247284 : 698000;
            const qint64 szGust  = isArpegeEu ? 340213 : 875000;
            if (usePressure) bytes += qint64(regSteps) * szPrmsl;
            if (useWind)     bytes += qint64(regSteps) * szWind;
            if (temp)        bytes += qint64(regSteps) * szTemp;
            if (humid)       bytes += qint64(regSteps) * szHumid;
            if (cloud)       bytes += qint64(regSteps) * szCloud;
            if (rain)        bytes += qint64(rainSteps) * szRain;
            if (GUSTsfc)     bytes += qint64(gustSteps) * szGust;
        }
        if (aromeCombo) {
            const qint64 nSteps = MfwamComboProvider::commonHours(days, interval).size();
            bytes += nSteps * MfwamProvider::bytesPerStep(true,
                            chkWaveSig->isChecked(), chkWaveTotal->isChecked(),
                            chkWaveSwell->isChecked(), chkWaveWind->isChecked(), false);
        }
        estimate = (int) qMin<qint64>(bytes, 2000000000LL);
    }
    else
    {
        int wavEstimate = estimate - atmEstimate;
        // reduce wave estimate due to land overlapping by average of 40%
        wavEstimate = wavEstimate * 0.6;
        // now adjusted estimate is
        estimate = atmEstimate + wavEstimate;

        // adjust for packing ~ 65%
        estimate = estimate * 0.65;
    }

    double estKB = estimate/1024.0;	// size in kb
	QString ssz;
    if (estKB <= 100)
        ssz = QString("%1 KB").arg(estKB,0,'f',2);
    else if (estKB <= 1024)
        ssz = QString("%1 KB").arg(estKB,0,'f',1);
	else
        ssz = QString("%1 MB").arg(estKB/1024.0,0,'f',1);

    QString sizeMsg;
    //message if atm model selected but no parameters set
    if (atmEstimate == 0 && cbModel->currentIndex() != 0)
        sizeMsg = tr("Size: ≃ ") + ssz + tr(" (max 50 MB) - NOTE: No sfc. or alt. parameters are selected!");
    //message if a wave model is selected but no wave parameter is ticked
    else if (cbWvModel->currentIndex() != 0
             && !chkWaveSig->isChecked()
             && !chkWaveSwell->isChecked()
             && !chkWaveWind->isChecked()
             && !(chkWaveTotal->isEnabled() && chkWaveTotal->isChecked())
             && !(chkWaveModelWind->isEnabled() && chkWaveModelWind->isChecked()))
        sizeMsg = tr("Size: ≃ ") + ssz + tr(" (max 50 MB) - NOTE: No wave parameters are selected!");
    else
        sizeMsg = tr("Size: ≃ ") + ssz + tr(" (max 50 MB)");
    
    // Size cap: 50 MB in general. Direct DWD wave downloads are whole files
    // fetched straight from DWD (there is no intermediate server to protect),
    // so their cap is 100 MB, above the largest case tested (GWAM, 1 day, all
    // wave parameters including total waves: about 93 MB).
    // Same 100 MB cap for ICON-EU + GWAM/EWAM (DwdComboProvider) and for
    // ICON-EU or ICON alone (DwdIconProvider, also straight from DWD;
    // pressure levels and Skew-T data make bigger files).
    // ECMWF open data likewise (EcmwfProvider).
    const double maxKB = (dwdDirect || dwdCombo || iconDirect || ecmwfDirect) ? 102400 : 51200;
    // MFWAM: the size is what is downloaded and has no cap; a large request
    // is confirmed in slotBtOK()
    if (mfwamDirect)
        sizeMsg = (estimate > 0)
                ? tr("Size: ≃ ") + ssz + tr(" - download (%1° grid)").arg(mfwamGrid)
                : tr("Size: ≃ ") + ssz + tr(" - NOTE: No wave parameters are selected!");
    if (mfDirect)
        sizeMsg = tr("Size: ≃ ") + ssz;
    else if (dwdDirect || dwdCombo || iconDirect || ecmwfDirect)
        sizeMsg.replace("50 MB", "100 MB");
    if (ecmwfDirect && ecmwfDownloadMB > 0)
        sizeMsg += tr(" - download ≃ %1 MB of global fields")
                   .arg(ecmwfDownloadMB, 0, 'f', 0);
    slotGribMessage(sizeMsg);

    // AROME + MFWAM downloads whole packages: confirmed in slotBtOK() too
    if (aromeCombo)
        mfwamEstimateMB = estKB / 1024.0;

    if (estimate == 0 || (!mfDirect && !mfwamDirect && estKB > maxKB))
        btOK->setEnabled(false);
    else
        btOK->setEnabled(true);

    if (aromeCombo && !MfwamProvider::useRegional(xmin, xmax, ymin, ymax)) {
        slotGribMessage(tr("AROME + MFWAM needs an area inside 38-53 N, 8 W - 12 E."));
        btOK->setEnabled(false);
    }
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotBtOK()
{
    setCursor(Qt::WaitCursor);
    // MFWAM downloads whole messages for every step: a large request is
    // confirmed first, with its cost
    if ((MfwamProvider::handles(atmosphericModel, waveModel)
         || MfwamComboProvider::handles(atmosphericModel, waveModel))
        && mfwamEstimateMB > 100.0) {
        const int answer = QMessageBox::question(this, tr("Large download"),
                tr("This request will download about %1 MB. Continue?")
                    .arg(mfwamEstimateMB, 0, 'f', 0),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            unsetCursor();
            return;
        }
    }
    btCancel->setText(tr("Stop"));
    loadInProgress = true;
    btOK->setEnabled(false);
    if (loadgrib) {
        loadgrib->abort();
        loadgrib->deleteLater ();
	}
    loadgrib = new FileLoaderGRIB (networkManager, this);
    connect(loadgrib, SIGNAL(signalGribDataReceived(QByteArray *, QString)),
            this,  SLOT(slotGribDataReceived(QByteArray *, QString)));
    connect(loadgrib, SIGNAL(signalGribReadProgress(int, int, int)),
            this,  SLOT(slotGribReadProgress(int, int, int)));
    connect(loadgrib, SIGNAL(signalGribLoadError(QString)),
            this,  SLOT(slotGribLoadError(QString)));
    connect(loadgrib, SIGNAL(signalGribSendMessage(QString)),
            this,  SLOT(slotGribMessage(QString)));
    connect(loadgrib, SIGNAL(signalGribStartLoadData()),
            this,  SLOT(slotGribStartLoadData()));
    loadgrib->getGribFile (atmosphericModel,
                    xmin, xmax, ymin, ymax,
                    resolution, interval, days, cycle,
					wind, pressure, rain, cloud, temp, humid, isotherm0,
                    snowDepth, snowCateg, frzRainCateg,
                    CAPEsfc, CINsfc, reflectivity,
					chkAltitude200->isChecked(),
					chkAltitude300->isChecked(),
					chkAltitude400->isChecked(),
					chkAltitude500->isChecked(),
					chkAltitude600->isChecked(),
					chkAltitude700->isChecked(),
					chkAltitude850->isChecked(),
					chkAltitude925->isChecked(),
					chkAltitude_SkewT->isChecked(),
					GUSTsfc,
                    waveModel,
                    chkWaveSig->isChecked(),
                    chkWaveSwell->isChecked(),
                    chkWaveWind->isChecked(),
                    chkWaveTotal->isEnabled() && chkWaveTotal->isChecked(),
                    chkWaveModelWind->isEnabled() && chkWaveModelWind->isChecked()

				);
}

//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotBtServerStatus ()
{
    DialogServerStatus dial (networkManager, this);
    dial.exec ();
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotBtProxy ()
{
    DialogProxy dial (this);
    dial.exec ();
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::slotBtCancel()
{
	setCursor(oldcursor);
	if (loadInProgress)
    {
        loadInProgress = false;
        btCancel->setText(tr("Cancel"));
        progressBar->setRange(0,100);
        progressBar->setValue(0);
        slotParameterUpdated();
        if (loadgrib) {
        	loadgrib->abort();
        	loadgrib->deleteLater ();
        	loadgrib = nullptr;
        }
    }
    else {
        reject();
    }
}
//-------------------------------------------------------------------------------
void DialogLoadGRIB::setZone (double x0, double y0, double x1, double y1)
{
//    DBG("Original setting: %f, %f,   %f, %f", x0, y0, x1, y1);
	double tmp;
	if (x0 > x1)  { tmp=x0; x0=x1; x1=tmp; }
    if (y0 > y1)  { tmp=y0; y0=y1; y1=tmp; }
//    DBG("After checking x0 > x1 etc: %f, %f,   %f, %f", x0, y0, x1, y1);

    // Show longitudes in -180..180. An area crossing 180 degrees
    // is displayed with West greater than East.
    double width = x1 - x0;
    if (width >= 359) {
        x0 = -180;
        x1 = 180;
    }
    else {
        x0 -= 360 * floor((x0 + 180) / 360);
        x1 = x0 + width;
        if (x1 > 180)
            x1 -= 360;
    }

    sbNorth->setValue ( y1 );
    sbSouth->setValue ( y0 );
    sbWest->setValue  ( x0 );
    sbEast->setValue  ( x1 );

    progressBar->setRange (0,100);
    progressBar->setValue (0);
    slotParameterUpdated ();
}
//-------------------------------------------------------------------------------
QFrame *DialogLoadGRIB::createFrameButtonsZone(QWidget *parent)
{
    int ind, lig,col;
    QFrame * ftmp;
    QFrame * frm = new QFrame(parent);
    assert(frm);
    QVBoxLayout  *lay = new QVBoxLayout(frm);
    assert(lay);
	lay->setContentsMargins (0,0,0,0);
	lay->setSpacing (3);
	//------------------------------------------------
	// Geographic area
	//------------------------------------------------
    int sizemin = 0;
    sbSouth = new QDoubleSpinBox(this);
    assert(sbSouth);
    sbSouth->setDecimals(2);
    sbSouth->setMinimum(-90);
    sbSouth->setMaximum(90);
//    sbSouth->setSuffix(tr(" °N"));
    sbNorth = new QDoubleSpinBox(this);
    assert(sbNorth);
    sbNorth->setDecimals(2);
    sbNorth->setMinimum(-90);
    sbNorth->setMaximum(90);
    // TODO suffix needs to be part of value. i.e. -25N is not acceptable
//    sbNorth->setSuffix(tr(" °N"));
    sbWest = new QDoubleSpinBox(this);
    assert(sbWest);
    sbWest->setDecimals(2);
    sbWest->setMinimum(-180);
    sbWest->setMaximum(180);
//    sbWest->setSuffix(tr(" °E"));
    sbEast = new QDoubleSpinBox(this);
    assert(sbEast);
    sbEast->setDecimals(2);
    sbEast->setMinimum(-180);
    sbEast->setMaximum(180);
//    sbEast->setSuffix(tr(" °E"));

    //model combobox
    cbModel = new QComboBox(this);
    assert(cbModel);
    cbModel->addItems(QStringList()<< tr("None") << "GFS"<< "ICON" << "Arpege" << "ECMWF"
                                    << "NAM CONUS" << "NAM CACBN" << "NAM PACIFIC" << "ICON-EU"
                                    << "Arpege-EU" << "Arome 0.025°" );
    cbModel->setMinimumWidth (sizemin);
    cbModel->setMaxVisibleItems(15);
    ind = Util::getSetting("downloadIndModel", 0).toInt();
    ind = Util::inRange(ind, 0, cbModel->count()-1);
    // NAM has no download path yet: it would silently return GFS data.
    // Disable instead of remove, the selection is saved by index.
    auto *modelItems = qobject_cast<QStandardItemModel *>(cbModel->model());
    assert(modelItems);
    for (const char *name : {"NAM CONUS", "NAM CACBN", "NAM PACIFIC"}) {
        int i = cbModel->findText(name);
        assert(i >= 0);
        modelItems->item(i)->setEnabled(false);
        modelItems->item(i)->setText(QString("%1 (n/a)").arg(name));
    }
    if (!modelItems->item(ind)->isEnabled())
        ind = 0;
    cbModel->setCurrentIndex(ind);

    //Wave model combobox
    cbWvModel = new QComboBox(this);
    assert(cbWvModel);
    cbWvModel->addItems(QStringList()<< tr("None") << "WW3"<< "GWAM" << "EWAM" << "ECMWF" << "MFWAM" );
    cbWvModel->setMinimumWidth (sizemin);
    ind = Util::getSetting("downloadIndWaveModel", 0).toInt();
    ind = Util::inRange(ind, 0, cbWvModel->count()-1);
    cbWvModel->setCurrentIndex(ind);


    //------------------------------------------------
	// Résolution, intervalle, durée
	//------------------------------------------------
    cbResolution = new QComboBox(this);
    assert(cbResolution);
    cbResolution->addItems(QStringList()<< "0.025" << "0.06" << "0.1" << "0.11" << "0.25" << "0.5" << "1.0");
    //arome_025, icon_eu_p10_, arpege_eu_p10_, nam..._, gfs_p25_, gfs_p50_, gfs_1p0_, icon_p25_, arpege_p50_
    cbResolution->setMinimumWidth (65);
	ind = Util::getSetting("downloadIndResolution", 0).toInt();
	ind = Util::inRange(ind, 0, cbResolution->count()-1);
    cbResolution->setCurrentIndex(ind);

    
    cbInterval = new QComboBox(this);
    assert(cbInterval);
    cbInterval->addItems(QStringList()<< "1" << "3" << "6" << "12");
    cbInterval->setMinimumWidth (sizemin);
	ind = Util::getSetting("downloadIndInterval", 0).toInt();
	ind = Util::inRange(ind, 0, cbInterval->count()-1);
    cbInterval->setCurrentIndex(ind);
    
    cbDays = new QComboBox(this);
    assert(cbDays);
    cbDays->addItems(QStringList()<< "1"<<"2"<<"3"<<"4"<<"5"<<"6"<<"7"<<"8"<<"9"<<"10");
    cbDays->setMinimumWidth (sizemin);
	ind = Util::getSetting("downloadIndNbDays", 7).toInt();	
	ind = Util::inRange(ind, 0, cbDays->count()-1);
    cbDays->setCurrentIndex(ind);
    
    cbRunCycle = new QComboBox(this);
    assert(cbRunCycle);
	ind = 0;
    cbRunCycle->insertItem (ind++, tr("Last"), "last");
    cbRunCycle->insertItem (ind++, tr("0 hr"), "00");
    cbRunCycle->insertItem (ind++, tr("6 hr"), "06");
    cbRunCycle->insertItem (ind++, tr("12 hr"), "12");
    cbRunCycle->insertItem (ind++, tr("18 hr"), "18");
    cbRunCycle->setMinimumWidth (sizemin);
    QString data = Util::getSetting("downloadRunCycle", "").toString();
    ind = cbRunCycle->findData (data);
    ind = Util::inRange(ind, 0, cbRunCycle->count()-1);
    cbRunCycle->setCurrentIndex (ind);

	//------------------------------------------------
    // Choice of weather data
	//------------------------------------------------
    chkWind     = new QCheckBox(tr("Wind (10 m)"));
    assert(chkWind);
    chkPressure = new QCheckBox(tr("Mean sea level pressure"));
    assert(chkPressure);
    chkRain     = new QCheckBox(tr("Total precipitation"));
    assert(chkRain);
    chkCloud     = new QCheckBox(tr("Cloud cover")+" ("+tr("total")+")");
    assert(chkCloud);
    chkCloudLayers     = new QCheckBox(tr("Cloud cover")+" ("+tr("layers")+")");
    assert(chkCloudLayers);
    chkTemp     = new QCheckBox(tr("Temperature (2 m)"));
    assert(chkTemp);
    chkHumid    = new QCheckBox(tr("Relative humidity (2 m)"));
    assert(chkHumid);
    chkIsotherm0    = new QCheckBox(tr("Isotherm 0°C"));
    assert(chkIsotherm0);
    
//    chkTempMin     = new QCheckBox(tr("Temperature min (2 m)"));
//    assert(chkTempMin);
//    chkTempMax     = new QCheckBox(tr("Temperature max (2 m)"));
//    assert(chkTempMax);
    chkSnowCateg     = new QCheckBox(tr("Snow (snowfall possible)"));
    assert(chkSnowCateg);
    chkFrzRainCateg     = new QCheckBox(tr("Frozen rain (rainfall possible)"));
    assert(chkFrzRainCateg);
    chkSnowDepth     = new QCheckBox(tr("Snow (depth)"));
    assert(chkSnowDepth);
    chkCAPEsfc     = new QCheckBox(tr("CAPE")+" ("+tr("surface")+")");
    assert(chkCAPEsfc);
    chkCINsfc     = new QCheckBox(tr("CIN")+" ("+tr("surface")+")");
    assert(chkCINsfc);
    chkReflectivity     = new QCheckBox(tr("Reflectivity")+" ("+tr("atmosphere")+")");
    assert(chkReflectivity);
    chkGUSTsfc     = new QCheckBox(tr("Wind gust (surface)"));
    assert(chkGUSTsfc);
//    chkSUNSDsfc     = new QCheckBox(tr("Sunshine duration"));
//    assert(chkSUNSDsfc);
	
    //--------------------------------------------------------------------------------
    chkWind->setChecked    (Util::getSetting("downloadWind", true).toBool());
    chkPressure->setChecked(Util::getSetting("downloadPressure", true).toBool());
    chkRain->setChecked    (Util::getSetting("downloadRain", true).toBool());
    chkCloud->setChecked   (Util::getSetting("downloadCloud", true).toBool());
    chkCloudLayers->setChecked   (Util::getSetting("downloadCloudLayers", true).toBool());
    chkTemp->setChecked    (Util::getSetting("downloadTemp", true).toBool());
    chkHumid->setChecked   (Util::getSetting("downloadHumid", true).toBool());
    chkIsotherm0->setChecked  (Util::getSetting("downloadIsotherm0", true).toBool());
    	
//    chkTempMin->setChecked    (Util::getSetting("downloadTempMin", false).toBool());
//    chkTempMax->setChecked    (Util::getSetting("downloadTempMax", false).toBool());
    chkSnowDepth->setChecked  (Util::getSetting("downloadSnowDepth", true).toBool());
    chkSnowCateg->setChecked  (Util::getSetting("downloadSnowCateg", true).toBool());
    chkFrzRainCateg->setChecked  (Util::getSetting("downloadFrzRainCateg", true).toBool());
    chkCAPEsfc->setChecked  (Util::getSetting("downloadCAPEsfc", true).toBool());
    chkCINsfc->setChecked  (Util::getSetting("downloadCINsfc", true).toBool());
    chkReflectivity->setChecked  (Util::getSetting("downloadReflectivity", true).toBool());
    chkGUSTsfc->setChecked  (Util::getSetting("downloadGUSTsfc", true).toBool());
//    chkSUNSDsfc->setChecked (Util::getSetting("downloadSUNSDsfc", false).toBool());
	//----------------------------------------------------------------
    chkAltitude925  = new QCheckBox ("925 "+tr("mb"));
    assert (chkAltitude925);
    chkAltitude925->setChecked  (Util::getSetting("downloadAltitudeData925", false).toBool());

    chkAltitude850  = new QCheckBox ("850 "+tr("mb"));
    assert (chkAltitude850);
    chkAltitude850->setChecked  (Util::getSetting("downloadAltitudeData850", false).toBool());
    chkAltitude700  = new QCheckBox ("700 "+tr("mb"));
    assert (chkAltitude700);
    chkAltitude700->setChecked  (Util::getSetting("downloadAltitudeData700", false).toBool());
	
    chkAltitude600  = new QCheckBox ("600 "+tr("mb"));
    assert (chkAltitude600);
    chkAltitude600->setChecked  (Util::getSetting("downloadAltitudeData600", false).toBool());

    chkAltitude500  = new QCheckBox ("500 "+tr("mb"));
    assert (chkAltitude500);
    chkAltitude500->setChecked  (Util::getSetting("downloadAltitudeData500", false).toBool());
	
    chkAltitude400  = new QCheckBox ("400 "+tr("mb"));
    assert (chkAltitude400);
    chkAltitude400->setChecked  (Util::getSetting("downloadAltitudeData400", false).toBool());

    chkAltitude300  = new QCheckBox ("300 "+tr("mb"));
    assert (chkAltitude300);
    chkAltitude300->setChecked  (Util::getSetting("downloadAltitudeData300", false).toBool());
    chkAltitude200  = new QCheckBox ("200 "+tr("mb"));
    assert (chkAltitude200);
    chkAltitude200->setChecked  (Util::getSetting("downloadAltitudeData200", false).toBool());

	chkAltitude_SkewT  = new QCheckBox (tr("Skewt-T"));
    assert (chkAltitude_SkewT);
    chkAltitude_SkewT->setChecked  (Util::getSetting("downloadSkewtData", false).toBool());

    chkAltitude_All = new QCheckBox (tr("All"));
    assert (chkAltitude_All);
	chkAltitude_All->setChecked  (
		      chkAltitude200->isChecked() && chkAltitude300->isChecked() && chkAltitude400->isChecked() 
		   && chkAltitude500->isChecked() && chkAltitude600->isChecked() && chkAltitude700->isChecked() 
		   && chkAltitude850->isChecked() && chkAltitude925->isChecked()
		);
	//----------------------------------------------------------------
	// Waves
	//----------------------------------------------------------------
    chkWaveSig  = new QCheckBox (tr("Significant height"));
    assert (chkWaveSig);
    chkWaveSwell  = new QCheckBox (tr("Swell"));
    assert (chkWaveSwell);
    chkWaveWind  = new QCheckBox (tr("Wind waves"));
    assert (chkWaveWind);
    chkWaveTotal  = new QCheckBox (tr("Mean direction/period"));
    assert (chkWaveTotal);
    chkWaveModelWind  = new QCheckBox (tr("Wind (wave model)"));
    assert (chkWaveModelWind);
	
    chkWaveSig->setChecked  (Util::getSetting("downoadWaveSig", false).toBool());
    chkWaveSwell->setChecked  (Util::getSetting("downloadWaveSwell", false).toBool());
    chkWaveWind->setChecked  (Util::getSetting("downloadWaveWind", false).toBool());
    chkWaveTotal->setChecked  (Util::getSetting("downloadWaveTotal", false).toBool());
    chkWaveModelWind->setChecked  (Util::getSetting("downloadWaveModelWind", false).toBool());
	
	//----------------------------------------------------------------
    btOK     = new QPushButton(tr("Download"), this);
    assert(btOK);
    btServerStatus = new QPushButton(tr("Server status"), this);
    assert(btServerStatus);
    btProxy = new QPushButton(tr("Connection"), this);
    assert(btProxy);
    btCancel = new QPushButton(tr("Cancel"), this);
    assert(btCancel);

    progressBar = new QProgressBar();
    assert(progressBar);

    QLayout  *tlay, *vlay;
    QGridLayout  *tgrid;
	//------------------------------------------------
    // Layout of widgets
	//------------------------------------------------
	ftmp = new QFrame(this);
    tgrid = new QGridLayout(ftmp);
    assert(tgrid);
	tgrid->setContentsMargins (0,0,0,0);
		tgrid->addWidget( new QLabel(tr("Latitude min :")), 0, 0, Qt::AlignRight);
        tgrid->addWidget( sbSouth, 0, 1);
		tgrid->addWidget( new QLabel(tr("Latitude max :")), 0, 2, Qt::AlignRight);
        tgrid->addWidget( sbNorth, 0, 3);
		tgrid->addWidget( new QLabel(tr("Longitude min :")), 1, 0, Qt::AlignRight);
		tgrid->addWidget( sbWest, 1, 1);
		tgrid->addWidget( new QLabel(tr("Longitude max :")), 1, 2, Qt::AlignRight);
		tgrid->addWidget( sbEast, 1, 3);
    lay->addWidget( ftmp);
    //-------------------------
    addSeparator (lay, 'H');


    ftmp = new QFrame(this);
    tgrid = new QGridLayout(ftmp);
    assert(tgrid);
    tgrid->setContentsMargins (0,0,0,0);
    QLabel* atmLabel = new QLabel;
    atmLabel->setText(tr("Atmospheric Model :"));
    atmLabel->setStyleSheet("font-weight: bold; color:orange;");
    tgrid->addWidget( atmLabel, 0, 0, Qt::AlignRight);
    tgrid->addWidget( cbModel, 0, 1);
    //-------------------------
//    addSeparator (tlay, 'V');
    //-------------------------
    QLabel* wvLabel = new QLabel;
    wvLabel->setText(tr("Wave Model :"));
    wvLabel->setStyleSheet("font-weight: bold; color:orange;");
    tgrid->addWidget( wvLabel, 0, 2, Qt::AlignRight);
    tgrid->addWidget( cbWvModel, 0, 3);
    lay->addWidget( ftmp);


    addSeparator (lay, 'H');
    //-------------------------
	ftmp = new QFrame(this);
    tlay = new QHBoxLayout(ftmp);
    assert(tlay);
	tlay->setContentsMargins (0,0,0,0);
		tlay->addWidget( new QLabel(tr("Resolution:")));
		tlay->addWidget( cbResolution);
		tlay->addWidget( new QLabel(tr("°")));
		//-------------------------
		addSeparator (tlay, 'V'); 
		//-------------------------
		tlay->addWidget( new QLabel(tr("Interval:")));
		tlay->addWidget( cbInterval);
		tlay->addWidget( new QLabel(tr("hours")));
		//-------------------------
		addSeparator (tlay, 'V'); 
		//-------------------------
		tlay->addWidget( new QLabel(tr("Period:")));
		tlay->addWidget( cbDays);
		tlay->addWidget( new QLabel(tr("days")));
		//-------------------------
		addSeparator (tlay, 'V'); 
		//-------------------------
        tlay->addWidget( new QLabel(tr("Run cycle:")));
        tlay->addWidget( cbRunCycle);
    lay->addWidget( ftmp);
    //-------------------------
    addSeparator (lay, 'H'); 
    //-------------------------
	QTabWidget *tabWidget = new QTabWidget (this);
    lay->addWidget (tabWidget);
	//-------------------------------------------
	// Standard TAB
	//-------------------------------------------
	QWidget  *tabbox;
	ftmp = new QFrame (this);
    tgrid = new QGridLayout (ftmp);
    assert (tgrid);
	tgrid->setContentsMargins (4,2,4,2);
	tgrid->setSpacing (2);
        // Column 1
    	col = 0;
    	lig = 0;
		tgrid->addWidget( chkWind ,      lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkGUSTsfc , lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkPressure ,  lig++, col, Qt::AlignLeft);
		tgrid->addWidget( chkTemp ,      lig++, col, Qt::AlignLeft);
//		tgrid->addWidget( chkTempMin ,   lig++, col, Qt::AlignLeft);
//		tgrid->addWidget( chkTempMax ,   lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkIsotherm0 , lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkCAPEsfc , lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkCINsfc , lig++, col, Qt::AlignLeft);

		// CAPE + CIN in the same frame
//		ftmp2 = new QFrame(this);
//		assert (ftmp2);
//		tlay = new QHBoxLayout (ftmp2);
//		assert (tlay);
//		tlay->setContentsMargins (0,0,0,0);
//			tlay->addWidget( chkCAPEsfc );
//			tlay->addWidget( chkCINsfc );
//		tgrid->addWidget( ftmp2,  lig++, col, Qt::AlignLeft);
        // Colonne 2
    	col = 1;
    	lig = 0;
        tgrid->addWidget( chkReflectivity ,   lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkCloud ,   lig++, col, Qt::AlignLeft);
        tgrid->addWidget( chkHumid ,   lig++, col, Qt::AlignLeft);
		tgrid->addWidget( chkRain ,    lig++, col, Qt::AlignLeft);
		tgrid->addWidget( chkSnowCateg ,  lig++, col, Qt::AlignLeft);
		tgrid->addWidget( chkSnowDepth ,  lig++, col, Qt::AlignLeft);
		tgrid->addWidget( chkFrzRainCateg , lig++, col, Qt::AlignLeft);
    tabWidget->addTab (ftmp, tr("Surface Data"));
	//-------------------------------------------
	// Altitude TAB
	//-------------------------------------------
	tabbox = new QWidget (ftmp);
	assert (tabbox);
	vlay = new QVBoxLayout (tabbox);
	assert (vlay);
	vlay->addWidget (new QLabel (
			tr("Atmosphere: geopotential altitude, wind, temperature, theta-e, relative humidity.") 
			+"\n"+
            tr("Warning: Selecting this data significantly increases the size of the GRIB file.")
		));
		ftmp = new QFrame(this);
		assert (ftmp);
		tlay = new QHBoxLayout (ftmp);
		assert (tlay);
		tlay->setContentsMargins (0,0,0,0);
		QFrame *fgrid = new QFrame(this);
		assert (fgrid);
		QGridLayout *gtmp = new QGridLayout (fgrid);
		assert (gtmp);
		gtmp->setContentsMargins (0,0,0,0);
			gtmp->addWidget (chkAltitude925, 0,0);
			gtmp->addWidget (chkAltitude850, 0,1);
			gtmp->addWidget (chkAltitude700, 0,2);
			gtmp->addWidget (chkAltitude600, 0,3);
			
            gtmp->addWidget (chkAltitude400, 1,0);
            gtmp->addWidget (chkAltitude500, 1,1);
			gtmp->addWidget (chkAltitude300, 1,2);
			gtmp->addWidget (chkAltitude200, 1,3);
		tlay->addWidget (fgrid);
		addSeparator (tlay, 'V'); 
		tlay->addWidget (chkAltitude_All);
		addSeparator (tlay, 'V'); 
		tlay->addWidget (chkAltitude_SkewT);
	vlay->addWidget (ftmp);
    tabWidget->addTab (tabbox, tr("Altitude Data"));
	//-------------------------------------------
	// Waves TAB
	//-------------------------------------------
	tabbox = new QWidget (ftmp);
	assert (tabbox);
    tgrid = new QGridLayout (tabbox);
    assert (tgrid);
	tgrid->setContentsMargins (4,2,4,2);
    tgrid->setSpacing (1);
    	// Colonne 1
    	col = 0;
    	lig = 0;
        tgrid->addWidget (chkWaveSig, lig++, col, Qt::AlignLeft);
        tgrid->addWidget (chkWaveSwell, lig++, col, Qt::AlignLeft);
        tgrid->addWidget (chkWaveWind, lig++, col, Qt::AlignLeft);
        tgrid->addWidget (chkWaveTotal, lig++, col, Qt::AlignLeft);
        tgrid->addWidget (chkWaveModelWind, lig++, col, Qt::AlignLeft);
		

    tabWidget->addTab (tabbox, tr("Wave Data"));
	
    //-------------------------
    addSeparator (lay, 'H'); 
    //-------------------------
    lay->addWidget( progressBar );
    //-------------------------
    labelMsg = new QLabel();
    lay->addWidget( labelMsg );
    //-------------------------
    addSeparator (lay, 'H'); 
    //-------------------------
	ftmp = new QFrame(this);
    tlay = new QHBoxLayout(ftmp);
    assert(tlay);
	tlay->setContentsMargins (0,0,0,0);
		tlay->addWidget (btOK);
		tlay->addWidget (btServerStatus);
		tlay->addWidget (btProxy);
		tlay->addWidget (btCancel);
    lay->addWidget( ftmp);

    return frm;
}
//----------------------------------------------------------------------------
void DialogLoadGRIB::addSeparator (QLayout *layout, char orientation)
{
	QFrame *ftmp = newSeparator (orientation);
	layout->addWidget(ftmp);
}
//----------------------------------------------------------------------------
QFrame *DialogLoadGRIB::newSeparator (char orientation)
{
	QFrame *ftmp;
	ftmp = new QFrame ();
	assert (ftmp);
	if (orientation == 'H') {
		ftmp->setFrameShape(QFrame::HLine);
	}
	else {
		ftmp->setFrameShape(QFrame::VLine);
	}
	ftmp->setStyleSheet ("color:#AAAAAA");
	return ftmp;
}









