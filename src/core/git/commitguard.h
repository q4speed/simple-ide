// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitprocess.h"
namespace commitguard {
struct Guard {
    QString hooks, originalHooks, expectedHead, expectedRef, expectedTree, error;
    QString resultFile;
    QProcessEnvironment environment() const;
};
Guard prepare(const QString &root, const QString &directory, const QString &head, const QString &ref,
              const QString &tree);
} // namespace commitguard
