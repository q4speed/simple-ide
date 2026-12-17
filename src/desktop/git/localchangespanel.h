// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <memory>
class LocalChangesPanel final : public QWidget {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit LocalChangesPanel(QString root, QWidget *parent = nullptr);
    ~LocalChangesPanel() override;
    void refresh();
    std::function<void(QString)> openFile;
    std::function<void()> commitRequested;
};
