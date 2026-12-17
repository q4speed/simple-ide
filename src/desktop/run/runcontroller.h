// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "launchtypes.h"
#include <QtWidgets>
class RunController final : public QObject {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit RunController(QWidget *owner);
    ~RunController() override;
    QWidget *selector() const;
    void setProject(QString root);
    void setCurrentFile(QString path, QString firstLine = {});
    void renamed(const QString &before, const QString &after);
    void run(bool debug = false);
    void edit();
    bool canDebug() const;
    bool canRun() const;
    QString selectedId() const;
    void refreshProviders();
    std::function<void()> stateChanged;
    void entry(const launches::Entry &, launches::EntryAction action);
    std::function<bool()> beforeRun;
    std::function<void(const launches::Config &, const launches::Plan &)> execute;
};
