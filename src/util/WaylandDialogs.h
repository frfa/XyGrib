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

#ifndef WAYLANDDIALOGS_H
#define WAYLANDDIALOGS_H

#include <QObject>
#include <QPointer>
#include <QList>

class QDialog;
class QWidget;

//======================================================================
// Movable modal dialogs on Wayland.
//
// GNOME attaches a modal dialog to its parent window (mutter's
// "attach-modal-dialogs"): it is drawn glued to the parent and cannot be
// dragged on its own. Qt announces modality to the compositor
// (xdg_dialog_v1.set_modal) from the window's modality when it is shown.
//
// This filter keeps every dialog a transient child of its parent (so it
// stays above it and is placed over it by the compositor) but shows modal
// dialogs to the compositor as ordinary, movable dialogs, and provides
// the modality itself: while such a dialog is open, user input to every
// other window of the application is dropped and that window hands focus
// back to the dialog. exec(), open() and setModal(true)+show() all work
// unchanged, for our dialogs and for Qt's own (QMessageBox, QInputDialog,
// non-native QFileDialog, ...).
//
// Installed only on Wayland. XYGRIB_NATIVE_MODAL_DIALOGS=1 turns it off
// (GNOME's attached modal dialogs).
//======================================================================
class WaylandDialogs : public QObject
{
    Q_OBJECT
    public:
        // Installs the filter on the application when running on Wayland.
        static void install();
        // The filter, or nullptr when not installed.
        static WaylandDialogs *instance();
        // The dialog that currently holds the modality, or nullptr.
        QWidget *modalDialog() const;
        // True when user input to receiver is dropped right now.
        bool blocks(QObject *receiver) const;

    protected:
        bool eventFilter(QObject *obj, QEvent *ev) override;

    private:
        explicit WaylandDialogs(QObject *parent);
        static bool isModalDialog(QWidget *w);
        static bool isInside(QObject *obj, QWidget *dialog);
        struct Entry {
            QPointer<QWidget> dialog;
            int modality;   // Qt::WindowModality to restore on hide
            bool explicitModality;  // Qt::WA_SetWindowModality to restore
        };
        QList<Entry> stack;  // nested modal dialogs, innermost last
        void prune();
};

#endif
