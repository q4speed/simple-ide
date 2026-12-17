#pragma once
#include "comparison.h"
#include "scrollmapping.h"
#include "latesttask.h"
#include "rungutter.h"
#include <Qsci/qsciscintilla.h>
#include <QtWidgets>
#include <optional>

class MarkdownPreview;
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
    std::function<void(launches::Entry,launches::EntryAction)> runEntry;
    std::function<void()> viewChanged;
    std::function<void(QString)> syntaxDiagnostic;
    bool hasChanges()const{return !hunks.isEmpty();}
    bool hasOriginalChanges()const{for(const auto& h:hunks)if(!h.old.isEmpty())return true;return false;}
    bool isMarkdown()const{return markdown;}
    int markdownMode()const{return currentMarkdownMode;}
    void setMarkdownMode(int mode);
    void setFilePath(const QString &path, bool allowMarkdown=true);
    void load(const QString &path, const QString &text, bool readOnly,bool allowMarkdown=true);
    void loadRevisionDiff(const QString &path, const QString &before, const QString &after,
                          const QString &revisions);
    void setBaseline(QString text);
    void clearBaseline();
    void showFind();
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
    QWidget* sourcePane;
    QSplitter* markdownSplit;
    MarkdownPreview* markdownPreview;
    QTimer previewTimer;
    bool markdown=false;
    int currentMarkdownMode=2;
    void updateMarkdown();
    enum class ScrollSource { Current, Original, Preview };
    void requestScrollSync(ScrollSource source);
    QTimer scrollSyncTimer;
    std::optional<ScrollSource> pendingScrollSource;
    bool markdownGeometryDirty=false;
    void syncCodeScroll(bool fromCurrent);
    void syncMarkdownScroll(bool fromSource);
    void rebuildMarkdownGeometry();
    bool syncingScroll=false;
    int lastCodeRow=-1, lastOriginalRow=-1;
    bool markdownScrollFromSource=true;
    // Markdown validity depends only on source text, whereas diff validity also
    // depends on the asynchronously loaded baseline.
    quint64 contentRevision=0, diffRevision=0, markdownRevision=0;
    ScrollMapping diffMapping, markdownMapping;
    QVector<QPair<int,int>> markdownBlocks;
    void highlight(const QString &path);
    void configureSyntax(QsciScintilla* target,const QString& path,bool original);
    void configureOriginalStyles();
    void configureChangeMarkers();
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
