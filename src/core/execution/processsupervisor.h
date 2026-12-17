// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace processes {
// GUI/event-loop processes outlive their views until the owned process group is reaped.
QProcess *create(QObject *owner);
QProcess *createTerminal(QObject *owner, int terminalSlave = -1, void *pseudoConsole = nullptr);
void stop(QProcess *, int graceMs = 900, bool sendTerminate = true);
bool active(const QProcess *);
void shutdown();
} // namespace processes
