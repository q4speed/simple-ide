// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "workspace.h"
#include "common/treeappearance.h"

class ProjectFileTree final : public QObject {
  public:
    explicit ProjectFileTree(QTreeWidget *view);
    void reset(const QString &directory);
    void apply(const Snapshot &next);
    void revealFolder(const QString &path);
    void removeFile(const QString &path);
    void saved(const QString &path, const QByteArray &bytes);
    void renameTreeItems(const QString &path, const QString &destination);
    void refreshColors(QSet<QString> dirty);
    QTreeWidgetItem *node(const QString &path) const { return treeNodes.value(path); }

  private:
    void populateIgnored(QTreeWidgetItem *item);
    void populateTracked(QTreeWidgetItem *item);
    void drawTree();
    QTreeWidget *tree;
    QObject *treeState = nullptr;
    QString root;
    Snapshot snapshot;
    bool reconcilePending = false;
    QHash<QString, QTreeWidgetItem *> treeNodes;
    QHash<QString, QByteArray> pendingSavedColors;
};

// Keep root actions anchored to the visible viewport edge, independent of column width.
class ProjectTree final : public QTreeWidget {
public:
    std::function<void(bool)> historyRequested;
    std::function<void(const QString &)> deleteRequested, copyRequested, pasteRequested;
    std::function<void(const QStringList &, const QString &)> moveRequested;
    static QStringList selectionPaths(const QList<QTreeWidgetItem *> &items);
    QString draggedFile(const QDropEvent *event) const;
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override;

protected:
    void startDrag(Qt::DropActions) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;

private:
    QPersistentModelIndex dropFolder;
    QTimer expandTimer;
    QPointer<QMimeData> activeDrag;
    const QMimeData *dragData(const QDropEvent *event) const;
    QTreeWidgetItem *destination(const QDropEvent *) const;

protected:
    bool event(QEvent *event) override {
        if (event->type() == QEvent::ShortcutOverride) {
            auto key = static_cast<QKeyEvent *>(event);
            if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
                key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Paste)) {
                key->accept();
                return true;
            }
        }
        return QTreeWidget::event(event);
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)) {
            event->accept();
            if (!event->isAutoRepeat() && historyRequested)
                historyRequested(event->matches(QKeySequence::Redo));
            return;
        }
        if (event->matches(QKeySequence::Copy) || event->matches(QKeySequence::Paste)) {
            event->accept();
            auto item = currentItem();
            auto &run = event->matches(QKeySequence::Copy) ? copyRequested : pasteRequested;
            if (run && item && item->isSelected() && !event->isAutoRepeat())
                run(item->data(0, Qt::UserRole + 1).toString());
            return;
        }
        if ((event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) &&
            event->modifiers() == Qt::NoModifier) {
            event->accept();
            auto item = currentItem();
            if (!event->isAutoRepeat() && item && item->isSelected() && deleteRequested) {
                const auto path = item->data(0, Qt::UserRole + 1).toString();
                if (!path.isEmpty())
                    deleteRequested(path);
            }
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }

private:
    QWidget* rootActions;
    class RootDelegate final : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override {
            auto adjusted=option;
            if(!index.parent().isValid())adjusted.rect.setRight(qMin(adjusted.rect.right(),option.widget->width()-56));
            QStyledItemDelegate::paint(painter,adjusted,index);
        }
    };
    void positionActions(){
        auto root=topLevelItem(0);
        auto rect=root?visualItemRect(root):QRect{};
        bool visible=root && rect.bottom()>=0 && rect.top()<viewport()->height();
        rootActions->setVisible(visible);
        if(visible){rootActions->setGeometry(viewport()->width()-54,rect.top(),52,rect.height());rootActions->raise();}
    }
protected:
    void paintEvent(QPaintEvent* event)override {
        QTreeWidget::paintEvent(event);positionActions();
        if (dropFolder.isValid()) {
            const auto rect = visualRect(dropFolder);
            QPainter painter(viewport());
            auto color = palette().highlight().color();
            painter.setPen(color.lighter(150));
            color.setAlpha(95);
            painter.setBrush(color);
            painter.drawRoundedRect(QRect(1, rect.top(), viewport()->width()-3, rect.height()-1), 3, 3);
        }
    }
    void resizeEvent(QResizeEvent* event)override {
        QTreeWidget::resizeEvent(event);positionActions();
    }
    void scrollContentsBy(int dx,int dy)override {
        QTreeWidget::scrollContentsBy(dx,dy);positionActions();
    }
public:
    void expandContents(){
        auto serial=property("expandSerial").toULongLong()+1;setProperty("expandSerial",serial);
        auto pending=std::make_shared<QList<QPersistentModelIndex>>();
        for(int i=0;i<topLevelItemCount();++i)pending->append(indexFromItem(topLevelItem(i)));
        auto timer=new QTimer(this);timer->setInterval(0);
        connect(timer,&QTimer::timeout,this,[this,timer,pending,serial]{
            if(property("expandSerial").toULongLong()!=serial){timer->deleteLater();return;}
            QElapsedTimer budget;budget.start();
            while(!pending->isEmpty()&&budget.elapsed()<6){auto index=pending->takeLast();if(!index.isValid())continue;auto item=itemFromIndex(index);if(!item||item->data(0,Qt::UserRole).isValid())continue;
                item->setExpanded(true);
                for(int n=0;n<item->childCount();++n)if(!item->child(n)->data(0,Qt::UserRole).isValid())pending->append(indexFromItem(item->child(n)));
            }
            if(pending->isEmpty())timer->deleteLater();
        });timer->start();
    }
    ProjectTree(){
        setSelectionMode(ExtendedSelection);
        setDragDropMode(InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setDropIndicatorShown(false);
        expandTimer.setSingleShot(true);
        connect(&expandTimer, &QTimer::timeout, this, [this] {
            if (dropFolder.isValid())
                expand(dropFolder);
        });
        setItemDelegate(new RootDelegate(this));
        rootActions=new QWidget(viewport());
        auto row=new QHBoxLayout(rootActions);row->setContentsMargins(0,0,2,0);row->setSpacing(0);
        for(bool expand:{true,false}){
            auto button=new QToolButton(rootActions);
            button->setObjectName(expand?"expandAll":"collapseAll");
            button->setIcon(activityIcon(expand?Activity::ExpandAll:Activity::CollapseAll));
            button->setIconSize(QSize(17,17));button->setFixedWidth(25);button->setAutoRaise(true);
            auto label=expand?QString("展开全部"):QString("收起全部");
            button->setToolTip(label);button->setAccessibleName(label);
            row->addWidget(button);
            connect(button,&QToolButton::clicked,this,[this,expand]{if(expand)expandContents();else{setProperty("expandSerial",property("expandSerial").toULongLong()+1);collapseAll();}});
        }
        rootActions->hide();
    }
};
