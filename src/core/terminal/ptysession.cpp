// SPDX-License-Identifier: GPL-3.0-only
#include "ptysession.h"
#include "processsupervisor.h"
#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <util.h>
#else
#include <pty.h>
#endif
#endif
#ifdef Q_OS_WIN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <condition_variable>
#include <mutex>
#include <process.h>
#include <windows.h>
#endif
namespace terminals {
#ifdef Q_OS_MACOS
// Finder launches may have no locale. macOS ls replaces non-printable bytes
// before they reach the PTY, and the Linux C.UTF-8 locale is unavailable here.
static void ensureTerminalLocale(QProcessEnvironment &env) {
    auto isPortable = [](const QString &name) {
        return name.compare("C", Qt::CaseInsensitive) == 0 ||
               name.compare("POSIX", Qt::CaseInsensitive) == 0;
    };
    auto isLinuxUtf8 = [](const QString &name) {
        return name.compare("C.UTF-8", Qt::CaseInsensitive) == 0 ||
               name.compare("C.UTF8", Qt::CaseInsensitive) == 0;
    };
    const auto all = env.value("LC_ALL");
    if (!all.isEmpty()) {
        if (isPortable(all) || isLinuxUtf8(all)) {
            env.remove("LC_ALL");
            env.insert("LANG", "C");
            env.insert("LC_CTYPE", "UTF-8");
        }
        return;
    }
    const auto lang = env.value("LANG");
    if (lang.isEmpty() || isLinuxUtf8(lang))
        env.insert("LANG", "en_US.UTF-8");
    const auto ctype = env.value("LC_CTYPE");
    if (isPortable(ctype) || isLinuxUtf8(ctype) || (ctype.isEmpty() && isPortable(lang)))
        env.insert("LC_CTYPE", "UTF-8");
}
#endif

struct Session::Impl {
    Session *owner;
    QPointer<QProcess> process;
    bool closed = false;
#ifdef Q_OS_UNIX
    int master = -1, slave = -1;
    QSocketNotifier *readable = nullptr, *writable = nullptr;
    QByteArray pending;
    void drain() {
        if (master < 0)
            return;
        char bytes[16384];
        int budget = 64 * 1024;
        QPointer<Session> guard(owner);
        while (budget > 0) {
            auto size = ::read(master, bytes, qMin(int(sizeof(bytes)), budget));
            if (size > 0) {
                budget -= size;
                emit owner->output(QByteArray(bytes, int(size)));
                if (!guard)
                    return;
            } else if (size < 0 && errno == EINTR)
                continue;
            else {
                if (size == 0 || (size < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
                    readable->setEnabled(false);
                break;
            }
        }
    }
    void flush() {
        while (master >= 0 && !pending.isEmpty()) {
            auto size = ::write(master, pending.constData(), size_t(pending.size()));
            if (size > 0)
                pending.remove(0, size);
            else if (size < 0 && errno == EINTR)
                continue;
            else if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                break;
            else {
                pending.clear();
                break;
            }
        }
        if (writable)
            writable->setEnabled(!pending.isEmpty());
    }
#endif
#ifdef Q_OS_WIN
    HPCON console = nullptr;
    HANDLE input = nullptr, output = nullptr;
    HANDLE reader = nullptr, writer = nullptr, closer = nullptr;
    QPointer<Session> guard;
    std::mutex mutex;
    std::condition_variable changed;
    QByteArray inbound, outbound;
    bool quitting = false, posted = false;
    void deliver() {
        QByteArray bytes;
        {
            std::lock_guard lock(mutex);
            bytes = std::move(inbound);
            inbound.clear();
            posted = false;
            changed.notify_all();
        }
        if (!bytes.isEmpty())
            emit owner->output(bytes);
    }
    void readLoop(QPointer<Session> guard) {
        char bytes[16384];
        DWORD count;
        while (ReadFile(output, bytes, sizeof(bytes), &count, nullptr) && count) {
            std::unique_lock lock(mutex);
            changed.wait(lock, [this] { return quitting || inbound.size() < 512 * 1024; });
            if (quitting)
                continue;
            inbound.append(bytes, int(count));
            if (!posted) {
                posted = true;
                QMetaObject::invokeMethod(
                    qApp,
                    [guard] {
                        if (guard)
                            guard->impl->deliver();
                    },
                    Qt::QueuedConnection);
            }
        }
    }
    void writeLoop() {
        while (true) {
            QByteArray bytes;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [this] { return quitting || !outbound.isEmpty(); });
                if (quitting)
                    return;
                bytes = std::move(outbound);
                outbound.clear();
            }
            qsizetype sent = 0;
            while (sent < bytes.size()) {
                DWORD count = 0;
                if (!WriteFile(input, bytes.constData() + sent, DWORD(bytes.size() - sent), &count,
                               nullptr) ||
                    !count)
                    break;
                sent += count;
            }
        }
    }
#endif
    void close() {
        if (closed)
            return;
        closed = true;
#ifdef Q_OS_UNIX
        if (readable)
            readable->setEnabled(false);
        if (writable)
            writable->setEnabled(false);
        if (master >= 0)
            ::close(master);
        if (slave >= 0)
            ::close(slave);
        master = slave = -1;
#endif
#ifdef Q_OS_WIN
        {
            std::lock_guard lock(mutex);
            quitting = true;
            changed.notify_all();
        }
        auto joinIo = [](HANDLE &thread) {
            if (!thread)
                return;
            // Retry cancellation if the worker was between two synchronous operations.
            do {
                CancelSynchronousIo(thread);
            } while (WaitForSingleObject(thread, 20) == WAIT_TIMEOUT);
            CloseHandle(thread);
            thread = nullptr;
        };
        joinIo(writer);
        if (input)
            CloseHandle(input);
        input = nullptr;
        if (closer) {
            WaitForSingleObject(closer, INFINITE);
            CloseHandle(closer);
            closer = nullptr;
        } else if (console)
            ClosePseudoConsole(console);
        console = nullptr;
        joinIo(reader);
        if (output)
            CloseHandle(output);
        output = nullptr;
#endif
    }
    explicit Impl(Session *s) : owner(s) {}
    ~Impl() { close(); }
};
Session::Session(QObject *parent) : QObject(parent), impl(std::make_unique<Impl>(this)) {}
Session::~Session() { stop(); }
void Session::start(QString program, QStringList arguments, QString cwd, QProcessEnvironment environment,
                    int rows, int columns) {
    if (impl->process)
        return;
#ifdef Q_OS_MACOS
    ensureTerminalLocale(environment);
#endif
    environment.insert("TERM", "xterm-256color");
    environment.insert("COLORTERM", "truecolor");
#ifdef Q_OS_UNIX
    winsize size{};
    size.ws_row = ushort(qBound(2, rows, 500));
    size.ws_col = ushort(qBound(2, columns, 1000));
    if (::openpty(&impl->master, &impl->slave, nullptr, nullptr, &size) < 0) {
        emit error(QString::fromLocal8Bit(strerror(errno)));
        return;
    }
    for (int fd : {impl->master, impl->slave})
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(impl->master, F_SETFL, ::fcntl(impl->master, F_GETFL) | O_NONBLOCK);
    impl->readable = new QSocketNotifier(impl->master, QSocketNotifier::Read, this);
    impl->writable = new QSocketNotifier(impl->master, QSocketNotifier::Write, this);
    impl->writable->setEnabled(false);
    connect(impl->readable, &QSocketNotifier::activated, this, [this] { impl->drain(); });
    connect(impl->writable, &QSocketNotifier::activated, this, [this] { impl->flush(); });
    impl->process = processes::createTerminal(this, impl->slave);
#endif
#ifdef Q_OS_WIN
    HANDLE readInput = nullptr, writeOutput = nullptr;
    if (!CreatePipe(&readInput, &impl->input, nullptr, 0) ||
        !CreatePipe(&impl->output, &writeOutput, nullptr, 0)) {
        if (readInput)
            CloseHandle(readInput);
        if (writeOutput)
            CloseHandle(writeOutput);
        impl->close();
        emit error("无法创建终端管道。");
        return;
    }
    auto result = CreatePseudoConsole(COORD{SHORT(qBound(2, columns, 1000)), SHORT(qBound(2, rows, 500))},
                                      readInput, writeOutput, 0, &impl->console);
    CloseHandle(readInput);
    CloseHandle(writeOutput);
    if (FAILED(result)) {
        impl->close();
        emit error("无法创建 ConPTY，请使用 Windows 10 1809 或更高版本。");
        return;
    }
    impl->process = processes::createTerminal(this, -1, impl->console);
    if (impl->process->property("terminalSetupFailed").toBool()) {
        impl->close();
        emit error("无法配置 ConPTY 进程属性。");
        return;
    }
    impl->guard = this;
    impl->reader = reinterpret_cast<HANDLE>(::_beginthreadex(
        nullptr, 0,
        [](void *context) -> unsigned {
            auto backend = static_cast<Impl *>(context);
            backend->readLoop(backend->guard);
            return 0;
        },
        impl.get(), 0, nullptr));
    impl->writer = reinterpret_cast<HANDLE>(::_beginthreadex(
        nullptr, 0,
        [](void *context) -> unsigned {
            static_cast<Impl *>(context)->writeLoop();
            return 0;
        },
        impl.get(), 0, nullptr));
    if (!impl->reader || !impl->writer) {
        impl->close();
        emit error("无法创建 ConPTY I/O 线程。");
        return;
    }
#endif
    if (!impl->process) {
        emit error("当前平台没有可用的终端后端。");
        return;
    }
    auto p = impl->process.data();
    p->setWorkingDirectory(cwd);
    p->setProcessEnvironment(environment);
    connect(p, &QProcess::started, this, [this] {
#ifdef Q_OS_UNIX
        if (impl->slave >= 0) {
            ::close(impl->slave);
            impl->slave = -1;
        }
#endif
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](auto failure) {
        if (failure == QProcess::FailedToStart)
            impl->close();
        if (failure != QProcess::Crashed || !p->property("userStopped").toBool())
            emit error(p->errorString());
    });
    connect(p, &QProcess::finished, this, [this](int code) {
#ifdef Q_OS_UNIX
        QPointer<Session> guard(this);
        impl->drain();
        if (!guard)
            return;
#endif
#ifdef Q_OS_WIN
        // ClosePseudoConsole can block until output is drained; never do it on the GUI thread.
        auto console = impl->console;
        if (console && !impl->closer)
            impl->closer = reinterpret_cast<HANDLE>(::_beginthreadex(
                nullptr, 0,
                [](void *handle) -> unsigned {
                    ClosePseudoConsole(static_cast<HPCON>(handle));
                    return 0;
                },
                console, 0, nullptr));
#endif
        processes::stop(impl->process);
        emit ended(code);
    });
    p->start(program, arguments);
}
bool Session::write(const QByteArray &bytes) {
    if (bytes.isEmpty())
        return true;
    if (!running())
        return false;
#ifdef Q_OS_UNIX
    if (impl->master < 0 || impl->pending.size() + bytes.size() > 1024 * 1024)
        return false;
    impl->pending += bytes;
    impl->flush();
    return true;
#endif
#ifdef Q_OS_WIN
    std::lock_guard lock(impl->mutex);
    if (impl->quitting || impl->outbound.size() + bytes.size() > 1024 * 1024)
        return false;
    impl->outbound += bytes;
    impl->changed.notify_all();
    return true;
#endif
    return false;
}
void Session::resize(int rows, int columns) {
#ifdef Q_OS_UNIX
    if (impl->master >= 0) {
        winsize size{};
        size.ws_row = ushort(qBound(2, rows, 500));
        size.ws_col = ushort(qBound(2, columns, 1000));
        ::ioctl(impl->master, TIOCSWINSZ, &size);
    }
#endif
#ifdef Q_OS_WIN
    if (impl->console && !impl->closer)
        ResizePseudoConsole(impl->console,
                            COORD{SHORT(qBound(2, columns, 1000)), SHORT(qBound(2, rows, 500))});
#endif
}
void Session::stop() {
    if (impl->process) {
        impl->process->setProperty("userStopped", true);
        processes::stop(impl->process);
    }
}
QProcess *Session::process() const { return impl->process; }
bool Session::running() const { return impl->process && processes::active(impl->process); }
} // namespace terminals
