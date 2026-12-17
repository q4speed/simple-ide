// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
namespace systemmessages {
enum class State { Running, Success, Warning, Error, Canceled, Info };
struct Entry { QString id, source, title, root, details; State state=State::Info; QDateTime started,finished; int exitCode=0; };
class Center final:public QAbstractListModel {
    QList<Entry> entries;
    QString storage;
    void save();
public:
    explicit Center(QString storage,QObject* parent=nullptr);
    int rowCount(const QModelIndex& parent={})const override;
    QVariant data(const QModelIndex&,int role)const override;
    const Entry* entry(int row)const;
    QString begin(QString source,QString title,QString root={},QString details={});
    void append(const QString& id,const QString& text);
    void finish(const QString& id,State state,int exitCode=0);
    void publish(QString source,QString title,State state=State::Info,QString details={},QString root={});
    void clearFinished();
};
QString stateText(State);
Center& center();
QAction* install(QMainWindow*, QMenu* viewMenu=nullptr);
void show(QMainWindow*);
}
