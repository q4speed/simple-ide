// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtConcurrent>
#include <QtWidgets>
#include <atomic>
#include <memory>

struct SearchScope {
    QString root;
    QStringList files;
    QHash<QString, QString> drafts;
};
struct LineMatch {
    QString path, preview, matched;
    int row, column;
    int previewOffset;
};
class SearchPanel final : public QWidget {
  public:
    SearchPanel();
    void focusSearch();
    void setFolder(QString path,bool selectDirectory=false);
    void reset();
    std::function<SearchScope()> scope;
    std::function<void(QString, int, int, QString)> jump;
    ~SearchPanel() {
        if (cancel)
            cancel->store(true);
    }

  private:
    QLineEdit *input,*folder,*extensions;
    QComboBox* range;
    QToolButton *caseSensitive,*regex,*wholeWord;
    QLabel *status;
    QTreeWidget *results;
    QTimer debounce;
    std::shared_ptr<std::atomic_bool> cancel;
    void search();
    QString currentFolder;
};
