// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include "gitprocess.h"
#include "settings/workbench.h"

namespace gitui {
gitprocess::Result runOperation(QWidget*,const QString& root,const QString& title,const QStringList& args,const QProcessEnvironment& overrides={},const QByteArray& input={});
workbench::SettingsPage settingsPage(QString root);
void commit(QWidget *parent, const QString &root);
bool pull(QWidget *parent, const QString &root);
QString clone(QWidget *parent);
} // namespace gitui
