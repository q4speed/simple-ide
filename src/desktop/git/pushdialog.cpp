// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "layout/layoutstate.h"
#include "pushdialog.h"
#include "changedfilesview.h"
#include "gitactions.h"
#include "gitquery.h"
#include "latesttask.h"
#include "pushmodel.h"
#include "common/systemmessages.h"
#include "common/theme.h"
#include "common/treeappearance.h"
namespace {
struct DetailRequest {
    QString root, oid;
};
class PushDialog final : public QDialog {
    QString root;
    gitui::Branches branches;
    QComboBox *source, *remote, *target;
    QCheckBox *upstream;
    QTreeWidget *commits;
    ChangedFilesView *files;
    QLabel *status;
    QProgressBar *busy;
    QPushButton *submit;
    LatestTask<gitpush::Selection, gitpush::Plan> *preview;
    LatestTask<DetailRequest, gitlog::Detail> *detail;
    QTimer debounce;
    std::optional<gitpush::Plan> plan;
    bool updating = true;
    bool refreshRemote = false;
    void showFiles(const QList<gitlog::File> &entries) {
        files->setHeaderLabel(QString("Changed files · %1").arg(entries.size()));
        QList<filetree::Entry> paths;paths.reserve(entries.size());
        for(const auto &entry:entries)paths<<filetree::Entry{entry.path,entry.status,{}};
        files->setEntries(QFileInfo(root).fileName(),std::move(paths));
    }

    gitpush::Selection selection() const {
        return {root, source->currentText(), remote->currentText(), target->currentText().trimmed(),
                upstream->isChecked(), !refreshRemote};
    }
    void schedule(bool refresh = false) {
        if (updating)
            return;
        refreshRemote = refresh;
        plan.reset();
        submit->setEnabled(false);
        preview->invalidate();
        detail->invalidate();
        commits->clear();
        files->clear();
        status->setText(refresh ? "正在查询远端分支…" : "正在读取待 Push 的提交…");
        busy->show();
        debounce.start();
    }
    void destinations() {
        updating = true;
        target->clear();
        QString configuredTarget, configuredRemote;
        for (const auto &b : branches.items)
            if (!b.remote && b.name == source->currentText()) {
                for (const auto &candidate : branches.items)
                    if (candidate.remote && candidate.name == b.upstream) {
                        configuredRemote = candidate.remoteName;
                        configuredTarget = candidate.name.mid(configuredRemote.size() + 1);
                    }
            }
        for (const auto &b : branches.items)
            if (b.remote && b.remoteName == remote->currentText())
                target->addItem(b.name.mid(b.remoteName.size() + 1));
        target->setCurrentText(configuredRemote == remote->currentText() && !configuredTarget.isEmpty()
                                   ? configuredTarget
                                   : source->currentText());
        upstream->setChecked(configuredRemote != remote->currentText() ||
                             configuredTarget != target->currentText());
        updating = false;
        schedule();
    }

