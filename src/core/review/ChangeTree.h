// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <map>
#include <string>

namespace ide::review {
enum class Change { unchanged, added, modified, removed };

// Counts describe all indexed descendant files, including unchanged ones.
struct Counts {
    std::size_t baseline = 0;
    std::size_t current = 0;
    std::size_t changed = 0;
};

// Workspace-relative paths use '/' on both platforms.
class ChangeTree {
public:
    void setFile(std::string path, Change status);
    void forgetFile(const std::string& path);
    Change directoryStatus(const std::string& path) const;

private:
    void adjustAncestors(const std::string& path, Change status, bool insert);
    std::map<std::string, Change> files_;
    std::map<std::string, Counts> directories_;
};
}
