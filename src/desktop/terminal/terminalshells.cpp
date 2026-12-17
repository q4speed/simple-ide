// SPDX-License-Identifier: GPL-3.0-only
#include "terminalshells.h"
namespace terminals {
QList<Shell> shells() {
    QList<Shell> result;
    QSet<QString> seen;
    auto add = [&](QString program, QString name, QStringList args) {
        if (!QDir::isAbsolutePath(program))
            program = QStandardPaths::findExecutable(program);
        QFileInfo file(program);
        if (!file.isFile() || !file.isExecutable())
            return;
        auto canonical = file.canonicalFilePath();
        if (seen.contains(canonical))
            return;
        seen.insert(canonical);
        result << Shell{name, program, args};
    };
#ifdef Q_OS_WIN
    add(qEnvironmentVariable("COMSPEC", "cmd.exe"), "cmd", {"/Q"});
    add("pwsh.exe", "PowerShell", {"-NoLogo"});
    add("powershell.exe", "Windows PowerShell", {"-NoLogo"});
#else
    add(qEnvironmentVariable("SHELL", "/bin/sh"),
        QFileInfo(qEnvironmentVariable("SHELL", "/bin/sh")).fileName(), {"-i"});
    for (auto name : {"zsh", "bash", "fish", "sh"})
        add(name, name, {"-i"});
#endif
    return result;
}
Shell preferred() {
    auto available = shells();
    auto selected = QSettings().value("terminal/defaultShell").toString();
    for (auto shell : available)
        if (shell.program == selected)
            return shell;
    return available.isEmpty() ? Shell{} : available.first();
}
} // namespace terminals
