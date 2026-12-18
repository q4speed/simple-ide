// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "jsondocument.h"
#include <QWidget>
#include <functional>
#include <optional>

namespace previews {
class JsonComparison final : public QWidget {
    std::function<void()> cancel;
  public:
    JsonComparison();
    std::function<void()> choose;
    std::function<void(QString, std::optional<QString>, jsonview::Document)> load;
    void reset();
    void highlight(bool active);
};
} // namespace previews
