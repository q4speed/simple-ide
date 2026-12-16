// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "logmodel.h"
#include <QtWidgets>
namespace gitlogui {
QMenu *contextMenu(QWidget *, const QString &root, const gitlog::Commit &, const QString &head,
                   bool reverting, std::function<bool(QString)> beforeChange = {},
                   std::function<void()> changed = {});
}
