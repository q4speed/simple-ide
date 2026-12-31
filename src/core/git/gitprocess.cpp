// SPDX-License-Identifier: GPL-3.0-only
#include "gitprocess.h"
namespace gitprocess {
Result execute(QString root, QStringList args, const QProcessEnvironment &overrides, const QByteArray &input,
               processes::Cancellation cancel) {
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto &key : overrides.keys())
        env.insert(key, overrides.value(key));
    env.insert("GIT_TERMINAL_PROMPT", "0");
    processes::Request request{"git", args, root, env, input};
    // Remote authentication and handshakes can outlast a local Git query.
    request.timeoutMs = args.value(0) == "ls-remote" ? 30000 : 8000;
    return processes::run(request, std::move(cancel));
}
} // namespace gitprocess
