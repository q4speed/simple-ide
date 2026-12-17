// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectmenu.h"
#include "common/appearance.h"
#include "common/theme.h"
#include <QtTest>
#include <stdexcept>
void check(bool condition,const char* text){if(!condition)throw std::runtime_error(text);}
int main(int argc,char** argv){
    QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QCoreApplication::setOrganizationName("SimpleIDE.ProjectTests");QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    app.setStyle("Fusion");app.setPalette(theme::palette());app.setStyleSheet(theme::stylesheet());appearance::applyUiFont();
    try {
        auto a=temp.filePath("alpha/shared"),b=temp.filePath("beta/shared"),missing=temp.filePath("missing");QDir().mkpath(a);QDir().mkpath(b);a=recentprojects::normalized(a);b=recentprojects::normalized(b);
        recentprojects::remember(a);recentprojects::remember(b);recentprojects::remember(a+"/../shared/.");check(recentprojects::paths()==QStringList{a,b},"MRU order and path deduplication");
#ifndef Q_OS_WIN
        auto alias=temp.filePath("alias");if(QFile::link(a,alias)){recentprojects::remember(alias);check(recentprojects::paths()==QStringList{a,b},"canonical symlink deduplication");}
#endif
        recentprojects::remember(missing);check(recentprojects::paths().size()==2,"invalid project is not recorded");
        QSettings().setValue("projects/recent",QStringList{a,b,missing});
        QMainWindow owner;owner.resize(650,400);owner.show();auto open=new QAction("打开项目…",&owner),clone=new QAction("clone…",&owner);open->setShortcut(QKeySequence::Open);QPointer<QAction> shared=open;
        int opened=0,commands=0;QString selected;QObject::connect(open,&QAction::triggered,&owner,[&]{++commands;});
        ProjectMenu menu(&owner,{open,clone});menu.setCurrentProject(a);menu.openRequested=[&](QString path){++opened;selected=path;};
        auto popup=[&]{menu.popup(owner.mapToGlobal(QPoint(20,50)));QTest::qWait(75);};popup();
        QAction *other=nullptr,*unavailable=nullptr;for(auto action:menu.actions()){if(action->data().toString()==b)other=action;if(action->data().toString()==missing)unavailable=action;}
        check(other&&unavailable&&!unavailable->isEnabled(),"missing projects are visibly disabled");check(!opened&&recentprojects::paths().first()==a,"opening menu does not switch or reorder projects");
        if(argc>1)menu.grab().save(QString::fromLocal8Bit(argv[1]));
        menu.setActiveAction(other);QTest::keyClick(&menu,Qt::Key_Return);QTest::qWait(10);check(opened==1&&selected==b,"keyboard activates recent project");
        check(recentprojects::paths().first()==a,"selection alone does not record an unsuccessful/canceled switch");
        popup();check(shared&&menu.actions().contains(open)&&open->shortcut()==QKeySequence::Open,"rebuilding preserves shared commands and shortcuts");open->trigger();menu.close();check(commands==1,"open project reuses existing action");
        popup();for(auto action:menu.actions())if(action->text()=="清理失效记录"){action->trigger();break;}menu.close();check(!recentprojects::paths().contains(missing),"remove missing history");
        menu.setOpenProjects({a, b + "/."});
        popup();
        bool empty = false;
        for (auto action : menu.actions()) {
            check(action->text() != "已打开项目", "no open projects section");
            check(!action->data().isValid(), "open tabs are excluded from recent rows");
            empty |= action->text() == "暂无最近项目";
        }
        menu.close();
        check(empty, "all recent projects open shows empty state");
        menu.setOpenProjects({a});
        popup();
        int returned = 0;
        for (auto action : menu.actions())
            returned += action->data().toString() == b;
        menu.close();
        check(returned == 1, "closed project returns to recent menu once");
        recentprojects::clear(a);check(recentprojects::paths()==QStringList{a},"clear history preserves current project");
        for(int i=0;i<20;++i){auto path=temp.filePath("project-"+QString::number(i));QDir().mkpath(path);recentprojects::remember(path);}check(recentprojects::paths().size()==recentprojects::limit&&recentprojects::paths().first().endsWith("project-19"),"bounded recent projects");
        check(QSettings().value("projects/recent").toStringList()==recentprojects::paths(),"history persisted in settings");return 0;
    }catch(const std::exception& error){qCritical()<<error.what();return 1;}
}
