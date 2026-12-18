// SPDX-License-Identifier: GPL-3.0-only
#include "jsontab.h"
#include "jsonfile.h"
#include "jsonpreview.h"
#include "jsontext.h"
#include "jsoncomparison.h"
#include "common/appearance.h"

namespace previews {
JsonTab::JsonTab() {
    setObjectName("jsonTab");
    setAcceptDrops(true);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 6);
    layout->setSpacing(2);
    auto bar = new QToolBar;
    auto row = new QHBoxLayout;
    row->setSpacing(6);
    layout->addLayout(row);
    row->addWidget(bar, 1);
    auto group = new QActionGroup(this);
    treeMode = bar->addAction("树形", this, &JsonTab::showTree);
    textMode = bar->addAction("文本", this, [this] {
        preview->showTools(false);
        if (formatted->document()->isEmpty())
            formatted->setPlainText(preview->snapshot().formatted());
        pages->setCurrentWidget(formatted);
        formatted->setFocus();
    });
    textMode->setObjectName("jsonTextMode");
    textMode->setToolTip("查看格式化 JSON，支持跨行选择和复制。请在树形中编辑");
    textMode->setEnabled(false);
    compareMode = bar->addAction("对比", this, [this] {
        preview->showTools(false);
        pages->setCurrentWidget(comparison);
        comparison->setFocus();
    });
    compareMode->setObjectName("jsonCompare");
    compareMode->setToolTip("打开或拖入另一个 JSON 文件，与当前内容对比");
    compareMode->setEnabled(false);
    for (auto action : {treeMode, textMode, compareMode}) {
        action->setCheckable(true);
        group->addAction(action);
    }
    treeMode->setObjectName("jsonTreeMode");
    bar->addSeparator();
    bar->addAction("新建", this, [this] { if (newTab) newTab({}); })->setToolTip("新建 JSON 标签页");
    bar->addAction("打开", this, &JsonTab::chooseFile)->setObjectName("jsonOpenFile");
    notice = new QLabel;
    notice->setTextFormat(Qt::PlainText);
    notice->setStyleSheet(QString("color:%1").arg(theme::muted));
    notice->setWordWrap(true);
    layout->addWidget(notice);
    notice->hide();
    pages = new QStackedWidget;
    layout->addWidget(pages, 1);
    auto edit = new JsonText;
    input = edit;
    input->setObjectName("jsonInput");
    input->setPlaceholderText("粘贴 JSON、拖入文件，或点击「打开」");
    input->setFrameShape(QFrame::NoFrame);
    input->document()->setDocumentMargin(12);
    input->setLineWrapMode(QPlainTextEdit::NoWrap);
    input->setAcceptDrops(false);
    pages->addWidget(input);
    formatted = new JsonText;
    formatted->setObjectName("jsonFormatted");
    formatted->setReadOnly(true);
    formatted->setAcceptDrops(false);
    formatted->setFrameShape(QFrame::NoFrame);
    formatted->document()->setDocumentMargin(12);
    formatted->setLineWrapMode(QPlainTextEdit::NoWrap);
    pages->addWidget(formatted);
    preview = new JsonPreview(bar, row);
    pages->addWidget(preview);
    comparison = new JsonComparison;
    comparison->choose = [this] { chooseFile(); };
    pages->addWidget(comparison);
    preview->availabilityChanged = [this](bool valid) {
        textMode->setEnabled(valid);
        if (!valid) formatted->clear();
        compareMode->setEnabled(valid);
        if (!valid) comparison->reset();
        else if (pages->currentWidget() == input) showTree();
    };
    preview->edited = [this](const jsonview::Edit &edit) {
        if (!edit.error.isEmpty()) {
            notice->setText(edit.error);
            notice->show();
            return;
        }
        QTextCursor cursor(input->document());
        cursor.setPosition(edit.begin);
        cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
        cursor.beginEditBlock();
        if (edit.replacement.isEmpty()) cursor.removeSelectedText();
        else cursor.insertText(edit.replacement);
        cursor.endEditBlock();
        input->setTextCursor(cursor);
        if (debounce.isActive()) {
            debounce.stop();
            preview->render({}, input->toPlainText());
        }
    };
    preview->installEventFilter(this);
    for (auto widget : preview->findChildren<QWidget *>()) {
        widget->setAcceptDrops(false);
        if (!qobject_cast<QLineEdit *>(widget)) widget->installEventFilter(this);
    }
    auto reader = new LatestTask<QString, JsonFile>(this, QThreadPool::globalInstance(),
        [](QString path, processes::Cancellation) { return readJsonFile(path); });
    read = [this, reader](QString path) {
        if (draft) {
            if (auto text = draft(path)) {
                loadFile(*text);
                return;
            }
        }
        notice->setText("正在读取…");
        notice->show();
        reader->submit(path);
    };
    cancelRead = [reader] { reader->invalidate(); };
    reader->completed = [this](JsonFile file) {
        if (!file.error.isEmpty()) { notice->setText(file.error); notice->show(); }
        else loadFile(file.text);
    };
    debounce.setSingleShot(true);
    debounce.setInterval(180);
    connect(input, &QPlainTextEdit::textChanged, this, [this] {
        cancelRead();
        notice->hide();
        preview->invalidate();
        debounce.stop();
        if (input->document()->isEmpty()) {
            preview->resetDocument();
            showInput();
        } else debounce.start();
    });
    connect(&debounce, &QTimer::timeout, this, [this] { preview->render({}, input->toPlainText()); });
    edit->pasted = [this] { preview->resetDocument(); showTree(); };
    preview->reveal = [this](int line, int column) {
        auto block = input->document()->findBlockByNumber(line);
        if (!block.isValid()) return;
        showInput();
        QTextCursor cursor(block);
        cursor.setPosition(block.position() + qMin(column, block.length() - 1));
        input->setTextCursor(cursor);
        input->centerCursor();
    };
    applyFont();
    showInput();
}

