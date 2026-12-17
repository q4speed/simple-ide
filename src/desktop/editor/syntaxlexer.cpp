// SPDX-License-Identifier: GPL-3.0-only
#include "syntaxlexer.h"
#include <Qsci/qsciscintilla.h>
#include <QtConcurrent>
namespace {
QThreadPool &syntaxPool() {
    static QThreadPool pool;
    static bool configured = false;
    if (!configured) {
        configured = true;
        pool.setMaxThreadCount(2);
    }
    return pool;
}
} // namespace
SyntaxLexer::SyntaxLexer(std::shared_ptr<const syntax::Grammar> value, QObject *parent)
    : QsciLexerCustom(parent), grammar(std::move(value)) {
    timer.setSingleShot(true);
    timer.setInterval(15);
    connect(&timer, &QTimer::timeout, this, [this] { launch(); });
}
void SyntaxLexer::setEditor(QsciScintilla *target) {
    QObject::disconnect(textConnection);
    if (cancellation)
        cancellation->store(true);
    ++revision;
    cache.reset();
    QsciLexerCustom::setEditor(target);
    if (target)
        textConnection = connect(target, &QsciScintilla::textChanged, this, [this] {
            ++revision;
            if (cancellation)
                cancellation->store(true);
            requestedStart = 0;
            requestedEnd = editor() ? editor()->length() : 0;
            pending = true;
            timer.start();
        });
}
SyntaxLexer::~SyntaxLexer() {
    if (cancellation)
        cancellation->store(true);
}
void SyntaxLexer::styleText(int start, int end) {
    if (!editor())
        return;
    if (!pending) {
        requestedStart = start;
        requestedEnd = end;
    } else {
        requestedStart = qMin(requestedStart, start);
        requestedEnd = qMax(requestedEnd, end);
    }
    pending = true;
    // Scintilla can paint immediately; completed immutable styles are applied later.
    startStyling(start);
    setStyling(qMax(0, end - start), 0);
    timer.start();
}
void SyntaxLexer::launch() {
    if (!editor() || !pending)
        return;
    if (running)
        return;
    running = true;
    pending = false;
    auto bytes = editor()->bytes(0, editor()->length());
    if (bytes.endsWith('\0'))
        bytes.chop(1);
    auto request = revision;
    auto job = std::make_shared<std::atomic_bool>(false);
    cancellation = job;
    auto watcher = new QFutureWatcher<syntax::Styled>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request] {
        auto result = watcher->result();
        watcher->deleteLater();
        running = false;
        if (!result.canceled && result.document) {
            cache = result.document;
            if (request == revision && editor()) {
                editor()->SendScintilla(QsciScintilla::SCI_STARTSTYLING, result.start);
                if (!result.styles.isEmpty())
                    editor()->SendScintilla(QsciScintilla::SCI_SETSTYLINGEX, result.styles.size(),
                                            result.styles.constData());
                if (applied)
                    applied(cache->diagnostic);
                if (cache->moreWork) {
                    requestedStart = 0;
                    for (const auto &line : cache->lines) {
                        if (!line.valid)
                            break;
                        requestedStart += line.text.size();
                    }
                    requestedEnd = cache->bytes;
                    pending = true;
                }
            }
        }
        if (pending)
            timer.start(0);
    });
    watcher->setFuture(QtConcurrent::run(&syntaxPool(), syntax::parse, grammar, bytes, cache, requestedStart,
                                         requestedEnd, job));
}
