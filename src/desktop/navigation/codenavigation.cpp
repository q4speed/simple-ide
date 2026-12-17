#include "documentservice.h"
// SPDX-License-Identifier: GPL-3.0-only
#include "codenavigation.h"
#include "editor/editor.h"
#include "languageregistry.h"
#include "common/theme.h"
#include <Qsci/qscilexer.h>
namespace {
constexpr int linkIndicator = 21, linkTextIndicator = 22;
class Gesture final : public QObject {
    QsciScintilla *view;
    QPointer<QObject> observed;
    QTimer debounce;
    QPoint mouse;
    bool consumed = false, commandHeld = false;
    int markedStart = -1, markedEnd = -1;
    void keepCursor() {
        QTimer::singleShot(0, this, [this] {
            if (markedStart >= 0 && contains(markedStart, markedEnd))
                view->viewport()->setCursor(Qt::PointingHandCursor);
        });
    }
    void hover(bool resolve = true) {
        auto point = mouse;
        if (!commandHeld) {
            clear();
            return;
        }
        int pos = view->SendScintilla(QsciScintilla::SCI_POSITIONFROMPOINTCLOSE, point.x(), point.y());
        if (pos < 0) {
            clear();
            return;
        }
        int start = view->SendScintilla(QsciScintilla::SCI_WORDSTARTPOSITION, pos, true),
            end = view->SendScintilla(QsciScintilla::SCI_WORDENDPOSITION, pos, true);
        if (end <= start) {
            clear();
            return;
        }
        // Feedback follows the gesture immediately; resolution only prepares the click.
        if (resolve && query)
            query(pos, true, start, end);
        if (markedStart < 0 && contains(start, end))
            mark(start, end);
    }

