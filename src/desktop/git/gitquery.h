// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/backgroundwait.h"
#include "gitprocess.h"
namespace gitui {
inline gitprocess::Result query(QString root, QStringList args, const QProcessEnvironment &env = {},
                                const QByteArray &input = {}) {
    if (QThread::currentThread() != qApp->thread())
        return gitprocess::execute(root, args, env, input);
    return background::wait(QApplication::activeWindow(), "正在读取 Git…",
                            [root, args, env, input](processes::Cancellation token) {
                                return gitprocess::execute(root, args, env, input, token);
                            });
}
} // namespace gitui
