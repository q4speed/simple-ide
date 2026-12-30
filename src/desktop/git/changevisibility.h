// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "commitmodel.h"

namespace gitui {
// Accept both raw Git paths (QByteArray) and decoded project paths (QString).
inline bool offerUntracked(const auto &path) {
    return path != ".gitkeep" && !path.endsWith("/.gitkeep");
}

inline commitmodel::State readVisibleChanges(const QString &root) {
    auto state = commitmodel::readState(root);
    state.files.removeIf([](const commitmodel::File &file) {
        return file.index == '?' && !offerUntracked(file.path);
    });
    return state;
}
} // namespace gitui
