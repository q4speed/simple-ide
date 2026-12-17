// SPDX-License-Identifier: GPL-3.0-only
#include "extensionstate.h"
#include "rungutter.h"
#include "common/appearance.h"
#include "latesttask.h"
#include <QtWidgets>
namespace {
constexpr int margin = 3, marker = 8;
QThreadPool &discoveryPool() {
    static QThreadPool pool;
    static bool set = [] {
        pool.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(set);
    return pool;
}
} // namespace
struct RunGutter::Impl {
    RunGutter *api;
    QsciScintilla *code;
    QString file;
    quint64 revision = 0;
    QTimer timer;
    QList<launches::Entry> entries;
    launches::Registry registry;
    QStringList loadedDirectories;
    struct Input {
        QString file, text;
        quint64 revision;
        QStringList directories;
        launches::Registry previous;
    };
    struct Output {
        launches::Discovery result;
        quint64 revision;
        launches::Registry registry;
        QStringList directories;
    };
    LatestTask<Input, Output> *task;
    Impl(RunGutter *owner, QsciScintilla *editor) : api(owner), code(editor) {
        code->setMarginType(margin, QsciScintilla::SymbolMargin);
        code->setMarginMarkerMask(margin, 1 << marker);
        code->setMarginWidth(margin, 0);
        code->setMarginSensitivity(margin, true);
        QPixmap icon(16, 16);
        icon.fill(Qt::transparent);
        QPainter p(&icon);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#8fd0a1"), 1.4));
        p.setBrush(Qt::NoBrush);
        QPolygonF points;
        points << QPointF(4, 2) << QPointF(13, 8) << QPointF(4, 14);
        p.drawPolygon(points);
        p.end();
        code->markerDefine(icon, marker);
        timer.setSingleShot(true);
        timer.setInterval(220);
        task = new LatestTask<Input, Output>(api, &discoveryPool(), [](auto input, auto token) {
            input.previous.retainDirectories(input.directories);
            launches::Registry candidate(input.directories);
            auto registry = candidate.errors().isEmpty() ? candidate : input.previous;
            auto result = registry.discover(input.file, input.text, token);
            if (!candidate.errors().isEmpty())
                result.error = candidate.errors().join("\n");
            return Output{std::move(result), input.revision, std::move(registry), input.directories};
        });
        task->completed = [this](Output out) {
            if (out.revision != revision)
                return;
            registry = out.registry;
            loadedDirectories = out.directories;
            entries = out.result.entries;
            code->markerDeleteAll(marker);
            code->setMarginWidth(margin, entries.isEmpty() ? 0 : 20);
            code->setProperty("runEntryCount", entries.size());
            code->setProperty("runEntryDiagnostic", out.result.error);
            for (const auto &entry : entries)
                code->markerAdd(entry.line, marker);
        };
        QObject::connect(code, &QsciScintilla::textChanged, api, [this] { invalidate(); });
        QObject::connect(&timer, &QTimer::timeout, api, [this] {
            auto dirs = extensionstate::directories("launchProviders");
            if (file.isEmpty() || !api->activate || code->length() > 1024 * 1024)
                return;
            auto text = code->text();
            if (dirs == loadedDirectories && !registry.recognizes(file, text))
                return;
            task->submit({file, std::move(text), revision, dirs, registry});
        });
        QObject::connect(
            code, &QsciScintilla::marginClicked, api, [this](int clicked, int line, Qt::KeyboardModifiers) {
                if (clicked != margin || !api->activate)
                    return;
                QMenu menu(code);
                for (auto entry : entries)
                    if (entry.line == line) {
                        auto run = menu.addAction("Run '" + entry.name + "'");
                        QObject::connect(run, &QAction::triggered, api, [this, entry] {
                            if (api->activate)
                                api->activate(entry, launches::EntryAction::Run);
                        });
                        if (entry.debug) {
                            auto debug = menu.addAction("Debug '" + entry.name + "'");
                            debug->setToolTip(entry.debugHelp);
                            QObject::connect(debug, &QAction::triggered, api, [this, entry] {
                                if (api->activate)
                                    api->activate(entry, launches::EntryAction::Debug);
                            });
                        }
                        auto save = menu.addAction("Save as Run Configuration…");
                        QObject::connect(save, &QAction::triggered, api, [this, entry] {
                            if (api->activate)
                                api->activate(entry, launches::EntryAction::Save);
                        });
                    }
                if (!menu.actions().isEmpty()) {
                    auto point = QCursor::pos();
                    menu.exec(point);
                }
            });
    }
    void invalidate() {
        ++revision;
        task->invalidate();
        entries.clear();
        code->markerDeleteAll(marker);
        code->setMarginWidth(margin, 0);
        code->setProperty("runEntryCount", 0);
        timer.start();
    }
};
RunGutter::RunGutter(QsciScintilla *code) : QObject(code), impl(std::make_unique<Impl>(this, code)) {}
RunGutter::~RunGutter() = default;
void RunGutter::setFile(QString file) {
    impl->file = file;
    impl->loadedDirectories.clear();
    impl->invalidate();
}
