// SPDX-License-Identifier: GPL-3.0-only
#include "processgroup.h"
#ifdef Q_OS_UNIX
#include <errno.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <libproc.h>
#endif
#endif
#ifdef Q_OS_WIN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include <tlhelp32.h>
#endif
namespace processes {
struct Group::Native {
#ifdef Q_OS_UNIX
    qint64 id = 0;
    bool terminal = false;
#endif
#ifdef Q_OS_WIN
    HANDLE job = nullptr;
    STARTUPINFOEXW startup{};
    QByteArray attributes;
    bool initialized = false;
#endif
};
namespace {
#ifdef Q_OS_UNIX
QSet<qint64> sessionGroups(qint64 session) {
    QSet<qint64> groups;
    if (session <= 1)
        return groups;
    groups.insert(session);
#ifdef Q_OS_MACOS
    int bytes = proc_listallpids(nullptr, 0);
    QVector<pid_t> pids(qMin(100000, bytes + 1024));
    int count = proc_listallpids(pids.data(), int(pids.size() * sizeof(pid_t)));
    for (int i = 0; i < qMin(count, int(pids.size())); ++i)
        if (pids[i] > 1 && ::getsid(pids[i]) == session) {
            auto group = ::getpgid(pids[i]);
            if (group > 1)
                groups.insert(group);
        }
#elif defined(Q_OS_LINUX)
    for (const auto &name : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        auto pid = name.toInt(&ok);
        if (ok && pid > 1 && ::getsid(pid) == session) {
            auto group = ::getpgid(pid);
            if (group > 1)
                groups.insert(group);
        }
    }
#endif
    return groups;
}
#endif
} // namespace
Group::Group() : native(std::make_unique<Native>()) {
#ifdef Q_OS_WIN
    native->job = CreateJobObjectW(nullptr, nullptr);
    if (native->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(native->job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            CloseHandle(native->job);
            native->job = nullptr;
        }
    }
#endif
}
Group::~Group() {
#ifdef Q_OS_UNIX
    if (native->id > 1) {
        if (native->terminal)
            for (auto group : sessionGroups(native->id))
                ::kill(-pid_t(group), SIGKILL);
        else
            ::kill(-pid_t(native->id), SIGKILL);
    }
#endif
#ifdef Q_OS_WIN
    if (native->job)
        CloseHandle(native->job);
    if (native->initialized)
        DeleteProcThreadAttributeList(native->startup.lpAttributeList);
#endif
}
void Group::configure(QProcess &process, int terminalSlave, void *pseudoConsole) {
#ifdef Q_OS_UNIX
    Q_UNUSED(pseudoConsole);
    native->terminal = terminalSlave >= 0;
    process.setChildProcessModifier([terminalSlave] {
        if (::setsid() < 0)
            ::_exit(127);
        if (terminalSlave >= 0) {
            if (::ioctl(terminalSlave, TIOCSCTTY, 0) < 0)
                ::_exit(127);
            for (int fd = 0; fd < 3; ++fd)
                if (::dup2(terminalSlave, fd) < 0)
                    ::_exit(127);
            if (terminalSlave > 2)
                ::close(terminalSlave);
        }
    });
#endif
#ifdef Q_OS_WIN
    Q_UNUSED(terminalSlave);
    if (pseudoConsole) {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        native->attributes.resize(int(bytes));
        native->startup.lpAttributeList =
            reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(native->attributes.data());
        native->initialized =
            InitializeProcThreadAttributeList(native->startup.lpAttributeList, 1, 0, &bytes);
        if (!native->initialized ||
            !UpdateProcThreadAttribute(native->startup.lpAttributeList, 0,
                                       PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, pseudoConsole, sizeof(HPCON),
                                       nullptr, nullptr)) {
            process.setProperty("terminalSetupFailed", true);
            return;
        }
    }
    process.setCreateProcessArgumentsModifier(
        [data = native.get(), pseudoConsole](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP;
            if (pseudoConsole) {
                data->startup.StartupInfo = *reinterpret_cast<STARTUPINFOW *>(args->startupInfo);
                data->startup.StartupInfo.cb = sizeof(STARTUPINFOEXW);
                data->startup.StartupInfo.dwFlags &= ~STARTF_USESTDHANDLES;
                args->startupInfo = reinterpret_cast<Q_STARTUPINFO *>(&data->startup.StartupInfo);
                args->flags |= EXTENDED_STARTUPINFO_PRESENT;
                args->inheritHandles = false;
            }
        });
#endif
}
QString Group::started(QProcess &process) {
#ifdef Q_OS_UNIX
    native->id = process.processId();
#endif
#ifdef Q_OS_WIN
    HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE,
                                DWORD(process.processId()));
    bool assigned = handle && native->job && AssignProcessToJobObject(native->job, handle);
    if (handle)
        CloseHandle(handle);
    bool resumed = false;
    if (assigned) {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        if (snapshot != INVALID_HANDLE_VALUE) {
            if (Thread32First(snapshot, &entry))
                do {
                    if (entry.th32OwnerProcessID == DWORD(process.processId())) {
                        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
                        if (thread) {
                            resumed = ResumeThread(thread) != DWORD(-1);
                            CloseHandle(thread);
                        }
                        if (resumed)
                            break;
                    }
                } while (Thread32Next(snapshot, &entry));
            CloseHandle(snapshot);
        }
    }
    if (!assigned || !resumed) {
        process.kill();
        return "无法建立 Windows 进程 Job，已取消启动。";
    }
#endif
    return {};
}
bool Group::alive() const {
#ifdef Q_OS_UNIX
    if (native->terminal) {
        for (auto group : sessionGroups(native->id))
            if (::kill(-pid_t(group), 0) == 0 || errno == EPERM)
                return true;
        return false;
    }
    return native->id > 1 && (::kill(-pid_t(native->id), 0) == 0 || errno == EPERM);
#endif
#ifdef Q_OS_WIN
    if (native->job) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        if (QueryInformationJobObject(native->job, JobObjectBasicAccountingInformation, &info, sizeof(info),
                                      nullptr))
            return info.ActiveProcesses > 0;
    }
#endif
    return false;
}
void Group::terminate(QProcess &process) {
#ifdef Q_OS_UNIX
    if (native->id > 1) {
        if (native->terminal)
            for (auto group : sessionGroups(native->id))
                ::kill(-pid_t(group), SIGTERM);
        else
            ::kill(-pid_t(native->id), SIGTERM);
    }
#endif
    process.terminate();
}
void Group::force(QProcess &process) {
#ifdef Q_OS_UNIX
    if (native->id > 1) {
        if (native->terminal)
            for (auto group : sessionGroups(native->id))
                ::kill(-pid_t(group), SIGKILL);
        else
            ::kill(-pid_t(native->id), SIGKILL);
    }
#endif
#ifdef Q_OS_WIN
    if (native->job)
        TerminateJobObject(native->job, 1);
#endif
    if (process.state() != QProcess::NotRunning)
        process.kill();
}
void Group::forget() {
#ifdef Q_OS_UNIX
    native->id = 0;
#endif
}
} // namespace processes
