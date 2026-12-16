// SPDX-License-Identifier: GPL-3.0-only
#include "codenavigation.h"
#include "languageregistry.h"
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
        QLineEdit *interpreter;
        QLineEdit *typescriptSdk;
        QLineEdit *vuePlugin;
    };
    QList<Row> rows;
    auto profiles = navigation::builtinProfiles();
    for (auto definition : languages::registry().definitions())
        if (!definition.languageServer.isEmpty()) {
            navigation::Profile item{definition.id, definition.name,
                                     definition.languageServer["languageId"].toString(definition.id),
                                     definition.languageServer["program"].toString()};
            for (auto arg : definition.languageServer["arguments"].toArray())
                item.arguments << arg.toString();
            if (item.program.startsWith("./"))
                item.program = QDir(definition.source).filePath(item.program.mid(2));
            profiles << item;
        }
    for (const auto &profile : profiles) {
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
        if (profile.id == "cpp") {
            auto tip = new QLabel("C/C++ 的准确性依赖编译配置。优先读取项目或 build 目录中的 "
                                  "compile_commands.json；其他位置可用 --compile-commands-dir 参数指定。");
            tip->setWordWrap(true);
            form->addRow(tip);
        }
        QLineEdit *interpreter = nullptr;
        if (profile.id == "python") {
            interpreter = new QLineEdit(QSettings().value(navigation::interpreterKey(root)).toString());
            interpreter->setPlaceholderText("自动使用项目 .venv；也可填写其他解释器的路径");
            form->addRow("项目 Python 解释器", interpreter);
        }
        QLineEdit *typescriptSdk = nullptr, *vuePlugin = nullptr;
        if (profile.id == "javascript") {
            typescriptSdk = new QLineEdit(QSettings().value(key + "typescriptSdk").toString());
            typescriptSdk->setObjectName("typescriptSdk");
            typescriptSdk->setPlaceholderText("自动查找项目或服务目录中的 typescript/lib");
            form->addRow("TypeScript SDK", typescriptSdk);
            vuePlugin = new QLineEdit(QSettings().value(key + "vuePlugin").toString());
            vuePlugin->setObjectName("vuePlugin");
            vuePlugin->setPlaceholderText("自动查找 @vue/typescript-plugin");
            form->addRow("Vue 插件", vuePlugin);
            auto tip = new QLabel("JS、TS 和 Vue 共用服务。路径别名读取 tsconfig.json / jsconfig.json；"
                                  "Vue 需要官方 @vue/typescript-plugin。");
            tip->setWordWrap(true);
            form->addRow(tip);
        }
        rows << Row{profile.id, enabled, program, arguments, interpreter, typescriptSdk, vuePlugin};
        tabs->addTab(page, profile.name);
    }
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Save)->setProperty("primary", true);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        for (auto row : rows) {
            auto key = "navigation/servers/" + row.id + "/";
            QSettings().setValue(key + "enabled", row.enabled->isChecked());
            if (row.interpreter)
                QSettings().setValue(navigation::interpreterKey(root), row.interpreter->text().trimmed());
            if (row.typescriptSdk)
                QSettings().setValue(key + "typescriptSdk", row.typescriptSdk->text().trimmed());
            if (row.vuePlugin)
                QSettings().setValue(key + "vuePlugin", row.vuePlugin->text().trimmed());
            QSettings().setValue(key + "program", row.program->text().trimmed());
            QSettings().setValue(key + "arguments",
                                 row.arguments->toPlainText().split('\n', Qt::SkipEmptyParts));
        }
        qApp->setProperty("navigationSettingsRevision",
                          qApp->property("navigationSettingsRevision").toULongLong() + 1);
        stop();
    }
}
