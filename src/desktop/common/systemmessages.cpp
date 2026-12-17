// SPDX-License-Identifier: GPL-3.0-only
#include "layout/layoutstate.h"
#include "systemmessages.h"
#include "appearance.h"
namespace systemmessages {
namespace {
constexpr int maximumEntries=100,maximumDetails=256*1024;
QString bounded(QString text,int limit=maximumDetails){if(text.size()>limit)return QString("[较早输出已截断]\n")+text.right(limit);return text;}
QColor color(State state){switch(state){case State::Error:return QColor("#f18c90");case State::Warning:case State::Canceled:return QColor("#d9b77b");case State::Success:return QColor("#8fd0a1");case State::Running:return QColor("#80baff");default:return QColor("#b4bfcc");}}
}
QString stateText(State state){switch(state){case State::Running:return "执行中";case State::Success:return "成功";case State::Warning:return "警告";case State::Error:return "失败";case State::Canceled:return "已取消 · 请核对状态";default:return "提示";}}
Center::Center(QString file,QObject* parent):QAbstractListModel(parent),storage(std::move(file)){
    if(storage.isEmpty())return;
    QFile input(storage);if(!input.open(QIODevice::ReadOnly)||input.size()>4*1024*1024)return;
    for(auto value:QJsonDocument::fromJson(input.readAll()).array()){
        auto object=value.toObject();int state=object["state"].toInt(int(State::Info));if(state<0||state>int(State::Info))continue;
        Entry e{object["id"].toString(),object["source"].toString(),object["title"].toString(),object["root"].toString(),bounded(object["details"].toString()),State(state),QDateTime::fromString(object["started"].toString(),Qt::ISODateWithMs),QDateTime::fromString(object["finished"].toString(),Qt::ISODateWithMs),object["exitCode"].toInt()};
        if(e.state==State::Running){e.state=State::Warning;e.details+="\n应用退出时操作尚未完成，结果未知，请核对。";}
        entries<<e;if(entries.size()>=maximumEntries)break;
    }
}
void Center::save(){
    if(storage.isEmpty())return;
    QJsonArray values;for(const auto& e:entries)values.append(QJsonObject{{"id",e.id},{"source",e.source},{"title",e.title},{"root",e.root},{"details",bounded(e.details,16*1024)},{"state",int(e.state)},{"started",e.started.toString(Qt::ISODateWithMs)},{"finished",e.finished.toString(Qt::ISODateWithMs)},{"exitCode",e.exitCode}});
    QDir().mkpath(QFileInfo(storage).absolutePath());QSaveFile file(storage);if(file.open(QIODevice::WriteOnly)){file.write(QJsonDocument(values).toJson(QJsonDocument::Compact));file.commit();}
}
int Center::rowCount(const QModelIndex& parent)const{return parent.isValid()?0:entries.size();}
const Entry* Center::entry(int row)const{return row>=0&&row<entries.size()?&entries[row]:nullptr;}
QVariant Center::data(const QModelIndex& index,int role)const{
    auto e=entry(index.row());if(!e)return {};
    if(role==Qt::DisplayRole)return e->started.toLocalTime().toString("MM-dd HH:mm:ss")+"  ·  "+e->source+"\n"+e->title+" · "+stateText(e->state);
    if(role==Qt::ForegroundRole)return color(e->state);
    if(role==Qt::ToolTipRole)return e->root;
    if(role==Qt::SizeHintRole)return QSize(260,58);
    return {};
}
QString Center::begin(QString source,QString title,QString root,QString details){
    if(entries.size()>=maximumEntries){for(int i=entries.size()-1;i>=0;--i)if(entries[i].state!=State::Running){beginRemoveRows({},i,i);entries.removeAt(i);endRemoveRows();break;}}
    Entry e{QUuid::createUuid().toString(QUuid::WithoutBraces),source,title,root,bounded(details),State::Running,QDateTime::currentDateTimeUtc(),{},0};
    beginInsertRows({},0,0);entries.prepend(e);endInsertRows();save();return e.id;
}
void Center::append(const QString& id,const QString& text){for(int i=0;i<entries.size();++i)if(entries[i].id==id){entries[i].details=bounded(entries[i].details+text);emit dataChanged(index(i),index(i));return;}}
void Center::finish(const QString& id,State state,int exitCode){for(int i=0;i<entries.size();++i)if(entries[i].id==id){entries[i].state=state;entries[i].exitCode=exitCode;entries[i].finished=QDateTime::currentDateTimeUtc();emit dataChanged(index(i),index(i));save();return;}}
void Center::publish(QString source,QString title,State state,QString details,QString root){auto id=begin(source,title,root,details);finish(id,state);}
void Center::clearFinished(){for(int i=entries.size()-1;i>=0;--i)if(entries[i].state!=State::Running){beginRemoveRows({},i,i);entries.removeAt(i);endRemoveRows();}save();}
Center& center(){static auto value=new Center(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/messages.json",qApp);return *value;}
void show(QMainWindow* window){if(auto dock=window->findChild<QDockWidget*>("systemMessages")){dock->show();dock->raise();}}
QAction* install(QMainWindow* window,QMenu* menu){
    auto& model=center();auto dock=new QDockWidget("系统消息",window);dock->setObjectName("systemMessages");layoutstate::dock(dock,"messages.height");dock->setAllowedAreas(Qt::BottomDockWidgetArea);dock->setFeatures(QDockWidget::DockWidgetClosable);
    auto page=new QWidget;auto layout=new QVBoxLayout(page);layout->setContentsMargins(12,8,12,10);layout->setSpacing(8);
    auto toolbar=new QHBoxLayout;auto filter=new QComboBox;filter->setObjectName("messageFilter");filter->addItems({"全部","失败与警告","执行中"});toolbar->addWidget(filter);toolbar->addStretch();
    auto copy=new QToolButton;copy->setText("复制详情");toolbar->addWidget(copy);auto clear=new QToolButton;clear->setText("清空已结束消息");toolbar->addWidget(clear);layout->addLayout(toolbar);
    auto split=new QSplitter;auto list=new QListView;list->setObjectName("messageList");list->setUniformItemSizes(true);
    class Filter final:public QSortFilterProxyModel {public:int kind=0;using QSortFilterProxyModel::QSortFilterProxyModel;
        bool filterAcceptsRow(int row,const QModelIndex&)const override{auto e=static_cast<Center*>(sourceModel())->entry(row);return e&&(kind==0||(kind==1&&(e->state==State::Error||e->state==State::Warning||e->state==State::Canceled))||(kind==2&&e->state==State::Running));}
        void setKind(int value){kind=value;invalidate();}
    };
    auto proxy=new Filter(page);proxy->setSourceModel(&model);list->setModel(proxy);split->addWidget(list);
    auto details=new QPlainTextEdit;details->setObjectName("messageDetails");details->setReadOnly(true);details->setFont(appearance::codeFont());details->setLineWrapMode(QPlainTextEdit::NoWrap);split->addWidget(details);layoutstate::splitter(split,"messages.columns",[](const QSplitter &){return QList<int>{3,7};});layout->addWidget(split,1);
    auto update=[list,proxy,details,&model]{auto e=model.entry(proxy->mapToSource(list->currentIndex()).row());
        if(!e){details->clear();return;}auto text=e->title+" · "+stateText(e->state)+"\n来源："+e->source+"\n项目："+e->root+"\n开始："+e->started.toLocalTime().toString("yyyy-MM-dd HH:mm:ss");
        if(e->finished.isValid())text+="\n结束："+e->finished.toLocalTime().toString("yyyy-MM-dd HH:mm:ss")+" · exit "+QString::number(e->exitCode);
        text+="\n\n"+e->details;auto scroll=details->verticalScrollBar();bool same=details->property("messageId").toString()==e->id;bool tail=scroll->value()>=scroll->maximum()-2;int position=scroll->value();details->setPlainText(text);details->setProperty("messageId",e->id);scroll->setValue(!same?0:tail?scroll->maximum():position);
    };
    QObject::connect(list->selectionModel(),&QItemSelectionModel::currentChanged,page,update);QObject::connect(&model,&QAbstractItemModel::dataChanged,page,update);
    QObject::connect(filter,&QComboBox::currentIndexChanged,page,[proxy,list](int value){proxy->setKind(value);if(proxy->rowCount())list->setCurrentIndex(proxy->index(0,0));});
    QObject::connect(clear,&QToolButton::clicked,page,[&model]{model.clearFinished();});QObject::connect(copy,&QToolButton::clicked,page,[details]{QApplication::clipboard()->setText(details->toPlainText());});
    QObject::connect(dock,&QDockWidget::visibilityChanged,page,[list,proxy](bool visible){if(visible&&!list->currentIndex().isValid()&&proxy->rowCount())list->setCurrentIndex(proxy->index(0,0));});
    dock->setWidget(page);window->addDockWidget(Qt::BottomDockWidgetArea,dock);window->resizeDocks({dock},{260},Qt::Vertical);dock->hide();
    auto button=new QToolButton(window);button->setObjectName("systemMessagesButton");button->setMaximumWidth(340);button->setToolTip("系统消息 · 查看执行进度、结果与错误详情");button->setAccessibleName("系统消息");window->statusBar()->addPermanentWidget(button);
    auto busy=new QProgressBar(window);busy->setRange(0,0);busy->setMaximumWidth(75);busy->setMaximumHeight(6);busy->setTextVisible(false);window->statusBar()->addPermanentWidget(busy);busy->hide();
    QObject::connect(button,&QToolButton::clicked,dock,[dock,list,proxy]{dock->setVisible(!dock->isVisible());if(dock->isVisible()){dock->raise();if(proxy->rowCount())list->setCurrentIndex(proxy->index(0,0));}});
    auto refresh=[button,busy,&model]{int running=0;for(int row=0;row<model.rowCount();++row)if(model.entry(row)->state==State::Running)++running;
        busy->setVisible(running>0);auto latest=model.entry(0);button->setText(running?QString("系统消息 · %1 项执行中").arg(running):latest?"系统消息 · "+latest->title.left(24)+" · "+stateText(latest->state):"系统消息");
    };
    QObject::connect(&model,&QAbstractItemModel::rowsInserted,page,[refresh,list,proxy]{refresh();if(proxy->rowCount())list->setCurrentIndex(proxy->index(0,0));});QObject::connect(&model,&QAbstractItemModel::rowsRemoved,page,[refresh,update]{refresh();update();});QObject::connect(&model,&QAbstractItemModel::dataChanged,page,[refresh,window,&model](const QModelIndex& first){refresh();auto e=model.entry(first.row());if(e&&e->state!=State::Running)window->statusBar()->showMessage(e->title+" · "+stateText(e->state),8000);});refresh();
    if(!menu)menu=window->menuBar()->addMenu("视图");auto action=dock->toggleViewAction();action->setText("系统消息");action->setShortcut(QKeySequence("Ctrl+Shift+M"));menu->addAction(action);return action;
}
}
