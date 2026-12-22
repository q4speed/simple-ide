// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
#ifdef Q_OS_MACOS
#include <sys/stat.h>
#endif
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 6000)
        QTest::qWait(10);
    return done();
}
QTreeWidgetItem *node(ProjectWindow &window, const QString &path) {
    for (QTreeWidgetItemIterator it(window.tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole + 1).toString() == path)
            return *it;
    return nullptr;
}
void write(const QString &root, const QString &path, QByteArray bytes = "fixture\n") {
    auto absolute = QDir(root).filePath(path);
    QDir().mkpath(QFileInfo(absolute).absolutePath());
    QFile f(absolute);
    check(f.open(QIODevice::WriteOnly), "fixture file");
    f.write(bytes);
}
void loaded(ProjectWindow &w) {
    w.show();
    check(await([&] { return node(w, "src") && node(w, "tests"); }), "project tree loaded");
    QTest::qWait(30);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE.TreeStateTest");
    QCoreApplication::setApplicationName("ProjectTree");
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir config, a, b;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       argc > 2 ? QString::fromLocal8Bit(argv[2]) : config.path());
    try {
        if (argc > 3 && QString(argv[1]) == "--probe") {
            ProjectWindow w(QString::fromLocal8Bit(argv[3]));
            loaded(w);
            check(!node(w, "")->isExpanded(), "cold process preserves collapsed root");
            node(w, "")->setExpanded(true);
            check(await([&] { return node(w, ".idea/deep") && node(w, ".idea/deep")->isExpanded(); }),
                  "cold process restores async ignored directories");
            check(!node(w, "tests")->isExpanded(), "cold process preserves closed directory");
            return 0;
        }
        {
            QTemporaryDir fixture;
            write(fixture.path(), "old/a.txt");
            write(fixture.path(), "other/b.txt");
            QTreeWidget view;
            ProjectFileTree tree(&view);
            tree.reset(fixture.path());
            Snapshot state;
            state.directories = state.ignored = {"old", "other"};
            state.children[""] = {"old", "other"};
            tree.apply(state);
            tree.node("")->setExpanded(true);
            tree.node("old")->setExpanded(true);
            tree.node("other")->setExpanded(true);
            check(QDir(fixture.path()).rename("old", "new"), "rename during ignored folder read");
            tree.renameTreeItems("old", "new");
            check(await([&] { return tree.node("new/a.txt") && tree.node("other/b.txt"); }),
                  "renamed folder retries while independent folder still loads");
            check(!tree.node("old/a.txt"), "stale paths never enter tree");
        }
        for (const auto &root : {a.path(), b.path()}) {
            write(root, "src/nested/a.cpp");
            write(root, "tests/b.cpp");
            write(root, ".DS_Store");
            write(root, ".agents/config");
            write(root, ".idea/deep/saved.txt");
            write(root, "src/placeholder/.gitkeep");
        }
#ifdef Q_OS_MACOS
        write(a.path(), "hidden-by-flag");
        check(::chflags(QFile::encodeName(a.filePath("hidden-by-flag")).constData(), UF_HIDDEN) == 0,
              "set macOS hidden flag");
#endif
        write(a.path(), ".gitignore", ".idea/\n");
        write(a.path(), ".idea/.DS_Store");
        write(a.path(), ".idea/.nested/data");
        check(gitprocess::execute(a.path(), {"init"}).code == 0, "git fixture");
        check(gitprocess::execute(a.path(), {"add", "src/placeholder/.gitkeep"}).code == 0, "track placeholder");
        auto checkVisibility = [&](ProjectWindow &w) {
            check(!node(w, ".DS_Store"), "hide Finder metadata");
            check(node(w, ".agents") && node(w, ".idea"), "show project configuration directories");
            node(w, "src")->setExpanded(true);
            check(node(w, "src/placeholder"), "parent of hidden file remains visible");
            node(w, "src/placeholder")->setExpanded(true);
            check(!node(w, "src/placeholder/.gitkeep"), "hide placeholder");
            node(w, "src")->setExpanded(false);
        };
        {
            ProjectWindow w(a.path());
            loaded(w);
            check(node(w, "")->isExpanded() && !node(w, "src")->isExpanded() &&
                      !node(w, "tests")->isExpanded(),
                  "first open expands only project root");
            checkVisibility(w);
#ifdef Q_OS_MACOS
            check(!node(w, "hidden-by-flag"), "honor the macOS hidden flag");
#endif
            node(w, "src")->setExpanded(true);
            node(w, "src/nested")->setExpanded(true);
            node(w, ".idea")->setExpanded(true);
            check(await([&] { return node(w, ".idea/deep"); }), "ignored children load");
            check(!node(w, ".idea/.DS_Store") && node(w, ".idea/.nested") && node(w, ".gitignore"),
                  "same visibility rules inside ignored folders");
            node(w, ".idea/deep")->setExpanded(true);
            check(await([&] { return node(w, ".idea/deep/saved.txt"); }), "nested ignored children load");
            node(w, "src")->setExpanded(false);
        }
        {
            ProjectWindow w(b.path());
            loaded(w);
            check(!node(w, "src")->isExpanded(), "projects do not share expansion state");
            checkVisibility(w);
            node(w, "tests")->setExpanded(true);
        }
        {
            ProjectWindow w(a.path());
            loaded(w);
            check(!node(w, "src")->isExpanded() && !node(w, "tests")->isExpanded(),
                  "reopen preserves collapsed folders");
            check(await([&] { return node(w, ".idea/deep") && node(w, ".idea/deep")->isExpanded(); }),
                  "reopen restores nested async ignored folder");
            node(w, "src")->setExpanded(true);
            check(await([&] { return node(w, "src/nested") && node(w, "src/nested")->isExpanded(); }),
                  "reopening parent preserves expanded descendant");
            node(w, "")->setExpanded(false);
            write(a.path(), "tests/new.cpp");
            QTest::qWait(1000);
            check(!node(w, "")->isExpanded(), "workspace refresh cannot expand collapsed root");
        }
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--probe", config.path(), a.path()});
        check(child.waitForFinished(12000), "cold process finishes");
        if (child.exitCode() != 0)
            qCritical() << child.readAllStandardError();
        check(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
              "cold process restoration");
        {
            ProjectWindow w(b.path());
            loaded(w);
            check(node(w, "tests")->isExpanded() && !node(w, "src")->isExpanded(),
                  "other project retains its independent state");
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
