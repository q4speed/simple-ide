// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QColor>
class QsciScintilla;
class QsciLexer;
namespace editorpresentation {
inline constexpr int functionIndicator = 20;
QColor paper(bool original);
QColor tone(QColor, bool original);
void lexer(QsciLexer *, bool original);
void surface(QsciScintilla *, bool original);
void functions(QsciScintilla *, bool enabled, bool original);
} // namespace editorpresentation
