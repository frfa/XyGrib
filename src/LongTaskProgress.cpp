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

#include <cassert>

#include <QApplication>
#include <QGuiApplication>

#include "Util.h" 
#include "LongTaskProgress.h" 


//------------------------------------------------------------
LongTaskProgress::LongTaskProgress (QWidget *parent)
{
    progress = new QProgressDialog 
					(QObject::tr("Loading file..."), 
					 QObject::tr("Cancel"), 
					 0, 100, 
					 parent);
	assert (progress);
	progress->setMinimumWidth (300);
	
	progress->setWindowModality(Qt::WindowModal);
	// On Wayland every window that is shown asks the compositor for an
	// activation token, and GNOME treats that request as an application
	// launch, with the busy cursor, until the token is used. This dialog
	// is often shown and hidden again within milliseconds (already in this
	// constructor, below), before the token arrives; Qt then drops it
	// unused and GNOME keeps the busy cursor for its 15 s timeout. A
	// progress dialog does not need to take focus, so do not ask.
	if (QGuiApplication::platformName().startsWith("wayland"))
		progress->setAttribute(Qt::WA_ShowWithoutActivating);
 	progress->setAutoClose (false);
 	progress->setAutoReset (false);
	continueDownload = true; 
	
	setWindowTitle (tr("Open file"));
	setMessage (LongTaskMessage::LTASK_OPEN_FILE);
	setVisible (false);
	
	connect (progress,  SIGNAL(canceled()), this, SLOT(downloadCanceled()));
}

//------------------------------------------------------------
LongTaskProgress::~LongTaskProgress ()
{
    delete progress;
}

//-------------------------------------------
void LongTaskProgress::downloadCanceled ()
{ 
	continueDownload = false;
	// Reader
	emit canceled();
}

//------------------------------------------------------------
void LongTaskProgress::setWindowTitle (const QString& title)
{
	progress->setWindowTitle (title);
}

//------------------------------------------------------------
void LongTaskProgress::setValue (int value)
{
	progress->setValue (value);
	progress->open ();
	qApp->processEvents ();
}

//------------------------------------------------------------
void LongTaskProgress::setVisible (bool vis)
{
 	progress->setVisible (vis);
	qApp->processEvents ();
}

//------------------------------------------------------------
void LongTaskProgress::setMessage (LongTaskMessage::LongTaskMessageType msgtype)
{
	switch (msgtype) {
		case LongTaskMessage::LTASK_OPEN_FILE :
			progress->setLabelText (QObject::tr("Loading file..."));
			setValue(0);
			break;
		case LongTaskMessage::LTASK_ANALYSE_DATA :
			progress->setLabelText (QObject::tr("Analyse data..."));
			break;
		case LongTaskMessage::LTASK_PREPARE_MAPS :
			progress->setLabelText (QObject::tr("Prepare maps..."));
			setValue(0);
			break;
		case LongTaskMessage::LTASK_UNCOMPRESS_FILE :
			progress->setLabelText (QObject::tr("Uncompress file..."));
			break;
	}
	qApp->processEvents ();
}






















