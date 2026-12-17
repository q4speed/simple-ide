// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>

class EditorTabs final : public QTabWidget {
public:
    std::function<bool(QWidget*)> confirmClose;
    std::function<bool(QWidget*)> isModified;
    std::function<void(QWidget*)> release;
    std::function<void()> toggleMaximize;

    explicit EditorTabs(QWidget* parent=nullptr):QTabWidget(parent){
        connect(this,&QTabWidget::tabBarDoubleClicked,this,[this](int index){
            if(index<0||!toggleMaximize)return;
            setCurrentIndex(index);
            toggleMaximize();
        });
        tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tabBar(),&QWidget::customContextMenuRequested,this,[this](QPoint point){
            int index=tabBar()->tabAt(point);if(index<0)return;
            auto menu=closeMenu(index,this);
            menu->exec(tabBar()->mapToGlobal(point));menu->deleteLater();
        });
        connect(this,&QTabWidget::tabCloseRequested,this,[this](int index){closePage(widget(index));});
    }
    bool closePage(QWidget* page){
        if(!page||indexOf(page)<0)return true;
        if(confirmClose&&!confirmClose(page))return false;
        if(release)release(page);
        removeTab(indexOf(page));page->deleteLater();return true;
    }
    QMenu* closeMenu(int clicked,QWidget* parent){
        auto menu=new QMenu(parent);
        if(clicked<0||clicked>=count())return menu;
        auto add=[&](QString title,std::function<bool(int,QWidget*)> include){
            QList<QPointer<QWidget>> pages;
            for(int i=0;i<count();++i)if(include(i,widget(i)))pages<<widget(i);
            auto action=menu->addAction(title);
            action->setEnabled(!pages.isEmpty());
            connect(action,&QAction::triggered,this,[this,pages]{
                for(auto page:pages)if(page&&!closePage(page))break;
            });
        };
        add("关闭",[clicked](int i,QWidget*){return i==clicked;});
        menu->addSeparator();
        add("关闭其他标签页",[clicked](int i,QWidget*){return i!=clicked;});
        add("关闭全部标签页",[](int,QWidget*){return true;});
        add("关闭未修改标签页",[this](int,QWidget* page){return !isModified||!isModified(page);});
        menu->addSeparator();
        add("关闭左侧标签页",[clicked](int i,QWidget*){return i<clicked;});
        add("关闭右侧标签页",[clicked](int i,QWidget*){return i>clicked;});
        return menu;
    }
};
