// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "textpreview.h"
#include <QTimer>

class QSplitter;
namespace previews {
class Host final : public QWidget {
    QSplitter *split = nullptr;
    TextPreview *viewer = nullptr;
    QString path, id;
    QTimer timer;
    bool dirty = true;
    int mode = 0;
    void refresh();

  public:
    Host();
    QWidget *const source;
    bool available() const { return viewer != nullptr; }
    int currentMode() const { return mode; }
    void bind(const QString &file);
    void setMode(int value, bool remember = true);
    void changed();
    void activateLink(int sourceLine);
    std::function<void(QString, QString)> openReference;
    void applyFont();
    void syncFromSource(double line);
    std::optional<double> sourceLine();
    std::function<void(const SourceLinks &)> updateLinks;
    std::function<QString()> read;
    std::function<void(int)> jumpToLine;
    std::function<void(QString)> openLocal;
    std::function<void(bool)> requestSync;
};
} // namespace previews
