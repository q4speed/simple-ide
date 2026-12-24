// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QColor>
class QsciScintilla;
class QsciLexer;
namespace editorpresentation {
namespace syntaxColor {
inline constexpr auto blue = "#56a8f5";
inline constexpr auto green = "#6aab73";
inline constexpr auto orange = "#cf8e6d";
inline constexpr auto cyan = "#2aacb8";
inline constexpr auto gold = "#d5b778";
} // namespace syntaxColor
inline constexpr int functionIndicator = 20;
QsciLexer *builtinLexer(const QString &ext, QsciScintilla *target);
QColor paper(bool original);
QColor tone(QColor, bool original);
void lexer(QsciLexer *, bool original);
void folding(QsciScintilla *view);
void surface(QsciScintilla *, bool original);
void functions(QsciScintilla *, bool enabled, bool original);
} // namespace editorpresentation
