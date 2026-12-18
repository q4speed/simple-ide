// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "blame.h"
#include "latesttask.h"
#include <Qsci/qsciscintilla.h>
#include <QtWidgets>

class BlameGutter final : public QObject {
    static constexpr int margin = 4;
    QsciScintilla *code;
    QTimer timer;
    struct Query { QString root, path, text; };
    LatestTask<Query, gitblame::Result> *task;
    QList<gitblame::Line> lines;
    QString root, path;
    void display(gitblame::Result result);
    void details(int line);

  public:
    QAction *action;
    explicit BlameGutter(QsciScintilla *code);
    void refresh(QString root, QString path);
};