  public:
    std::function<void(int, bool, int, int)> query;
    std::function<void()> canceled, prepare;
    explicit Gesture(QsciScintilla *editor) : QObject(editor), view(editor), observed(editor) {
        setObjectName("codeNavigationGesture");
        view->setMouseTracking(true);
        view->viewport()->setMouseTracking(true);
        // Observe modifier changes even while another pane has keyboard focus.
        qApp->installEventFilter(this);
        view->indicatorDefine(QsciScintilla::PlainIndicator, linkIndicator);
        view->setIndicatorForegroundColor(QColor(theme::accent), linkIndicator);
        view->indicatorDefine(QsciScintilla::TextColorIndicator, linkTextIndicator);
        view->setIndicatorForegroundColor(QColor(theme::accent), linkTextIndicator);
        debounce.setSingleShot(true);
        debounce.setInterval(75);
        connect(&debounce, &QTimer::timeout, this, [this] { hover(); });
    }
    void clear() {
        debounce.stop();
        if (markedStart < 0)
            return;
        markedStart = markedEnd = -1;
        for (int indicator : {linkIndicator, linkTextIndicator}) {
            view->SendScintilla(QsciScintilla::SCI_SETINDICATORCURRENT, indicator);
            view->SendScintilla(QsciScintilla::SCI_INDICATORCLEARRANGE, 0, view->length());
        }
        view->viewport()->unsetCursor();
    }
    bool contains(int start, int end) const {
        int pos = view->SendScintilla(QsciScintilla::SCI_POSITIONFROMPOINTCLOSE, mouse.x(), mouse.y());
        return commandHeld && view->isVisible() && pos >= start && pos < end;
    }
    void mark(int start, int end) {
        clear();
        if (commandHeld && end > start) {
            markedStart = start;
            markedEnd = end;
            for (int indicator : {linkIndicator, linkTextIndicator}) {
                view->SendScintilla(QsciScintilla::SCI_SETINDICATORCURRENT, indicator);
                view->SendScintilla(QsciScintilla::SCI_INDICATORFILLRANGE, start, end - start);
            }
            view->viewport()->setCursor(Qt::PointingHandCursor);
            keepCursor();
        }
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        // Application filters also run while the parent is losing its derived vtable.
        // QPointer alone clears later, in QObject's destructor, so verify the live type.
        if (!dynamic_cast<QsciScintilla *>(observed.data()))
            return false;
        const bool inEditor = object == view || object == view->viewport();
        if (event->type() == QEvent::ApplicationDeactivate ||
            (event->type() == QEvent::WindowDeactivate && object == view->window())) {
            commandHeld = false;
            clear();
        }
        if (event->type() == QEvent::KeyRelease) {
            auto e = static_cast<QKeyEvent *>(event);
            commandHeld = e->modifiers().testFlag(Qt::ControlModifier) && e->key() != Qt::Key_Control;
            if (!commandHeld)
                clear();
        }
        if (event->type() == QEvent::KeyPress) {
            auto e = static_cast<QKeyEvent *>(event);
            if (inEditor && e->key() == Qt::Key_Escape && canceled) {
                canceled();
                clear();
            }
            commandHeld = e->key() == Qt::Key_Control || e->modifiers().testFlag(Qt::ControlModifier);
            if (commandHeld && view->isVisible()) {
                mouse = view->viewport()->mapFromGlobal(QCursor::pos());
                if (view->viewport()->rect().contains(mouse)) {
                    hover(false);
                    debounce.start();
                }
            }
        }
        if (!inEditor)
            return false;
        if (event->type() == QEvent::FocusIn && prepare)
            prepare();
        if (event->type() == QEvent::MouseMove) {
            auto e = static_cast<QMouseEvent *>(event);
            mouse = e->position().toPoint();
            if (object == view)
                mouse = view->viewport()->mapFrom(view, mouse);
            commandHeld = e->modifiers().testFlag(Qt::ControlModifier);
            if (markedStart >= 0 && contains(markedStart, markedEnd)) {
                keepCursor();
                return false;
            }
            clear();
            if (commandHeld) {
                hover(false);
                debounce.start();
            }
        }
        if (event->type() == QEvent::Leave) {
            mouse = QPoint(-1, -1);
            clear();
        }
        if (event->type() == QEvent::FocusOut)
            clear();
        if (event->type() == QEvent::MouseButtonPress) {
            auto e = static_cast<QMouseEvent *>(event);
            if (e->button() == Qt::LeftButton && (e->modifiers() & Qt::ControlModifier)) {
                consumed = true;
                debounce.stop();
                int pos = view->SendScintilla(QsciScintilla::SCI_POSITIONFROMPOINTCLOSE,
                                              int(e->position().x()), int(e->position().y()));
                if (pos >= 0 && query)
                    query(pos, false, view->SendScintilla(QsciScintilla::SCI_WORDSTARTPOSITION, pos, true),
                          view->SendScintilla(QsciScintilla::SCI_WORDENDPOSITION, pos, true));
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonRelease && consumed) {
            consumed = false;
            return true;
        }
        return false;
    }
};
Gesture *gesture(Editor *editor) {
    return dynamic_cast<Gesture *>(
        editor->code->findChild<QObject *>("codeNavigationGesture", Qt::FindDirectChildrenOnly));
}
bool equal(const navigation::Location &a, const navigation::Location &b) {
    return a.path == b.path && a.line == b.line && a.column == b.column;
}
} // namespace
CodeNavigation::CodeNavigation(QWidget *widget) : QObject(widget), owner(widget) {
    setObjectName("codeNavigation");
}
void CodeNavigation::setProject(QString directory) {
    stop();
    root = directory;
    files.clear();
    history.clear();
    historyIndex = -1;
}
void CodeNavigation::stop() {
    for (auto editor : files.keys())
        if (auto link = gesture(editor))
            link->clear();
    lookup.reset();
    ++generation;
    const auto current = clients;
    clients.clear();
    for (auto client : current) {
        client->cancel();
        client->stop();
        QTimer::singleShot(1200, client, &QObject::deleteLater);
    }
}
navigation::Location CodeNavigation::position(Editor *editor) const {
    navigation::Location result{files.value(editor), 0, 0};
    if (!editor)
        return result;
    int column = 0;
    editor->code->getCursorPosition(&result.line, &column);
    auto start = editor->code->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE, result.line);
    auto pos = editor->code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS);
    result.column = QString::fromUtf8(editor->code->bytes(start, pos)).remove(QChar(0)).size();
    return result;
}
void CodeNavigation::attach(Editor *editor, QString path) {
    files[editor] = path;
    editor->setProperty("navigationPath", path);
    auto link = new Gesture(editor->code);
    link->canceled = [this] { cancelRequests(); };
    QPointer<Editor> target = editor;
    link->query = [this, target](int byte, bool preview, int start, int end) {
        if (target)
            query(target, byte, false, preview, start, end);
    };
    auto warmup = new QTimer(editor);
    warmup->setSingleShot(true);
    warmup->setInterval(600);
    link->prepare = [warmup] { warmup->start(); };
    connect(warmup, &QTimer::timeout, this, [this, target] {
        if (target && owner->isVisible() && target->code->isVisible())
            prepare(target);
    });
    warmup->start();
    auto timer = new QTimer(editor);
    timer->setSingleShot(true);
    timer->setInterval(200);
    connect(editor->code, &QsciScintilla::textChanged, this, [this, link, timer] {
        ++generation;
        lookup.reset();
        link->clear();
        for (auto client : clients)
            client->cancel();
        timer->start();
    });
    connect(timer, &QTimer::timeout, this, [this, target] {
        if (!target || !files.contains(target))
            return;
        const auto path = files.value(target);
        auto profile = navigation::profile(path);
        auto client = clients.value(profile.id);
        if (client && client->running() && target->code->length() <= 2 * 1024 * 1024)
            client->update(path, target->code->text(), profile.language);
    });
    connect(editor, &QObject::destroyed, this, [this, editor] {
        ++generation;
        lookup.reset();
        const auto path = files.take(editor);
        for (auto client : clients) {
            client->cancel();
            client->closeDocument(path);
        }
    });
}
void CodeNavigation::renamed(const QString &before, const QString &after) {
    cancelRequests();
    for (auto it = files.begin(); it != files.end(); ++it) {
        auto next = documents::renamedPath(it.value(), before, after);
        if (next == it.value()) continue;
        for (auto client : clients) client->closeDocument(it.value());
        it.value() = next;
        it.key()->setProperty("navigationPath", next);
        if (auto link = dynamic_cast<Gesture *>(it.key()->code->findChild<QObject *>("codeNavigationGesture")))
            link->clear();
    }
    for (auto &location : history) location.path = documents::renamedPath(location.path, before, after);
}
void CodeNavigation::prepare(Editor *editor) {
    if (editor && files.contains(editor) && editor->code->isVisible())
        query(editor, editor->code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS), false, true, -1, -1);
}
void CodeNavigation::go(Editor *editor, bool type) {
    if (!editor || !files.contains(editor))
        return;
    int pos = editor->code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS);
    query(editor, pos, type, false, pos, pos);
}
void CodeNavigation::query(Editor *editor, int byte, bool type, bool preview, int start, int end) {
    auto request = generation;
    const bool preparing = start < 0;
    if (preparing && lookup)
        return;
    QPointer<Editor> target = editor;
    auto path = files.value(editor);
    if (path.isEmpty())
        return;
    int line = editor->code->SendScintilla(QsciScintilla::SCI_LINEFROMPOSITION, byte);
    int base = editor->code->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE, line);
    int column = QString::fromUtf8(editor->code->bytes(base, byte)).remove(QChar(0)).size();
    navigation::Location source{path, line, column};
    auto local = navigation::localLink(path, editor->code->text(line), column, root);
    if (!preparing && !type && !local.targets.isEmpty()) {
        request = ++generation;
        if (preview) {
            auto text = editor->code->text(line);
            gesture(editor)->mark(base + text.left(local.start).toUtf8().size(),
                                  base + text.left(local.end).toUtf8().size());
        } else
            choose(editor, source, local.targets, request);
        return;
    }
    auto revision = qApp->property("navigationSettingsRevision").toULongLong(),
         extensionRevision = qApp->property("extensionsRevision").toULongLong();
    if (revision != settingsRevision || extensionRevision != extensionsRevision) {
        stop();
        settingsRevision = revision;
        extensionsRevision = extensionRevision;
        request = ++generation;
    }
    if (!preparing) {
        int wordStart = editor->code->SendScintilla(QsciScintilla::SCI_WORDSTARTPOSITION, byte, true);
        int wordEnd = editor->code->SendScintilla(QsciScintilla::SCI_WORDENDPOSITION, byte, true);
        if (wordEnd <= wordStart)
            return;
        start = wordStart;
        end = wordEnd;
        if (lookup && lookup->editor == editor && lookup->start == start && lookup->end == end &&
            lookup->type == type) {
            bool valid = !lookup->ready || lookup->age.elapsed() < 2000;
            QHash<QString, int> changedTargets;
            if (lookup->ready)
                for (int i = 0; i < lookup->reply.locations.size(); ++i) {
                    QFileInfo file(lookup->reply.locations[i].path);
                    if (!file.exists() || lookup->stamps[i] != qMakePair(file.lastModified(), file.size())) {
                        valid = false;
                        changedTargets[file.absoluteFilePath()] = file.exists() ? 2 : 3;
                    }
                }
            if (!changedTargets.isEmpty())
                for (auto client : clients)
                    client->filesChanged(changedTargets);
            if (valid) {
                lookup->source = source;
                if (!preview) {
                    lookup->activate = true;
                    if (lookup->ready)
                        choose(editor, source, lookup->reply.locations, generation);
                } else if (lookup->ready)
                    gesture(editor)->mark(start, end);
                return;
            }
        }
    }
    request = ++generation;
    lookup.reset();
    for (auto client : clients)
        client->cancel();
    auto profile = navigation::profile(path);
    auto report = [this, preview](QString message) {
        if (!preview && feedback)
            feedback(message);
    };
    if (profile.id.isEmpty()) {
        report("当前语言的符号跳转尚未接入；明确的本地文件路径可以直接跳转。");
        return;
    }
    if (editor->code->length() > 2 * 1024 * 1024) {
        report("此文件超过 2 MiB，暂不启用语言服务跳转。");
        return;
    }
    auto server = navigation::server(profile, root);
    if (server.id.isEmpty()) {
        report("此语言服务已禁用，可在“导航 → 语言服务”中启用。");
        return;
    }
    if (!server.configurationError.isEmpty()) {
        report(server.configurationError);
        return;
    }
    if (server.program.isEmpty() || !QFileInfo(server.program).isExecutable()) {
        report("找不到 " + profile.program + "，请在“导航 → 语言服务”中选择已安装的可执行文件。");
        return;
    }
    auto client = clients.value(profile.id);
    if (!client) {
        if (clients.size() >= 2)
            stop();
        client = new navigation::Client(server, root, this);
        clients[profile.id] = client;
        request = ++generation;
    }
    for (auto value : clients)
        value->cancel();
    int budget = 0, count = 0;
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (navigation::profile(it.value()).id != profile.id || it.key()->code->length() > 2 * 1024 * 1024)
            continue;
        if (it.key() != editor && !it.key()->code->isModified()) {
            client->closeDocument(it.value());
            continue;
        }

        ++count;
        budget += it.key()->code->length();
        if (count > 64 || budget > 8 * 1024 * 1024) {
            report("当前语言的同步资源超过 64 个文件或 8 MiB，请关闭部分标签后重试。");
            return;
        }
        client->update(it.value(), it.key()->code->text(), navigation::profile(it.value()).language);
    }
    if (preparing) {
        client->prepare();
        return;
    }
    auto pending = std::make_shared<Lookup>();
    pending->editor = editor;
    pending->start = start;
    pending->end = end;
    pending->type = type;
    pending->activate = !preview;
    pending->source = source;
    lookup = pending;
    client->query(path, line, column, type,
                  [this, target, request, pending, start, end](navigation::Reply reply) {
                      if (!target || generation != request ||
                          qApp->property("extensionsRevision").toULongLong() != extensionsRevision)
                          return;
                      pending->reply = reply;
                      pending->ready = true;
                      pending->age.start();
                      for (const auto &location : reply.locations) {
                          QFileInfo file(location.path);
                          pending->stamps << qMakePair(file.lastModified(), file.size());
                      }
                      if (!reply.error.isEmpty() || reply.locations.isEmpty())
                          lookup.reset();
                      if (!pending->activate) {
                          if (reply.error.isEmpty() && !reply.locations.isEmpty() &&
                              gesture(target)->contains(start, end))
                              gesture(target)->mark(start, end);
                          return;
                      }
                      if (!reply.error.isEmpty()) {
                          if (feedback)
                              feedback(reply.error);
                          return;
                      }
                      if (reply.locations.isEmpty()) {
                          if (feedback)
                              feedback("没有找到可跳转的定义。");
                          return;
                      }
                      choose(target, pending->source, reply.locations, request);
                  });
}
void CodeNavigation::choose(Editor *editor, navigation::Location source, QList<navigation::Location> targets,
                            quint64 request) {
    auto target = targets.first();
    if (targets.size() > 1) {
        QMenu menu;
        menu.setObjectName("navigationTargets");
        menu.addSection("选择跳转目标");
        for (int i = 0; i < targets.size(); ++i) {
            const auto &item = targets[i];
            menu.addAction(QDir(root).relativeFilePath(item.path) + ":" + QString::number(item.line + 1))
                ->setData(i);
        }
        QPointer<CodeNavigation> guard(this);
        QPointer<Editor> origin = editor;
        auto action = menu.exec(QCursor::pos());
        if (!guard || !origin || generation != request || !action)
            return;
        target = targets[action->data().toInt()];
    }
    jump(source, target);
}
void CodeNavigation::jump(navigation::Location source, navigation::Location target) {
    if (!QFileInfo(target.path).isFile()) {
        if (feedback)
            feedback("跳转目标已不存在：" + target.path);
        return;
    }
    while (history.size() > historyIndex + 1)
        history.removeLast();
    if (history.isEmpty() || !equal(history.last(), source))
        history << source;
    if (!equal(history.last(), target))
        history << target;
    while (history.size() > 100)
        history.removeFirst();
    historyIndex = history.size() - 1;
    if (openTarget)
        openTarget(target);
}
void CodeNavigation::filesChanged(const QHash<QString, QByteArray> &before,
                                  const QHash<QString, QByteArray> &after) {
    if (before.isEmpty())
        return;
    bool active = false;
    for (auto client : clients)
        if (client->running())
            active = true;
    if (!active)
        return;
    QHash<QString, int> changes;
    for (auto it = after.begin(); it != after.end(); ++it)
        if (before.value(it.key()) != it.value())
            changes[QDir(root).filePath(it.key())] = before.contains(it.key()) ? 2 : 1;
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key()))
            changes[QDir(root).filePath(it.key())] = 3;
    if (changes.isEmpty())
        return;
    if (changes.size() > 512) {
        stop();
        return;
    }
    cancelRequests();
    for (const auto &id : clients.keys()) {
        auto client = clients.value(id);
        if (client->restartRequired(changes)) {
            clients.remove(id);
            client->stop();
            QTimer::singleShot(1200, client, &QObject::deleteLater);
        } else
            client->filesChanged(changes);
    }
}
void CodeNavigation::cancelRequests() {
    lookup.reset();
    ++generation;
    for (auto client : clients)
        client->cancel();
    for (auto editor : files.keys())
        if (auto link = gesture(editor))
            link->clear();
}
void CodeNavigation::back(Editor *current) {
    if (historyIndex > 0 && openTarget) {
        if (current && files.contains(current))
            history[historyIndex] = position(current);
        ++generation;
        openTarget(history[--historyIndex]);
    }
}
void CodeNavigation::forward(Editor *current) {
    if (historyIndex + 1 < history.size() && openTarget) {
        if (current && files.contains(current))
            history[historyIndex] = position(current);
        ++generation;
        openTarget(history[++historyIndex]);
    }
}
