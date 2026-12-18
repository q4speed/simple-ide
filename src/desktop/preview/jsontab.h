// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <optional>

namespace previews {
class JsonPreview;
class JsonComparison;
class JsonTab final : public QWidget {
    QPlainTextEdit *input, *formatted;
    JsonPreview *preview;
    JsonComparison *comparison;
    QStackedWidget *pages;
    QLabel *notice;
    QAction *treeMode, *textMode, *compareMode;
    QTimer debounce;
    std::function<void(QString)> read;
    std::function<void()> cancelRead;
    void loadFile(const QString &text);
    void chooseFile();
    void openPath(const QString &path);
    void showInput();
    void showTree();
    void paste();
    void replace(const QString &text);
    QString droppedFile(const QDropEvent *) const;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  public:
    JsonTab();
    std::function<void(std::optional<QString>)> newTab;
    std::function<QString(const QDropEvent *)> projectFile;
    std::function<std::optional<QString>(const QString &)> draft;
    void present(std::optional<QString> snapshot = {});
    void applyFont();
    void find();
};
} // namespace previews
