// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>

// Transient editor-only layout. Ownership, processes and persistent layout remain unchanged.
class EditorAreaFocus final : public QObject {
    struct Panel {
        QPointer<QWidget> view;
        bool visible = false;
    };
    struct Split {
        QPointer<QSplitter> view;
        QByteArray state;
    };
    QPointer<QMainWindow> window;
    QList<Panel> panels;
    QList<Split> splits;
    QList<QPointer<QWidget>> held;
    bool maximized = false, changing = false;
    quint64 transition = 0;
    void restore(QWidget *reveal);
    bool eventFilter(QObject *, QEvent *) override;

  public:
    EditorAreaFocus(QMainWindow *, QList<QWidget *>);
    bool isMaximized() const { return maximized; }
    void toggle();
    void restore() { restore(nullptr); }
    std::function<void(bool)> changed;
};
