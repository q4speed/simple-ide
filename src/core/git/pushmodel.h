// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "logmodel.h"
namespace gitpush {
struct Selection {
    QString root, branch, remote, target;
    bool upstream = false;
    bool preferTracking = false;
};
struct Plan {
    Selection selection;
    QString sourceOid, targetOid, pushUrl, error, trackingRef, trackingOid;
    QStringList fetchSpecs;
    QList<gitlog::Commit> commits;
    QList<gitlog::File> files;
    int count = 0;
    bool fromTracking = false;
};
Plan prepare(const Selection &, processes::Cancellation = {});
QString validate(const Plan &, processes::Cancellation = {});
QStringList arguments(const Plan &);
// Local bookkeeping after a successful fixed-URL push. Errors are warnings; push already succeeded.
QString recordSuccess(const Plan &, processes::Cancellation = {});
} // namespace gitpush
