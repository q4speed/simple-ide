// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <memory>
class GitLogPanel final : public QWidget {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit GitLogPanel(QString root, QString path = {}, QWidget *parent = nullptr);
    ~GitLogPanel() override;
    std::function<void(QString)> openFile;
    std::function<void(QString path, QString parent, QString oid)> openRevisionDiff;
    std::function<bool(QString)> beforeChange;
    std::function<void()> repositoryChanged;
    void refresh();
    const QString &scopePath() const;
    void setPath(const QString &);
};
