// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitprocess.h"
#include <memory>
namespace commitmodel {
enum class Source { WorkingTree, Index };
struct File {
    QString path;
    char index = ' ', work = ' ';
    bool conflicted() const {
        return index == 'U' || work == 'U' || (index == 'A' && work == 'A') || (index == 'D' && work == 'D');
    }
    bool staged() const { return index != ' ' && index != '?'; }
};
struct State {
    QList<File> files;
    QString head, branch, author, lastAuthor, lastMessage, operation, error;
    QString repositoryRoot;
    QStringList conflicts, stagedPaths;
    QByteArray operationSnapshot;
    bool pending() const { return !operation.isEmpty() || !conflicts.isEmpty(); }
};
State readState(const QString &root);
struct Plan {
    QString root, head, reference, indexTree, tree, signature, operation, error;
    Source source;
    QStringList paths;
    std::shared_ptr<QTemporaryDir> storage;
    bool hasChanges = false;
    QProcessEnvironment environment() const;
};
using PlanPtr = std::shared_ptr<Plan>;
PlanPtr prepare(const QString &root, QStringList paths, Source source);
struct Validated {
    PlanPtr plan;
    QString error;
};
Validated validate(PlanPtr plan);
struct Options {
    bool amend = false, signoff = false;
    QString author;
};
struct Outcome {
    bool committed = false;
    QString head, error, warning;
};
using Runner =
    std::function<gitprocess::Result(const QStringList &, const QProcessEnvironment &, const QByteArray &)>;
Outcome commit(const Validated &, const QString &message, const Options &, const Runner &);
struct Preview {
    QString before, after, notice, error;
    bool text = false;
};
Preview previewTrees(const QString &root, const QString &beforeTree, const QString &afterTree,
                     const QString &path);
Preview preview(PlanPtr plan, const QString &path);
} // namespace commitmodel
