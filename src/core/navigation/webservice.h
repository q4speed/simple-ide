// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "lspclient.h"
namespace navigation {
// Resolve the shared JS/TS/Vue backend's SDK and plugin without changing project files.
void configureWebService(Server &, const QString &root);
} // namespace navigation