  public:
    PushDialog(QWidget *parent, QString directory, gitui::Branches available, QStringList remotes)
        : QDialog(parent), root(std::move(directory)), branches(std::move(available)) {
        setObjectName("gitPush");
        setWindowTitle("Push Commits to " + QFileInfo(root).fileName());
        resize(1000, 650);
        setMinimumSize(760, 480);
        auto layout = new QVBoxLayout(this);
        dialogui::arrange(layout);
        auto mapping = new QGridLayout;
        mapping->setHorizontalSpacing(12);
        mapping->setVerticalSpacing(6);
        source = new QComboBox;
        source->setObjectName("gitPushSource");
        remote = new QComboBox;
        remote->setObjectName("gitPushRemote");
        remote->addItems(remotes);
        target = new QComboBox;
        target->setObjectName("gitPushTarget");
        target->setEditable(true);
        target->setInsertPolicy(QComboBox::NoInsert);
        for (auto combo : {source, remote, target}) {
            combo->setMinimumContentsLength(15);
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }
        QString current, preferred = "origin";
        for (const auto &b : branches.items)
            if (!b.remote && !b.unborn) {
                source->addItem(b.name);
                if (b.current) {
                    current = b.name;
                    for (const auto &v : branches.items)
                        if (v.remote && v.name == b.upstream)
                            preferred = v.remoteName;
                }
            }
        source->setCurrentText(current);
        if (remote->findText(preferred) >= 0)
            remote->setCurrentText(preferred);
        mapping->addWidget(new QLabel("Local branch"), 0, 0);
        mapping->addWidget(new QLabel("Remote"), 0, 1);
        mapping->addWidget(new QLabel("Target branch"), 0, 2);
        mapping->addWidget(source, 1, 0);
        mapping->addWidget(remote, 1, 1);
        mapping->addWidget(target, 1, 2);
        for (int i = 0; i < 3; ++i)
            mapping->setColumnStretch(i, 1);
        layout->addLayout(mapping);
        upstream = new QCheckBox("Set upstream");
        upstream->setObjectName("gitPushUpstream");
        upstream->setToolTip("Push 成功后，将本地分支关联到选定的 remote branch。");
        auto options = new QHBoxLayout;
        options->addWidget(upstream);
        options->addStretch();
        auto refresh = new QToolButton;
        refresh->setObjectName("gitPushRefresh");
        refresh->setAutoRaise(true);
        refresh->setIcon(activityIcon(Activity::Refresh));
        refresh->setToolTip("从远端刷新 Push 预览");
        options->addWidget(refresh);
        layout->addLayout(options);
        busy = new QProgressBar;
        busy->setRange(0, 0);
        busy->setTextVisible(false);
        busy->setMaximumHeight(5);
        layout->addWidget(busy);
        auto splitter = new QSplitter;
        layout->addWidget(splitter, 1);
        commits = new QTreeWidget;
        commits->setObjectName("gitPushCommits");
        commits->setHeaderLabel("Commits");
        commits->setUniformRowHeights(true);
        files = new ChangedFilesView;
        files->setObjectName("gitPushFiles");
        files->setHeaderLabel("Changed files");
        files->setUniformRowHeights(true);
        splitter->addWidget(commits);
        splitter->addWidget(files);
        layoutstate::splitter(splitter,"git.push.columns",[](const QSplitter &){return QList<int>{1,1};});
        status = new QLabel;
        status->setObjectName("gitPushStatus");
        status->setProperty("role", "muted");
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        layout->addWidget(status);
        submit = dialogui::actions(*this, layout, "push", "gitPushConfirm").primary;
        submit->setEnabled(false);
        preview = new LatestTask<gitpush::Selection, gitpush::Plan>(this, QThreadPool::globalInstance(),
                                                                    gitpush::prepare);
        detail = new LatestTask<DetailRequest, gitlog::Detail>(
            this, QThreadPool::globalInstance(),
            [](auto q, auto token) { return gitlog::detail(q.root, q.oid, token); });
        detail->completed = [this](auto result) {
            if (result.error.isEmpty())
                showFiles(result.files);
            else
                status->setText(result.error);
        };
        preview->completed = [this](auto result) {
            busy->hide();
            plan = std::move(result);
            commits->clear();
            files->clear();
            if (!plan->error.isEmpty()) {
                status->setText(plan->error);
                return;
            }
            status->setText(QString("%1 commits · %2 files%3%4")
                                .arg(plan->count)
                                .arg(plan->files.size())
                                .arg(plan->count > 200 ? " · 仅显示最近 200 条提交，Push 包含全部提交" : "")
                                .arg(plan->fromTracking ? " · 基于本地跟踪记录，推送前会核对远端" : ""));
            if (plan->count == 0) {
                status->setText("Everything up-to-date");
                return;
            }
            auto group =
                new QTreeWidgetItem(commits, {plan->selection.branch + " → " + plan->selection.remote +
                                              " / " + plan->selection.target});
            group->setToolTip(0, plan->sourceOid + " → " +
                                     (plan->targetOid.isEmpty() ? "New branch" : plan->targetOid));
            for (const auto &c : plan->commits) {
                auto item = new QTreeWidgetItem(group, {c.subject});
                item->setData(0, Qt::UserRole, c.oid);
                item->setToolTip(0, c.oid + "\n" + c.author + " · " + c.date);
            }
            group->setExpanded(true);
            commits->setCurrentItem(group);
            submit->setEnabled(true);
        };
        debounce.setSingleShot(true);
        debounce.setInterval(180);
        connect(&debounce, &QTimer::timeout, this, [this] { preview->submit(selection()); });
        connect(source, &QComboBox::currentTextChanged, this, [this] { destinations(); });
        connect(remote, &QComboBox::currentTextChanged, this, [this] { destinations(); });
        connect(target, &QComboBox::currentTextChanged, this, [this] { schedule(); });
        connect(refresh, &QToolButton::clicked, this, [this] { schedule(true); });
        connect(commits, &QTreeWidget::currentItemChanged, this, [this](auto item) {
            detail->invalidate();
            files->clear();
            if (!item || !plan)
                return;
            auto oid = item->data(0, Qt::UserRole).toString();
            if (oid.isEmpty())
                showFiles(plan->files);
            else
                detail->submit({root, oid});
        });
        connect(submit, &QPushButton::clicked, this, [this] {
            if (plan && plan->error.isEmpty() && submit->isEnabled()) {
                plan->selection.upstream = upstream->isChecked();
                accept();
            }
        });
        destinations();
    }
    gitpush::Plan reviewed() const { return *plan; }
};
} // namespace
bool gitui::pushWithPreview(QWidget *parent, const QString &root) {
    auto branches = readBranches(root);
    if (!branches.error.isEmpty()) {
        dialogui::notice(parent, "push", branches.error);
        return false;
    }
    bool local = false;
    for (const auto &b : branches.items)
        local |= !b.remote && !b.unborn;
    if (!local) {
        dialogui::notice(parent, "push", "请先创建有提交的 Local branch。");
        return false;
    }
    auto names = query(root, {"remote"}).text().split('\n', Qt::SkipEmptyParts);
    if (names.isEmpty()) {
        dialogui::notice(parent, "push", "当前仓库没有配置 remote。");
        return false;
    }
    PushDialog dialog(parent, root, branches, names);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    auto plan = dialog.reviewed();
    auto error = background::wait(parent, "正在确认 Push…",
                                  [plan](auto token) { return gitpush::validate(plan, token); });
    if (!error.isEmpty()) {
        systemmessages::center().publish("Git", "push · 未执行", systemmessages::State::Warning, error, root);
        dialogui::notice(parent, "push", error);
        return false;
    }
    if (runOperation(parent, root, "push " + plan.selection.branch, gitpush::arguments(plan)).code)
        return false;
    auto warning=background::wait(parent,"正在更新 Push 跟踪信息…",[plan](auto token){return gitpush::recordSuccess(plan,token);},false);
    if(!warning.isEmpty())systemmessages::center().publish("Git","push · 跟踪信息未更新",systemmessages::State::Warning,warning,root);
    return true;
}
