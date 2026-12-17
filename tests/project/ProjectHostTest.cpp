// SPDX-License-Identifier: GPL-3.0-only
#include "project/projecthost.h"
#include "project/projectmenu.h"
#include "common/theme.h"
#include <QtTest>
#include <stdexcept>
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Fixture {QMainWindow* view;QPlainTextEdit* editor;QProcess* process;int saves=0,stops=0;bool allowClose=true;};
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QCoreApplication::setOrganizationName("SimpleIDE.HostTests");QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());app.setPalette(theme::palette());app.setStyleSheet(theme::stylesheet());
    try {
        auto a=temp.filePath("alpha/shared"),b=temp.filePath("beta/shared");QDir().mkpath(a);QDir().mkpath(b);a=recentprojects::normalized(a);b=recentprojects::normalized(b);
        QHash<QString,std::shared_ptr<Fixture>> fixtures;int created=0;
        auto factory=[&](const QString& path,QWidget* parent){++created;auto f=std::make_shared<Fixture>();fixtures[path]=f;f->view=new QMainWindow(parent,Qt::Widget);f->view->setWindowTitle(path);f->editor=new QPlainTextEdit;f->editor->setPlainText("original "+path);f->view->setCentralWidget(f->editor);f->view->setFocusProxy(f->editor);f->process=new QProcess(f->view);
            auto menu=f->view->menuBar()->addMenu("文件");auto save=menu->addAction("save "+path);save->setShortcut(QKeySequence::Save);f->view->addAction(save);QObject::connect(save,&QAction::triggered,f->view,[f]{++f->saves;});
            return ProjectHost::Page{f->view,f->view->menuBar(),[f]{return f->allowClose;},[f]{++f->stops;if(f->process->state()!=QProcess::NotRunning){f->process->kill();f->process->waitForFinished(1000);}},[f](bool active,const QStringList&){f->view->setProperty("active",active);}};
        };
        ProjectHost host(factory);host.show();host.activateWindow();host.raise();host.openProject(a);QTest::qWait(100);auto first=fixtures[a];first->editor->setFocus();first->editor->setPlainText("unsaved A");first->editor->document()->setModified(true);auto cursor=first->editor->textCursor();cursor.setPosition(3);first->editor->setTextCursor(cursor);
#ifdef Q_OS_WIN
        first->process->start("ping",{"-n","10","127.0.0.1"});
#else
        first->process->start("/bin/sleep",{"10"});
#endif
        check(first->process->waitForStarted(1000),"background process starts");host.openProject(b);QTest::qWait(50);auto second=fixtures[b];second->editor->setFocus();second->editor->setPlainText("unsaved B");second->editor->document()->setModified(true);
        check(created==2&&host.projectCount()==2&&first->editor->toPlainText()=="unsaved A"&&first->editor->document()->isModified(),"opening second project retains first draft");
        check(first->process->state()==QProcess::Running&&!first->view->isEnabled(),"background process continues while commands are disabled");
        QTest::keySequence(second->editor,QKeySequence::Save);check(second->saves==1&&first->saves==0,"save shortcut only targets active project");
        host.openProject(a);QTest::qWait(50);check(created==2&&host.currentProject()==first->view&&first->editor->textCursor().position()==3,"reopening project selects existing state");first->editor->setFocus();QTest::keySequence(first->editor,QKeySequence::Save);check(first->saves==1&&second->saves==1,"shortcut routing follows selected project");
        host.openProject(b);first->allowClose=false;check(!host.closeProject(0)&&host.projectCount()==2&&first->process->state()==QProcess::Running,"cancel closing retains draft and process");
        first->allowClose=true;host.openProject(b);check(host.closeProject(0)&&host.projectCount()==1&&host.currentProject()==second->view&&first->stops==1&&second->stops==0,"close inactive project preserves current project and stops only its process");
        second->allowClose=false;check(!host.close()&&second->stops==0,"cancel application close preserves process lifetimes");second->allowClose=true;check(host.close()&&second->stops==1,"closing application stops confirmed pages");
        QSettings().setValue("projects/open",QStringList{a,b,a,temp.filePath("missing")});fixtures.clear();created=0;ProjectHost restored(factory);restored.restore(b);restored.show();check(restored.projectCount()==2&&created==1&&restored.currentProject()==fixtures[b]->view,"restore only loads active project");
        restored.openProject(a);check(created==2&&restored.projectCount()==2,"lazy project loads once on activation");restored.projectTabs()->moveTab(0,1);check(restored.projectPaths()==QStringList{b,a},"project order follows moved tabs");check(QSettings().value("projects/open").toStringList()==restored.projectPaths(),"open project order persisted");
        fixtures[b]->allowClose=false;check(!restored.close()&&fixtures[a]->stops==0&&fixtures[b]->stops==0,"all project guards run before any process stops");fixtures[b]->allowClose=true;check(restored.close(),"all projects close after confirmation");return 0;
    }catch(const std::exception& error){qCritical()<<error.what();return 1;}
}
