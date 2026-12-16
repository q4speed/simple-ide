// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

namespace dialogui {
inline constexpr int padding = 20, spacing = 14, buttonGap = 8;
inline void arrange(QLayout *layout) {
    layout->setContentsMargins(padding, padding, padding, padding);
    layout->setSpacing(spacing);
}

inline QLabel *label(QVBoxLayout *layout, const QString &text, const QString &role) {
    auto item = new QLabel(text);
    item->setTextFormat(Qt::PlainText);
    item->setWordWrap(true);
    item->setProperty("role", role);
    item->setObjectName(role);
    item->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(item);
    return item;
}

inline void heading(QVBoxLayout *layout, const QString &question, const QString &effect) {
    arrange(layout);
    label(layout, question, "dialogQuestion");
    if (!effect.isEmpty())
        label(layout, effect, "dialogEffect");
}

// Order is explicit on every platform. Destructive choices never receive the Return key.
inline QHBoxLayout *actionRow(QVBoxLayout *layout) {
    auto row = new QHBoxLayout;
    row->setSpacing(buttonGap);
    row->setContentsMargins(0, 0, 0, 0);
    row->addStretch();
    layout->addLayout(row);
    return row;
}
inline QPushButton *action(QHBoxLayout *row, const QString &title, const QString &name,
                           bool primary = false) {
    auto button = new QPushButton(title);
    button->setObjectName(name);
    button->setAutoDefault(false);
    button->setProperty("primary", primary);
    button->setMinimumSize(96, 34);
    row->addWidget(button);
    return button;
}
inline QPushButton *cancelButton(QDialog &dialog, QHBoxLayout *row, const QString &title = "取消") {
    auto cancel = action(row, title, "dialogCancel");
    cancel->setDefault(true);
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    return cancel;
}
struct Actions {
    QPushButton *cancel, *primary, *secondary;
};
inline Actions actions(QDialog &dialog, QVBoxLayout *layout, const QString &title = "确认",
                       const QString &name = "dialogPrimary", const QString &secondary = {}) {
    auto row = actionRow(layout);
    auto extra = secondary.isEmpty() ? nullptr : action(row, secondary, "dialogSecondary");
    auto cancel = cancelButton(dialog, row);
    auto ok = action(row, title, name, true);
    return {cancel, ok, extra};
}
inline QPushButton *footer(QDialog &dialog, QVBoxLayout *layout, const QString &name = "dialogPrimary",
                           const QString &title = "确认", bool form = false) {
    auto buttons = actions(dialog, layout, title, name);
    if (form)
        buttons.primary->setDefault(true);
    QObject::connect(buttons.primary, &QPushButton::clicked, &dialog, &QDialog::accept);
    return buttons.primary;
}

inline QSize contentSize(const QVBoxLayout &layout, int width) {
    width = qMax(width, layout.totalMinimumSize().width());
    const int height = layout.totalHeightForWidth(width);
    return {width, height < 0 ? layout.totalSizeHint().height() : height};
}

class Prompt final : public QDialog {
    QVBoxLayout column{this};
    QMessageBox::StandardButton choice = QMessageBox::Cancel;
    void bind(QPushButton *button, QMessageBox::StandardButton id) {
        button->setProperty("decision", int(id));
        connect(button, &QPushButton::clicked, this, [this, id] {
            choice = id;
            accept();
        });
    }

  public:
    Prompt(QWidget *parent, const QString &title, const QString &question, const QString &effect = {})
        : QDialog(parent) {
        setObjectName("dialogPrompt");
        setWindowTitle(title);
        heading(&column, question, effect);
        setMinimumWidth(qMin(480, screen()->availableGeometry().width() * 2 / 3));
        column.addStretch();
    }
    QSize sizeHint() const override { return contentSize(column, minimumWidth()); }
    QPushButton *button(QMessageBox::StandardButton id) const {
        for (auto item : findChildren<QPushButton *>())
            if (item->property("decision").toInt() == int(id))
                return item;
        return nullptr;
    }
    void setDetailedText(const QString &text) {
        auto toggle = new QToolButton;
        toggle->setText("显示详情");
        toggle->setCheckable(true);
        column.addWidget(toggle, 0, Qt::AlignLeft);
        auto details = new QPlainTextEdit(text);
        details->setObjectName("dialogDetails");
        details->setReadOnly(true);
        details->hide();
        column.addWidget(details, 1);
        connect(toggle, &QToolButton::toggled, this, [this, toggle, details](bool visible) {
            toggle->setText(visible ? "收起详情" : "显示详情");
            details->setVisible(visible);
            adjustSize();
        });
    }
    bool confirmed() { return choose(QMessageBox::Ok, "确认") == QMessageBox::Ok; }
    QMessageBox::StandardButton choose(QMessageBox::StandardButton first, const QString &firstLabel,
                                       QMessageBox::StandardButton other = QMessageBox::NoButton,
                                       const QString &otherLabel = {}) {
        const auto buttons = dialogui::actions(*this, &column, firstLabel, "dialogPrimary", otherLabel);
        buttons.cancel->setProperty("decision", int(QMessageBox::Cancel));
        bind(buttons.primary, first);
        if (buttons.secondary)
            bind(buttons.secondary, other);
        return exec() == Accepted ? choice : QMessageBox::Cancel;
    }
    void notify() {
        auto close = action(actionRow(&column), "知道了", "dialogPrimary", true);
        close->setDefault(true);
        connect(close, &QPushButton::clicked, this, &QDialog::accept);
        exec();
    }
};
inline void notice(QWidget *parent, const QString &title, const QString &message) {
    const bool longMessage = message.size() > 400 || message.count('\n') > 6;
    Prompt box(parent, title, longMessage ? message.section('\n', 0, 4).left(360) + "…" : message);
    if (longMessage)
        box.setDetailedText(message);
    box.notify();
}
inline bool input(QWidget *parent, const QString &title, const QString &caption, QWidget &field) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setObjectName("inputDialog");
    dialog.setMinimumWidth(480);
    QVBoxLayout column(&dialog);
    arrange(&column);
    label(&column, caption, "dialogQuestion")->setBuddy(&field);
    column.addWidget(&field);
    footer(dialog, &column, "dialogPrimary", "确认", true);
    dialog.resize(contentSize(column, dialog.minimumWidth()));
    field.setFocus();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    field.setParent(nullptr);
    return accepted;
}
inline QString getText(QWidget *parent, const QString &title, const QString &caption,
                       QLineEdit::EchoMode mode, const QString &value, bool *ok) {
    QLineEdit field(value);
    field.setEchoMode(mode);
    field.selectAll();
    *ok = input(parent, title, caption, field);
    return field.text();
}
inline int getInt(QWidget *parent, const QString &title, const QString &caption, int value, int min, int max,
                  int step, bool *ok) {
    QSpinBox field;
    field.setRange(min, max);
    field.setSingleStep(step);
    field.setValue(value);
    field.selectAll();
    *ok = input(parent, title, caption, field);
    return field.value();
}
} // namespace dialogui
