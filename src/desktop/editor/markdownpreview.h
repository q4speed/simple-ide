// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>
class MarkdownPreview final : public QTextBrowser {
    bool sizing = false;
    void formatDocument();
    void updatePageMargins();

  protected:
    QVariant loadResource(int, const QUrl &) override;
    void resizeEvent(QResizeEvent *) override;

  public:
    explicit MarkdownPreview(QWidget *parent = nullptr);
    void setMarkdown(const QString &);
    void setPlainText(const QString &);
    void applyFont();
    std::function<void(QString)> openLocal;
};
