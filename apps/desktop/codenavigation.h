// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "navigation.h"
#include <QtWidgets>
#include <memory>
class Editor;
class CodeNavigation final : public QObject {
    QWidget *owner;
    QString root;
    QHash<Editor *, QString> files;
    QHash<QString, navigation::Client *> clients;
    QList<navigation::Location> history;
    int historyIndex = -1;
    quint64 generation = 0, settingsRevision = 0, extensionsRevision = 0;
    struct Lookup {
        QPointer<Editor> editor;
        int start = 0, end = 0;
        bool type = false, activate = false;
        navigation::Location source;
        navigation::Reply reply;
        bool ready = false;
        QElapsedTimer age;
        QList<QPair<QDateTime, qint64>> stamps;
    };
    std::shared_ptr<Lookup> lookup;
    void query(Editor *, int byte, bool type, bool preview, int start, int end);
    void choose(Editor *, navigation::Location, QList<navigation::Location>, quint64);
    void jump(navigation::Location, navigation::Location);

  public:
    explicit CodeNavigation(QWidget *);
    void setProject(QString);
    void attach(Editor *, QString path);
    void renamed(const QString &before, const QString &after);
    void prepare(Editor *);
    void go(Editor *, bool type = false);
    void back(Editor *current = nullptr);
    void forward(Editor *current = nullptr);
    void stop();
    void cancelRequests();
    void filesChanged(const QHash<QString, QByteArray> &before, const QHash<QString, QByteArray> &after);
    void configure();
    bool canBack() const { return historyIndex > 0; }
    bool canForward() const { return historyIndex + 1 < history.size(); }
    navigation::Location position(Editor *) const;
    std::function<void(navigation::Location)> openTarget;
    std::function<void(QString)> feedback;
};
