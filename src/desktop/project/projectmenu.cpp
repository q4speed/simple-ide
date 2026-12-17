// SPDX-License-Identifier: GPL-3.0-only
#include "projectmenu.h"
#include "common/theme.h"
#include <algorithm>
namespace recentprojects {
QString normalized(const QString& path){if(path.trimmed().isEmpty())return {};QFileInfo info(path);auto canonical=info.canonicalFilePath();return QDir::cleanPath(canonical.isEmpty()?info.absoluteFilePath():canonical);}
bool same(const QString& a,const QString& b){
#ifdef Q_OS_WIN
    return normalized(a).compare(normalized(b),Qt::CaseInsensitive)==0;
#else
    return normalized(a)==normalized(b);
#endif
}
QStringList paths(){QStringList result;for(const auto& raw:QSettings().value("projects/recent").toStringList()){auto path=normalized(raw);if(path.isEmpty())continue;bool duplicate=false;for(const auto& item:result)duplicate|=same(item,path);if(!duplicate)result<<path;if(result.size()==limit)break;}return result;}
void remember(const QString& value){auto path=normalized(value);if(path.isEmpty()||!QFileInfo(path).isDir())return;auto recent=paths();for(int i=recent.size()-1;i>=0;--i)if(same(recent[i],path))recent.removeAt(i);recent.prepend(path);while(recent.size()>limit)recent.removeLast();QSettings().setValue("projects/recent",recent);}
void clear(const QString& current){QSettings().remove("projects/recent");remember(current);}
void removeMissing(){auto recent=paths();for(int i=recent.size()-1;i>=0;--i)if(!QFileInfo(recent[i]).isDir())recent.removeAt(i);QSettings().setValue("projects/recent",recent);}
QIcon icon(const QString& path){QPixmap pix(56,56);pix.fill(Qt::transparent);QPainter painter(&pix);painter.setRenderHint(QPainter::Antialiasing);painter.setBrush(QColor("#526778"));painter.setPen(Qt::NoPen);painter.drawRoundedRect(QRectF(2,2,52,52),10,10);auto font=QApplication::font();font.setPixelSize(25);font.setWeight(QFont::DemiBold);painter.setFont(font);painter.setPen(QColor("#eef2f6"));QString title=QFileInfo(path).fileName();if(title.isEmpty())title=QDir::toNativeSeparators(path);auto words=title.split(QRegularExpression("[-_ .]+"),Qt::SkipEmptyParts);QString initials;for(const auto& word:words){initials+=word.left(1);if(initials.size()==2)break;}painter.drawText(pix.rect(),Qt::AlignCenter,initials.toUpper());return QIcon(pix);}
}
namespace {
QString displayPath(const QString& path){auto home=QDir::homePath();if(path==home)return "~";if(path.startsWith(home+"/"))return "~"+path.mid(home.size());return QDir::toNativeSeparators(path);}
class ProjectRow final:public QAbstractButton {
    QMenu* menu;QAction* action;QString path;
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);auto selected=menu->activeAction()==action;
        if(selected&&isEnabled()){p.setPen(Qt::NoPen);p.setBrush(palette().color(QPalette::Highlight));p.drawRoundedRect(rect().adjusted(1,1,-1,-1),4,4);}
        recentprojects::icon(path).paint(&p,QRect(12,(height()-28)/2,28,28));
        auto f=font();f.setWeight(QFont::Medium);p.setFont(f);p.setPen(palette().color(isEnabled()?QPalette::Active:QPalette::Disabled,QPalette::Text));int top=8;auto name=QFileInfo(path).fileName();if(name.isEmpty())name=path;auto suffix=!isEnabled()?QString("  · 目录不存在"):QString{};
        p.drawText(QRect(50,top,width()-62,fontMetrics().height()+2),Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(f).elidedText(name+suffix,Qt::ElideRight,width()-62));
        f.setWeight(QFont::Normal);f.setPointSizeF(qMax(10.0,font().pointSizeF()-1));p.setFont(f);p.setPen(QColor(theme::muted));
        p.drawText(QRect(50,top+fontMetrics().height()+4,width()-62,QFontMetrics(f).height()+2),Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(f).elidedText(displayPath(path),Qt::ElideMiddle,width()-62));
    }
    void enterEvent(QEnterEvent* event)override{if(isEnabled())menu->setActiveAction(action);QAbstractButton::enterEvent(event);update();}
public:
    ProjectRow(QMenu* parent,QAction* item,QString value):QAbstractButton(parent),menu(parent),action(item),path(std::move(value)){
        setFocusPolicy(Qt::NoFocus);setAccessibleName(QFileInfo(path).fileName()+" "+path);setToolTip(path);setEnabled(item->isEnabled());setFixedHeight(fontMetrics().height()*2+22);setMinimumWidth(440);
        connect(this,&QAbstractButton::clicked,parent,[parent,item]{parent->close();item->trigger();});connect(parent,&QMenu::hovered,this,[this]{update();});
    }
};
}
ProjectMenu::ProjectMenu(QWidget* parent,QList<QAction*> items):QMenu(parent),commands(std::move(items)){
    setObjectName("projectMenu");setMinimumWidth(440);connect(this,&QMenu::aboutToShow,this,[this]{rebuild();});
}
void ProjectMenu::rebuild(){
    // Shared commands keep their shortcuts and ownership in the main window.
    for(auto command:commands)removeAction(command);QMenu::clear();for(auto command:commands)addAction(command);addSeparator();
    auto addProject=[this](const QString& path){auto action=new QWidgetAction(this);action->setText(QFileInfo(path).fileName());action->setData(path);action->setEnabled(QFileInfo(path).isDir());action->setToolTip(path);action->setDefaultWidget(new ProjectRow(this,action,path));addAction(action);connect(action,&QAction::triggered,this,[this,path]{if(openRequested)openRequested(path);});};
    addAction("最近项目")->setEnabled(false);
    bool any = false, missing = false;
    for (const auto &path : recentprojects::paths()) {
        if (recentprojects::same(path, current) ||
            std::any_of(opened.cbegin(), opened.cend(),
                        [&](const QString &tab) { return recentprojects::same(tab, path); }))
            continue;
        addProject(path);
        any = true;
        missing |= !QFileInfo(path).isDir();
    }
    if(!any)addAction("暂无最近项目")->setEnabled(false);
    addSeparator();if(missing){auto clean=addAction("清理失效记录");connect(clean,&QAction::triggered,this,[]{recentprojects::removeMissing();});}
    auto clear=addAction("清空最近项目");clear->setEnabled(any);connect(clear,&QAction::triggered,this,[this]{recentprojects::clear(current);});
}
