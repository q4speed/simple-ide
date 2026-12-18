// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

namespace previews {
// Keep search reachable even when secondary actions move into the overflow menu.
class PreviewTools final : public QWidget {
    QToolBar *actions;
    QLabel *count = new QLabel;
    QAction *previous;
    QAction *next;
    QTreeView *tree;
    QVector<int> matches;
    int position = -1;

    void step(int delta) {
        if (matches.isEmpty()) return;
        position = (position + delta + matches.size()) % matches.size();
        if (select) select(matches[position]);
        count->setText(QString("%1/%2").arg(position + 1).arg(matches.size()));
    }

    bool eventFilter(QObject *obj, QEvent *event) override {
        if (obj == query && event->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) {
                query->clear();
                tree->setFocus();
                return true;
            }
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
                key->modifiers().testFlag(Qt::ShiftModifier)) {
                step(-1);
                return true;
            }
        }
        return QWidget::eventFilter(obj, event);
    }

  public:
    QLineEdit *const query = new QLineEdit;
    QToolButton *caseSensitive, *wholeWord;
    std::function<void(int)> select;

    PreviewTools(QTreeView *view, QToolBar *bar) : actions(bar), tree(view) {
        auto row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(4);
        query->setClearButtonEnabled(true);
        query->setMinimumWidth(88);
        query->setMaximumWidth(172);
        count->setObjectName("jsonMatchCount");
        row->addWidget(count);
        count->hide();
        actions->setStyleSheet("QToolBar { padding:0; spacing:2px; } QToolButton { padding:3px 5px; }");
        actions->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto navigation = new QToolBar;
        navigation->setStyleSheet(actions->styleSheet());
        row->addWidget(navigation);
        row->addWidget(query);
        auto toggle = [row](QString label, QString name, QString hint) {
            auto button = new QToolButton;
            button->setObjectName(name);
            button->setText(label);
            button->setToolTip(hint);
            button->setAccessibleName(hint);
            button->setAutoRaise(true);
            button->setCheckable(true);
            button->setFocusPolicy(Qt::TabFocus);
            button->setFixedSize(32, 30);
            row->addWidget(button);
            return button;
        };
        caseSensitive = toggle("Aa", "jsonCaseSensitive", "区分大小写");
        wholeWord = toggle("W", "jsonWholeWord", "整词匹配，搜索 user 时排除 username 和 user_id");
        navigation->hide();
        connect(query, &QLineEdit::textChanged, navigation, [this, navigation](const QString &text) {
            count->setVisible(!text.isEmpty());
            navigation->setVisible(!text.isEmpty());
        });
        previous = navigation->addAction("上一个", this, [this] { step(-1); });
        next = navigation->addAction("下一个", this, [this] { step(1); });
        previous->setToolTip("上一个匹配 (Shift+Enter)");
        next->setToolTip("下一个匹配 (Enter)");
        query->installEventFilter(this);
        add("展开", "全部展开", [this] {
            tree->expandAll();
        });
        add("收起", "收起到第一层", [this] {
            tree->collapseAll();
            tree->expandToDepth(0);
        });
        connect(query, &QLineEdit::returnPressed, this, [this] { step(1); });
        setMatches({});
    }
    QAction *add(const QString &text, const QString &hint, std::function<void()> callback = {}) {
        auto action = actions->addAction(text);
        action->setToolTip(hint);
        if (callback) connect(action, &QAction::triggered, this, std::move(callback));
        return action;
    }
    void setMatches(QVector<int> ids) {
        matches = std::move(ids);
        position = -1;
        previous->setEnabled(!matches.isEmpty());
        next->setEnabled(!matches.isEmpty());
        if (matches.isEmpty()) count->setText(query->text().isEmpty() ? "" : "0");
        else step(1);
    }
};
} // namespace previews
