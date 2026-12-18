// SPDX-License-Identifier: GPL-3.0-only
#include "editor/editor.h"
#include <QTest>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QCoreApplication::setOrganizationName("SimpleIDE.ScrollTests");
    auto settle=[&]{
        // A scroll notification can be delivered during a paint, followed by a
        // queued synchronization and another paint. Drain all three turns.
        for(int i=0;i<3;++i){app.processEvents();QTest::qWait(15);}
    };
    try {
        // Insertions and deletions have a gap on the opposite side, not a row.
        for (auto pair : {qMakePair(QString("a\nb\nc\n"),QString("a\nx\ny\nb\nc\n")),
                          qMakePair(QString("a\nx\ny\nb\nc\n"),QString("a\nb\nc\n")),
                          qMakePair(QString("a\nb\nc\n"),QString("x\ny\na\nb\nc\n"))}) {
            auto hunks = compareText(pair.first, pair.second);
            auto map = diffScrollMapping(hunks,pair.first.count('\n')+1,pair.second.count('\n')+1);
            int oldB=pair.first.left(pair.first.indexOf("b\n")).count('\n');
            int newB=pair.second.left(pair.second.indexOf("b\n")).count('\n');
            check(map.map(oldB)==newB && map.map(newB,true)==oldB,"unchanged lines must map exactly in both directions");
            auto h=hunks.first();
            if(h.old.isEmpty())check(map.map(h.line+0.5,true)==h.oldLine,"insertion maps to original gap");
            if(!h.count)check(map.map(h.oldLine+0.5)==h.line,"deletion maps to current gap");
        }
        auto replace = diffScrollMapping(compareText("a\nx\ny\nz\nb\n","a\np\nq\nb\n"),6,5);
        check(qAbs(replace.map(2.5)-2)<0.001,"replacement uses local hunk progress");

        Editor editor;editor.resize(1100,550);editor.show();
        if(QGuiApplication::platformName()=="cocoa"){
            editor.raise();editor.activateWindow();
            check(QTest::qWaitForWindowExposed(&editor),"native editor window must be exposed before interaction");
        }
        settle();
        {
            Editor wide;
            wide.resize(800, 400);
            wide.show();
            const QString line = QString(700, 'W') + "END";
            wide.loadRevisionDiff("long.cpp", line, line + "2", "before / after");
            settle();
            auto before = wide.findChild<QsciScintilla *>("originalDocument");
            for (auto pane : {wide.code, before}) {
                auto bar = pane->horizontalScrollBar();
                // Scintilla measures during paint and publishes the range on a later UI turn.
                check(QTest::qWaitFor([&] { return bar->maximum() > 3000; }), "horizontal range follows long source lines");
                auto wheel = [pane](QPoint pixels, QPoint angles, Qt::KeyboardModifiers mods) {
                    QWheelEvent event(QPointF(40, 40), QPointF(40, 40), pixels, angles, Qt::NoButton,
                                      mods, Qt::ScrollUpdate, false);
                    QApplication::sendEvent(pane->viewport(), &event);
                };
                wheel({-62, 1}, {}, Qt::NoModifier);
                settle();
                check(pane->SendScintilla(QsciScintilla::SCI_GETXOFFSET) == 62, "pixel trackpad pan");
                wheel({}, {0, -120}, Qt::ShiftModifier);
                settle();
                check(pane->SendScintilla(QsciScintilla::SCI_GETXOFFSET) > 62, "shift wheel pan");
                bar->setValue(bar->maximum());
                settle();
                auto end = pane->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0UL, pane->length());
                check(end <= pane->viewport()->width() && end > 0, "line end reachable");
                wheel({80, 0}, {}, Qt::NoModifier);
                check(bar->value() == bar->maximum() - 80, "pan back from the end");
                bar->setValue(0);
            }
        }
        QStringList original;
        for(int i=0;i<250;++i)original << QString("original line %1").arg(i);
        auto current=original;for(int i=0;i<40;++i)current.insert(10,QString("inserted %1").arg(i));
        editor.load("file.cpp",current.join('\n'),false);editor.setBaseline(original.join('\n'));
        QElapsedTimer wait;wait.start();
        while(!editor.hasChanges()&&wait.elapsed()<3000)QTest::qWait(20);
        check(editor.hasChanges(),"diff calculation timed out");
        editor.toggleSideBySide();settle();
        auto left=editor.findChild<QsciScintilla*>("originalDocument");
        editor.code->verticalScrollBar()->setValue(120);settle();
        check(left->firstVisibleLine()==80,"current-to-original scroll uses diff offset");
        left->verticalScrollBar()->setValue(150);settle();
        check(editor.code->firstVisibleLine()==190,"original-to-current scroll uses diff offset");
        editor.code->verticalScrollBar()->setValue(25);settle();
        check(left->firstVisibleLine()==10,"scrolling inside added region pins old gap");
        left->verticalScrollBar()->setValue(90);settle();
        check(editor.code->firstVisibleLine()==130,"native scrollbar drag also synchronizes");
        auto cursor=editor.code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS);
        left->verticalScrollBar()->setValue(60);settle();
        check(editor.code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS)==cursor,"sync must not move cursor");

        // Different pane widths and wrapped rows still refer to the same source line.
        QSettings().setValue("editor/wrap",true);editor.applyFont();
        auto longLines=original;
        for(auto& text:longLines)text+=QString(90,'x');
        editor.load("file.cpp",longLines.join('\n'),false);editor.setBaseline(longLines.join('\n'));
        QTest::qWait(450);editor.toggleSideBySide();settle();
        // Native wrapping is finalized while painting a newly shown pane.
        // Finish that initial layout before simulating the user's next scroll.
        editor.code->viewport()->repaint();left->viewport()->repaint();settle();
        editor.code->verticalScrollBar()->setValue(editor.code->SendScintilla(QsciScintilla::SCI_VISIBLEFROMDOCLINE,60));
        settle();
        check(left->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE,left->firstVisibleLine())==60,"wrapped document line correspondence");

        QSettings().setValue("editor/wrap",false);editor.applyFont();
        QString markdown;
        for(int i=0;i<60;++i)markdown+=QString("## Heading %1\n\nParagraph **bold %1** and [link](https://example.com).\n\n```cpp\nint value%1 = %1;\n```\n\n").arg(i);
        editor.load("doc.md",markdown,false);editor.setPreviewMode(2);QTest::qWait(350);
        auto preview=editor.findChild<QTextBrowser*>("markdownPreview");
        // Scintilla emits UPDATEUI from its paint handler on macOS. Other panes
        // must not scroll inside that notification stack (Cocoa backing store).
        bool inSourceNotification=false, reentrantPreviewScroll=false;
        auto connection=QObject::connect(preview->verticalScrollBar(),&QScrollBar::valueChanged,
            &editor,[&]{if(inSourceNotification)reentrantPreviewScroll=true;});
        editor.code->verticalScrollBar()->setValue(80);
        inSourceNotification=true;
        editor.code->SCN_UPDATEUI(QsciScintilla::SC_UPDATE_V_SCROLL);
        inSourceNotification=false;
        check(!reentrantPreviewScroll,"must defer preview scrolling until source paint notification returns");
        QObject::disconnect(connection);
        QTest::qWait(30);
        auto blocks=markdownSourceBlocks(markdown,preview->document());
        check(blocks.size()>=180,"headings, paragraphs with links and code need source anchors");
        editor.code->verticalScrollBar()->setValue(160);settle();
        int headingPosition=preview->toPlainText().indexOf("Heading 20");
        auto block=preview->document()->findBlock(headingPosition);
        int y=qRound(preview->document()->documentLayout()->blockBoundingRect(block).top());
        check(qAbs(preview->verticalScrollBar()->value()-y)<=2,"source scroll aligns actual rendered heading");
        int otherPosition=preview->toPlainText().indexOf("Heading 30");
        auto other=preview->document()->findBlock(otherPosition);
        auto otherY=qRound(preview->document()->documentLayout()->blockBoundingRect(other).top());
        preview->verticalScrollBar()->setValue(otherY);settle();
        check(qAbs(editor.code->firstVisibleLine()-240)<=1,"preview scroll aligns corresponding source heading");
        for(int i=0;i<10;++i)settle();
        check(qAbs(editor.code->firstVisibleLine()-240)<=1,"scroll feedback loop remains stable");
        editor.resize(850,650);settle();
        check(qAbs(editor.code->firstVisibleLine()-240)<=1,"resizing preserves corresponding section");
        editor.code->insertAt("intro\n\n",0,0);QTest::qWait(450);
        editor.code->verticalScrollBar()->setValue(162);settle();
        headingPosition=preview->toPlainText().indexOf("Heading 20");
        block=preview->document()->findBlock(headingPosition);
        y=qRound(preview->document()->documentLayout()->blockBoundingRect(block).top());
        check(qAbs(preview->verticalScrollBar()->value()-y)<=2,"editing rebuilds source correspondence");
        // Real wheel input also schedules sync if native UPDATEUI is postponed.
        auto beforeWheel=preview->verticalScrollBar()->value();
        QWheelEvent wheel(QPointF(80,80),editor.code->viewport()->mapToGlobal(QPoint(80,80)),
                          QPoint(),QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(editor.code->viewport(),&wheel);settle();
        check(preview->verticalScrollBar()->value()>beforeWheel,"source wheel scroll drives preview without waiting for paint notification");
        QString fixture="# Header\n\n> Quote with **bold**\n\n- Item A\n- Item B\n\n| Col A | Col B |\n| --- | --- |\n| Cell A | Cell B |\n\n![image](missing.png)\n\n## After image\n\nRepeated text\n\nRepeated text\n";
        QTextDocument fixtureDocument;fixtureDocument.setMarkdown(fixture);
        auto fixtureBlocks=markdownSourceBlocks(fixture,&fixtureDocument);
        QSet<int> mappedLines;
        for(auto [line,position]:fixtureBlocks)mappedLines.insert(line);
        check(mappedLines.contains(2)&&mappedLines.contains(4)&&mappedLines.contains(5)
              &&mappedLines.contains(7)&&mappedLines.contains(9)&&mappedLines.contains(13)
              &&mappedLines.contains(15)&&mappedLines.contains(17),"quotes, lists, tables, images and repeated text retain ordered source anchors");
        // The real application loads Markdown, then asynchronously attaches its
        // Git baseline. That changes diff state without changing preview content.
        // Freeze the document that reproduced the original bug; product documentation may evolve.
        QFile architecture(QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../fixtures/scroll-architecture.md"));
        check(architecture.open(QIODevice::ReadOnly),"read real ARCHITECTURE.md fixture");
        auto architectureText=QString::fromUtf8(architecture.readAll());
        editor.load("ARCHITECTURE.md",architectureText,false);editor.setPreviewMode(2);
        QTest::qWait(250);
        editor.setBaseline(architectureText);QTest::qWait(350);
        auto sectionLine=[&](QString heading){return architectureText.left(architectureText.indexOf("## "+heading)).count('\n');};
        auto sectionY=[&](QString heading){
            for(auto b=preview->document()->begin();b.isValid();b=b.next())
                if(b.text()==heading)return qRound(preview->document()->documentLayout()->blockBoundingRect(b).top());
            throw std::runtime_error("missing architecture section");
        };
        editor.code->verticalScrollBar()->setValue(sectionLine("5. 调度、资源与关闭"));settle();
        check(qAbs(preview->verticalScrollBar()->value()-sectionY("5. 调度、资源与关闭"))<=2,
              "ARCHITECTURE.md source scroll must sync after asynchronous Git baseline arrives");
        preview->verticalScrollBar()->setValue(sectionY("6. 扩展点与开发者契约"));settle();
        check(qAbs(editor.code->firstVisibleLine()-sectionLine("6. 扩展点与开发者契约"))<=1,
              "ARCHITECTURE.md preview scroll must sync after Git baseline arrives");
        editor.clearBaseline();
        editor.code->verticalScrollBar()->setValue(sectionLine("4. 文件、快照与审阅链路"));settle();
        check(qAbs(preview->verticalScrollBar()->value()-sectionY("4. 文件、快照与审阅链路"))<=2,
              "removing a diff baseline must not disable Markdown scroll synchronization");
        if(argc>1)editor.grab().save(QString::fromLocal8Bit(argv[1]));
        // Exercise actual backing-store paints, resizes and view-mode changes,
        // in a QMainWindow as in the shipped application (also run with Cocoa).
        editor.hide();
        QMainWindow window;
        auto stress=new Editor;
        window.setCentralWidget(stress);window.resize(1100,650);window.show();
        stress->load("stress.md",markdown,false);stress->setPreviewMode(2);QTest::qWait(250);
        auto stressPreview=stress->findChild<QTextBrowser*>("markdownPreview");
        for(int i=0;i<80;++i){
            stress->code->setFirstVisibleLine((i*37)%400);
            stress->code->viewport()->repaint();
            QTest::qWait(3);
            stressPreview->verticalScrollBar()->setValue((i*131)%qMax(1,stressPreview->verticalScrollBar()->maximum()));
            window.resize(850+(i%4)*60,550+(i%3)*30);
            if(i%10==0){stress->setPreviewMode(0);stress->setPreviewMode(2);}
            if(i%20==0){window.hide();window.show();}
            QTest::qWait(3);
        }
        // Closing an editor must discard work queued by its last paint event.
        auto closing=new Editor;
        closing->load("closing.md",markdown,false);closing->setPreviewMode(2);
        closing->code->setFirstVisibleLine(80);
        closing->code->SCN_UPDATEUI(QsciScintilla::SC_UPDATE_V_SCROLL);
        delete closing;settle();
        window.close();
        editor.load("short.md","# short",false);editor.setPreviewMode(2);QTest::qWait(250);
        check(preview->verticalScrollBar()->value()==0,"short documents stay at top");
    } catch (const std::exception& error) { qCritical()<<error.what();return 1; }
}
