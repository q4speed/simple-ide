// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitprocess.h"
namespace gitlog {
struct Ref {
    QString name, value, group;
};
enum class Publication { Unknown, LocalOnly, RemoteKnown };
struct Commit {
    QString oid, parents, author, date, refs, subject;
    Publication publication = Publication::Unknown;
};
struct Query {
    QString root, ref, path;
    int limit = 200; // Page size; not a total history limit.
    int offset = 0;
    QStringList tips; // Pinned revisions returned by the first page.
};
struct Log {
    QList<Commit> commits;
    QList<Ref> refs;
    QStringList tips;
    QString error, head, publicationError;
    bool reverting = false;
    bool more = false;
};
struct File {
    QString path;
    char status = 'M';
};
struct Detail {
    QString oid, parent, message, error;
    QList<File> files;
};
Log read(const Query &, processes::Cancellation = {});
Detail detail(const QString &root, const QString &oid, processes::Cancellation = {});

} // namespace gitlog
