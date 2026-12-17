// SPDX-License-Identifier: GPL-3.0-only
#include "terminal/terminalview.h"
#include <QSignalSpy>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root;
    const QString name = "中文 文件.md";
    QFile file(root.filePath(name));
    if (!root.isValid() || !file.open(QIODevice::WriteOnly))
        return 1;
    file.close();

    const QStringList preserved = {"LANG=zh_CN.UTF-8", "LC_ALL=en_US.UTF-8", "LC_CTYPE=UTF-8"};
    const QStringList fallback = {"", "LANG=C", "LANG=C.UTF-8", "LANG=C.utf8", "LC_CTYPE=C",
                                  "LC_ALL=C", "LC_ALL=POSIX", "LC_ALL=C.UTF-8"};
    for (const auto &setting : fallback + preserved) {
        QProcessEnvironment env;
        env.insert("PATH", "/usr/bin:/bin");
        if (!setting.isEmpty())
            env.insert(setting.section('=', 0, 0), setting.section('=', 1));
        TerminalView view;
        view.resize(800, 300);
        view.show();
        QSignalSpy ended(view.session(), &terminals::Session::ended);
        view.start("/bin/zsh", {"-fc", "/bin/ls -1"}, root.path(), env);
        if ((ended.isEmpty() && !ended.wait(3000)) || ended.first().first().toInt() != 0 ||
            !view.screenText().contains(name)) {
            qCritical() << setting << view.screenText();
            return 2;
        }
        if (preserved.contains(setting) &&
            !view.session()->process()->processEnvironment().toStringList().contains(setting))
            return 3;
    }
    return 0;
}
