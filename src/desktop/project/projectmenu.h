// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
namespace recentprojects {
inline constexpr int limit=15;
QString normalized(const QString&);
bool same(const QString&,const QString&);
QStringList paths();
void remember(const QString&);
void clear(const QString& current);
void removeMissing();
QIcon icon(const QString&);
}
class ProjectMenu final:public QMenu {
    QString current;QStringList opened;
    QList<QAction*> commands;
    void rebuild();
public:
    explicit ProjectMenu(QWidget* parent,QList<QAction*> commands);
    void setCurrentProject(const QString& path){current=path;}
    void setOpenProjects(const QStringList& paths){opened=paths;}
    std::function<void(QString)> openRequested;
};
