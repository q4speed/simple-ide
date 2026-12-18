// SPDX-License-Identifier: GPL-3.0-only
#include "blamegutter.h"

BlameGutter::BlameGutter(QsciScintilla *view) : QObject(view), code(view) {
    action = new QAction("Git Blame", this);
    action->setCheckable(true);
    action->setToolTip("显示每行的最后修改人、日期和提交号，点击左侧标注查看详情。");
    task = new LatestTask<Query, gitblame::Result>(this, QThreadPool::globalInstance(),
        [](Query q, auto cancel) { return gitblame::read(q.root, q.path, q.text, cancel); });
    task->completed = [this](gitblame::Result result) { display(std::move(result)); };
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this] { task->submit({root, path, code->text()}); });
    connect(action, &QAction::toggled, this, [this](bool enabled) {
        if (enabled) {
            if (code->margins() <= margin) code->setMargins(margin + 1);
            code->setMarginType(margin, QsciScintilla::TextMargin);
            code->setMarginSensitivity(margin, true);
            code->setMarginWidth(margin, "  0000-00-00  00000000  000000000000  ");
            code->setMarginText(0, "  正在读取…", QsciScintilla::STYLE_LINENUMBER);
            timer.start(0);
        } else {
            timer.stop();
            task->invalidate();
            lines.clear();
            code->clearMarginText();
            code->setMarginWidth(margin, 0);
        }
    });
    connect(code, &QsciScintilla::textChanged, this, [this] {
        if (action->isChecked()) refresh(root, path);
    });
    connect(code, &QsciScintilla::marginClicked, this, [this](int which, int line, auto) {
        if (which == margin && action->isChecked()) details(line);
    });
}

void BlameGutter::refresh(QString directory, QString file) {
    root = std::move(directory);
    path = std::move(file);
    if (!action->isChecked()) return;
    task->invalidate();
    lines.clear();
    code->clearMarginText();
    timer.start(450);
}

void BlameGutter::display(gitblame::Result result) {
    code->clearMarginText();
    if (!result.error.isEmpty()) {
        action->setChecked(false);
        QToolTip::showText(code->mapToGlobal(QPoint(10, 10)), result.error.toHtmlEscaped(), code);
        return;
    }
    lines = std::move(result.lines);
    const QFontMetrics metrics(code->font());
    for (int i = 0; i < lines.size(); ++i) {
        const auto &item = lines[i];
        const auto label = item.oid.isEmpty() ? QString("  未提交") :
            "  " + item.date.left(10) + "  " + item.oid.left(8) + "  " +
            metrics.elidedText(item.author, Qt::ElideRight, metrics.horizontalAdvance("000000000000"));
        code->setMarginText(i, label, QsciScintilla::STYLE_LINENUMBER);
    }
}

void BlameGutter::details(int line) {
    if (line < 0 || line >= lines.size()) return;
    const auto &item = lines[line];
    auto menu = new QMenu(code);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (!item.oid.isEmpty()) {
        menu->addAction((item.author + " · " + item.date).replace("&", "&&"))->setEnabled(false);
        menu->addAction(item.summary.simplified().replace("&", "&&"))->setEnabled(false);
        menu->addAction("复制提交号 " + item.oid.left(12), menu, [oid = item.oid] {
            QApplication::clipboard()->setText(oid);
        });
        menu->addSeparator();
    }
    menu->addAction("关闭 Git Blame", action, [this] { action->setChecked(false); });
    menu->popup(QCursor::pos());
}
