// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QPlainTextEdit>
#include <QUrl>
#include <functional>

// Plain-text, bounded console output with incremental URL highlighting.
class LogView : public QPlainTextEdit {
  public:
    explicit LogView(QWidget *parent = nullptr);
    std::function<void(QString)> lineClicked;
    std::function<void(QUrl)> linkActivated;

  protected:
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;

  private:
    QUrl urlAt(QPoint) const;
    QPoint pressedPosition;
    QUrl pressedUrl;
};

// Editable stdin tail in the same surface as immutable process output.
class ProcessLogView final : public LogView {
  public:
    explicit ProcessLogView(QWidget *parent = nullptr);
    void appendOutput(const QString &);
    void finishInput();
    void clearOutput();
    std::function<void(QString)> inputSubmitted;

  protected:
    void keyPressEvent(QKeyEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    void insertFromMimeData(const QMimeData *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

  private:
    int inputStart = 0;
    bool accepting = true;
    void prepareInput();
};
