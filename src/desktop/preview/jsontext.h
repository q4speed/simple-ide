// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/horizontalscroll.h"
#include <QtWidgets>

namespace previews {
class JsonText final : public QPlainTextEdit {
  public:
    JsonText() {
        setLineWrapMode(QPlainTextEdit::NoWrap);
        HorizontalScroll::install(this);
    }
    std::function<void()> pasted;
    QMimeData *createMimeDataFromSelection() const override {
        auto data = new QMimeData;
        data->setText(textCursor().selection().toPlainText());
        return data;
    }
    void insertFromMimeData(const QMimeData *data) override {
        if (!data->hasText()) return;
        const auto cursor = textCursor();
        const bool whole = cursor.selectionStart() == 0 &&
                           cursor.selectionEnd() == document()->characterCount() - 1;
        insertPlainText(data->text());
        if (whole && pasted && !document()->isEmpty()) pasted();
    }
};
} // namespace previews
