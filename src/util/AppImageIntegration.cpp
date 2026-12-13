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

#include "AppImageIntegration.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#ifdef Q_OS_UNIX
#include <utime.h>
#endif

// Desktop integration of the AppImage: a launcher in the user's menu, so
// GNOME shows XyGrib's name and icon for its window (app id
// org.opengribs.XyGrib, from the organisation domain) and it can be started
// and pinned from the dock. Written only when it is missing or points at
// another file (the AppImage was moved or replaced), not on every start.
// Exec= argument for path, or empty if path has characters that need the
// desktop entry's double escaping (", `, $, \), which we do not attempt.
static QString desktopExecQuote(const QString &path)
{
    for (QChar c : QStringLiteral("\"`$\\"))
        if (path.contains(c))
            return QString();
    QString q = path;
    q.replace("%", "%%");
    return "\"" + q + "\"";
}

void AppImageIntegration::run()
{
    const QString appimage = qEnvironmentVariable("APPIMAGE");
    const QString appdir = qEnvironmentVariable("APPDIR");
    if (appimage.isEmpty() || appdir.isEmpty())
        return;
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString apps = data + "/applications";
    const QString target = apps + "/org.opengribs.XyGrib.desktop";
    const QString quoted = desktopExecQuote(appimage);
    if (quoted.isEmpty())
        return;
    const QString execLine = "Exec=" + quoted + " %f";

    const QString icons = data + "/icons/hicolor";
    const QStringList sizes = {"32x32", "48x48", "64x64", "128x128", "256x256"};
    bool iconsPresent = true;
    for (const QString &size : sizes)
        iconsPresent = iconsPresent && QFile::exists(icons + "/" + size + "/apps/xygrib-sun.png");

    // GNOME Shell (like GTK) rescans an icon theme folder only when the
    // folder's own modification time changes, not when files are added to
    // its size subfolders. If hicolor already existed when the icons were
    // copied (it usually does), the running shell never sees them and the
    // dock shows a generic icon. Touch it whenever our icons are newer.
    auto refreshIconTheme = [&icons]() {
#ifdef Q_OS_UNIX
        ::utime(QFile::encodeName(icons).constData(), nullptr);
#endif
    };

    QFile current(target);
    if (iconsPresent && current.open(QIODevice::ReadOnly)
            && QString::fromUtf8(current.readAll()).split('\n').contains(execLine)) {
        const QDateTime iconTime = QFileInfo(icons + "/48x48/apps/xygrib-sun.png").lastModified();
        if (QFileInfo(icons).lastModified() < iconTime)
            refreshIconTheme();
        return;                                 // launcher up to date
    }
    current.close();

    QFile tmpl(appdir + "/usr/share/applications/org.opengribs.XyGrib.desktop");
    if (!tmpl.open(QIODevice::ReadOnly))
        return;
    QStringList out;
    for (const QString &line : QString::fromUtf8(tmpl.readAll()).split('\n')) {
        if (line.startsWith("Exec=") || line.startsWith("TryExec=")
                || line.startsWith("StartupWMClass="))
            continue;
        out << line;
        if (line == "[Desktop Entry]")
            out << execLine << "TryExec=" + appimage
                << "StartupWMClass=org.opengribs.XyGrib";
    }
    QDir().mkpath(apps);
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(out.join('\n').toUtf8());
    if (!f.commit())
        return;

    // Icons for Icon=xygrib-sun
    for (const QString &size : sizes) {
        const QString dir = icons + "/" + size + "/apps";
        QDir().mkpath(dir);
        QFile::remove(dir + "/xygrib-sun.png");
        QFile::copy(appdir + "/usr/share/icons/hicolor/" + size + "/apps/xygrib.png",
                    dir + "/xygrib-sun.png");
    }
    // Also makes GNOME ignore an icon cache that earlier test builds left in
    // hicolor (gtk-update-icon-cache), which would hide the new icons.
    refreshIconTheme();
    // Earlier test builds left a launcher that cannot start (Exec=XyGrib).
    QFile old(apps + "/xygrib.desktop");
    if (old.open(QIODevice::ReadOnly)
            && QString::fromUtf8(old.readAll()).split('\n').contains("Exec=XyGrib")) {
        old.close();
        old.remove();
    }
}
