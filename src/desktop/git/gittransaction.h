// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/backgroundwait.h"
#include "commitmodel.h"
#include "gitui.h"

namespace gitui {
// Prepare and verify on the worker. Only the interactive command runs on the UI thread.
// Return dispatch separately: a completed command may still need post-operation checks.
template <class Work> auto transaction(QWidget *parent, QString root, QString title, Work work) {
    QPointer<QWidget> owner(parent);
    return background::wait(
        parent, title,
        [owner, root, title, work](auto cancel) {
            bool dispatched = false;
            commitmodel::Runner run = [&](const auto &args, const auto &env, const auto &input) {
                gitprocess::Result result{-1, {}, "操作已取消", processes::Failure::Canceled};
                QMetaObject::invokeMethod(
                    qApp,
                    [&] {
                        if (owner && !cancel->load()) {
                            dispatched = true;
                            result = runOperation(owner, root, title, args, env, input);
                        }
                    },
                    Qt::BlockingQueuedConnection);
                return result;
            };
            auto outcome = work(run);
            return std::make_pair(std::move(outcome), dispatched);
        },
        false);
}
} // namespace gitui
