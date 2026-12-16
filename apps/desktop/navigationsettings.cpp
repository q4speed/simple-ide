// SPDX-License-Identifier: GPL-3.0-only
#include "codenavigation.h"
#include "theme.h"
void CodeNavigation::configure() {
    cancelRequests();
    QDialog dialog(owner);
    dialog.setWindowTitle("语言服务");
    dialog.resize(760, 540);
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(14);
    auto description = new QLabel("按需启动，空闲 2 分钟退出。程序支持命令名或完整路径。");
    description->setWordWrap(true);
    layout->addWidget(description);
    auto tabs = new QTabWidget;
    layout->addWidget(tabs);
    struct Row {
        QString id;
        QCheckBox *enabled;
        QLineEdit *program;
        QPlainTextEdit *arguments;
    };
    QList<Row> rows;
    QHash<QString, QLineEdit *> fields;
    for (const auto &server : navigation::serverSettings(root)) {
        const auto &profile = server.profile;
        auto page = new QWidget;
        auto form = new QFormLayout(page);
        form->setHorizontalSpacing(16);
        form->setVerticalSpacing(12);
        auto key = "navigation/servers/" + profile.id + "/";
        auto enabled = new QCheckBox("启用语言服务");
        enabled->setChecked(QSettings().value(key + "enabled", true).toBool());
        form->addRow(enabled);
        auto program = new QLineEdit(QSettings().value(key + "program", profile.program).toString());
        program->setObjectName("serverProgram_" + profile.id);
        form->addRow("程序", program);
        auto arguments = new QPlainTextEdit(
            QSettings().value(key + "arguments", profile.arguments).toStringList().join('\n'));
        arguments->setMaximumHeight(90);
        form->addRow("参数（每行一项）", arguments);
        auto availability = new QLabel;
        availability->setWordWrap(true);
        auto update = [program, availability] {
            auto text = program->text().trimmed();
            auto path = QDir::isAbsolutePath(text) ? text : QStandardPaths::findExecutable(text);
            availability->setText(QFileInfo(path).isExecutable()
                                      ? "已找到：" + path
                                      : "尚未找到此程序。安装对应语言服务后，填写可执行文件路径。");
        };
        connect(program, &QLineEdit::textChanged, &dialog, update);
        update();
        form->addRow(availability);
        for (const auto &field : server.fields) {
            auto input = new QLineEdit(QSettings().value(field.key).toString());
            input->setObjectName(field.name);
            input->setPlaceholderText(field.placeholder);
            form->addRow(field.label, input);
            fields.insert(field.key, input);
        }
        if (!server.help.isEmpty()) {
            auto tip = new QLabel(server.help);
            tip->setWordWrap(true);
            form->addRow(tip);
        }
        rows << Row{profile.id, enabled, program, arguments};
        tabs->addTab(page, profile.name);
    }
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Save)->setProperty("primary", true);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        for (auto it = fields.cbegin(); it != fields.cend(); ++it)
            QSettings().setValue(it.key(), it.value()->text().trimmed());
        for (auto row : rows) {
            auto key = "navigation/servers/" + row.id + "/";
            QSettings().setValue(key + "enabled", row.enabled->isChecked());
            QSettings().setValue(key + "program", row.program->text().trimmed());
            QSettings().setValue(key + "arguments",
                                 row.arguments->toPlainText().split('\n', Qt::SkipEmptyParts));
        }
        qApp->setProperty("navigationSettingsRevision",
                          qApp->property("navigationSettingsRevision").toULongLong() + 1);
        stop();
    }
}
