// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "git/gitui.h"
#include "git/clonerequest.h"
#include "common/appearance.h"
#include <QtTest>
#include <stdexcept>
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
QByteArray git(const QString& root,QStringList args){auto result=gitprocess::execute(root,args);if(result.code)throw std::runtime_error(result.err.constData());return result.out.trimmed();}
void directory(QDialog* dialog,const QString& value){auto field=dialog->findChild<QLineEdit*>("cloneDirectory");field->setText(value);QMetaObject::invokeMethod(field,"textEdited",Qt::DirectConnection,Q_ARG(QString,value));}
int main(int argc,char** argv){
    QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QCoreApplication::setOrganizationName("SimpleIDE.CloneTests");QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());workbench::applyStyle(app);appearance::applyUiFont();
    try {
        QSettings().setValue("clone/parent",temp.path());auto source=temp.filePath("source"),dest=temp.filePath("cloned-repo"),shallow=temp.filePath("shallow-repo");QDir().mkpath(source);
        git(source,{"init","-b","main"});git(source,{"config","user.name","Fixture"});git(source,{"config","user.email","fixture@example.invalid"});
        for(int i=0;i<3;++i){QFile file(source+"/hello.txt");check(file.open(QIODevice::WriteOnly),"fixture write");file.write(QByteArray::number(i));file.close();git(source,{"add","hello.txt"});git(source,{"commit","-m","revision "+QString::number(i)});}
        auto address=QUrl::fromLocalFile(source).toString();
        check(clonerequest::name("https://example.invalid/team/repo.git/")=="repo"&&clonerequest::name("git@example.invalid:team/my-repo.git")=="my-repo","URL directory inference");
        check(!clonerequest::error("ext::invalid",dest).isEmpty()&&!clonerequest::error("--upload-pack=x",dest).isEmpty(),"only URL forms accepted");check(!clonerequest::error(address,"relative/path").isEmpty(),"absolute destination required");
        QWidget owner;owner.resize(800,500);owner.show();QTest::qWait(100);
        QTimer::singleShot(0,&app,[&]{auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());check(dialog&&dialog->objectName()=="cloneDialog","single clone dialog");auto url=dialog->findChild<QComboBox*>("cloneUrl");auto submit=dialog->findChild<QPushButton*>("cloneSubmit");check(!submit->isEnabled(),"blank URL disabled");url->setEditText("git@example.invalid:team/repo.git");check(dialog->findChild<QLineEdit*>("cloneDirectory")->text().endsWith("/repo"),"directory auto fills");directory(dialog,dest);url->setEditText(address);check(dialog->findChild<QLineEdit*>("cloneDirectory")->text()==dest,"manual path retained after URL edit");if(argc>1)dialog->grab().save(QString::fromLocal8Bit(argv[1]));check(submit->isEnabled(),"valid clone enabled");submit->click();});
        auto result=gitui::clone(&owner);check(result==dest&&git(dest,{"rev-parse","HEAD"})==git(source,{"rev-parse","HEAD"}),"full clone succeeds");check(git(dest,{"rev-list","--count","HEAD"})=="3","complete history is default");check(QSettings().value("clone/urls").toStringList().contains(address),"successful URL retained");
        QTimer::singleShot(0,&app,[&]{auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());dialog->findChild<QComboBox*>("cloneUrl")->setEditText(address);directory(dialog,dest);check(!dialog->findChild<QPushButton*>("cloneSubmit")->isEnabled(),"nonempty target disabled");directory(dialog,shallow);dialog->findChild<QCheckBox*>("cloneShallow")->setChecked(true);dialog->findChild<QSpinBox*>("cloneDepth")->setValue(1);dialog->findChild<QPushButton*>("cloneSubmit")->click();});
        check(gitui::clone(&owner)==shallow&&git(shallow,{"rev-parse","--is-shallow-repository"})=="true"&&git(shallow,{"rev-list","--count","HEAD"})=="1","depth option passed to real git clone");
        bool sawError=false,retried=false;auto retry=temp.filePath("retry-repo");QTimer flow;flow.setInterval(20);int phase=0;
        QObject::connect(&flow,&QTimer::timeout,&app,[&]{auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!dialog)return;if(auto box=dynamic_cast<dialogui::Prompt*>(dialog)){sawError=true;box->accept();return;}if(dialog->objectName()!="cloneDialog")return;
            auto url=dialog->findChild<QComboBox*>("cloneUrl");if(phase==0){phase=1;url->setEditText(QUrl::fromLocalFile(temp.filePath("not-a-repository")).toString());directory(dialog,retry);QTimer::singleShot(0,dialog,[dialog]{dialog->findChild<QPushButton*>("cloneSubmit")->click();});}
            else if(phase==1&&sawError){phase=2;retried=true;url->setEditText(address);QTimer::singleShot(0,dialog,[dialog]{dialog->findChild<QPushButton*>("cloneSubmit")->click();});}
        });flow.start();check(gitui::clone(&owner)==retry,"clone dialog permits retry after failure");flow.stop();check(sawError&&retried,"failure shown before retry");
        auto canceled=temp.filePath("canceled-repo");QTimer::singleShot(0,&app,[&]{auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());dialog->findChild<QComboBox*>("cloneUrl")->setEditText(address);directory(dialog,canceled);dialog->reject();});check(gitui::clone(&owner).isEmpty()&&!QFileInfo::exists(canceled),"cancel does not create destination");return 0;
    }catch(const std::exception& error){qCritical()<<error.what();return 1;}
}
