// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "configstore.h"
#include <QtWidgets>
struct RunConfigurationResult {
    bool saved = false;
    QString selected;
};
RunConfigurationResult editRunConfigurations(QWidget *, const QString &root, const launches::Registry &,
                                             QString selected = {}, std::optional<launches::Config> add = {});
