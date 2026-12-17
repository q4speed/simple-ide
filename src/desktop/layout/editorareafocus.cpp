// SPDX-License-Identifier: GPL-3.0-only
#include "editorareafocus.h"
#include "layoutstate.h"
EditorAreaFocus::EditorAreaFocus(QMainWindow *owner, QList<QWidget *> views) : QObject(owner), window(owner) {
    setObjectName("editorAreaFocus");
    for (auto view : views)
        if (view) {
            panels.append({view, false});
            view->installEventFilter(this);
        }
}
void EditorAreaFocus::toggle() {
    if (maximized) {
        restore();
        return;
    }
    if (!window)
        return;
    ++transition;
    changing = true;
    maximized = true;
    splits.clear();
    held.clear();
    QSet<QSplitter *> outer;
    for (const auto &panel : panels)
        if (panel.view)
            for (auto parent = panel.view->parentWidget(); parent && parent != window;
                 parent = parent->parentWidget())
                if (auto split = qobject_cast<QSplitter *>(parent);
                    split && split->property("layoutStateBound").toBool())
                    outer.insert(split);
    // Inner editor splits stay interactive and keep saving intentional user drags.
    for (auto view : outer) {
        splits.append({view, view->saveState()});
        held.append(view);
    }
    for (auto dock : window->findChildren<QDockWidget *>())
        held.append(dock);
    for (auto view : held)
        if (view)
            layoutstate::setSuspended(view, true);
    for (auto &panel : panels)
        if (panel.view) {
            panel.visible = !panel.view->isHidden();
            panel.view->hide();
        }
    changing = false;
    if (changed)
        changed(true);
}
void EditorAreaFocus::restore(QWidget *reveal) {
    if (!maximized)
        return;
    const auto version = ++transition;
    changing = true;
    maximized = false;
    for (const auto &panel : panels)
        if (panel.view)
            panel.view->setVisible(panel.visible || panel.view == reveal);
    for (const auto &split : splits)
        if (split.view)
            split.view->restoreState(split.state);
    // Keep queued show/resize work out of the user's saved layout as well.
    QTimer::singleShot(0, this, [this, version] {
        if (maximized || transition != version)
            return;
        for (auto view : held)
            if (view)
                layoutstate::setSuspended(view, false);
        held.clear();
        splits.clear();
    });
    changing = false;
    if (changed)
        changed(false);
}
bool EditorAreaFocus::eventFilter(QObject *object, QEvent *event) {
    // An explicit request to open a tool window also exits editor-only mode.
    if (maximized && !changing && event->type() == QEvent::Show)
        restore(qobject_cast<QWidget *>(object));
    return false;
}
