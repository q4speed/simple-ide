// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
namespace plugins {
struct Command {
    QString id, title, directory, program, entry;
};
class Registry {
    QList<Command> commands_;
    QStringList attempted, errors;
    bool initialized = false;
    quint64 version = 0;

  public:
    QStringList reload(const QStringList &, bool force = false);
    const QList<Command> &commands() const { return commands_; }
    quint64 generation() const { return version; }
    void retainDirectories(const QStringList &);
};
Registry &registry();
QStringList reload(bool force = false);
processes::Result invoke(const Command &, QString selection, processes::Cancellation);
struct Reply {
    QString message, error;
};
Reply response(const processes::Result &);
} // namespace plugins
