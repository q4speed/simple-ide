// SPDX-License-Identifier: GPL-3.0-only
#include "activityicons.h"
#include "appearance.h"
#include "backgroundwait.h"
#include "changedfilesview.h"
#include "changelists.h"
#include "commitmessage.h"
#include "commitmodel.h"
#include "editor.h"
#include "gitactions.h"
#include "gitui.h"
#include "layoutstate.h"
#include "systemmessages.h"
#include "treeappearance.h"
#include <QtConcurrent>
namespace {
QString messageComposer(QWidget *parent, const QString &root, const QStringList &paths) {
    QDialog dialog(parent);
    dialog.setObjectName("commitMessageBuilder");
    dialog.setWindowTitle("Commit Message");
    dialog.resize(760, 650);
    QVBoxLayout layout(&dialog);
    layout.setContentsMargins(24, 24, 24, 24);
    layout.setSpacing(14);
    QFormLayout form;
    form.setHorizontalSpacing(18);
    form.setVerticalSpacing(12);
    layout.addLayout(&form);
    QComboBox type;
    type.setObjectName("commitType");
    for (auto pair : {qMakePair("feat", "A new feature"), qMakePair("fix", "A bug fix"),
                      qMakePair("docs", "Documentation"), qMakePair("style", "Formatting"),
                      qMakePair("refactor", "Code refactoring"), qMakePair("perf", "Performance"),
                      qMakePair("test", "Tests"), qMakePair("build", "Build system / dependencies"),
                      qMakePair("ci", "Continuous integration"), qMakePair("chore", "Maintenance"),
                      qMakePair("revert", "Revert a change")})
        type.addItem(QString(pair.first) + " — " + pair.second, pair.first);
    form.addRow("Type", &type);
    QComboBox scope;
    scope.setObjectName("commitScope");
    scope.setEditable(true);
    scope.addItem("");
    auto key =
        "commit/scopes/" +
        QString::fromLatin1(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
    QStringList scopes = QSettings().value(key).toStringList();
    for (const auto &path : paths) {
        auto folder = QFileInfo(path).path();
        if (folder != ".") {
            scopes << folder.section('/', 0, 0) << folder.section('/', -1);
        }
    }
    scopes.removeDuplicates();
    scopes.removeAll(QString{});
    scopes.sort();
    scope.addItems(scopes);
    form.addRow("Scope", &scope);
    QLineEdit summary;
    summary.setObjectName("commitSummary");
    summary.setPlaceholderText("必填：简短描述本次修改");
    form.addRow("Summary", &summary);
    QPlainTextEdit body;
    body.setObjectName("commitBody");
    body.setMaximumHeight(95);
    form.addRow("Body", &body);
    QPlainTextEdit breaking;
    breaking.setObjectName("commitBreaking");
    breaking.setMaximumHeight(65);
    breaking.setPlaceholderText("可选：不兼容变更，生成 ! 与 BREAKING CHANGE footer");
    form.addRow("Breaking changes", &breaking);
    QLineEdit issues;
    issues.setObjectName("commitIssues");
    issues.setPlaceholderText("可选，例如 123, #456");
    form.addRow("Closed issues", &issues);
    QLabel label("Preview");
    layout.addWidget(&label);
    QPlainTextEdit preview;
    preview.setObjectName("commitMessagePreview");
    preview.setReadOnly(true);
    preview.setFont(appearance::codeFont());
    layout.addWidget(&preview, 1);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Cancel)->setText("Cancel");
    auto ok = buttons.button(QDialogButtonBox::Ok);
    ok->setText("OK");
    ok->setProperty("primary", true);
    layout.addWidget(&buttons);
    auto generated = [&] {
        return commitmessage::format({type.currentData().toString(), scope.currentText(), summary.text(),
                                      body.toPlainText(), breaking.toPlainText(), issues.text()});
    };
    auto update = [&] {
        auto value = generated();
        preview.setPlainText(value);
        ok->setEnabled(!value.isEmpty() && !scope.currentText().contains(QRegularExpression("[()\\r\\n]")));
    };
    for (auto input : {&summary, &issues})
        QObject::connect(input, &QLineEdit::textChanged, &dialog, update);
    for (auto input : {&body, &breaking})
        QObject::connect(input, &QPlainTextEdit::textChanged, &dialog, update);
    QObject::connect(&type, &QComboBox::currentIndexChanged, &dialog, update);
    QObject::connect(&scope, &QComboBox::currentTextChanged, &dialog, update);
    update();
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    auto used = scope.currentText().trimmed();
    if (!used.isEmpty()) {
        scopes.removeAll(used);
        scopes.prepend(used);
        while (scopes.size() > 30)
            scopes.removeLast();
        QSettings().setValue(key, scopes);
    }
    return generated();
}

class CommitDialog final : public QDialog {
    QString root;
    QWidget *owner;
    std::shared_ptr<changelists::Store> lists;
    QComboBox *changelist;
    QString classificationError;
    QHash<QString, int> groupSources;
    QString selectionKey() const {
        return changelist->currentData().toString() + ":" + QString::number(int(mode()));
    }
    void chooseListSource() {
        auto id = changelist->currentData().toString();
        if (!groupSources.contains(id)) {
            bool staged = false;
            for (const auto &file : state.files)
                if (lists->owner(file.path) == id)
                    staged |= file.staged();
            groupSources[id] = staged ? 1 : 0;
        }
        QSignalBlocker block(source);
        source->setCurrentIndex(groupSources[id]);
    }
    void updateLists() {
        QSignalBlocker block(changelist);
        auto current = changelist->currentData().toString();
        if (!lists->contains(current))
            current = lists->defaultId();
        changelist->clear();
        QHash<QString, int> counts;
        for (const auto &file : state.files)
            ++counts[lists->owner(file.path)];
        for (const auto &list : lists->lists()) {
            int count = counts.value(list.id);
            changelist->addItem(list.name + (list.id == lists->defaultId() ? " · default" : "") +
                                    QString(" (%1)").arg(count),
                                list.id);
        }
        changelist->setCurrentIndex(changelist->findData(current));
    }
    commitmodel::State state;
    ChangedFilesView *files;
    QComboBox *source;
    QPlainTextEdit *message;
    QLineEdit *author;
    QCheckBox *amend, *signoff;
    QLabel *branch, *status, *diffTitle, *previewNotice;
    Editor *comparison;
    QToolButton *submit, *refreshButton;
    QWidget *inputs, *optionsPane;
    QTimer debounce;
    bool updating = false, preparing = false, rebuild = false, refreshing = false, committing = false;
    bool previewing = false, previewAgain = false;
    QString shownSource;
    quint64 revision = 0, planRevision = 0, previewRevision = 0;
    QMap<QString, QSet<QString>> selections;
    QSet<QString> initialized;
    commitmodel::PlanPtr plan;
    QStringList selectedPaths() const {
        auto result = selections.value(selectionKey()).values();
        result.sort();
        return result;
    }
    commitmodel::Source mode() const { return commitmodel::Source(source->currentData().toInt()); }
    void enabled() {
        changelist->setEnabled(!committing && !refreshing);
        source->setEnabled(!committing && !refreshing);
        optionsPane->setEnabled(!committing && !refreshing);
        submit->setEnabled(classificationError.isEmpty() && lists->error().isEmpty() && !files->loading() &&
                           !committing && !refreshing && !preparing && plan && planRevision == revision &&
                           plan->error.isEmpty() && !message->toPlainText().trimmed().isEmpty() &&
                           (plan->hasChanges || amend->isChecked() || !plan->operation.isEmpty()));
    }
    void schedule() {
        if (updating || committing)
            return;
        ++revision;
        ++previewRevision;
        plan.reset();
        comparison->hide();
        previewNotice->setText("正在准备 diff…");
        previewNotice->show();
        enabled();
        debounce.start();
    }
    void populate() {
        updating = true;
        auto current = files->currentPath();
        auto index = selectionKey();
        shownSource = index;
        QSet<QString> eligible;
        for (const auto &file : state.files)
            if (lists->owner(file.path) == changelist->currentData().toString() &&
                (mode() != commitmodel::Source::Index || file.staged()))
                eligible.insert(file.path);
        if (!initialized.contains(index)) {
            selections[index] = eligible;
            initialized.insert(index);
        } else
            selections[index].intersect(eligible);
        QList<filetree::Entry> entries;
        entries.reserve(eligible.size());
        for (const auto &file : state.files) {
            if (!eligible.contains(file.path))
                continue;
            char kind = mode() == commitmodel::Source::Index ? file.index : file.work;
            if (kind == ' ')
                kind = file.index;
            entries << filetree::Entry{file.path, kind, QString(QChar(file.index)) + QChar(file.work)};
        }
        files->setEntries(QFileInfo(root).fileName(), std::move(entries), true, selections[index], current);
        updating = false;
        schedule();
    }
    void prepare() {
        if (committing || refreshing)
            return;
        if (preparing) {
            rebuild = true;
            return;
        }
        preparing = true;
        rebuild = false;
        enabled();
        auto request = revision;
        auto paths = selectedPaths();
        auto selectedMode = mode();
        status->setText(QString("%1 files · 正在准备 commit 快照…").arg(paths.size()));
        auto watcher = new QFutureWatcher<commitmodel::PlanPtr>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request] {
            auto result = watcher->result();
            watcher->deleteLater();
            preparing = false;
            if (request == revision) {
                plan = result;
                planRevision = request;
                status->setText(plan->error.isEmpty()
                                    ? QString("%1 files · %2")
                                          .arg(plan->paths.size())
                                          .arg(plan->hasChanges ? "有可提交的变更" : "没有内容变化")
                                    : plan->error);
                preview();
            }
            enabled();
            if (rebuild || request != revision)
                debounce.start(0);
        });
        watcher->setFuture(QtConcurrent::run(commitmodel::prepare, root, paths, selectedMode));
    }
    void preview() {
        ++previewRevision;
        if (!plan || !plan->error.isEmpty())
            return;
        auto path = files->currentPath();
        if (path.isEmpty()) {
            comparison->hide();
            previewNotice->setText("请选择文件查看 diff。");
            previewNotice->show();
            return;
        }
        if (previewing) {
            previewAgain = true;
            return;
        }
        previewing = true;
        previewAgain = false;
        auto request = previewRevision;
        auto snapshot = plan;
        auto selected = plan->paths.contains(path);
        auto selectedMode = mode();
        diffTitle->setText("Diff · " + path + (selected ? QString{} : " · 未勾选"));
        comparison->hide();
        previewNotice->setText("正在读取文件版本…");
        previewNotice->show();
        auto watcher = new QFutureWatcher<commitmodel::Preview>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, path] {
            auto value = watcher->result();
            watcher->deleteLater();
            previewing = false;
            if (request == previewRevision) {
                if (value.text) {
                    comparison->load(QDir(root).filePath(path), value.after, true, false);
                    comparison->setBaseline(value.before);
                    comparison->applyShortcuts(owner);
                    comparison->show();
                    comparison->toggleSideBySide();
                    previewNotice->hide();
                } else {
                    comparison->hide();
                    previewNotice->setText(value.error.isEmpty() ? value.notice : value.error);
                    previewNotice->show();
                }
            }
            if (previewAgain || request != previewRevision)
                preview();
        });
        watcher->setFuture(QtConcurrent::run([snapshot, selected, path, selectedMode] {
            auto value = selected ? snapshot : commitmodel::prepare(snapshot->root, {path}, selectedMode);
            return commitmodel::preview(value, path);
        }));
    }
    void refresh() {
        if (committing || refreshing)
            return;
        refreshing = true;
        ++revision;
        ++previewRevision;
        plan.reset();
        enabled();
        inputs->setEnabled(false);
        refreshButton->setEnabled(false);
        status->setText("正在读取 git status…");
        auto watcher = new QFutureWatcher<commitmodel::State>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            state = watcher->result();
            watcher->deleteLater();
            inputs->setEnabled(true);
            refreshButton->setEnabled(true);
            if (!state.error.isEmpty()) {
                refreshing = false;
                status->setText(state.error);
                enabled();
                return;
            }
            branch->setText("branch · " +
                            (state.branch.isEmpty() ? "HEAD " + state.head.left(8) : state.branch));
            QSet<QString> changed;
            for (const auto &file : state.files)
                changed << file.path;
            classificationError = lists->observe(changed);
            refreshing = false;
            updateLists();
            chooseListSource();
            if (!classificationError.isEmpty()) {
                status->setText(classificationError);
                enabled();
                return;
            }
            amend->setEnabled(!state.head.isEmpty() && state.operation.isEmpty());
            if (!amend->isEnabled())
                amend->setChecked(false);
            author->setPlaceholderText(amend->isChecked() ? state.lastAuthor : state.author);
            populate();
        });
        watcher->setFuture(QtConcurrent::run(commitmodel::readState, root));
    }
    void commit(bool pushAfter) {
        if (!submit->isEnabled() || !plan)
            return;
        if (!author->text().trimmed().isEmpty() &&
            !QRegularExpression("^.+ <[^<>]+>$").match(author->text().trimmed()).hasMatch()) {
            QMessageBox::warning(this, "Author", "请使用 Name <email> 格式，留空则沿用 Git 的作者信息。");
            return;
        }
        if (amend->isChecked()) {
            QMessageBox confirm(QMessageBox::Question, "commit --amend",
                                "将重写最后一次 commit：" + plan->head.left(8),
                                QMessageBox::Ok | QMessageBox::Cancel, this);
            confirm.setOption(QMessageBox::Option::DontUseNativeDialog);
            confirm.setDefaultButton(QMessageBox::Cancel);
            if (confirm.exec() != QMessageBox::Ok)
                return;
        }
        committing = true;
        inputs->setEnabled(false);
        refreshButton->setEnabled(false);
        enabled();
        status->setText("正在核对 commit 内容…");
        auto watcher = new QFutureWatcher<commitmodel::Validated>(this);
        auto snapshot = plan;
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, pushAfter] {
            auto checked = watcher->result();
            watcher->deleteLater();
            if (!checked.error.isEmpty()) {
                committing = false;
                inputs->setEnabled(true);
                refreshButton->setEnabled(true);
                status->setText(checked.error);
                systemmessages::center().publish("Git", "commit · 内容已变化", systemmessages::State::Warning,
                                                 checked.error, root);
                QMessageBox::information(this, "commit 内容已变化", checked.error);
                refresh();
                return;
            }
            bool executed = false;
            auto text = message->toPlainText();
            commitmodel::Options options{amend->isChecked(), signoff->isChecked(), author->text()};
            auto result = background::wait(
                this, "正在核对 commit…",
                [this, checked, text, options, &executed](processes::Cancellation cancel) {
                    return commitmodel::commit(
                        checked, text, options,
                        [this, cancel, &executed](const auto &args, const auto &env, const auto &input) {
                            if (cancel->load())
                                return gitprocess::Result{
                                    -1, {}, "commit 已取消", processes::Failure::Canceled};
                            gitprocess::Result value;
                            QMetaObject::invokeMethod(
                                this,
                                [&] {
                                    executed = true;
                                    value = gitui::runOperation(this, root, "commit", args, env, input);
                                },
                                Qt::BlockingQueuedConnection);
                            return value;
                        });
                },
                false);
            committing = false;
            inputs->setEnabled(true);
            refreshButton->setEnabled(true);
            if (!result.committed) {
                if (!executed)
                    systemmessages::center().publish("Git", "commit · 未完成", systemmessages::State::Error,
                                                     result.error, root);
                status->setText(result.error.isEmpty() ? "commit 未完成" : result.error);
                schedule();
                return;
            }
            if (!result.warning.isEmpty()) {
                systemmessages::center().publish("Git", "commit · 请核对 index",
                                                 systemmessages::State::Warning, result.warning, root);
                QMessageBox::information(this, "commit", result.warning);
            }
            committing = true;
            auto remaining =
                background::wait(this, "正在更新 Local Changes…", [root = root](processes::Cancellation) {
                    return commitmodel::readState(root);
                });
            if (remaining.error.isEmpty()) {
                QSet<QString> paths;
                for (const auto &file : remaining.files)
                    paths << file.path;
                auto error = lists->observe(paths);
                if (!error.isEmpty())
                    systemmessages::center().publish("Git", "Changelist · 未保存",
                                                     systemmessages::State::Warning, error, root);
            }
            committing = false;
            pushRequested = pushAfter && result.warning.isEmpty();
            committed = true;
            accept();
        });
        watcher->setFuture(QtConcurrent::run(commitmodel::validate, snapshot));
    }
    void reject() override {
        if (!committing)
            QDialog::reject();
    }

  public:
    bool committed = false, pushRequested = false;
    CommitDialog(QWidget *parent, QString directory)
        : QDialog(parent), root(std::move(directory)), owner(parent),
          lists(changelists::Store::acquire(root)) {
        setObjectName("commitDialog");
        setWindowTitle("commit");
        resize(1100, 780);
        setMinimumSize(820, 620);
        auto outer = new QVBoxLayout(this);
        outer->setContentsMargins(20, 16, 20, 16);
        outer->setSpacing(12);
        auto bar = new QHBoxLayout;
        branch = new QLabel("branch");
        bar->addWidget(branch);
        bar->addStretch();
        bar->addWidget(new QLabel("Changelist"));
        changelist = new QComboBox;
        changelist->setObjectName("commitChangelist");
        changelist->setMinimumContentsLength(18);
        bar->addWidget(changelist);
        updateLists();
        bar->addWidget(new QLabel("Source"));
        source = new QComboBox;
        source->setObjectName("commitSource");
        source->addItem("Working tree", int(commitmodel::Source::WorkingTree));
        source->addItem("Staged", int(commitmodel::Source::Index));
        bar->addWidget(source);
        refreshButton = new QToolButton;
        refreshButton->setObjectName("commitRefresh");
        refreshButton->setAutoRaise(true);
        refreshButton->setIcon(activityIcon(Activity::Refresh));
        refreshButton->setToolTip("Refresh");
        bar->addWidget(refreshButton);
        outer->addLayout(bar);
        auto vertical = new QSplitter(Qt::Vertical);
        outer->addWidget(vertical, 1);
        auto top = new QWidget;
        auto topLayout = new QHBoxLayout(top);
        topLayout->setContentsMargins(0, 0, 0, 0);
        topLayout->setSpacing(18);
        inputs = new QWidget;
        auto left = new QVBoxLayout(inputs);
        left->setContentsMargins(0, 0, 0, 0);
        left->setSpacing(8);
        files = new ChangedFilesView(2);
        files->setObjectName("commitFiles");
        files->setHeaderLabel("Changes");
        left->addWidget(files, 2);
        auto title = new QHBoxLayout;
        title->addWidget(new QLabel("Commit Message"));
        title->addStretch();
        auto compose = new QToolButton;
        compose->setObjectName("commitCompose");
        compose->setAutoRaise(true);
        compose->setIcon(activityIcon(Activity::CommitMessage));
        compose->setToolTip("Commit Message · 按 type、scope 等生成说明");
        compose->setAccessibleName("Commit Message Builder");
        title->addWidget(compose);
        left->addLayout(title);
        message = new QPlainTextEdit;
        message->setObjectName("commitMessage");
        message->setPlaceholderText("输入 Commit Message，或点击右上角按钮生成。");
        left->addWidget(message, 1);
        topLayout->addWidget(inputs, 3);
        optionsPane = new QWidget;
        auto form = new QFormLayout(optionsPane);
        form->setContentsMargins(0, 4, 0, 0);
        form->setSpacing(14);
        auto heading = new QLabel("Git");
        heading->setProperty("role", "heading");
        form->addRow(heading);
        author = new QLineEdit;
        author->setObjectName("commitAuthor");
        author->setToolTip("Name <email>；留空使用 Git 默认作者");
        form->addRow("Author", author);
        amend = new QCheckBox("commit --amend");
        amend->setObjectName("commitAmend");
        form->addRow(amend);
        signoff = new QCheckBox("commit --signoff");
        signoff->setObjectName("commitSignoff");
        form->addRow(signoff);
        auto note = new QLabel("勾选仅决定本次 commit 的文件。\nWorking tree 使用完整磁盘内容；Staged "
                               "保留部分暂存的边界。\n预览不会修改真实 index。");
        note->setWordWrap(true);
        note->setProperty("role", "muted");
        form->addRow(note);
        topLayout->addWidget(optionsPane, 1);
        vertical->addWidget(top);
        auto bottom = new QWidget;
        auto bottomLayout = new QVBoxLayout(bottom);
        bottomLayout->setContentsMargins(0, 0, 0, 0);
        diffTitle = new QLabel("Diff");
        bottomLayout->addWidget(diffTitle);
        comparison = new Editor;
        comparison->setObjectName("commitComparison");
        comparison->hide();
        bottomLayout->addWidget(comparison, 1);
        previewNotice = new QLabel("请选择文件查看 diff。");
        previewNotice->setWordWrap(true);
        bottomLayout->addWidget(previewNotice, 1);
        vertical->addWidget(bottom);
        layoutstate::splitter(vertical, "git.commit.rows",
                              [](const QSplitter &) { return QList<int>{5, 4}; });
        auto footer = new QHBoxLayout;
        status = new QLabel;
        status->setWordWrap(true);
        status->setProperty("role", "muted");
        footer->addWidget(status, 1);
        auto cancel = new QPushButton("Cancel");
        connect(cancel, &QPushButton::clicked, this, &CommitDialog::reject);
        footer->addWidget(cancel);
        submit = new QToolButton;
        submit->setObjectName("commitSubmit");
        submit->setText("commit");
        submit->setProperty("role", "commitPrimary");
        submit->setPopupMode(QToolButton::MenuButtonPopup);
        auto menu = new QMenu(submit);
        auto push = menu->addAction("commit and push…");
        submit->setMenu(menu);
        footer->addWidget(submit);
        outer->addLayout(footer);
        connect(submit, &QToolButton::clicked, this, [this] { commit(false); });
        connect(push, &QAction::triggered, this, [this] { commit(true); });
        debounce.setSingleShot(true);
        debounce.setInterval(120);
        connect(&debounce, &QTimer::timeout, this, [this] { prepare(); });
        connect(files, &ChangedFilesView::checksChanged, this, [this](QSet<QString> paths) {
            if (updating)
                return;
            selections[shownSource] = std::move(paths);
            schedule();
        });
        connect(files->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] {
            if (!updating)
                preview();
        });
        connect(files, &ChangedFilesView::ready, this, [this] {
            enabled();
            if (!updating)
                preview();
        });
        connect(source, &QComboBox::currentIndexChanged, this, [this] {
            groupSources[changelist->currentData().toString()] = source->currentIndex();
            populate();
        });
        connect(changelist, &QComboBox::currentIndexChanged, this, [this] {
            chooseListSource();
            populate();
        });
        connect(lists.get(), &changelists::Store::changed, this, [this] {
            if (!refreshing && !committing) {
                updateLists();
                chooseListSource();
                populate();
            }
        });
        connect(refreshButton, &QToolButton::clicked, this, [this] { refresh(); });
        connect(message, &QPlainTextEdit::textChanged, this, [this] { enabled(); });
        connect(amend, &QCheckBox::toggled, this, [this](bool checked) {
            author->setPlaceholderText(checked ? state.lastAuthor : state.author);
            if (checked && message->toPlainText().trimmed().isEmpty())
                message->setPlainText(state.lastMessage);
            enabled();
        });
        connect(compose, &QToolButton::clicked, this, [this] {
            auto text = messageComposer(this, root, selectedPaths());
            if (!text.isEmpty())
                message->setPlainText(text);
        });
        refresh();
    }
};
} // namespace
void gitui::commit(QWidget *parent, const QString &root) {
    auto repository = gitprocess::execute(root, {"rev-parse", "--show-toplevel"});
    if (repository.code) {
        QMessageBox::information(parent, "commit", "当前目录没有可用的 Git worktree。");
        return;
    }
    CommitDialog dialog(parent, repository.text());
    dialog.exec();
    if (dialog.committed && dialog.pushRequested)
        gitui::push(parent, repository.text());
}
