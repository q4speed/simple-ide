// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace terminals {
struct Shell {
    QString name, program;
    QStringList arguments;
};
QList<Shell> shells();
Shell preferred();
} // namespace terminals
