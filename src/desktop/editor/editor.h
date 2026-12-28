#pragma once
#include "comparison.h"
#include "scrollmapping.h"
#include "latesttask.h"
#include "rungutter.h"
#include <Qsci/qsciscintilla.h>
#include <QtWidgets>
#include <optional>

namespace previews { class Host; }
class ChangeOverview;
class Editor : public QWidget {
  public:
    Editor();
    ~Editor()override;
protected:
    bool eventFilter(QObject* watched,QEvent* event)override;
public:
    QsciScintilla *code = nullptr;
    std::function<void(QString)> openLocal;
    std::function<void(QString, QString)> openReference;
    std::function<void(launches::Entry,launches::EntryAction)> runEntry;
    std::function<void()> viewChanged;
    std::function<void(QString)> syntaxDiagnostic;
    bool hasChanges()const{return !hunks.isEmpty();}
    bool hasOriginalChanges()const{for(const auto& h:hunks)if(!h.old.isEmpty())return true;return false;}
    bool hasPreview() const;
    int previewMode() const;
    void setPreviewMode(int mode, bool remember = true);
    void setFilePath(const QString &path, bool allowPreview=true);
    void load(const QString &path, const QString &text, bool readOnly,bool allowPreview=true);
    void loadRevisionDiff(const QString &path, const QString &before, const QString &after,
                          const QString &revisions);
    void setBaseline(QString text);
    void clearBaseline();
    void showFind();
    void toggleComment();
    void navigate(int delta);
    void applyFont();
    void applyShortcuts(QWidget* commandsOwner=nullptr);
    void refreshLanguages();
    void toggleOriginal();
    void toggleSideBySide();

  private:
    bool changeGutterHovered = false;
    ChangeOverview* changeOverview;
    RunGutter* runGutter;
    previews::Host *preview;
    enum class ScrollSource { Current, Original, Preview };
    void requestScrollSync(ScrollSource source);
    QTimer scrollSyncTimer;
    std::optional<ScrollSource> pendingScrollSource;
    void syncCodeScroll(bool fromCurrent);
    bool syncingScroll=false;
    int lastCodeRow=-1, lastOriginalRow=-1;
    quint64 diffRevision = 0;
    ScrollMapping diffMapping;
    void highlight(const QString &path);
    void configureSyntax(QsciScintilla* target,const QString& path,bool original);
    void configureOriginalStyles();
    QByteArray originalStyles(const Hunk& h)const;
    struct DiffInput {QString before,after;quint64 revision;};
    struct DiffOutput {ReviewResult result;quint64 revision;};
    LatestTask<DiffInput,DiffOutput>* diffTask;
    void schedule();
    void paintHunks();
    QsciScintilla *leftCode;
    QWidget* findBar;QLineEdit* findInput;
    QFrame* reviewPopup;
    QLabel *revisionSummary = nullptr;
    QLabel* reviewTitle;
    QsciScintilla* originalView;
    int popupHunk=-1;
    void showOriginal(int index);
    QList<Hunk> hunks;
    std::optional<QString> baseline;
    quint64 revision = 0;
    QTimer debounce;
    QString languagePath;
    int selected = -1;
};
