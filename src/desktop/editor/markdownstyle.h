// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/appearance.h"
#include <array>
namespace markdownstyle {
inline constexpr qreal narrowWidth = 640, sidePadding = 20, narrowSidePadding = 12;
inline constexpr qreal pagePadding = 32, narrowPadding = 20;
inline constexpr qreal paragraphHeight = 165, tableHeight = 145, codeHeight = 130;
inline constexpr qreal cellPaddingY = 8, cellPaddingX = 12, codeInset = 16;
inline constexpr qreal codeTop = 22, codeRadius = 5;
inline constexpr std::array<qreal, 6> headings{2.2, 1.65, 1.3, 1.125, 1.0, 1.0};
inline QFont bodyFont() {
    auto font = QApplication::font();
    font.setPointSizeF(appearance::points() + 2);
    return font;
}
inline QFont codeFont() {
    auto font = appearance::codeFont();
    font.setPointSizeF(appearance::points() + 2);
    return font;
}
} // namespace markdownstyle
