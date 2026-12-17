// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "settings/extensionmanager.h"
#include "projectwindow_p.h"
void ProjectWindow::history(bool file, const QString &explicitPath) {
    auto path = !explicitPath.isNull() ? explicitPath : file ? docs.value(active()).path : QString();
    QDialog dlg(this);
    dlg.setWindowTitle("最近修改 · 72 小时");
    dlg.resize(690, 430);
    auto l = new QVBoxLayout(&dlg);
    dialogui::arrange(l);
    auto scope = new QCheckBox("只看 " + path);
    scope->setChecked(!path.isEmpty());
    scope->setVisible(!path.isEmpty());
    l->addWidget(scope);
    auto list = new QListWidget;
    l->addWidget(list);
    auto more = new QPushButton("加载更早记录");
    l->addWidget(more);
    auto owner = ws;
    int generation = 0;
    qint64 cursor = 0;
    auto fill = [&](bool reset) {
        if (reset) {
            list->clear();
            cursor = std::numeric_limits<qint64>::max();
            ++generation;
        }
        more->setEnabled(false);
        auto request = generation;
        auto query = scope->isChecked() ? path : QString{};
        tasks::read(
            &dlg, [owner, query, cursor] { return owner->history(query, cursor); },
            [&, request](const QList<Record> &rows) {
                if (request != generation)
                    return;
                for (const auto &r : rows) {
                    auto item =
                        new QListWidgetItem(QDateTime::fromSecsSinceEpoch(r.time).toString("MM-dd HH:mm:ss") +
                                                "    " + r.kind + "    " + r.path,
                                            list);
                    item->setData(Qt::UserRole, r.id);
                    item->setData(Qt::UserRole + 1, r.path);
                    cursor = r.id;
                }
                if (!list->count()) {
                    auto item = new QListWidgetItem("暂无记录 · 工作区打开后的文件变化会显示在这里", list);
                    item->setFlags(Qt::NoItemFlags);
                }
                more->setVisible(rows.size() == 200);
                more->setEnabled(true);
            });
    };
    fill(true);
    connect(more, &QPushButton::clicked, &dlg, [&] { fill(false); });
    connect(scope, &QCheckBox::toggled, &dlg, [&] { fill(true); });
    auto viewRecord = [&](QListWidgetItem *item) {
        if (!item || !item->data(Qt::UserRole).isValid() || !list->isEnabled())
            return;
        list->setEnabled(false);
        auto path = item->data(Qt::UserRole + 1).toString();
        auto id = item->data(Qt::UserRole).toLongLong();
        tasks::read(
            &dlg, [owner, id] { return owner->record(id); },
            [&, path](const HistoryVersion &r) {
                list->setEnabled(true);
                if (!r.available) {
                    dialogui::notice(&dlg, "历史预览", "此版本已过期或没有可预览的正文");
                    return;
                }
                auto e = new Editor;
                e->syntaxDiagnostic = [this, path](QString error) {
                    message("语法着色 · " + path + " · " + error, systemmessages::State::Warning);
                };
                e->viewChanged = [this] { updateMode(); };
                e->load(ws->root + "/" + path, readText(r.after), true);
                e->setBaseline(readText(r.before));
                tabs->setCurrentIndex(
                    tabs->addTab(e, projectIcon(path, false), "历史 · " + QFileInfo(path).fileName()));
                e->applyShortcuts();
                dlg.accept();
            });
    };
    connect(list, &QListWidget::itemClicked, &dlg, viewRecord);
    connect(list, &QListWidget::itemActivated, &dlg, viewRecord);
    dlg.exec();
}

void ProjectWindow::applyExtensions(bool force) {
    if (codeNavigation)
        codeNavigation->stop();
    rebuildExtensions(force);
    if (runController)
        runController->refreshProviders();
    for (int i = 0; i < tabs->count(); ++i)
        if (auto editor = dynamic_cast<Editor *>(tabs->widget(i)))
            editor->refreshLanguages();
}
void ProjectWindow::rebuildExtensions(bool force) {
    auto issues = languages::reload(force);
    issues.append(plugins::reload(force));
    auto diagnostic = issues.join("\n");
    if (!diagnostic.isEmpty() && diagnostic != lastExtensionError)
        message("扩展配置未更新，保留上一有效版本：" + diagnostic, systemmessages::State::Warning);
    lastExtensionError = diagnostic;
    languageVersion = languages::registry().generation();
    pluginVersion = plugins::registry().generation();
    extensions->clear();
    extensions->addAction("扩展管理…", this, [this] {
        extensionmanager::Dialog dialog(this);
        dialog.exec();
        QTimer::singleShot(0, this, [this] { applyExtensions(true); });
    });
    extensions->addSeparator();
    for (const auto &command : plugins::registry().commands()) {
        auto action = extensions->addAction(command.title, this, [this, command] {
            auto selection = active() ? active()->code->selectedText() : QString{};
            auto root = ws->root;
            auto accepted = extensionTasks->run(
                [command, selection](processes::Cancellation token) {
                    return plugins::invoke(command, selection, token);
                },
                [this, command, root](processes::Result result) {
                    auto response = plugins::response(result);
                    systemmessages::center().publish(
                        "扩展", command.title,
                        response.error.isEmpty() ? systemmessages::State::Success
                                                 : systemmessages::State::Error,
                        response.error.isEmpty() ? response.message : response.error, root);
                });
            if (!accepted)
                message("扩展任务已达到并发上限，请等待当前任务结束。", systemmessages::State::Warning);
        });
        shortcuts::bind(action, "plugin/" + command.id, "扩展");
        addAction(action);
    }
}
