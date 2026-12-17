// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "launchtypes.h"
#include <Qsci/qsciscintilla.h>
class RunGutter final : public QObject {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit RunGutter(QsciScintilla *);
    ~RunGutter() override;
    void setFile(QString);
    std::function<void(launches::Entry, launches::EntryAction)> activate;
};
