// SPDX-License-Identifier: GPL-3.0-only
#include "gitui.h"
#include "appearance.h"
#include "gitquery.h"
#include "processsupervisor.h"
#include "systemmessages.h"

namespace {
using gitprocess::Result;
using gitui::query;
// Interactive operations (network, hooks, staging) run via the event loop.
Result operation(QWidget *parent, QString root, QString title, QStringList args,const QProcessEnvironment& overrides={},const QByteArray& input={}) {
    // Show immediately: QProgressDialog needs setValue()/show() to start its delay.
    class Progress final:public QDialog {public:std::function<void()> cancel;using QDialog::QDialog;
        void reject()override{if(cancel)cancel();}
    } progress(parent);
    progress.setObjectName("gitOperation");progress.setWindowTitle("Git · "+title);progress.resize(680,360);
    progress.setWindowModality(Qt::WindowModal);
    QVBoxLayout layout(&progress);layout.setContentsMargins(20,16,20,16);layout.setSpacing(12);
    QLabel heading(title+" · 执行中");heading.setObjectName("gitOperationStatus");layout.addWidget(&heading);
    QProgressBar busy;busy.setObjectName("gitOperationProgress");busy.setRange(0,0);busy.setTextVisible(false);busy.setMaximumHeight(7);layout.addWidget(&busy);
    QLabel location(root);location.setWordWrap(true);location.setProperty("role","muted");location.setTextInteractionFlags(Qt::TextSelectableByMouse);layout.addWidget(&location);
    QPlainTextEdit output;output.setObjectName("gitOperationOutput");output.setReadOnly(true);output.setMaximumBlockCount(4000);output.setFont(appearance::codeFont());layout.addWidget(&output,1);
    QPushButton cancel("取消");QHBoxLayout footer;footer.addStretch();footer.addWidget(&cancel);layout.addLayout(&footer);
    auto managed=processes::create(&progress);QProcess& process=*managed;process.setWorkingDirectory(root);
    auto env = QProcessEnvironment::systemEnvironment();
    for(const auto& key:overrides.keys())env.insert(key,overrides.value(key));
    env.insert("GIT_TERMINAL_PROMPT", "0");process.setProcessEnvironment(env);
    if(!args.isEmpty()&&QStringList{"push","pull","fetch","clone"}.contains(args.first())&&!args.contains("--progress"))args.insert(1,"--progress");
    // Never record the stdin payload (e.g. commit message) or environment values.
    auto displayArgs=args;for(auto& arg:displayArgs){QUrl url(arg);if(url.isValid()&&!url.scheme().isEmpty()&&!url.userInfo().isEmpty()){url.setUserInfo({});arg=url.toString();}}
    auto id=systemmessages::center().begin("Git",title,root,"$ git "+displayArgs.join(' ')+"\n\n");
    QEventLoop loop;bool canceled=false;QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](auto e) {if (e == QProcess::FailedToStart)loop.quit();});
    auto requestCancel=[&]{if(canceled)return;canceled=true;heading.setText(title+" · 正在取消…");cancel.setEnabled(false);
        processes::stop(&process,1500);};
    progress.cancel=requestCancel;QObject::connect(&cancel,&QPushButton::clicked,&progress,requestCancel);
    QString pendingOutput;
    auto flush=[&]{if(pendingOutput.isEmpty())return;auto text=std::exchange(pendingOutput,QString{});systemmessages::center().append(id,text);auto scroll=output.verticalScrollBar();bool tail=scroll->value()>=scroll->maximum()-2;QTextCursor cursor(output.document());cursor.movePosition(QTextCursor::End);cursor.insertText(text);if(output.document()->characterCount()>2*1024*1024){QTextCursor trim(output.document());trim.setPosition(0);trim.setPosition(output.document()->characterCount()-1024*1024,QTextCursor::KeepAnchor);trim.removeSelectedText();}if(tail)scroll->setValue(scroll->maximum());};
    QTimer flushTimer;flushTimer.setInterval(50);QObject::connect(&flushTimer,&QTimer::timeout,&progress,flush);flushTimer.start();
    QByteArray out,err;QStringDecoder outDecoder(QStringDecoder::Utf8),errDecoder(QStringDecoder::Utf8);
    auto drain=[&](bool standardError){auto bytes=standardError?process.readAllStandardError():process.readAllStandardOutput();if(bytes.isEmpty())return;
        auto& buffer=standardError?err:out;buffer+=bytes;if(buffer.size()>256*1024)buffer=buffer.right(256*1024);
        QString text=standardError?QString(errDecoder(bytes)):QString(outDecoder(bytes));text.replace('\r','\n');
        pendingOutput+=text;if(pendingOutput.size()>256*1024)pendingOutput="[输出过快，已截断]\n"+pendingOutput.right(128*1024);
    };
    QObject::connect(&process,&QProcess::readyReadStandardOutput,&progress,[&]{drain(false);});QObject::connect(&process,&QProcess::readyReadStandardError,&progress,[&]{drain(true);});
    progress.show();process.start("git", args);
    if(!input.isEmpty())process.write(input);process.closeWriteChannel();
    if (process.state() != QProcess::NotRunning)loop.exec();
    drain(false);drain(true);flushTimer.stop();flush();progress.hide();
    Result r{process.error() == QProcess::FailedToStart || process.exitStatus() == QProcess::CrashExit ? -1 : process.exitCode(),out,err};
    if(canceled){r.code=-1;r.failure=processes::Failure::Canceled;}
    if(r.code&&r.err.isEmpty()&&!canceled){r.err=r.out.trimmed().isEmpty()?process.errorString().toUtf8():r.out;systemmessages::center().append(id,QString::fromUtf8(r.err));}
    auto state=canceled?systemmessages::State::Canceled:r.code?systemmessages::State::Error:systemmessages::State::Success;
    systemmessages::center().append(id,QString("\n\n[%1 · exit %2 · %3 s]\n").arg(systemmessages::stateText(state)).arg(r.code).arg(elapsed.elapsed()/1000.0,0,'f',2));
    if(canceled)systemmessages::center().append(id,"取消仅表示停止等待或执行，不保证远端或本地操作已撤销，请核对 git status / log 与远端状态。\n");
    systemmessages::center().finish(id,state,r.code);
    if(r.code&&!canceled){
        QMessageBox error(QMessageBox::Warning,title+" · 失败","Git 操作失败，详情已记录到系统消息。",QMessageBox::Ok,parent);
        error.setObjectName("gitOperationError");error.setOption(QMessageBox::Option::DontUseNativeDialog);
        error.setInformativeText(QString::fromUtf8(r.err).trimmed().right(1600));error.setDetailedText("$ git "+displayArgs.join(' ')+"\n\n"+QString::fromUtf8(r.out)+QString::fromUtf8(r.err));error.exec();
    }
    return r;
}
QString repo(QWidget *parent, QString root) {
    auto r = query(root, {"rev-parse", "--show-toplevel"});
    if (r.code) {
        QMessageBox::information(parent, "Git",
                                 "当前目录没有可用的 Git 仓库。可从“文件 → clone”打开远程项目。");
        return {};
    }
    return r.text();
}
} // namespace
gitprocess::Result gitui::runOperation(QWidget* parent,const QString& root,const QString& title,const QStringList& args,const QProcessEnvironment& overrides,const QByteArray& input){
    return operation(parent,root,title,args,overrides,input);
}
bool gitui::pull(QWidget *parent, const QString &root) {
    auto dir = repo(parent, root);
    if (dir.isEmpty())
        return false;
    auto upstream = query(dir, {"rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{upstream}"});
    if (upstream.code) {
        QMessageBox::information(parent, "pull",
                                 "当前分支未配置 upstream，请先通过 push 设置，或 clone 已有远程仓库。");
        return false;
    }
    auto r = operation(parent, dir, "pull " + upstream.text(), {"pull", "--ff-only"});
    if (!r.code)
        QMessageBox::information(parent, "pull", r.text());
    return !r.code;
}
