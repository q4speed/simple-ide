// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "commitmodel.h"
namespace historyactions {
enum class Action { Undo, Revert, ContinueRevert, AbortRevert };
struct Plan {
    QString root, oid, head, reference, tree, error;
    QStringList parents;
    Action action = Action::Undo;
};
struct Result {
    bool changed = false;
    QString error;
};
Plan prepare(const QString &, const QString &oid, Action, processes::Cancellation = {});
Result execute(const Plan &, int mainline, const commitmodel::Runner &);
} // namespace historyactions
