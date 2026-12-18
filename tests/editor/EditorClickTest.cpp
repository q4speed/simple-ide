#include "common/dialogui.h"
#include "editor/editor.h"
#include "editor/editorcommands.h"
#include <QTest>
#include <QSignalSpy>
#include <stdexcept>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QCoreApplication::setOrganizationName("SimpleIDE.MarkdownTests");
    Editor editor;
    editor.resize(600, 450);
    editor.show();
    editor.load("spacing.cpp","int value = 1;\n// line two\n",false);
    QSettings().setValue("editor/lineSpacing",1.0);editor.applyFont();
    const int compact=editor.code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
    QSettings().setValue("editor/lineSpacing",1.6);editor.applyFont();
    const int spacious=editor.code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
    if(spacious<=compact||editor.code->text()!="int value = 1;\n// line two\n")return 17;
    editor.applyFont();
    if(editor.code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0)!=spacious)return 18;
    for(auto name:{"originalDocument","originalContent"}){
        auto view=editor.findChild<QsciScintilla*>(name);
        if(qAbs(view->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0)-spacious)>1)return 19;
    }
    QSettings().remove("editor/lineSpacing");editor.applyFont();
    for (const QString &body : {QString(), QString("one line"), QString("a\nb\nc\n")}) {
        editor.load("test.cpp", body, false);
        app.processEvents();
        auto *viewport = editor.code->viewport();
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, QPoint(110, viewport->height() - 6));
        if (editor.code->text() != body)
            return 1;
    }    editor.load("README.md","# Heading\n\n**Bold** and 中文\n",false);
    app.processEvents();
    auto preview=editor.findChild<QTextBrowser*>("markdownPreview");
    auto source=editor.findChild<QWidget*>("previewSource");
    if(!preview||!preview->isVisible()||!source->isVisible()||preview->toPlainText().contains("# Heading"))return 2;
    editor.code->append("\nLive update");
    editor.code->setModified(true);
    QTest::qWait(250);
    if(!preview->toPlainText().contains("Live update"))return 3;
    editor.setPreviewMode(1);
    if(source->isVisible()||!preview->isVisible()||!editor.code->isModified())return 4;
    editor.setPreviewMode(0);
    if(!source->isVisible()||preview->isVisible())return 5;
    editor.load("file.cpp","int x;",false);
    if(editor.hasPreview()||editor.findChild<QTextBrowser*>("markdownPreview"))return 6;

    auto waitDiff=[&]{
        QElapsedTimer timer;timer.start();
        while(!editor.hasChanges()&&timer.elapsed()<3000)QTest::qWait(20);
        if(!editor.hasChanges())throw std::runtime_error("missing diff");
    };
    editor.load("test.cpp","/* header\nnew comment\n*/\nint count = 2;\n",false);
    editor.setBaseline("/* header\nold comment\n*/\nint count = 1;\n");waitDiff();
    if(!(editor.code->markersAtLine(1)&(1<<1))||editor.code->SendScintilla(QsciScintilla::SCI_ANNOTATIONGETLINES,0)!=0)return 7;
    editor.navigate(1);editor.toggleOriginal();
    auto popup=editor.findChild<QFrame*>("changeReview");
    auto old=editor.findChild<QsciScintilla*>("originalContent");
    if(!popup->isVisible()||old->text()!="old comment")return 8;
    if(old->SendScintilla(QsciScintilla::SCI_STYLEGETSIZEFRACTIONAL,0)!=1500)return 9;
    editor.navigate(1);editor.toggleOriginal();
    if(old->text()!="int count = 1;")return 10;
    QSet<int> colours;
    for(int i=0;i<old->text().size();++i){
        auto style=old->SendScintilla(QsciScintilla::SCI_GETSTYLEAT,i);
        colours.insert(old->SendScintilla(QsciScintilla::SCI_STYLEGETFORE,style));
    }
    if(colours.size()<3||!(old->markersAtLine(0)&(1<<3)))return 11;
    popup->hide();
    editor.load("test.cpp","keep\nnew line\n",false);editor.setBaseline("keep\n");waitDiff();
    if(!(editor.code->markersAtLine(1)&(1<<4)))return 12;
    editor.navigate(1);editor.toggleOriginal();
    if(popup->isVisible())return 13;
    editor.load("test.cpp","keep\n",false);editor.setBaseline("deleted\nkeep\n");waitDiff();
    if(!(editor.code->markersAtLine(0)&(1<<5)))return 14;
    editor.navigate(1);editor.toggleOriginal();
    if(!popup->isVisible()||old->text()!="deleted"||!(old->markersAtLine(0)&(1<<7)))return 15;
    editor.load("test.cpp","",true);editor.setBaseline("all deleted\n");waitDiff();
    editor.navigate(1);editor.toggleOriginal();
    if(old->text()!="all deleted"||!popup->isVisible())return 16;
    if(argc>1)popup->grab().save(QString::fromLocal8Bit(argv[1]));
    popup->hide();editor.hide();
    QWidget host;host.resize(700,450);QVBoxLayout hostLayout(&host);
    auto keysEditor=new Editor;hostLayout.addWidget(keysEditor);
    QAction jump("跳到行", &host);
    jump.setShortcut(QKeySequence("Ctrl+L"));
    host.addAction(&jump);
    shortcuts::bind(&jump, "goToLine", "编辑");
    QSignalSpy jumped(&jump, &QAction::triggered);
    editorcommands::registerActions(&host,nullptr,[keysEditor]{return keysEditor->code;});
    keysEditor->load("keys.cpp","Hello 中文 Straße\n",false);keysEditor->applyShortcuts();
    host.show();host.activateWindow();keysEditor->code->setFocus();QTest::qWait(100);
    auto command=[&](QString id){for(auto action:shortcuts::commands(&host))if(action->property("commandId")==id)return action;return static_cast<QAction*>(nullptr);};
    auto upper=command("editor.SelectionUpperCase"),lower=command("editor.SelectionLowerCase");
    if(!upper||!lower||upper->shortcut().isEmpty()||lower->shortcut().isEmpty())return 20;
    qInfo()<<"case defaults"<<upper->shortcut().toString(QKeySequence::NativeText)<<lower->shortcut().toString(QKeySequence::NativeText);
    keysEditor->code->selectAll();QTest::keySequence(keysEditor->code,upper->shortcut());
    if(keysEditor->code->text()!="HELLO 中文 STRASSE\n"){qInfo()<<"uppercase actual"<<keysEditor->code->text();return 21;}
    keysEditor->code->undo();if(keysEditor->code->text()!="Hello 中文 Straße\n")return 22;
    keysEditor->code->selectAll();QTest::keySequence(keysEditor->code,lower->shortcut());
    if(keysEditor->code->text()!="hello 中文 straße\n")return 23;
    keysEditor->code->setReadOnly(true);keysEditor->code->selectAll();upper->trigger();
    if(keysEditor->code->text()!="hello 中文 straße\n")return 24;
    keysEditor->code->setReadOnly(false);
    auto originalUpper=upper->shortcut();
    {
        shortcuts::SettingsEditor settingsEditor(&host);
        auto error=settingsEditor.validationError();if(!error.isEmpty()){qCritical()<<error;return 25;}
        settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase")->setKeySequence(QKeySequence("Ctrl+Alt+U"));
        settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase.alternate")->setKeySequence(QKeySequence("Ctrl+Alt+Y"));
        error=settingsEditor.validationError();if(!error.isEmpty()){qCritical()<<error;return 26;}
        settingsEditor.save();keysEditor->applyShortcuts();
    }
    keysEditor->code->selectAll();QTest::keySequence(keysEditor->code,originalUpper);
    if(keysEditor->code->text()!="hello 中文 straße\n")return 27;
    QTest::keySequence(keysEditor->code,QKeySequence("Ctrl+Alt+Y"));
    if(keysEditor->code->text()!="HELLO 中文 STRASSE\n")return 28;
    {
        shortcuts::SettingsEditor settingsEditor(&host);
        settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase")->clear();
        settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase.alternate")->clear();
        settingsEditor.save();keysEditor->applyShortcuts();
    }
    keysEditor->code->setText("mixed Case");keysEditor->code->selectAll();
    QSignalSpy upperTriggered(upper,&QAction::triggered);
    QTest::keySequence(keysEditor->code,QKeySequence("Ctrl+Alt+Y"));
    auto upperNative=keysEditor->code->standardCommands()->find(QsciCommand::SelectionUpperCase);
    if(upperTriggered.count()!=0||upperNative->key()!=0||upperNative->alternateKey()!=0)return 29;
    keysEditor->code->setText("mixed Case");keysEditor->code->selectAll();
    {
        shortcuts::SettingsEditor settingsEditor(&host);
        settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase")->setKeySequence(QKeySequence("Ctrl+Alt+K, Ctrl+Alt+U"));
        settingsEditor.save();keysEditor->applyShortcuts();
    }
    keysEditor->code->setFocus();QTest::keySequence(keysEditor->code,QKeySequence("Ctrl+Alt+K, Ctrl+Alt+U"));
    if(keysEditor->code->text()!="MIXED CASE")return 30;
    keysEditor->code->selectAll();auto copy=command("editor.SelectionCopy");QTest::keySequence(keysEditor->code,copy->shortcut());
    if(QApplication::clipboard()->text()!="MIXED CASE")return 31;
    QTest::keyClick(keysEditor->code,Qt::Key_Left);
    int row,column;keysEditor->code->getCursorPosition(&row,&column);
    if(row!=0||column!=0)return 32;
    {
        shortcuts::SettingsEditor settingsEditor(&host);
        auto oldLower=lower->shortcut();
        hostLayout.addWidget(&settingsEditor);keysEditor->hide();
        host.resize(850,600);settingsEditor.show();host.activateWindow();
        auto lookup = settingsEditor.findChild<QKeySequenceEdit *>("shortcutKeyFilter");
        auto commands = settingsEditor.findChild<QTreeWidget *>("shortcutCommands");
        auto visible = [&] {
            QStringList names;
            for (int i = 0; i < commands->topLevelItemCount(); ++i) {
                auto item = commands->topLevelItem(i);
                if (!item->isHidden()) names << item->text(0);
            }
            return names;
        };
        auto initial = visible();
#ifdef Q_OS_MACOS
        auto textFilter = settingsEditor.findChild<QLineEdit *>("shortcutTextFilter");
        for (auto query : {"Cmd+U", "command + L"}) {
            textFilter->setText(query);
            if (visible().isEmpty()) return 75;
        }
        textFilter->clear();
#endif
        upperTriggered.clear();
        lookup->setFocus();
        QTest::keySequence(lookup, QKeySequence("Ctrl+Alt+K"));
        if (visible().size() != 1 || !visible().first().contains("转为大写")) return 71;
        QTest::keySequence(lookup, QKeySequence("Ctrl+Alt+U"));
        if (visible().size() != 1 || lookup->keySequence() != upper->shortcut() || upperTriggered.count()) {
            qCritical() << "shortcut search" << visible() << lookup->keySequence() << upper->shortcut()
                        << upperTriggered.count();
            return 72;
        }
        lookup->clear();
        if (visible() != initial) return 73;
        QTest::keySequence(lookup, jump.shortcut());
        if (!jumped.isEmpty() || visible().size() != 1 || !visible().first().contains("跳到行")) return 76;
        lookup->clear();
#ifdef Q_OS_MACOS
        auto command = settingsEditor.findChild<QToolButton *>("shortcutSearchCommand");
        textFilter->setFocus();
        command->click();
        if (!lookup->hasFocus() || !command->isChecked()) return 77;
        QTest::keyClick(lookup, Qt::Key_L);
        if (command->isChecked() || lookup->keySequence() != jump.shortcut() || !jumped.isEmpty() ||
            visible().size() != 1 || !visible().first().contains("跳到行")) return 78;
        command->click();
        textFilter->setFocus();
        if (command->isChecked()) return 79;
        lookup->clear();
#endif
        for(auto input:settingsEditor.findChildren<QLineEdit*>())if(input->objectName()=="shortcutTextFilter")input->setText("转为大写");
        lookup->setKeySequence(oldLower);
        if (!visible().isEmpty()) return 74;
        lookup->clear();
        auto incoming=settingsEditor.findChild<QKeySequenceEdit*>("editor.SelectionUpperCase");
        incoming->setFocus();QTest::qWait(50);
        bool conflictShown=false;
        QTimer answer;
        QObject::connect(&answer,&QTimer::timeout,&app,[&]{
            auto box=dynamic_cast<dialogui::Prompt*>(QApplication::activeModalWidget());
            if(!box)return;
            if(box->objectName()!="shortcutConflict"||!box->findChild<QLabel *>("dialogEffect")->text().contains("转为小写"))throw std::runtime_error("case conflict not shown");
            conflictShown=true;
            for(auto button:box->findChildren<QPushButton *>())if(button->text()=="确认"){button->click();return;}
        });
        answer.start(10);
        QTest::keySequence(incoming,oldLower);
        QElapsedTimer wait;wait.start();
        while(!conflictShown&&wait.elapsed()<2500)QTest::qWait(20);
        answer.stop();
        if(!conflictShown){qInfo()<<"recording diagnostic"<<incoming->hasFocus()<<incoming->keySequence()<<QApplication::activeWindow();return 33;}
        if(!settingsEditor.save())return 33;
        settingsEditor.hide();keysEditor->show();host.activateWindow();
        keysEditor->applyShortcuts();
        if(!lower->shortcuts().isEmpty())return 34;
        keysEditor->code->setText("mixed Case");keysEditor->code->selectAll();keysEditor->code->setFocus();
        QTest::qWait(50);QTest::keySequence(keysEditor->code,oldLower);
        if(keysEditor->code->text()!="MIXED CASE")return 35;
    }


}
