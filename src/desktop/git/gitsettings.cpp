// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "gitquery.h"
#include "gitui.h"
workbench::SettingsPage gitui::settingsPage(QString root) {
    return {
        "Git", [root](QFormLayout &form) {
            auto parent = form.parentWidget();
            auto gitTitle = new QLabel("提交与远程仓库");
            gitTitle->setProperty("role", "heading");
            form.addRow(gitTitle);
            bool local = !query(root, {"rev-parse", "--show-toplevel"}).code;
            auto scope = new QComboBox;
            if (local)
                scope->addItem("仅当前仓库", "--local");
            scope->addItem("当前用户的所有仓库", "--global");
            form.addRow("署名范围", scope);
            auto name = new QLineEdit;
            auto email = new QLineEdit;
            form.addRow("提交姓名", name);
            form.addRow("提交邮箱", email);
            auto reload = [=] {
                for (auto [key, field] : {std::pair{"user.name", name}, std::pair{"user.email", email}}) {
                    auto r = query(root, {"config", scope->currentData().toString(), "--get", key});
                    field->setText(r.text());
                    field->setModified(false);
                    field->setPlaceholderText(scope->currentData() == "--local"
                                                  ? query(root, {"config", "--global", "--get", key}).text()
                                                  : QString{});
                }
            };
            reload();
            QObject::connect(scope, &QComboBox::currentIndexChanged, parent, reload);
            auto auth =
                new QLabel("HTTPS 使用 Git 已配置的凭据助手，SSH 使用系统密钥。提交署名与远程登录分别管理。");
            auth->setWordWrap(true);
            form.addRow("远程认证", auth);
            if (local) {
                auto remotes = new QComboBox;
                auto probe = new QPushButton("测试连接");
                auto row = new QHBoxLayout;
                remotes->addItems(query(root, {"remote"}).text().split('\n', Qt::SkipEmptyParts));
                row->addWidget(remotes);
                row->addWidget(probe);
                form.addRow("远程仓库", row);
                probe->setEnabled(remotes->count() > 0);
                QObject::connect(probe, &QPushButton::clicked, parent, [=] {
                    if (!runOperation(parent, root, "测试远程读取权限",
                                      {"ls-remote", "--", remotes->currentText(), "HEAD"})
                             .code)
                        dialogui::notice(parent, "连接成功", "当前凭据可以读取该远程仓库。");
                });
            }
            return [=] {
                for (auto [key, field] : {std::pair{"user.name", name}, std::pair{"user.email", email}}) {
                    if (!field->isModified())
                        continue;
                    auto val = field->text().trimmed();
                    QStringList args{"config", scope->currentData().toString()};
                    if (val.isEmpty())
                        args << "--unset-all" << key;
                    else
                        args << "--replace-all" << key << val;
                    auto r = query(root, args);
                    if (r.code && !(val.isEmpty() && r.code == 5)) {
                        dialogui::notice(parent, "保存 Git 设置失败", QString::fromUtf8(r.err));
                        return false;
                    }
                    field->setModified(false);
                }
                return true;
            };
        }};
}
