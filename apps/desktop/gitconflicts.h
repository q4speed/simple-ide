// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "commitmodel.h"
class QWidget;
namespace gitui {
void resolveConflicts(QWidget *, commitmodel::State);
}
