#pragma once
#include <QtWidgets>
#include "activityicons.h"

class ProjectTreeItem final : public QTreeWidgetItem {
  public:
    using QTreeWidgetItem::QTreeWidgetItem;
    static constexpr int GitIgnoredRole = Qt::UserRole + 4;
    bool operator<(const QTreeWidgetItem &other) const override {
        const bool ignored = data(0, GitIgnoredRole).toBool();
        const bool otherIgnored = other.data(0, GitIgnoredRole).toBool();
        if (ignored != otherIgnored)
            return ignored;
        bool file = data(0, Qt::UserRole).isValid(), otherFile = other.data(0, Qt::UserRole).isValid();
        if (file != otherFile)
            return !file;
        return text(0).compare(other.text(0), Qt::CaseInsensitive) < 0;
    }
};

inline QIcon projectIcon(const QString &name, bool folder) {
    // Icon hue indicates file family; label colour remains reserved for version status.
    struct Glyph {
        QString label;
        QColor color;
    };
    static const QHash<QString, Glyph> styles = {
        {"cpp", {"C++", "#87baff"}}, {"cc", {"C++", "#87baff"}},  {"h", {"H", "#a1b7db"}},
        {"hpp", {"H++", "#a1b7db"}}, {"c", {"C", "#87baff"}},     {"py", {"Py", "#e3bf74"}},
        {"js", {"JS", "#dfc576"}},   {"ts", {"TS", "#84bee8"}},   {"java", {"J", "#e2aa84"}},
        {"go", {"Go", "#8dd6df"}},   {"rs", {"Rs", "#e3ac90"}},   {"md", {"M↓", "#c0b0ef"}},
        {"json", {"{}", "#d5c281"}}, {"yaml", {":", "#c9ad8c"}},  {"yml", {":", "#c9ad8c"}},
        {"sh", {">_", "#a2c5ac"}},   {"cmake", {"△", "#9bb6bf"}}, {"png", {"▧", "#c8a6bb"}},
        {"jpg", {"▧", "#c8a6bb"}},   {"svg", {"▧", "#c8a6bb"}},   {"html", {"<>", "#d9af8c"}},
        {"css", {"#", "#b4a3df"}},   {"sql", {"DB", "#90b9cc"}}};
    auto ext = name == "CMakeLists.txt" ? QString("cmake") : QFileInfo(name).suffix().toLower();
    auto glyph = styles.value(ext, {"≡", QColor("#a9b4c1")});
    QString key = folder ? "folder" : ext == "vue" ? "vue" : glyph.label + glyph.color.name();
    static QHash<QString, QIcon> cache;
    if (cache.contains(key))
        return cache.value(key);
    QPixmap pm(48, 48);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(Qt::NoPen);
    if (folder) {
        QPainterPath tab, body;
        tab.addRoundedRect(QRectF(2, 5, 9, 7), 1.5, 1.5);
        body.addRoundedRect(QRectF(2, 8, 20, 12), 2, 2);
        p.setBrush(QColor("#54575b"));
        p.setPen(QPen(QColor(255, 255, 255, 165), 1.0));
        p.drawPath(tab.united(body));
    } else if (ext == "vue") {
        // Vector V mark stays crisp at tree and tab icon sizes; no badge background.
        p.setBrush(QColor("#41b883"));
        p.drawPolygon(QPolygonF{QPointF(1, 3), QPointF(6, 3), QPointF(12, 13),
                                QPointF(18, 3), QPointF(23, 3), QPointF(12, 22)});
        p.setBrush(QColor("#35495e"));
        p.drawPolygon(QPolygonF{QPointF(6, 3), QPointF(9, 3), QPointF(12, 8),
                                QPointF(15, 3), QPointF(18, 3), QPointF(12, 13)});
    } else {
        auto bg = glyph.color;
        bg.setAlpha(42);
        p.setBrush(bg);
        p.drawRoundedRect(QRectF(1, 2, 22, 20), 4, 4);
        QFont f = QApplication::font();
        f.setBold(true);
        f.setPixelSize(glyph.label.size() > 2 ? 9 : 12);
        p.setFont(f);
        p.setPen(glyph.color);
        p.drawText(QRect(0, 0, 24, 24), Qt::AlignCenter, glyph.label);
    }
    p.end();
    pm.setDevicePixelRatio(2);
    return cache.insert(key, QIcon(pm)).value();
}


// Keep root actions anchored to the visible viewport edge, independent of column width.
class ProjectTree final : public QTreeWidget {
public:
    std::function<void(const QString &)> deleteRequested;

protected:
    void keyPressEvent(QKeyEvent *event) override {
        if ((event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) &&
            event->modifiers() == Qt::NoModifier) {
            event->accept();
            auto item = currentItem();
            if (!event->isAutoRepeat() && item && item->isSelected() && deleteRequested) {
                const auto path = item->data(0, Qt::UserRole).toString();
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
