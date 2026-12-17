// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "syntaxgrammar.h"
namespace languages {
struct Definition {
    QString id, name, lexer, source;
    QStringList extensions, filenames;
    QMap<int, QStringList> keywords;
    std::shared_ptr<const syntax::Grammar> grammar;
    QJsonObject languageServer;
};
class Registry {
    QList<Definition> custom;
    QStringList disabledBuiltins;
    QStringList attempted, errors;
    bool initialized = false;
    quint64 version = 0;

  public:
    QStringList reload(const QStringList &, bool force = false);
    Definition match(const QString &) const;
    QList<Definition> definitions() const;
    void setDisabledBuiltins(const QStringList &);
    void retainDirectories(const QStringList &);
    quint64 generation() const { return version; }
};
QList<Definition> builtinDefinitions();
Registry &registry();
QStringList reload(bool force = false);
} // namespace languages
