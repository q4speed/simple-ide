// SPDX-License-Identifier: GPL-3.0-only
#include "commitmodel.h"
#include "git/commitmessage.h"
#include <stdexcept>
static void check(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
static QByteArray git(QString root,QStringList args){auto result=gitprocess::execute(root,args);if(result.code)throw std::runtime_error(result.err.constData());return result.out.trimmed();}
static void write(QString path,QByteArray text){QSaveFile file(path);check(file.open(QIODevice::WriteOnly)&&file.write(text)==text.size()&&file.commit(),"write fixture");}
static commitmodel::Outcome perform(commitmodel::PlanPtr plan,QString message,commitmodel::Options options={}){
    auto checked=commitmodel::validate(plan);check(checked.error.isEmpty(),qPrintable(checked.error));
    return commitmodel::commit(checked,message,options,[&](const auto& args,const auto& env,const auto& input){return gitprocess::execute(plan->root,args,env,input);});
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);QTemporaryDir repo,config;
    qputenv("GIT_CONFIG_GLOBAL",QFile::encodeName(config.filePath("gitconfig")));qputenv("GIT_CONFIG_NOSYSTEM","1");
    try{
        auto formatted=commitmessage::format({"feat","editor","add viewer","Detailed body\nSecond line","remove old API","123, #456"});
        check(formatted=="feat(editor)!: add viewer\n\nDetailed body\nSecond line\n\nBREAKING CHANGE: remove old API\nCloses #123\nCloses #456","conventional commit fields");
        check(commitmessage::format({"fix",{},"minimal",{},{},{}})=="fix: minimal","minimal commit header");
        check(commitmessage::format({"feat",{}," ",{},{},{}}).isEmpty(),"empty summary cannot generate message");
        git(repo.path(),{"init","-b","main"});git(repo.path(),{"config","user.name","Fixture"});git(repo.path(),{"config","user.email","fixture@example.invalid"});
        write(repo.filePath("a.txt"),"a0\n");write(repo.filePath("b.txt"),"b0\n");git(repo.path(),{"add","-A"});git(repo.path(),{"commit","-m","base"});
        write(repo.filePath("a.txt"),"a1\n");git(repo.path(),{"add","a.txt"});write(repo.filePath("a.txt"),"a2\n");
        write(repo.filePath("b.txt"),"b1\n");git(repo.path(),{"add","b.txt"});
        auto originalIndex=git(repo.path(),{"write-tree"});
        auto indexPlan=commitmodel::prepare(repo.path(),{"a.txt"},commitmodel::Source::Index);
        check(indexPlan->error.isEmpty(),qPrintable(indexPlan->error));auto preview=commitmodel::preview(indexPlan,"a.txt");
        check(preview.text&&preview.before=="a0\n"&&preview.after=="a1\n","staged preview respects partial staging");
        check(git(repo.path(),{"write-tree"})==originalIndex,"preview leaves real index untouched");
        auto done=perform(indexPlan,"fix(core): selected staged");check(done.committed&&done.warning.isEmpty(),qPrintable(done.error+done.warning));
        check(git(repo.path(),{"show","HEAD:a.txt"})=="a1"&&git(repo.path(),{"show","HEAD:b.txt"})=="b0","only selected index file committed");
        check(git(repo.path(),{"show",":b.txt"})=="b1"&&git(repo.path(),{"diff","--cached","--name-only"})=="b.txt","unselected staged file preserved");
        QFile working(repo.filePath("a.txt"));check(working.open(QIODevice::ReadOnly)&&working.readAll()=="a2\n","unstaged portion preserved");working.close();
        write(repo.filePath("new[1].txt"),"new0\n");
        auto workingPlan=commitmodel::prepare(repo.path(),{"a.txt","new[1].txt"},commitmodel::Source::WorkingTree);
        auto beforeIndex=git(repo.path(),{"write-tree"});check(workingPlan->error.isEmpty(),qPrintable(workingPlan->error));
        check(commitmodel::preview(workingPlan,"a.txt").after=="a2\n","working tree preview includes whole file");
        workingPlan.reset();check(git(repo.path(),{"write-tree"})==beforeIndex,"cancelled plan leaves index unchanged");
        workingPlan=commitmodel::prepare(repo.path(),{"a.txt","new[1].txt"},commitmodel::Source::WorkingTree);
        write(repo.filePath("a.txt"),"a3\n");check(!commitmodel::validate(workingPlan).error.isEmpty(),"external file changes invalidate preview");
        done=perform(commitmodel::prepare(repo.path(),{"a.txt","new[1].txt"},commitmodel::Source::WorkingTree),"feat: full selected files");
        check(done.committed&&done.warning.isEmpty(),qPrintable(done.error+done.warning));
        check(git(repo.path(),{"show","HEAD:a.txt"})=="a3"&&git(repo.path(),{"show","HEAD:new[1].txt"})=="new0","working tree selection committed literally");
        check(git(repo.path(),{"show","HEAD:b.txt"})=="b0"&&git(repo.path(),{"show",":b.txt"})=="b1","unselected index preserved across working commit");
        QFile::remove(repo.filePath("a.txt"));auto deletion=commitmodel::prepare(repo.path(),{"a.txt"},commitmodel::Source::WorkingTree);
        check(commitmodel::preview(deletion,"a.txt").after.isEmpty(),"deletion preview empty current side");
        check(perform(deletion,"fix: delete selected file").committed,"selected deletion committed");
        write(repo.filePath("new[1].txt"),"new1\n");auto stale=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);
        write(repo.filePath("b.txt"),"b2\n");git(repo.path(),{"add","b.txt"});check(!commitmodel::validate(stale).error.isEmpty(),"external index changes invalidate plan");
        stale=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);git(repo.path(),{"commit","-m","outside"});
        check(!commitmodel::validate(stale).error.isEmpty(),"external HEAD changes invalidate plan");
        auto hook=repo.filePath(".git/hooks/pre-commit");write(hook,"#!/bin/sh\nexit 1\n");QFile::setPermissions(hook,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);
        auto failed=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);auto headBefore=git(repo.path(),{"rev-parse","HEAD"});beforeIndex=git(repo.path(),{"write-tree"});
        check(!perform(failed,"test hook").committed,"failing hook rejects commit");
        check(git(repo.path(),{"rev-parse","HEAD"})==headBefore&&git(repo.path(),{"write-tree"})==beforeIndex,"failed commit leaves real HEAD and index unchanged");QFile::remove(hook);
        auto parent=git(repo.path(),{"rev-parse","HEAD^"});
        done=perform(commitmodel::prepare(repo.path(),{},commitmodel::Source::WorkingTree),"amended message",{true,false,{}});
        check(done.committed&&git(repo.path(),{"rev-parse","HEAD^"})==parent&&git(repo.path(),{"log","-1","--format=%s"})=="amended message","message-only amend keeps parent and tree");
        done=perform(commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree),"fix: author and signoff",{false,true,"Other <other@example.invalid>"});
        check(done.committed&&git(repo.path(),{"log","-1","--format=%an <%ae>"})=="Other <other@example.invalid>","author override applied");
        check(git(repo.path(),{"log","-1","--format=%B"}).contains("Signed-off-by: Fixture <fixture@example.invalid>"),"signoff applied");
        write(repo.filePath("image.bin"),QByteArray("\0abc\1",5));auto binary=commitmodel::prepare(repo.path(),{"image.bin"},commitmodel::Source::WorkingTree);
        check(!commitmodel::preview(binary,"image.bin").text&&perform(binary,"feat: binary").committed,"binary commit supported without text preview");
        write(repo.filePath(".git/MERGE_HEAD"),git(repo.path(),{"rev-parse","HEAD"})+"\n");
        check(!commitmodel::prepare(repo.path(),{"b.txt"},commitmodel::Source::WorkingTree)->error.isEmpty(),"merge blocks partial working-tree commit");QFile::remove(repo.filePath(".git/MERGE_HEAD"));
        write(repo.filePath("new[1].txt"),"concurrent version\n");auto concurrent=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);auto checked=commitmodel::validate(concurrent);
        done=commitmodel::commit(checked,"fix: preserve concurrent index",{},[&](const auto& args,const auto& env,const auto& input){
            auto result=gitprocess::execute(repo.path(),args,env,input);write(repo.filePath("concurrent.txt"),"keep\n");git(repo.path(),{"add","concurrent.txt"});return result;
        });
        check(done.committed&&!done.warning.isEmpty()&&git(repo.path(),{"show",":concurrent.txt"})=="keep","concurrent index changes are retained");
        write(repo.filePath("new[1].txt"),"planned version\n");auto racing=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);
        auto raceChecked=commitmodel::validate(racing);QByteArray externalHead;
        done=commitmodel::commit(raceChecked,"must not revert external commit",{},[&](const auto& args,const auto& env,const auto& input){
            write(repo.filePath("b.txt"),"external B\n");git(repo.path(),{"add","b.txt"});git(repo.path(),{"commit","-m","external concurrent commit"});externalHead=git(repo.path(),{"rev-parse","HEAD"});return gitprocess::execute(repo.path(),args,env,input);
        });
        check(!done.committed&&git(repo.path(),{"rev-parse","HEAD"})==externalHead&&git(repo.path(),{"show","HEAD:b.txt"})=="external B","reference transaction rejects HEAD race without reverting other files");
        auto changingHook=repo.filePath(".git/hooks/pre-commit");write(changingHook,"#!/bin/sh\nprintf hook > hook-added.txt\ngit add hook-added.txt\n");QFile::setPermissions(changingHook,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);
        auto hookPlan=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);externalHead=git(repo.path(),{"rev-parse","HEAD"});
        check(!perform(hookPlan,"must review hook content").committed&&git(repo.path(),{"rev-parse","HEAD"})==externalHead,"hook cannot silently expand reviewed tree");QFile::remove(changingHook);
        auto switchPlan=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);
        auto startBranch=git(repo.path(),{"symbolic-ref","--short","HEAD"});auto originalOid=git(repo.path(),{"rev-parse","HEAD"});git(repo.path(),{"branch","race-target"});
        done=commitmodel::commit(commitmodel::validate(switchPlan),"must not commit to another branch",{},[&](const auto& args,const auto& env,const auto& input){git(repo.path(),{"symbolic-ref","HEAD","refs/heads/race-target"});return gitprocess::execute(repo.path(),args,env,input);});
        check(!done.committed&&git(repo.path(),{"rev-parse","HEAD"})==originalOid,"same-OID branch switch race is rejected before reference update");git(repo.path(),{"symbolic-ref","HEAD","refs/heads/"+QString::fromUtf8(startBranch)});
        auto confirmed=commitmodel::prepare(repo.path(),{"new[1].txt"},commitmodel::Source::WorkingTree);
        done=commitmodel::commit(commitmodel::validate(confirmed),"confirm reference despite later cancellation",{},[&](const auto& args,const auto& env,const auto& input){auto result=gitprocess::execute(repo.path(),args,env,input);check(!result.code,"commit fixture completes");result.code=-1;result.failure=processes::Failure::Canceled;return result;});
        check(done.committed&&!done.warning.isEmpty(),"confirmed reference is reported even after cancellation");
        QTemporaryDir unborn;git(unborn.path(),{"init","-b","main"});git(unborn.path(),{"config","user.name","Fixture"});git(unborn.path(),{"config","user.email","fixture@example.invalid"});
        write(unborn.filePath("first.txt"),"first\n");auto first=commitmodel::prepare(unborn.path(),{"first.txt"},commitmodel::Source::WorkingTree);
        check(first->error.isEmpty()&&perform(first,"feat: first commit").committed,"unborn working-tree commit");
    }catch(const std::exception& error){qCritical()<<error.what();return 1;}
}
