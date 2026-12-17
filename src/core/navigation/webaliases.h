// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace navigation {
// Read only literal aliases; never import or execute the project's Vite configuration.
QStringList viteConfigurationFiles(const QString &root);
QJsonObject staticViteAliases(const QString &root);
} // namespace navigation
