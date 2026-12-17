// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
namespace gitprocess {
using Result = processes::Result;
Result execute(QString root, QStringList args, const QProcessEnvironment &overrides = {},
               const QByteArray &input = {}, processes::Cancellation cancel = {});
} // namespace gitprocess
