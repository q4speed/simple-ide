// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include "../support/Modal.h"
#include "git/gitactions.h"
#include "pushmodel.h"
#include "common/theme.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(QString root, QStringList args) {
    auto r = gitprocess::execute(root, args);
    if (r.code)
        throw std::runtime_error(r.err.constData());
    return r.out.trimmed();
}
void write(QString path, QByteArray value) {
    QSaveFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(value) == value.size() && f.commit(), "write fixture");
}
bool await(std::function<bool()> ready) {
    QElapsedTimer t;
    t.start();
    while (!ready() && t.elapsed() < 12000)
        QTest::qWait(20);
    return ready();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    auto font = app.font();
    font.setPointSize(15);
    app.setFont(font);
    QTemporaryDir work, remote, config, other;
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    try {
        git(work.path(), {"init", "-b", "main"});
        git(work.path(), {"config", "user.name", "Fixture"});
        git(work.path(), {"config", "user.email", "fixture@example.invalid"});
        write(work.filePath("readme.md"), "base\n");
        write(work.filePath("removed.txt"), "removed\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-m", "base"});
        auto base = git(work.path(), {"rev-parse", "HEAD"});
        git(remote.path(), {"init", "--bare"});
        git(work.path(), {"remote", "add", "origin", remote.path()});
        git(work.path(), {"push", "-u", "origin", "main"});
        git(work.path(), {"switch", "-c", "feature/work"});
        QDir(work.path()).mkdir("src");
        write(work.filePath("src/new.cpp"), "int main() { return 0; }\n");
        write(work.filePath("readme.md"), "feature\n");
        QFile::remove(work.filePath("removed.txt"));
        git(work.path(), {"add", "-A"});
        git(work.path(), {"commit", "-m", "feat: selected branch change"});
        auto feature = git(work.path(), {"rev-parse", "HEAD"});
        git(work.path(), {"switch", "main"});
        write(work.filePath("readme.md"), "unsaved disk content\n");
        gitpush::Selection selection{work.path(), "feature/work", "origin", "main", false};
        auto p = gitpush::prepare(selection);
        check(p.error.isEmpty() && p.count == 1 && p.sourceOid == feature && p.targetOid == base,
              "outgoing range uses selected branch");
        QMap<QString, char> colors;
        for (auto f : p.files)
            colors[f.path] = f.status;
        check(colors["readme.md"] == 'M' && colors["removed.txt"] == 'D' && colors["src/new.cpp"] == 'A',
              "net file statuses");
        check(gitpush::validate(p).isEmpty(), "snapshot validation");
        git(work.path(), {"update-ref", "refs/heads/feature/work", QString::fromLatin1(base)});
        check(!gitpush::validate(p).isEmpty(), "changed local branch invalidates confirmation");
        git(work.path(), {"update-ref", "refs/heads/feature/work", QString::fromLatin1(feature)});
        auto invalid = selection;
        invalid.target = "bad..branch";
        check(!gitpush::prepare(invalid).error.isEmpty(), "invalid destination rejected");
        invalid = selection;
        invalid.remote = "missing";
        check(!gitpush::prepare(invalid).error.isEmpty(), "missing remote rejected");
        git(other.path(), {"init", "--bare"});
        git(work.path(), {"config", "remote.origin.pushurl", other.path()});
        auto local = selection;
        local.preferTracking = true;
        auto alternate = gitpush::prepare(local);
        check(alternate.error.isEmpty() && alternate.targetOid.isEmpty() && alternate.count == 2,
              "preview reads push URL instead of fetch URL");
        check(!gitpush::validate(p).isEmpty(), "changed push URL invalidates confirmation");
        git(work.path(), {"config", "--add", "remote.origin.pushurl", remote.path()});
        check(!gitpush::prepare(selection).error.isEmpty(),
              "multiple push destinations cannot be silently omitted");
        git(work.path(), {"config", "--unset-all", "remote.origin.pushurl"});
        // Keep the tracking ref but make the destination unreachable.
        git(work.path(), {"remote", "set-url", "origin", work.filePath("offline.git")});
        auto offline = gitpush::prepare(local);
        check(offline.fromTracking && offline.error.isEmpty() && offline.commits.size() == 1 &&
                  offline.commits.first().oid == feature && offline.files.size() == 3,
              "outgoing commits and files load without remote access");
        check(!gitpush::validate(offline).isEmpty() && !gitpush::prepare(selection).error.isEmpty(),
              "local preview cannot bypass live verification or explicit refresh");
        git(work.path(), {"remote", "set-url", "origin", remote.path()});
        git(work.path(), {"remote", "add", "backup", other.path()});
        // Freeze the destination even if the remote alias changes after final validation.
        auto race = selection;
        race.target = "race-proof";
        auto reviewed = gitpush::prepare(race);
        check(reviewed.error.isEmpty() && gitpush::validate(reviewed).isEmpty(), "prepare fixed destination");
        git(work.path(), {"remote", "set-url", "origin", other.path()});
        git(work.path(), gitpush::arguments(reviewed));
        check(git(remote.path(), {"rev-parse", "refs/heads/race-proof"}) == feature,
              "push uses reviewed URL after alias change");
        check(gitprocess::execute(other.path(), {"rev-parse", "--verify", "refs/heads/race-proof"}).code != 0,
              "unreviewed repository untouched");
        check(!gitpush::recordSuccess(reviewed).isEmpty(), "changed configuration prevents bookkeeping");
        git(work.path(), {"remote", "set-url", "origin", remote.path()});
        whenModal("gitPush", [&] {
            auto d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto source = d->findChild<QComboBox *>("gitPushSource"),
                 target = d->findChild<QComboBox *>("gitPushTarget");
            auto submit = d->findChild<QPushButton *>("gitPushConfirm");
            auto status = d->findChild<QLabel *>("gitPushStatus");
            check(await([&] { return status->text() == "Everything up-to-date"; }),
                  "current branch has nothing outgoing");
            check(!submit->isEnabled(), "up-to-date disables push");
            auto remoteChoice = d->findChild<QComboBox *>("gitPushRemote");
            remoteChoice->setCurrentText("backup");
            check(await([&] { return submit->isEnabled(); }), "alternate remote previews new destination");
            remoteChoice->setCurrentText("origin");
            source->setCurrentText("feature/work");
            target->setCurrentText("main");
            check(await([&] { return submit->isEnabled(); }), "selected branch preview becomes actionable");
            auto commits = d->findChild<QTreeWidget *>("gitPushCommits");
            auto files = d->findChild<ChangedFilesView *>("gitPushFiles");
            check(commits->topLevelItemCount() == 1 && commits->topLevelItem(0)->childCount() == 1,
                  "outgoing commit list");
            check(status->text().contains("本地跟踪记录"), "initial preview uses local tracking ref");
            d->findChild<QToolButton *>("gitPushRefresh")->click();
            check(await([&] { return submit->isEnabled() && !status->text().contains("本地跟踪记录"); }),
                  "refresh explicitly reads live target");
            auto row = commits->topLevelItem(0)->child(0);
            commits->setCurrentItem(row);
            check(await([&] { return !files->loading() && files->model()->rowCount() > 0; }),
                  "selected commit files preview");
            target->setCurrentText("release/preview");
            check(!submit->isEnabled(), "changed target disables stale push immediately");
            check(await([&] { return submit->isEnabled() && commits->topLevelItem(0)->childCount() == 2; }),
                  "new target includes complete reachable history");
            d->findChild<QCheckBox *>("gitPushUpstream")->setChecked(false);
            if (argc > 1)
                d->grab().save(QString::fromLocal8Bit(argv[1]));
            submit->click();
        });
        check(gitui::push(nullptr, work.path()), "push selected branch without switching");
        check(git(remote.path(), {"rev-parse", "refs/heads/release/preview"}) == feature,
              "remote receives selected source at custom target");
        check(git(remote.path(), {"rev-parse", "refs/heads/main"}) == base,
              "other remote branches preserved");
        check(git(work.path(), {"branch", "--show-current"}) == "main", "push never changes checkout");
        check(git(work.path(), {"config", "--get", "branch.main.merge"}) == "refs/heads/main",
              "existing upstream preserved");
        QFile dirty(work.filePath("readme.md"));
        check(dirty.open(QIODevice::ReadOnly) && dirty.readAll() == "unsaved disk content\n",
              "uncommitted content preserved");
        dirty.close();
        whenModal("gitPush", [] { qobject_cast<QDialog *>(QApplication::activeModalWidget())->reject(); });
        check(!gitui::push(nullptr, work.path()), "cancel performs no push and cancels pending preview");
        QTest::qWait(250);
        git(remote.path(), {"update-ref", "refs/heads/main", QString::fromLatin1(feature)});
        check(!gitpush::validate(p).isEmpty(), "remote moved after preview invalidates confirmation");
        auto stale = gitpush::prepare(local);
        check(stale.fromTracking && !gitpush::validate(stale).isEmpty(),
              "remote changes invalidate tracking-based preview");
        auto behind = selection;
        behind.branch = "main";
        check(!gitpush::prepare(behind).error.isEmpty(), "non fast-forward push blocked");
        git(work.path(), {"branch", "-D", "feature/work"});
        check(!gitpush::prepare(selection).error.isEmpty(), "deleted source rejected");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
