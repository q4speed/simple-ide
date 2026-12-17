// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <memory>
namespace processes {
class Group {
    struct Native;
    std::unique_ptr<Native> native;

  public:
    Group();
    ~Group();
    void configure(QProcess &, int terminalSlave = -1, void *pseudoConsole = nullptr);
    QString started(QProcess &);
    bool alive() const;
    void terminate(QProcess &);
    void force(QProcess &);
    void forget();
};
} // namespace processes
