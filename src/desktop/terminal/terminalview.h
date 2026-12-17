// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ptysession.h"
#include <QtWidgets>
#include <memory>
class TerminalView final : public QAbstractScrollArea {
    Q_OBJECT
    struct Impl;
    std::unique_ptr<Impl> impl;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery) const override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool event(QEvent *) override;
    bool focusNextPrevChild(bool) override { return false; }

  public:
    explicit TerminalView(QWidget *parent = nullptr);
    ~TerminalView() override;
    void start(QString program, QStringList arguments, QString cwd, QProcessEnvironment environment);
    void applyFont();
    void receive(const QByteArray &);
    QString screenText() const;
    QString selectedText() const;
    terminals::Session *session() const;
    std::function<void()> closeRequested;
  signals:
    void error(QString);
    void ended(int);
    void inputGenerated(QByteArray);
};
