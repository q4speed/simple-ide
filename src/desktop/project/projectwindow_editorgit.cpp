// SPDX-License-Identifier: GPL-3.0-only
#include "common/horizontalscroll.h"
#include "blamegutter.h"
#include "common/dialogui.h"
#include "latesttask.h"
#include "layout/layoutstate.h"
#include "projectwindow_p.h"
#include "selectionhistory.h"

namespace {
class PatchColors final : public QSyntaxHighlighter {
  public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    void highlightBlock(const QString &line) override {
        if (line.startsWith('+'))
            setFormat(0, line.size(), QColor(theme::diffAdded));
        else if (line.startsWith('-'))
            setFormat(0, line.size(), QColor("#e68b86"));
        else if (line.startsWith("@@"))
            setFormat(0, line.size(), QColor(theme::accent));
    }
};

void showSelectionHistory(QWidget *parent, selectionhistory::Query query) {
    QDialog dialog(parent);
    dialog.setObjectName("selectionHistory");
    dialog.setWindowTitle("Show History for Selection");
    dialog.resize(960, 660);
    QVBoxLayout layout(&dialog);
    dialogui::arrange(&layout);
    auto lines = QString("L%1").arg(query.first + 1);
    if (query.last != query.first)
        lines += QString("–%1").arg(query.last + 1);
    auto scope = dialogui::label(&layout, query.path + " · " + lines + " · HEAD " + query.head.left(10),
                                 "dialogQuestion");
    scope->setToolTip(query.path);
    auto split = new QSplitter(Qt::Vertical);
    auto list = new QTreeWidget;
    list->setObjectName("selectionCommits");
    list->setRootIsDecorated(false);
    list->setHeaderLabels({"Commit", "Author", "Date"});
    list->header()->setStretchLastSection(false);
    list->setColumnWidth(1, 160);
    list->setColumnWidth(2, 140);
    layoutstate::header(list->header(), "git.selection.commits", {}, 0);
    auto patch = new QPlainTextEdit;
    patch->setObjectName("selectionPatch");
    patch->setReadOnly(true);
    HorizontalScroll::install(patch);
    patch->setFont(appearance::codeFont());
    patch->setLineWrapMode(QPlainTextEdit::NoWrap);
    new PatchColors(patch->document());
    split->addWidget(list);
    split->addWidget(patch);
    layoutstate::splitter(split, "git.selection", [](const QSplitter &) { return QList<int>{2, 3}; });
    layout.addWidget(split, 1);
    auto row = dialogui::actionRow(&layout);
    auto status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    row->insertWidget(0, status);
    auto more = dialogui::action(row, "Load more", "selectionMore");
    dialogui::cancelButton(dialog, row, "关闭");
    QObject::connect(list, &QTreeWidget::currentItemChanged, patch, [patch](QTreeWidgetItem *item) {
        if (item)
            patch->setPlainText(item->data(0, Qt::UserRole).toString());
    });
    auto task = new LatestTask<int, selectionhistory::Page>(
        &dialog, QThreadPool::globalInstance(),
        [query](int offset, auto token) { return selectionhistory::read(query, offset, token); });
    task->completed = [=](selectionhistory::Page page) {
        for (const auto &entry : page.entries) {
            auto item = new QTreeWidgetItem(
                list, {entry.oid.left(9) + "  " + entry.subject, entry.author, entry.date});
            item->setToolTip(0, entry.oid + "\n" + entry.subject);
            item->setData(0, Qt::UserRole, entry.patch);
        }
        if (!list->currentItem() && list->topLevelItemCount())
            list->setCurrentItem(list->topLevelItem(0));
        more->setVisible(page.more);
        more->setEnabled(page.more);
        status->setText(QString("共 %1 条提交").arg(list->topLevelItemCount()));
        if (!page.error.isEmpty())
            patch->setPlainText(page.error);
    };
    auto load = [=] {
        more->setEnabled(false);
        status->setText("正在查询选区历史…");
        task->submit(list->topLevelItemCount());
    };
    QObject::connect(more, &QPushButton::clicked, task, load);
    load();
    dialog.exec();
}
} // namespace

void ProjectWindow::attachEditorGit(Editor *editor) {
    auto code = editor->code;
    code->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(code, &QWidget::customContextMenuRequested, editor, [this, editor, code](QPoint point) {
        auto menu = code->createStandardContextMenu();
        menu->setAttribute(Qt::WA_DeleteOnClose);
        if (ws && snapshot.gitRepository && docs.contains(editor)) {
            menu->addSeparator();
            auto git = menu->addMenu("Git");
            git->setObjectName("editorGitMenu");
            git->setToolTipsVisible(true);
            auto action = [&](QString label, QString hint, auto run) {
                auto item = git->addAction(label);
                item->setToolTip(hint);
                connect(item, &QAction::triggered, editor, [this, editor, run] {
                    if (ws && docs.contains(editor))
                        run(docs.value(editor).path);
                });
                return item;
            };
            auto &doc = docs[editor];
            if (!doc.blame) {
                doc.blame = new BlameGutter(code);
                doc.blame->refresh(ws->root, doc.path);
            }
            doc.blame->action->setEnabled(doc.blame->action->isChecked() ||
                (!snapshot.gitHead.isEmpty() && !snapshot.untracked.contains(doc.path) &&
                 !snapshot.gitAdded.contains(doc.path) && !snapshot.isIgnored(doc.path)));
            git->addAction(doc.blame->action);
            action("Show Diff", "对比 HEAD 与当前编辑内容，包含尚未保存的修改。", [this, code](QString path) {
                openRevisionDiff(path, snapshot.gitHead, {}, code->text());
            });
            git->addSeparator();
            action("Show History", "在 Git Log 中查看当前文件的提交历史。",
                   [this](QString path) { console->showGitLog(ws->root, path); });
            auto selection = action(
                "Show History for Selection…", "查看修改过所选行的提交和片段差异。",
                [this, code](QString path) {
                    if (!code->hasSelectedText())
                        return;
                    int first, startColumn, last, endColumn;
                    code->getSelection(&first, &startColumn, &last, &endColumn);
                    if (!endColumn && last > first)
                        --last;
                    if (snapshot.gitHead.isEmpty() || snapshot.untracked.contains(path) ||
                        snapshot.gitAdded.contains(path)) {
                        dialogui::notice(this, "Show History for Selection",
                                         "此文件还没有可查询的提交记录。");
                        return;
                    }
                    showSelectionHistory(this, {ws->root, path, snapshot.gitHead, code->text(), first, last});
                });
            selection->setEnabled(code->hasSelectedText());
        }
        menu->popup(code->viewport()->mapToGlobal(point));
    });
}
