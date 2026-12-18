#include "common/dialogui.h"
#include "project/projectwindow_p.h"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE");
    QCoreApplication::setApplicationName("Simple IDE");
    std::unique_ptr<QTemporaryDir> guardSettings;
    if(argc>4&&QString::fromLocal8Bit(argv[2])=="--smoke-test"&&QStringList{"projectguard","projecttabs"}.contains(QString::fromLocal8Bit(argv[4]))){
        guardSettings=std::make_unique<QTemporaryDir>();QCoreApplication::setOrganizationName("SimpleIDE.ProjectGuard");QStandardPaths::setTestModeEnabled(true);QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,guardSettings->path());
    }
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QString root = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QSettings().value("workspace").toString();
    if (root.isEmpty() || !QFileInfo(root).isDir())
        root = QFileDialog::getExistingDirectory(nullptr, "选择项目文件夹");
    if (root.isEmpty())
        return 0;
    const bool smoke=argc>2&&QString::fromLocal8Bit(argv[2])=="--smoke-test";
    auto smokeMode=argc>4?QString::fromLocal8Bit(argv[4]):QString{};
    if(!smoke||smokeMode=="projecttabs"||smokeMode=="projecttabsview"){
        ProjectHost* shell=nullptr;
        ProjectHost host([&](const QString& path,QWidget* parent){
            auto page=new ProjectWindow(path,parent);
            page->openProjectRequested=[&](const QString& target){shell->openProject(target);};
            page->closeProjectRequested=[&,path]{shell->closeProject(shell->projectPaths().indexOf(path));};
            return ProjectHost::Page{page,page->menuBar(),[page]{return page->confirmProjectClose();},[page]{page->stopProject();},[page](bool active,const QStringList& paths){page->setSessionActive(active,paths);},[page]{return page->prepareApplicationExit();},[page]{return page->hasRunningTasks(); }, [page] { return page->closeStillValid(); }};
        });shell=&host;host.restore(root);host.show();
        if(smokeMode=="projecttabsview"){
            if(argc>5)host.openProject(QString::fromLocal8Bit(argv[5]));
            QTimer::singleShot(1500,&host,[&]{host.openProject(root);host.grab().save(QString::fromLocal8Bit(argv[3]));app.exit(0);});
        }
        if(smokeMode=="projecttabs"){
            auto target=std::make_shared<QTemporaryDir>();QFile secondFile(target->filePath("DESIGN.md"));if(!secondFile.open(QIODevice::WriteOnly)){return 30;}secondFile.write("# Second project\n");secondFile.close();
            QTimer::singleShot(1100,&host,[&,target]{
                auto first=static_cast<ProjectWindow*>(host.currentProject());first->open("DESIGN.md");auto a=static_cast<Editor*>(first->tabs->currentWidget());a->setPreviewMode(0);a->code->append("\nproject A draft\n");
                for(auto action:shortcuts::commands(first))if(action->property("commandId")=="projectSearch")action->trigger();
                first->projectMenu->openRequested(target->path());
                for(auto dialog:first->findChildren<QDialog*>())if(dialog->isVisible()&&!dialog->isModal()){app.exit(37);return;}
                QTimer::singleShot(1100,&host,[&,target,first,a]{
                    auto second=static_cast<ProjectWindow*>(host.currentProject());second->open("DESIGN.md");auto b=static_cast<Editor*>(second->tabs->currentWidget());b->setPreviewMode(0);b->code->append("\nproject B draft\n");
                    host.openProject(root);
                    if(host.projectCount()!=2||host.currentProject()!=first||!a->code->isModified()||!b->code->isModified()||shortcuts::owner(a)!=first||shortcuts::owner(b)!=second){app.exit(31);return;}
                    for(auto editor:{a,b})for(auto action:editor->code->actions())if(action->property("editorCommand").isValid()&&action->parent()!=(editor==a?first:second)){app.exit(32);return;}
                    for(auto action:shortcuts::commands(first))if(action->property("commandId")=="save")action->trigger();
                    QFile diskA(QDir(root).filePath("DESIGN.md")),diskB(target->filePath("DESIGN.md"));
                    if(!diskA.open(QIODevice::ReadOnly)||!diskB.open(QIODevice::ReadOnly)||!diskA.readAll().contains("project A draft")||diskB.readAll().contains("project B draft")||a->code->isModified()||!b->code->isModified()){app.exit(33);return;}diskA.close();diskB.close();
                    QMessageBox::StandardButton answer=QMessageBox::Cancel;int prompts=0;QTimer prompt;QObject::connect(&prompt,&QTimer::timeout,&app,[&]{if(auto box=dynamic_cast<dialogui::Prompt*>(QApplication::activeModalWidget())){++prompts;box->button(answer)->click();}});prompt.start(20);
                    if(host.closeProject(1)||prompts!=1||host.projectCount()!=2||!b->code->isModified()){app.exit(34);return;}prompt.stop();
                    answer=QMessageBox::Save;prompt.start(20);bool closed=host.closeProject(1);prompt.stop();
                    QFile savedB(target->filePath("DESIGN.md"));if(!savedB.open(QIODevice::ReadOnly)||!savedB.readAll().contains("project B draft")||!closed||prompts!=2||host.projectCount()!=1||host.currentProject()!=first){app.exit(35);return;}savedB.close();
                    QSaveFile restore(QDir(root).filePath("DESIGN.md"));if(!restore.open(QIODevice::WriteOnly)||restore.write("# Project switch fixture\n")<0||!restore.commit()){app.exit(36);return;}app.exit(0);
                });
            });
        }
        return app.exec();
    }
    ProjectWindow w(root);
    w.show();
    if (argc > 2 && QString::fromLocal8Bit(argv[2]) == "--smoke-test") {
        QTimer::singleShot(1400, &w, [&] {
            if (!w.tree->topLevelItemCount()) {
                app.exit(2);
                return;
            }
            w.open("DESIGN.md");
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="commit"){
                QTimer capture;capture.setInterval(100);int attempts=0;
                QObject::connect(&capture,&QTimer::timeout,&w,[&]{
                    auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if(!dialog||dialog->objectName()!="commitDialog")return;
                    auto comparison=dialog->findChild<QWidget*>("commitComparison");
                    if((!comparison||!comparison->isVisible())&&++attempts<100)return;
                    capture.stop();dialog->grab().save(QString::fromLocal8Bit(argv[3]));
                    QTimer::singleShot(150,dialog,[&,dialog]{
                        QTimer::singleShot(150,dialog,[&,dialog]{
                            auto builder=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                            if(!builder||builder->objectName()!="commitMessageBuilder"){dialog->reject();return;}
                            builder->findChild<QLineEdit*>("commitSummary")->setText("add selectable commit files");
                            builder->findChild<QComboBox*>("commitScope")->setCurrentText("git");
                            builder->findChild<QPlainTextEdit*>("commitBody")->setPlainText("Preview the selected changes before committing.");
                            builder->findChild<QLineEdit*>("commitIssues")->setText("123");
                            builder->grab().save(QString::fromLocal8Bit(argv[3])+".builder.png");
                            builder->reject();QTimer::singleShot(0,dialog,&QDialog::reject);
                        });
                        dialog->findChild<QToolButton*>("commitCompose")->click();
                    });
                });
                capture.start();gitui::commit(&w,root);capture.stop();app.exit(0);return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="projectguard"){
                auto editor=static_cast<Editor*>(w.tabs->currentWidget());editor->setPreviewMode(0, false);
                QFile beforeFile(QDir(root).filePath("DESIGN.md"));if(!beforeFile.open(QIODevice::ReadOnly)){app.exit(26);return;}auto before=beforeFile.readAll();beforeFile.close();
                auto title=w.projectTitle->text();editor->code->append("\nunsaved switch guard\n");
                QTemporaryDir target;QMessageBox::StandardButton answer=QMessageBox::Cancel;int prompts=0;QTimer prompt;
                QObject::connect(&prompt,&QTimer::timeout,&app,[&]{if(auto box=dynamic_cast<dialogui::Prompt*>(QApplication::activeModalWidget())){++prompts;box->button(answer)->click();}});prompt.start(20);
                w.projectMenu->openRequested(target.path());prompt.stop();
                QFile unchanged(QDir(root).filePath("DESIGN.md"));if(!unchanged.open(QIODevice::ReadOnly)){app.exit(26);return;}
                if(prompts!=1||w.projectTitle->text()!=title||!editor->code->isModified()||unchanged.readAll()!=before||!recentprojects::same(recentprojects::paths().first(),root)){app.exit(24);return;}unchanged.close();
                answer=QMessageBox::Save;prompt.start(20);w.projectMenu->openRequested(target.path());prompt.stop();
                QFile saved(QDir(root).filePath("DESIGN.md"));if(!saved.open(QIODevice::ReadOnly)){app.exit(26);return;}
                if(prompts!=2||!saved.readAll().contains("unsaved switch guard")||!recentprojects::same(recentprojects::paths().first(),target.path())){app.exit(25);return;}
                saved.close();QSaveFile restore(QDir(root).filePath("DESIGN.md"));if(!restore.open(QIODevice::WriteOnly)||restore.write(before)!=before.size()||!restore.commit()){app.exit(26);return;}app.exit(0);return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="projects"){
                w.projectMenu->popup(w.projectTitle->mapToGlobal(QPoint(0,w.projectTitle->height())));
                QTimer::singleShot(200,&app,[&]{w.grab().save(QString::fromLocal8Bit(argv[3]));w.projectMenu->grab().save(QString::fromLocal8Bit(argv[3])+".menu.png");w.projectMenu->close();app.exit(0);});return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="branches"){
                w.grab().save(QString::fromLocal8Bit(argv[3]));
                w.branchMenu->popup(w.branchButton->mapToGlobal(QPoint(0,w.branchButton->height())));
                QTimer::singleShot(250,&app,[&]{
                    w.branchMenu->grab().save(QString::fromLocal8Bit(argv[3])+".menu.png");
                    QMenu* local=nullptr;for(auto action:w.branchMenu->actions())if(action->text()=="Local")local=action->menu();
                    if(local){local->popup(w.branchMenu->mapToGlobal(QPoint(w.branchMenu->width()-2,w.branchMenu->height()-45)));
                        local->grab().save(QString::fromLocal8Bit(argv[3])+".local.png");local->close();}
                    w.branchMenu->close();app.exit(0);
                });return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="projectcontext"){
                for(auto action:shortcuts::commands(&w))if(action->property("commandGroup")=="Git"&&action->property("commandId").toString().isEmpty()){app.exit(12);return;}
                for(auto path:{QString{},QString("src"),QString("src/desktop"),QString("src/desktop/main.cpp"),QString(".idea")}){
                    std::unique_ptr<QMenu> menu(w.createProjectMenu(path));
                    if(menu->actions().isEmpty()){app.exit(13);return;}
                    if(path.isEmpty()&&menu->actions().first()->property("commandId")!="projectSearch"){app.exit(14);return;}
                    if(path.endsWith(".cpp")&&menu->actions().first()->text()!="打开"){app.exit(15);return;}
                }
                auto path=argc>5?QString::fromLocal8Bit(argv[5]):QString("src/desktop/main.cpp");
                QTreeWidgetItem* selected=nullptr;
                for(QTreeWidgetItemIterator it(w.tree);*it;++it)if((*it)->data(0,Qt::UserRole+1).toString()==path){selected=*it;break;}
                if(!selected){app.exit(16);return;}
                for(auto parent=selected->parent();parent;parent=parent->parent())parent->setExpanded(true);
                w.tree->setCurrentItem(selected);w.tree->scrollToItem(selected);
                QTimer::singleShot(100,&app,[&]{
                    auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu){app.exit(17);return;}
                    menu->grab().save(QString::fromLocal8Bit(argv[3]));
                    QMenu* git=nullptr;for(auto action:menu->actions())if(action->text()=="Git")git=action->menu();
                    if(!git){menu->close();return;}
                    git->popup(menu->mapToGlobal(QPoint(menu->width()-2,menu->height()/2)));
                    QTimer::singleShot(100,git,[&,git,menu]{git->grab().save(QString::fromLocal8Bit(argv[3])+".git.png");git->close();menu->close();});
                });
                w.showProjectContext(path,w.tree->viewport()->mapToGlobal(w.tree->visualItemRect(selected).center()));app.exit(0);return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="settings"){
                QTimer::singleShot(200,&w,[&]{
                    auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if(!dialog){app.exit(9);return;}
                    dialog->grab().save(QString::fromLocal8Bit(argv[3]));
                    for(auto nav:dialog->findChildren<QListWidget*>())if(nav->count()==3){nav->setCurrentRow(2);break;}
                    QTimer::singleShot(150,dialog,[&,dialog]{
                        dialog->grab().save(QString::fromLocal8Bit(argv[3])+".shortcuts.png");
                        for(auto input:dialog->findChildren<QLineEdit*>())if(input->objectName()=="shortcutTextFilter")input->setText("大写");
                        dialog->grab().save(QString::fromLocal8Bit(argv[3])+".case.png");dialog->reject();
                    });
                });
                for(auto action:shortcuts::commands(&w))if(action->property("commandId")=="settings"){action->trigger();break;}
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="search"){
                for(auto action:w.findChildren<QAction*>())if(action->text()=="在文件中查找…"){action->trigger();break;}
                if(argc>3)QApplication::activeWindow()->grab().save(QString::fromLocal8Bit(argv[3]));
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="gitlog"){
                for(auto action:shortcuts::commands(&w))if(action->property("commandId")=="gitHistory"){action->trigger();break;}
                QTimer::singleShot(1200,&w,[&]{auto log=w.findChild<QWidget*>("gitLogPanel");auto commits=log?log->findChild<QTreeWidget*>("gitCommits"):nullptr;w.grab().save(QString::fromLocal8Bit(argv[3]));app.exit(commits&&commits->topLevelItemCount()?0:42);});return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="window")w.grab().save(QString::fromLocal8Bit(argv[3]));
            if (argc > 3 && argc <= 4) w.tabs->grab().save(QString::fromLocal8Bit(argv[3]));
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="oldcode"){
                w.open("README.md");
                auto editor=static_cast<Editor*>(w.tabs->currentWidget());editor->setPreviewMode(0, false);
                QTimer::singleShot(1100,&app,[&,editor]{
                    if(!editor->hasOriginalChanges()){app.exit(6);return;}
                    editor->navigate(1);editor->toggleOriginal();
                    editor->navigate(1);editor->toggleOriginal();
                    w.grab().save(QString::fromLocal8Bit(argv[3]));
                    for(auto popup:editor->findChildren<QFrame*>())if(popup->objectName()=="changeReview"&&popup->isVisible())popup->grab().save(QString::fromLocal8Bit(argv[3])+".popup.png");
                    app.exit(0);
                });return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="editcolors"){
                w.open("src/core/review/ChangeTree.h");
                auto editor=static_cast<Editor*>(w.tabs->currentWidget());
                editor->code->insert("// colour check");
                for(QTreeWidgetItemIterator it(w.tree);*it;++it){
                    auto path=(*it)->data(0,Qt::UserRole+1).toString();
                    if(QStringList{"","src","src/core","src/core/review","src/core/review/ChangeTree.h"}.contains(path)&&(*it)->foreground(0).color()!=theme::gitFileColor('M')){app.exit(4);return;}
                }
                if(argc>3)w.grab().save(QString::fromLocal8Bit(argv[3]));
                editor->code->undo();
                for(QTreeWidgetItemIterator it(w.tree);*it;++it)
                    if((*it)->data(0,Qt::UserRole).toString()=="src/core/review/ChangeTree.h"&&(*it)->foreground(0).color()!=theme::gitFileColor(' ')){app.exit(5);return;}
                app.exit(0);return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="tabmenu"){
                auto menu=static_cast<EditorTabs*>(w.tabs)->closeMenu(w.tabs->currentIndex(),&w);
                menu->popup(w.tabs->tabBar()->mapToGlobal(w.tabs->tabBar()->tabRect(w.tabs->currentIndex()).bottomLeft()));
                QTimer::singleShot(150,&app,[&,menu]{menu->grab().save(QString::fromLocal8Bit(argv[3]));app.exit(0);});
                return;
            }
            if(argc>4&&QString::fromLocal8Bit(argv[4])=="tooltip"){
                auto target=w.tree->findChild<QToolButton*>("expandAll");
                QToolTip::showText(target->mapToGlobal(QPoint(0,target->height()+4)),target->toolTip(),target);
                QTimer::singleShot(150,&app,[&]{
                    for(auto widget:QApplication::topLevelWidgets())if(widget->inherits("QTipLabel"))widget->grab().save(QString::fromLocal8Bit(argv[3]));
                    app.exit(0);
                });
                return;
            }
            app.exit(
                w.tabs->currentWidget() && w.tabs->tabToolTip(w.tabs->currentIndex()) == "DESIGN.md" ? 0 : 3);
        });
    }
    return app.exec();
}
