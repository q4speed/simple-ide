#include "editor/editortabs.h"
#include <stdexcept>
int main(int argc,char**argv){
    QApplication app(argc,argv);
    EditorTabs tabs;
    auto a=new QWidget,b=new QWidget,c=new QWidget;
    for(auto page:{a,b,c})tabs.addTab(page,"file");
    tabs.isModified=[b](QWidget* p){return p==b;};
    tabs.confirmClose=[b](QWidget* p){return p!=b;}; // Simulate Cancel for the dirty page.
    auto trigger=[&](int clicked,const QString& label){
        std::unique_ptr<QMenu> menu(tabs.closeMenu(clicked,&tabs));
        for(auto action:menu->actions())if(action->text()==label){action->trigger();return;}
        throw std::runtime_error("missing close action");
    };
    tabs.setCurrentWidget(a);
    trigger(1,"关闭");
    if(tabs.count()!=3||tabs.currentWidget()!=a)return 1;
    trigger(1,"关闭未修改标签页");
    if(tabs.count()!=1||tabs.widget(0)!=b)return 2;
    auto d=new QWidget,e=new QWidget;
    tabs.addTab(d,"d");tabs.addTab(e,"e");tabs.tabBar()->moveTab(2,0);
    trigger(1,"关闭右侧标签页");
    if(tabs.count()!=2||tabs.indexOf(d)>=0||tabs.widget(0)!=e)return 3;
    trigger(1,"关闭全部标签页"); // e closes, Cancel on b stops the operation.
    if(tabs.count()!=1||tabs.widget(0)!=b)return 4;
    tabs.confirmClose=[](QWidget*){return true;};
    tabs.tabCloseRequested(0);
    return tabs.count()?5:0;
}
