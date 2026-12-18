// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QWidget>
#include <functional>
#include <optional>

namespace previews {
// A viewer consumes snapshots. It never owns the source buffer or saves files.
class TextPreview : public QWidget {
  public:
    virtual ~TextPreview() = default;
    virtual void render(const QString &path, const QString &text) = 0;
    virtual void applyFont() {}
    virtual void scrollFromSource(double) {}
    virtual std::optional<double> sourceLine() { return {}; }
    std::function<void()> scrolled;
    std::function<void(QString)> openLocal;
};
} // namespace previews
