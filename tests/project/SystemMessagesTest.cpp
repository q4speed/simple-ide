// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "git/gitui.h"
#include "common/systemmessages.h"
#include <QtTest>
#include <stdexcept>
using namespace systemmessages;
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(int argc,char** argv){
    QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QCoreApplication::setOrganizationName("SimpleIDE.MessageTests");workbench::applyStyle(app);
    try {
        QTemporaryDir temp;QString storage=temp.filePath("messages.json");
        {Center model(storage);auto id=model.begin("Git","push",temp.path());model.append(id,"phase one\n");model.finish(id,State::Error,9);check(model.entry(0)->exitCode==9,"exit code retained");
            auto running=model.begin("Git","fetch",temp.path());model.append(running,"pending");model.clearFinished();check(model.rowCount()==1&&model.entry(0)->state==State::Running,"clear preserves running task");}
        {Center restored(storage);check(restored.rowCount()==1&&restored.entry(0)->state==State::Warning&&restored.entry(0)->details.contains("结果未知"),"interrupted task does not become success");}
        {Center model({});for(int i=0;i<105;++i)model.publish("Test",QString::number(i));check(model.rowCount()==100&&model.entry(0)->title=="104","bounded recent history");auto id=model.begin("Git","test");model.append(id,QString(300000,'x'));check(model.entry(0)->details.size()<270000&&model.entry(0)->details.contains("截断"),"bounded output");}
        QProcess fixture;fixture.setWorkingDirectory(temp.path());fixture.start("git",{"init"});check(fixture.waitForFinished(5000)&&!fixture.exitCode(),"fixture repository");
        QMainWindow owner;owner.resize(950,640);owner.setCentralWidget(new QWidget);systemmessages::install(&owner);owner.show();QTest::qWait(150);
        bool sawRunning=false,sawOutput=false;QTimer inspect;inspect.setInterval(10);
        QObject::connect(&inspect,&QTimer::timeout,&app,[&]{auto dialog=owner.findChild<QDialog*>("gitOperation");if(!dialog||!dialog->isVisible())return;
            auto bar=dialog->findChild<QProgressBar*>("gitOperationProgress");check(bar&&bar->isVisible()&&bar->minimum()==0&&bar->maximum()==0,"progress immediately visible");sawRunning=true;
            auto output=dialog->findChild<QPlainTextEdit*>("gitOperationOutput");if(output->toPlainText().contains("phase one"))sawOutput=true;
            if(argc>1&&sawOutput)dialog->grab().save(QString::fromLocal8Bit(argv[1])+".progress.png");
        });inspect.start();
        auto result=gitui::runOperation(&owner,temp.path(),"test progress",{"-c","alias.progress=!printf 'phase one\\n'; sleep 1; printf 'phase two\\n'","progress"});inspect.stop();
        check(!result.code&&sawRunning&&sawOutput,"streamed output while process runs");check(center().entry(0)->state==State::Success&&center().entry(0)->details.contains("phase two"),"success recorded");
        bool sawError=false;QTimer errors;errors.setInterval(10);QObject::connect(&errors,&QTimer::timeout,&app,[&]{auto box=dynamic_cast<dialogui::Prompt*>(QApplication::activeModalWidget());if(!box)return;sawError=box->findChild<QLabel *>("dialogEffect")->text().contains("network rejected")&&box->findChild<QPlainTextEdit *>("dialogDetails")->toPlainText().contains("network rejected");if(argc>1)box->grab().save(QString::fromLocal8Bit(argv[1])+".error.png");box->accept();});errors.start();
        result=gitui::runOperation(&owner,temp.path(),"test failure",{"-c","alias.failure=!printf 'network rejected\\n' >&2; exit 9","failure"});errors.stop();
        check(result.code&&sawError&&center().entry(0)->state==State::Error,"failure visible and retained");
        QTimer cancel;cancel.setInterval(20);QObject::connect(&cancel,&QTimer::timeout,&app,[&]{auto dialog=owner.findChild<QDialog*>("gitOperation");if(dialog&&dialog->isVisible()){cancel.stop();dialog->reject();}});cancel.start();
        result=gitui::runOperation(&owner,temp.path(),"test cancel",{"-c","alias.wait=!sleep 1","wait"});cancel.stop();
        check(result.code&&center().entry(0)->state==State::Canceled&&center().entry(0)->details.contains("不保证"),"cancel distinct from success/failure");
        auto button=owner.findChild<QToolButton*>("systemMessagesButton");check(button&&button->text().contains("已取消"),"persistent completion status");button->click();
        auto dock=owner.findChild<QDockWidget*>("systemMessages");auto list=dock->findChild<QListView*>("messageList");check(dock->isVisible(),"message panel opens");
        auto filter=dock->findChild<QComboBox*>("messageFilter");filter->setCurrentIndex(1);check(list->model()->rowCount()>=2,"error and cancellation filter");
        list->setCurrentIndex(list->model()->index(1,0));check(dock->findChild<QPlainTextEdit*>("messageDetails")->toPlainText().contains("network rejected"),"error detail available after dialog closes");
        if(argc>1){QTest::qWait(100);owner.grab().save(QString::fromLocal8Bit(argv[1])+".panel.png");}
        return 0;
    }catch(const std::exception& error){qCritical()<<error.what();return 1;}
}
