#include "project/searchpanel.h"
#include <QtTest>
#include <stdexcept>

int main(int argc,char**argv){
    QApplication app(argc,argv);
    QTemporaryDir dir,settings;
    QCoreApplication::setOrganizationName("SimpleIDE.Tests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QDir(dir.path()).mkdir("sub");
    QFile f(dir.filePath("one.txt"));f.open(QIODevice::WriteOnly);f.write("你好 Needle needle needlework\n");f.close();
    SearchPanel panel;
    panel.scope=[&]{return SearchScope{dir.path(),{"one.txt","sub/two.cpp"},{{"sub/two.cpp","needle NEEDLE"}}};};
    panel.resize(760,460);panel.show();
    for(auto b:panel.findChildren<QToolButton*>()){
        if(b->isCheckable()&&(b->toolTip().isEmpty()||b->accessibleName().isEmpty()))return 4;
    }
    auto input=panel.findChild<QLineEdit*>("query");
    auto results=panel.findChild<QTreeWidget*>();
    auto run=[&](QString query,int expected){
        input->setText(query);QTest::keyClick(input,Qt::Key_Return);
        QElapsedTimer timer;timer.start();
        while(timer.elapsed()<3000){
            QTest::qWait(20);
            bool busy=false;for(auto label:panel.findChildren<QLabel*>())busy|=label->text()=="正在搜索…";
            if(!busy)break;
        }
        int count=0;for(int i=0;i<results->topLevelItemCount();++i)count+=results->topLevelItem(i)->childCount();
        if(count!=expected){qWarning()<<query<<count<<expected;throw std::runtime_error("unexpected match count");}
    };
    run("needle",5);
    for(int g=0;g<results->topLevelItemCount();++g){
        auto group=results->topLevelItem(g);
        if(group->foreground(0).color()!=QColor("#8dbbed"))return 6;
        for(int n=0;n<group->childCount();++n){
            auto item=group->child(n);
            if(item->text(0).mid(item->data(0,Qt::UserRole+4).toInt(),item->data(0,Qt::UserRole+5).toInt())!=item->data(0,Qt::UserRole+2).toString())return 7;
        }
    }
    if(argc>1)panel.grab().save(QString::fromLocal8Bit(argv[1]));
    panel.findChild<QToolButton*>("word")->setChecked(true);run("needle",4);
    panel.findChild<QToolButton*>("case")->setChecked(true);run("needle",2);
    panel.findChild<QLineEdit*>("mask")->setText("*.cpp");run("needle",1);
    panel.findChild<QLineEdit*>("mask")->clear();
    panel.setFolder("sub");panel.findChild<QComboBox*>("range")->setCurrentIndex(1);run("needle",1);
    auto folder=panel.findChild<QLineEdit*>("folder");
    if(folder->text()!="sub"||folder->isReadOnly())return 5;
    folder->setText(".");run("needle",2);
    folder->setText("sub");
    panel.findChild<QToolButton*>("regex")->setChecked(true);run("n[a-z]+",1);
    bool located=false;panel.jump=[&](QString path,int row,int col,QString matched){located=path=="sub/two.cpp"&&row==0&&col==0&&matched=="needle";};
    results->itemActivated(results->topLevelItem(0)->child(0),0);if(!located)return 2;
    run("[",0);
    panel.reset();return results->topLevelItemCount()?3:0;
}
