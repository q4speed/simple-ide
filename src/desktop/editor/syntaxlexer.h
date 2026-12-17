// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "syntaxgrammar.h"
#include <QFutureWatcher>
#include <QTimer>
#include <Qsci/qscilexercustom.h>
class SyntaxLexer final : public QsciLexerCustom {
    std::shared_ptr<const syntax::Grammar> grammar;
    std::shared_ptr<const syntax::Document> cache;
    std::shared_ptr<std::atomic_bool> cancellation;
    QTimer timer;
    quint64 revision = 0;
    bool running = false, pending = false;
    int requestedStart = 0, requestedEnd = 0;
    QMetaObject::Connection textConnection;
    void launch();

  public:
    SyntaxLexer(std::shared_ptr<const syntax::Grammar>, QObject *parent);
    ~SyntaxLexer() override;
    const char *language() const override { return "Language pack"; }
    QString description(int style) const override {
        return QStringList{"text", "keyword",  "string",    "comment", "number",   "escape",
                           "tag",  "function", "attribute", "type",    "directive"}
            .value(style);
    }
    void styleText(int start, int end) override;
    void setEditor(QsciScintilla *) override;
    std::function<void(QString)> applied;
    bool idle() const { return !running && !pending && !timer.isActive(); }
    int parsedLines() const { return cache ? cache->parsedLines : 0; }
};
