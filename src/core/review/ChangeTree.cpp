// SPDX-License-Identifier: GPL-3.0-only
#include "review/ChangeTree.h"

namespace ide::review {
void ChangeTree::adjustAncestors(const std::string& path, Change status, bool insert) {
    auto end = path.size();
    while (end > 0) {
        const auto slash = path.rfind('/', end - 1);
        end = slash == std::string::npos ? 0 : slash;
        auto directory = path.substr(0, end);
        auto& counts = directories_[directory];
        auto adjust = [insert](std::size_t& value) {
            if (insert) ++value;
            else --value;
        };
        if (status != Change::added) adjust(counts.baseline);
        if (status != Change::removed) adjust(counts.current);
        if (status != Change::unchanged) adjust(counts.changed);
        if (counts.baseline == 0 && counts.current == 0) directories_.erase(directory);
    }
}

void ChangeTree::setFile(std::string path, Change status) {
    auto it = files_.find(path);
    if (it != files_.end()) {
        if (it->second == status) return;
        adjustAncestors(path, it->second, false);
    }
    files_[path] = status;
    adjustAncestors(path, status, true);
}

void ChangeTree::forgetFile(const std::string& path) {
    auto it = files_.find(path);
    if (it == files_.end()) return;
    adjustAncestors(path, it->second, false);
    files_.erase(it);
}

Change ChangeTree::directoryStatus(const std::string& path) const {
    const auto it = directories_.find(path);
    if (it == directories_.end() || it->second.changed == 0) return Change::unchanged;
    if (it->second.baseline == 0) return Change::added;
    if (it->second.current == 0) return Change::removed;
    return Change::modified;
}
}
