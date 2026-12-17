// SPDX-License-Identifier: GPL-3.0-only
#include "git/gitlogpanel.h"
#include "git/gitui.h"
#include "logmodel.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(const QString &root, QStringList args, QByteArray input = {}) {
    auto result = gitprocess::execute(root, args, {}, input);
    check(!result.code, qPrintable(QString::fromUtf8(result.err)));
    return result.out.trimmed();
}
bool await(std::function<bool()> done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 10000)
        QTest::qWait(10);
    return done();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.GitLogPagingTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    workbench::applyStyle(app);
    try {
        git(root.path(), {"init", "-b", "main"});
        QByteArray stream;
        for (int i = 0; i < 2051; ++i) {
            auto subject = "commit-" + QByteArray::number(i);
            stream += "commit refs/heads/main\ncommitter Fixture <fixture@example.invalid> " +
                      QByteArray::number(1700000000 + i * 60) + " +0000\ndata " +
                      QByteArray::number(subject.size()) + "\n" + subject + "\n\n";
        }
        git(root.path(), {"fast-import", "--quiet"}, stream);
        auto first = gitlog::read({root.path(), {}, {}, 127});
        check(first.error.isEmpty() && first.commits.size() == 127 && first.more && !first.tips.isEmpty(),
              "first bounded page pins history revisions");
        git(root.path(),
            {"tag", "start", QString::fromLatin1(git(root.path(), {"rev-list", "--max-parents=0", "HEAD"}))});
        stream = "commit refs/heads/main\ncommitter Fixture <fixture@example.invalid> 1800000000 +0000\ndata "
                 "17\nnew-after-preview\nfrom " +
                 git(root.path(), {"rev-parse", "HEAD"}) + "\n\n";
        git(root.path(), {"fast-import", "--quiet"}, stream);
        QList<gitlog::Commit> all = first.commits;
        bool more = first.more;
        while (more) {
            auto page = gitlog::read({root.path(), {}, {}, 127, int(all.size()), first.tips});
            check(page.error.isEmpty() && !page.commits.isEmpty(), "page reads older records");
            all.append(page.commits);
            more = page.more;
        }
        QSet<QString> ids;
        for (const auto &commit : all)
            ids.insert(commit.oid);
        check(all.size() == 2051 && ids.size() == 2051 && all.last().subject == "commit-0" &&
                  all.first().subject == "commit-2050",
              "paging passes 2000 and reaches root without gaps or duplicates despite concurrent commit");
        GitLogPanel panel(root.path());
        panel.resize(1300, 650);
        panel.show();
        auto tree = panel.findChild<QTreeWidget *>("gitCommits");
        auto next = panel.findChild<QToolButton *>("gitLogLoadMore");
        check(await([&] { return tree->topLevelItemCount() == 200 && next->isEnabled(); }), "initial page");
        auto selected = tree->topLevelItem(10);
        tree->setCurrentItem(selected);
        check(QDir(root.path()).rename(".git", ".git-disabled"), "temporarily unavailable fixture");
        tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->maximum());
        check(await([&] { return next->isEnabled(); }) && tree->topLevelItemCount() == 200,
              "failed next page preserves existing rows and allows retry");
        check(QDir(root.path()).rename(".git-disabled", ".git"), "restore fixture");
        const int scroll = tree->verticalScrollBar()->value();
        next->click();
        check(await([&] { return tree->topLevelItemCount() == 400 && next->isEnabled(); }),
              "retry appends next page");
        check(tree->currentItem() == selected && tree->topLevelItem(10) == selected &&
                  tree->verticalScrollBar()->value() == scroll,
              "append preserves existing item objects, selection and scroll position");
        while (tree->topLevelItemCount() < 2052) {
            auto before = tree->topLevelItemCount();
            tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->maximum());
            check(await([&] { return tree->topLevelItemCount() > before; }),
                  "scroll automatically appends history");
        }
        ids.clear();
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            ids.insert(tree->topLevelItem(i)->data(0, Qt::UserRole).toString());
        check(ids.size() == 2052 && !next->isEnabled() &&
                  tree->topLevelItem(2051)->text(0).contains("commit-0"),
              "scroll reaches oldest commit beyond previous hard limit and stops at end");
        panel.refresh();
        check(await([&] { return tree->isEnabled() && tree->topLevelItemCount() == 2052; }),
              "refresh retains already loaded history depth");
        auto branches = panel.findChild<QTreeWidget *>("gitLogBranches");
        branches->setCurrentItem(branches->topLevelItem(1)); // HEAD resets the range to one page.
        check(
            await([&] { return tree->isEnabled() && tree->topLevelItemCount() == 200 && next->isEnabled(); }),
            "changing branch range starts at first page");
        next->click(); // Cancel this in-flight append by immediately choosing a different scope.
        QTreeWidgetItem *startTag = nullptr;
        for (QTreeWidgetItemIterator it(branches); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == "refs/tags/start")
                startTag = *it;
        check(startTag, "root tag in branch range tree");
        branches->setCurrentItem(startTag);
        check(await([&] { return tree->isEnabled() && tree->topLevelItemCount() == 1; }) &&
                  tree->topLevelItem(0)->text(0).contains("commit-0") && !next->isEnabled(),
              "switching range discards in-flight page rather than appending it to another branch");
        panel.close();
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
