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

#include "WaylandDialogs.h"
#include <QTimer>
#include <QPointer>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QGuiApplication>
#include <QWidget>

static WaylandDialogs *gInstance = nullptr;

//---------------------------------------------------------------------
void WaylandDialogs::install()
{
    if (gInstance || !qApp)
        return;
    if (!QGuiApplication::platformName().startsWith("wayland"))
        return;
    if (qEnvironmentVariableIntValue("XYGRIB_NATIVE_MODAL_DIALOGS") == 1)
        return;
    gInstance = new WaylandDialogs(qApp);
    qApp->installEventFilter(gInstance);
}

WaylandDialogs *WaylandDialogs::instance()
{
    return gInstance;
}

WaylandDialogs::WaylandDialogs(QObject *parent)
    : QObject(parent)
{
}

//---------------------------------------------------------------------
QWidget *WaylandDialogs::modalDialog() const
{
    for (int i = stack.size() - 1; i >= 0; i--)
        if (stack[i].dialog)
            return stack[i].dialog;
    return nullptr;
}

void WaylandDialogs::prune()
{
    for (int i = stack.size() - 1; i >= 0; i--)
        if (!stack[i].dialog)
            stack.removeAt(i);
}

//---------------------------------------------------------------------
// A top-level dialog that Qt is about to show as modal.
bool WaylandDialogs::isModalDialog(QWidget *w)
{
    return w && w->isWindow()
        && (qobject_cast<QDialog *>(w) || w->windowType() == Qt::Dialog)
        && w->testAttribute(Qt::WA_ShowModal);
}

// Whether obj belongs to dialog: the dialog itself, its child widgets,
// and windows opened from it (combo box popups, menus, nested dialogs).
bool WaylandDialogs::isInside(QObject *obj, QWidget *dialog)
{
    if (QAction *a = qobject_cast<QAction *>(obj)) {
        for (QObject *o : a->associatedObjects())
            if (isInside(o, dialog))
                return true;
        return isInside(a->parent(), dialog);
    }
    for (QObject *o = obj; o; o = o->parent())
        if (o == dialog)
            return true;
    return false;
}

bool WaylandDialogs::blocks(QObject *receiver) const
{
    QWidget *dialog = modalDialog();
    if (!dialog || !dialog->isVisible())
        return false;
    // Input reaches the platform window (QWindow) first, then Qt passes it
    // on to the widget under the mouse or with the focus. Decide there: the
    // QWindow is not a child of its widget, so it would look "outside".
    if (receiver && receiver->isWindowType())
        return false;
    if (isInside(receiver, dialog))
        return false;
    // Popups and tooltips: while a modal dialog is open they can only have
    // been opened from it (input elsewhere is dropped), but they often have
    // no parent: a line edit's completion list (QCompleter) is a parentless
    // popup, and while it is shown Qt sends every key to it. Blocking it
    // made typing a file name in QFileDialog impossible.
    if (QWidget *w = qobject_cast<QWidget *>(receiver)) {
        const Qt::WindowType type = w->window()->windowType();
        if (type == Qt::Popup || type == Qt::ToolTip)
            return false;
    }
    return true;
}

//---------------------------------------------------------------------
bool WaylandDialogs::eventFilter(QObject *obj, QEvent *ev)
{
    switch (ev->type()) {
    case QEvent::Show: {
        // Sent just before the platform window is shown: the last moment
        // to keep the modality away from the compositor.
        QWidget *w = qobject_cast<QWidget *>(obj);
        if (isModalDialog(w)) {
            prune();
            stack.append({ w, int(w->windowModality()),
                           w->testAttribute(Qt::WA_SetWindowModality) });
            w->setAttribute(Qt::WA_ShowModal, false);   // window becomes NonModal
        }
        break;
    }
    case QEvent::Hide: {
        QWidget *w = qobject_cast<QWidget *>(obj);
        for (int i = stack.size() - 1; i >= 0; i--) {
            if (stack[i].dialog == w) {
                // Restore the modality for the next show (setModal(true)
                // dialogs; exec() resets it itself afterwards).
                const auto m = Qt::WindowModality(stack[i].modality);
                const bool explicitModality = stack[i].explicitModality;
                stack.removeAt(i);
                w->setWindowModality(m);
                w->setAttribute(Qt::WA_SetWindowModality, explicitModality);
                // Give the focus back to the dialog underneath, but only
                // once this event is over and only if it is still open and
                // not focused already. On Wayland activateWindow() asks the
                // compositor for an activation token; GNOME shows the busy
                // cursor until it is used, for up to 15 s. After a GRIB
                // download the save dialog and the download dialog close at
                // once, and the activation of the closing dialog was never
                // used: busy cursor after loading the file.
                if (QWidget *next = modalDialog()) {
                    QPointer<QWidget> pn(next);
                    QTimer::singleShot(0, next, [pn]() {
                        if (pn && pn->isVisible() && !pn->isActiveWindow())
                            pn->activateWindow();
                    });
                }
                break;
            }
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
        if (blocks(obj)) {
            // Like a blocked window under native modality: give the
            // dialog the focus back instead.
            if (QWidget *dialog = modalDialog()) {
                dialog->raise();
                dialog->activateWindow();
            }
            return true;
        }
        break;
    case QEvent::MouseButtonRelease:
    case QEvent::Wheel:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::Shortcut:
    case QEvent::ShortcutOverride:
    case QEvent::ContextMenu:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop:
        if (blocks(obj))
            return true;
        break;
    case QEvent::Close:
        // The compositor's close button on a blocked window (the main
        // window behind an open dialog) must not close it.
        if (obj->isWidgetType() && static_cast<QWidget *>(obj)->isWindow()
                && blocks(obj)) {
            ev->ignore();
            return true;
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(obj, ev);
}