void JsonTab::loadFile(const QString &text) {
    notice->hide();
    if (newTab && !input->document()->isEmpty()) newTab(text);
    else replace(text);
}

void JsonTab::chooseFile() {
    const auto title = compareMode->isChecked() ? "选择对比文件" : "打开 JSON 文件";
    auto picker = new QFileDialog(this, title, {}, "JSON (*.json);;所有文件 (*)");
    picker->setAttribute(Qt::WA_DeleteOnClose);
    picker->setFileMode(QFileDialog::ExistingFile);
    connect(picker, &QFileDialog::fileSelected, this, &JsonTab::openPath);
    picker->open();
}

void JsonTab::openPath(const QString &path) {
    if (compareMode->isChecked())
        comparison->load(path, draft ? draft(path) : std::nullopt, preview->snapshot());
    else read(path);
}

void JsonTab::showInput() {
    preview->showTools(false);
    treeMode->setChecked(true);
    pages->setCurrentWidget(input);
    input->setFocus();
}

void JsonTab::showTree() {
    if (input->document()->isEmpty()) return showInput();
    if (debounce.isActive()) {
        debounce.stop();
        preview->render({}, input->toPlainText());
    }
    preview->showTools(true);
    treeMode->setChecked(true);
    pages->setCurrentWidget(preview);
    preview->focusTree();
}

void JsonTab::replace(const QString &text) {
    cancelRead();
    if (text.size() > jsonview::maxBytes || text.toUtf8().size() > jsonview::maxBytes) {
        notice->show();
        notice->setText("JSON 查看器支持 4 MiB 以内的文本");
        return;
    }
    preview->resetDocument();
    QTextCursor cursor(input->document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    cursor.movePosition(QTextCursor::Start);
    input->setTextCursor(cursor);
    if (text.isEmpty()) showInput();
    else {
        debounce.start();
        showTree();
    }
}

void JsonTab::paste() {
    auto text = QApplication::clipboard()->text();
    if (!text.isEmpty()) replace(text);
}

bool JsonTab::eventFilter(QObject *object, QEvent *event) {
    const bool onTree = object->objectName() == "jsonTree";
    if (onTree && event->type() == QEvent::ShortcutOverride) {
        auto key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete ||
            key->key() == Qt::Key_F2 || key->matches(QKeySequence::SelectAll) ||
            key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Paste)) {
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent *>(event);
        if (onTree && preview->handleKey(key)) return true;
        if (key->matches(QKeySequence::Undo)) input->undo();
        else if (key->matches(QKeySequence::Redo)) input->redo();
        else if (key->matches(QKeySequence::Paste)) {
            if (onTree || object != preview) paste();
        }
        else return QWidget::eventFilter(object, event);
        return true;
    }
    return QWidget::eventFilter(object, event);
}

QString JsonTab::droppedFile(const QDropEvent *event) const {
    if (!event->possibleActions().testFlag(Qt::CopyAction)) return {};
    if (projectFile) {
        auto file = projectFile(event);
        if (!file.isEmpty()) return file;
    }
    const auto urls = event->mimeData()->urls();
    return urls.size() == 1 && urls.first().isLocalFile() ? urls.first().toLocalFile() : QString{};
}
void JsonTab::dragEnterEvent(QDragEnterEvent *event) {
    if (droppedFile(event).isEmpty()) { event->ignore(); return; }
    if (compareMode->isChecked()) comparison->highlight(true);
    event->setDropAction(Qt::CopyAction);
    event->accept();
}
void JsonTab::dragLeaveEvent(QDragLeaveEvent *event) {
    comparison->highlight(false);
    event->accept();
}
void JsonTab::dropEvent(QDropEvent *event) {
    comparison->highlight(false);
    auto path = droppedFile(event);
    if (path.isEmpty()) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    openPath(path);
}

void JsonTab::present(std::optional<QString> snapshot) {
    if (snapshot) replace(*snapshot);
    else if (pages->currentWidget() == input) input->setFocus();
    else if (pages->currentWidget() == formatted) formatted->setFocus();
    else preview->focusTree();
}
void JsonTab::applyFont() {
    input->setFont(appearance::codeFont());
    formatted->setFont(input->font());
    preview->applyFont();
}
void JsonTab::find() {
    if (input->document()->isEmpty()) return;
    showTree();
    preview->focusSearch();
}
} // namespace previews
