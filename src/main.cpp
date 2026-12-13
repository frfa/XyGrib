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

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTimer>
#include <QWindow>
#include "WaylandDialogs.h"
#include "SelfTest.h"
#include "AppImageIntegration.h"
#include <QIcon>
#include <QTranslator>
#include <QTime>
#include <QMessageBox>
#include <QImageWriter>

#include "MainWindow.h"
#include "Settings.h"
#include "Version.h"
#include "Font.h"
#include "Util.h"
#include "DataMeteoAbstract.h"
#include "ColorScale.h"

#include "Stylesheet.h"

//===========================================================

int main (int argc, char *argv[])
{
    // Silence a harmless Qt Wayland warning that fires when several
    // top-level surfaces compete for text-input focus.
    if (qEnvironmentVariableIsEmpty("QT_LOGGING_RULES"))
        qputenv("QT_LOGGING_RULES", "qt.qpa.wayland.textinput=false");
    QApplication app(argc, argv);
    // Movable modal dialogs on Wayland (see WaylandDialogs.h)
    WaylandDialogs::install();
    // Lets GNOME/Wayland match the window to the desktop file so the
    // dock uses the Icon= entry instead of the tiny window icon. In the
    // AppImage the app id comes from the organisation domain instead
    // (org.opengribs.XyGrib), matching the launcher AppImageIntegration
    // writes; setting a desktop file name there was reported to make the
    // portal registration fail ("Connection already associated with an
    // application ID").
    if (qEnvironmentVariableIsEmpty("APPIMAGE"))
        app.setDesktopFileName("xygrib");
    else
        AppImageIntegration::run();
    // Application-wide icon (sun, same as Windows/macOS). The window
    // icon is set later; this covers the taskbar before the window exists.
    {
        QIcon appIcon;
        appIcon.addFile(Util::pathImg("xyGrib_sun.png"));
        appIcon.addFile(Util::pathImg("xyGrib_128.png"));
        appIcon.addFile(Util::pathImg("xyGrib_256.png"));
        app.setWindowIcon(appIcon);
    }

    bool foundAppData;

    QCoreApplication::setOrganizationName("openGribs");
    QCoreApplication::setOrganizationDomain("opengribs.org");
    QCoreApplication::setApplicationName("XyGrib");

    Util::setSetting("AppVersion", Version::getCompleteName());


#ifdef Q_OS_MACOS
    // Qt6 dropped QSysInfo::MacintoshVersion / MV_10_*. The original
    // check applied the Mavericks font workaround on macOS 10.9+.
    // Qt6 only supports modern macOS, so always apply it.
    // https://bugreports.qt-project.org/browse/QTBUG-32789
    QFont::insertSubstitution(".Lucida Grande UI", "Lucida Grande");
    // fix the "currentPath bug" in Mac OS X 10.9 (mavericks) 
    QDir::setCurrent (QDir::cleanPath(QCoreApplication::applicationDirPath()+"/../../.."));
#endif

	// Remove warning:
	// qt.network.ssl: QSslSocket: cannot resolve SSLv2_client_method
	QLoggingCategory::setFilterRules("qt.network.ssl.warning=false");

	//----------------------------------------------------------
    // Find/initialize application settings files
    //----------------------------------------------------------
	Settings::initializeSettingsDir();
	Settings::initializeGribFilesDir();

    //----------------------------------------------------------
    // Find application data files
    //----------------------------------------------------------
    foundAppData = Settings::findAppDataDir();

   //----------------------------------------------------------
    // Fonts
    //----------------------------------------------------------
	Font::loadAllFonts();

	//----------------------------------------------------------
    // Load language
    //----------------------------------------------------------
    QTranslator trXygrib;
    QTranslator trSystem;

    // A. Degwerth [Cassidian]: added new parsing of command line options
    // added new Command line option "-Ini:<key>=<value>" to make it possible to replace
    // ini-entries via the command line.
    // e.g. zygrip.exe -Ini:appLanguage=ar starts zygrib always with the arabic UI
    bool openLatestGribFile = true;
	bool shiftsWindow = false;
    //--
    // check if we have commandline arguments which should replace some INI settings
    //--
    QStringList cmdLineArgs = QApplication::arguments();
    
    foreach(QString str, cmdLineArgs)
    {
		//qDebug() << "CommandLineArg: " << str;
		if (str.startsWith("-Ini:", Qt::CaseInsensitive))
		{
			// replace all "
			str.remove("\"");
			str.remove("-Ini:", Qt::CaseInsensitive);

			QStringList kv = str.split("=");
			if (kv.size() == 2)
			{
				// put the values into the ini
				Util::setSetting(kv[0].trimmed(),kv[1].trimmed());
				//qDebug() << "Overwrite INI:" << kv[0].trimmed() << "=" << kv[1].trimmed();
			}
		}
		else if (str == "-n")
		{
			openLatestGribFile = false;
		}
		else if (str == "-sw")
		{
			shiftsWindow = true;
		}
		else if (str == "-exit")
		{
			// Quit as soon as the event loop starts. Used by the Valgrind
			// CI job so it sees a full construct/destroy cycle.
			QTimer::singleShot(0, &app, &QApplication::quit);
		}
		else if (SelfTest::parseOption(str))
		{
			// test modes for CI (see SelfTest.h); no file opened at start
			openLatestGribFile = false;
		}
    }

    QString lang = Util::getSetting("appLanguage", "").toString();
    if (lang == "") {
		//----------------------------------------------------------
        // first call of XyGrib : choice language
		//----------------------------------------------------------
        DialogChooseLang langChooser (nullptr, "");
		langChooser.exec ();
        lang = langChooser.getLanguage();
        Util::setSetting("appLanguage", lang);
    }

    //-----------------------------------------------
    // Set language
    //-----------------------------------------------
    if (lang == "fr") {
        QLocale::setDefault(QLocale("fr_FR"));
        Util::loadQtTranslation(trSystem, "fr");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "fi") {
        QLocale::setDefault(QLocale("fi_FI"));
        Util::loadQtTranslation(trSystem, "fi");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "de") {
        QLocale::setDefault(QLocale("de_DE"));
        Util::loadQtTranslation(trSystem, "de");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "ru") {
        QLocale::setDefault(QLocale("ru_RU"));
        Util::loadQtTranslation(trSystem, "ru");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "pl") {
        QLocale::setDefault(QLocale("pl_PL"));
        Util::loadQtTranslation(trSystem, "pl");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "pt") {
        QLocale::setDefault(QLocale("pt_PT"));
        Util::loadQtTranslation(trSystem, "pt");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "es") {
        QLocale::setDefault(QLocale("es_ES"));
        Util::loadQtTranslation(trSystem, "es");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "it") {
        QLocale::setDefault(QLocale("it_IT"));
        Util::loadQtTranslation(trSystem, "it");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "nl") {
        QLocale::setDefault(QLocale("nl_NL"));
        Util::loadQtTranslation(trSystem, "nl");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "cz") {
        QLocale::setDefault(QLocale("cz_CZ"));
        Util::loadQtTranslation(trSystem, "cz");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    // A. Degwerth [Cassidian] added Arabic language support
    else if (lang == "ar") {
        QLocale::setDefault(QLocale("ar_AR"));
        Util::loadQtTranslation(trSystem, "ar");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "gr") {
        QLocale::setDefault(QLocale("gr_GR"));
        Util::loadQtTranslation(trSystem, "gr");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "he") {
        QLocale::setDefault(QLocale("he_IL"));
        Util::loadQtTranslation(trSystem, "he");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else if (lang == "cn") {
        QLocale::setDefault(QLocale("zh_CN"));
        Util::loadQtTranslation(trSystem, "cn");
        trXygrib.load( Util::pathTr(lang));
        QApplication::installTranslator(&trXygrib);
        QApplication::installTranslator(&trSystem);
    }
    else { 	// e=English = default
        QLocale::setDefault(QLocale("en_US"));
    }
    //-----------------------------------------------
	// Set layout orientation
    //-----------------------------------------------
    if (lang == "ar" ) {
        QApplication::setLayoutDirection (Qt::RightToLeft);
	}
	else {
        QApplication::setLayoutDirection (Qt::LeftToRight);
	}

    //====================================================
    // Open main window
    //====================================================
	Util::setApplicationProxy ();

	MainWindow *win = new MainWindow (800, 600);
	assert (win);
	//-----------------------------------------------------
	if (shiftsWindow) {
		QRect rsz = QGuiApplication::primaryScreen()->availableGeometry ();
		int ws = rsz.width ();
		int hs = rsz.height ();
		int x = win->x ();
		int y = win->y ();
		int w = win->width ();
		int h = win->height ();
		int d = 20;
		if (x+w+d < ws)
			x += d;
		else
			x = 0;
		if (y+h+d < hs)
			y += d;
		else
			y = 0;
		win->move (x, y);
	}
	//---------------------
    // dark skin?
    if (Util::getSetting("showDarkSkin", true).toBool()){
        // As in the Qt 5 version: menus for the whole application, the rest
        // for the main window and its children (dialogs keep the main window
        // as parent). On the application it would also restyle every QLabel
        // (a QFrame) in the meteotable cells with the grey background.
        QString sheet = styleSheetDef;
        sheet.replace("%CHECKMARK%", ":/img/checkmark.png");    // built in
        app.setStyleSheet(menuStyleSheetDef);
        win->setStyleSheet(sheet);
    }
    win->show();
    //-------------------------------------------------------------------
    // Open file (command line parameter or last open)
    //-------------------------------------------------------------------
    // A. Degwerth [Cassidian] short modifications because the command line is parsed above
	if (openLatestGribFile) {
		QString filename = "";

		if (cmdLineArgs.size() > 1) {
			// find the last argument without "-"
			for(int i = 1; i < cmdLineArgs.size(); i++)
			{
				QString arg = cmdLineArgs[i];
				//qDebug() << "CommandLineArg: " << str;
				if (! arg.startsWith("-"))
				{
					filename = arg;
				}
			}
			if(! QFile::exists(filename)) {
				filename = "";
			}
		}
		
		if (filename == "") {
			filename = Util::getSetting("gribFileName", "").toString();
		}
		if (QFile::exists(filename))
		{
			win->openMeteoDataFile (filename);
		}

	}
    //====================================================
    // TODO implement manual selection of data folder if appData not found
    if ( ! foundAppData ){
        // implement folder selection dialog via mainwindow method
    }


    // -selftest / -check-* modes (CI), see SelfTest.h
    SelfTest::start(win);

    // Check for a new version once the window is up and idle (the lookup
    // runs off the main thread, see MainWindow::slotCheckForUpdates).
    // (not in the self-test: a "new version" message box would wait for a click)
    if (!SelfTest::active())
        QTimer::singleShot(1500, win, [win]() { win->checkUpdates(); });

    return QApplication::exec();
}
