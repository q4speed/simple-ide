// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "preview/textpreview.h"
#include "scrollmapping.h"
#include <QtWidgets>
#include <functional>
class MarkdownPreview final : public QTextBrowser {
    struct CodeRange {
        QTextBlock first, last;
        QString text() const;
    };
    QVector<CodeRange> codeRanges;
    QSet<int> fenceStarts;
    static QString normalizeBreaks(const QString &source);
    void indexFences(const QString &source);
    QVector<QToolButton *> copyButtons;
    QToolButton *copyButton(int index);
    void highlightCode();
    bool sizing = false;
    void updatePageMargins();

  protected:
    QVariant loadResource(int, const QUrl &) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

  public:
    explicit MarkdownPreview(QWidget *parent = nullptr);
    void setMarkdown(const QString &);
    void setPlainText(const QString &);
    void applyFont();
    void formatDocument();
    std::function<void(QString)> openLocal;
};

namespace previews {
class MarkdownPane final : public TextPreview {
    MarkdownPreview *browser = new MarkdownPreview;
    ScrollMapping mapping;
    QVector<QPair<int,int>> blocks;
    int lines = 0;
    bool geometryDirty = false;
    void rebuild();
  public:
    MarkdownPane();
    void render(const QString &, const QString &) override;
    void applyFont() override;
    void scrollFromSource(double) override;
    std::optional<double> sourceLine() override;
};
} // namespace previews
