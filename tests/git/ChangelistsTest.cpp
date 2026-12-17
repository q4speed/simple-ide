// SPDX-License-Identifier: GPL-3.0-only
#include "changelists.h"
#include "filehierarchy.h"
#include <QtCore>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE.ChangelistsTest");
    QTemporaryDir config, project, other;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    try {
        auto store = changelists::Store::acquire(project.path());
        QString original = store->defaultId(), backlog, next;
        check(store->observe({"a.cpp", "dir/b.js", "新文件.vue"}).isEmpty(), "observe new paths");
        check(store->create("稍后提交", &backlog).isEmpty() && store->create("当前任务", &next).isEmpty(),
              "create lists");
        check(store->move({"dir/b.js"}, backlog).isEmpty(), "move pending file");
        check(store->setDefault(next).isEmpty(), "change default");
        check(store->observe({"a.cpp", "dir/b.js", "新文件.vue", "new.py"}).isEmpty(),
              "observe additional change");
        check(store->owner("a.cpp") == original && store->owner("dir/b.js") == backlog &&
                  store->owner("new.py") == next,
              "changing default never moves existing paths");
        check(!store->create("当前任务").isEmpty() && !store->rename(backlog, "当前任务").isEmpty(),
              "duplicate names rejected");
        check(!store->move({"not-observed.txt"}, backlog).isEmpty() &&
                  !store->observe({"../escape"}).isEmpty(),
              "invalid or stale paths rejected");
        check(store->rename(backlog, "本地测试").isEmpty(), "rename stable ID");
        store.reset();
        store = changelists::Store::acquire(project.path());
        check(store->defaultId() == next && store->owner("dir/b.js") == backlog && store->lists().size() == 3,
              "reload persisted groups and default");
        auto isolated = changelists::Store::acquire(other.path());
        check(isolated->lists().size() == 1, "worktrees isolated");
        check(store->observe({"dir/b.js", "new.py"}).isEmpty() &&
                  store->observe({"dir/b.js", "new.py", "a.cpp"}).isEmpty() && store->owner("a.cpp") == next,
              "cleaned and later edited file uses current default");
        check(store->remove(backlog).isEmpty() && store->owner("dir/b.js") == next,
              "delete group reassigns files");
        check(store->remove(next).isEmpty() && store->defaultId() == original &&
                  store->owner("dir/b.js") == original,
              "deleting default chooses remaining group");
        check(!store->remove(original).isEmpty(), "last list retained");
        filetree::Input input{"Project",
                              {{"src/x.cpp", 'M', "src", "one"}, {"src/y.cpp", 'A', "src", "two"}},
                              {},
                              {{"one", "Changes"}, {"two", "Later"}, {"empty", "Empty"}}};
        auto tree = filetree::build(input);
        check(tree->nodes[0].children.size() == 3 && tree->nodes[tree->paths["src/x.cpp"]].group == "one" &&
                  tree->nodes[tree->paths["src/y.cpp"]].group == "two",
              "grouped tree retains real Git paths and empty lists");
        check(tree->nodes[0].leaves == 2, "group counts aggregate accurately");
        store.reset();
        QString key = "git/changelists/v1/" +
                      QString(QCryptographicHash::hash(QFileInfo(project.path()).canonicalFilePath().toUtf8(),
                                                       QCryptographicHash::Sha256)
                                  .toHex());
        QSettings().setValue(key, QByteArray("broken"));
        store = changelists::Store::acquire(project.path());
        check(!store->error().isEmpty() && !store->create("overwrite").isEmpty(),
              "corrupt local metadata cannot silently select and commit all files");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
