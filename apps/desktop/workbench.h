// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
namespace workbench {
struct SettingsPage {
    QString title;
    using Save = std::function<bool()>;
    std::function<Save(QFormLayout &)> build;
};
void applyStyle(QApplication &);
void settings(QWidget *, SettingsPage, std::function<void(int)> applyFont);
} // namespace workbench
