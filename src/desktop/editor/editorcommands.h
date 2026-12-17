// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/shortcuts.h"
#include <Qsci/qsciscintilla.h>
#include <Qsci/qscicommand.h>
#include <Qsci/qscicommandset.h>

namespace editorcommands {
struct Definition {QsciCommand::Command command;const char* id;const char* title;bool navigation;};
inline const QList<Definition>& definitions(){
    static const QList<Definition> values{
        {QsciCommand::LineDown,"editor.LineDown","下移一行",true},
        {QsciCommand::LineDownExtend,"editor.LineDownExtend","扩展选区：下移一行",true},
        {QsciCommand::LineDownRectExtend,"editor.LineDownRectExtend","扩展矩形选区：下移一行",true},
        {QsciCommand::LineScrollDown,"editor.LineScrollDown","向下滚动一行",true},
        {QsciCommand::LineUp,"editor.LineUp","上移一行",true},
        {QsciCommand::LineUpExtend,"editor.LineUpExtend","扩展选区：上移一行",true},
        {QsciCommand::LineUpRectExtend,"editor.LineUpRectExtend","扩展矩形选区：上移一行",true},
        {QsciCommand::LineScrollUp,"editor.LineScrollUp","向上滚动一行",true},
        {QsciCommand::ScrollToStart,"editor.ScrollToStart","滚动到文档开头",true},
        {QsciCommand::ScrollToEnd,"editor.ScrollToEnd","滚动到文档末尾",true},
        {QsciCommand::VerticalCentreCaret,"editor.VerticalCentreCaret","将光标所在行置于中央",true},
        {QsciCommand::ParaDown,"editor.ParaDown","移到下一段",true},
        {QsciCommand::ParaDownExtend,"editor.ParaDownExtend","扩展选区：移到下一段",true},
        {QsciCommand::ParaUp,"editor.ParaUp","移到上一段",true},
        {QsciCommand::ParaUpExtend,"editor.ParaUpExtend","扩展选区：移到上一段",true},
        {QsciCommand::CharLeft,"editor.CharLeft","左移一个字符",true},
        {QsciCommand::CharLeftExtend,"editor.CharLeftExtend","扩展选区：左移一个字符",true},
        {QsciCommand::CharLeftRectExtend,"editor.CharLeftRectExtend","扩展矩形选区：左移一个字符",true},
        {QsciCommand::CharRight,"editor.CharRight","右移一个字符",true},
        {QsciCommand::CharRightExtend,"editor.CharRightExtend","扩展选区：右移一个字符",true},
        {QsciCommand::CharRightRectExtend,"editor.CharRightRectExtend","扩展矩形选区：右移一个字符",true},
        {QsciCommand::WordLeft,"editor.WordLeft","左移一个单词",true},
        {QsciCommand::WordLeftExtend,"editor.WordLeftExtend","扩展选区：左移一个单词",true},
        {QsciCommand::WordRight,"editor.WordRight","右移一个单词",true},
        {QsciCommand::WordRightExtend,"editor.WordRightExtend","扩展选区：右移一个单词",true},
        {QsciCommand::WordLeftEnd,"editor.WordLeftEnd","移到上一单词末尾",true},
        {QsciCommand::WordLeftEndExtend,"editor.WordLeftEndExtend","扩展选区：移到上一单词末尾",true},
        {QsciCommand::WordRightEnd,"editor.WordRightEnd","移到下一单词末尾",true},
        {QsciCommand::WordRightEndExtend,"editor.WordRightEndExtend","扩展选区：移到下一单词末尾",true},
        {QsciCommand::WordPartLeft,"editor.WordPartLeft","左移一个单词片段",true},
        {QsciCommand::WordPartLeftExtend,"editor.WordPartLeftExtend","扩展选区：左移一个单词片段",true},
        {QsciCommand::WordPartRight,"editor.WordPartRight","右移一个单词片段",true},
        {QsciCommand::WordPartRightExtend,"editor.WordPartRightExtend","扩展选区：右移一个单词片段",true},
        {QsciCommand::Home,"editor.Home","移到逻辑行开头",true},
        {QsciCommand::HomeExtend,"editor.HomeExtend","扩展选区：移到逻辑行开头",true},
        {QsciCommand::HomeRectExtend,"editor.HomeRectExtend","扩展矩形选区：移到逻辑行开头",true},
        {QsciCommand::HomeDisplay,"editor.HomeDisplay","移到显示行开头",true},
        {QsciCommand::HomeDisplayExtend,"editor.HomeDisplayExtend","扩展选区：移到显示行开头",true},
        {QsciCommand::HomeWrap,"editor.HomeWrap","移到显示行或逻辑行开头",true},
        {QsciCommand::HomeWrapExtend,"editor.HomeWrapExtend","扩展选区：移到显示行或逻辑行开头",true},
        {QsciCommand::VCHome,"editor.VCHome","移到行内首个非空白字符",true},
        {QsciCommand::VCHomeExtend,"editor.VCHomeExtend","扩展选区：移到行内首个非空白字符",true},
        {QsciCommand::VCHomeRectExtend,"editor.VCHomeRectExtend","扩展矩形选区：移到行内首个非空白字符",true},
        {QsciCommand::VCHomeWrap,"editor.VCHomeWrap","移到显示行或逻辑行首个非空白字符",true},
        {QsciCommand::VCHomeWrapExtend,"editor.VCHomeWrapExtend","扩展选区：移到显示行或逻辑行首个非空白字符",true},
        {QsciCommand::LineEnd,"editor.LineEnd","移到逻辑行末尾",true},
        {QsciCommand::LineEndExtend,"editor.LineEndExtend","扩展选区：移到逻辑行末尾",true},
        {QsciCommand::LineEndRectExtend,"editor.LineEndRectExtend","扩展矩形选区：移到逻辑行末尾",true},
        {QsciCommand::LineEndDisplay,"editor.LineEndDisplay","移到显示行末尾",true},
        {QsciCommand::LineEndDisplayExtend,"editor.LineEndDisplayExtend","扩展选区：移到显示行末尾",true},
        {QsciCommand::LineEndWrap,"editor.LineEndWrap","移到显示行或逻辑行末尾",true},
        {QsciCommand::LineEndWrapExtend,"editor.LineEndWrapExtend","扩展选区：移到显示行或逻辑行末尾",true},
        {QsciCommand::DocumentStart,"editor.DocumentStart","移到文档开头",true},
        {QsciCommand::DocumentStartExtend,"editor.DocumentStartExtend","扩展选区：移到文档开头",true},
        {QsciCommand::DocumentEnd,"editor.DocumentEnd","移到文档末尾",true},
        {QsciCommand::DocumentEndExtend,"editor.DocumentEndExtend","扩展选区：移到文档末尾",true},
        {QsciCommand::PageUp,"editor.PageUp","上移一页",true},
        {QsciCommand::PageUpExtend,"editor.PageUpExtend","扩展选区：上移一页",true},
        {QsciCommand::PageUpRectExtend,"editor.PageUpRectExtend","扩展矩形选区：上移一页",true},
        {QsciCommand::PageDown,"editor.PageDown","下移一页",true},
        {QsciCommand::PageDownExtend,"editor.PageDownExtend","扩展选区：下移一页",true},
        {QsciCommand::PageDownRectExtend,"editor.PageDownRectExtend","扩展矩形选区：下移一页",true},
        {QsciCommand::StutteredPageUp,"editor.StutteredPageUp","上移一页（分步）",true},
        {QsciCommand::StutteredPageUpExtend,"editor.StutteredPageUpExtend","扩展选区：上移一页（分步）",true},
        {QsciCommand::StutteredPageDown,"editor.StutteredPageDown","下移一页（分步）",true},
        {QsciCommand::StutteredPageDownExtend,"editor.StutteredPageDownExtend","扩展选区：下移一页（分步）",true},
        {QsciCommand::Delete,"editor.Delete","删除后一个字符",true},
        {QsciCommand::DeleteBack,"editor.DeleteBack","删除前一个字符",true},
        {QsciCommand::DeleteBackNotLine,"editor.DeleteBackNotLine","删除前一个字符（不跨行）",true},
        {QsciCommand::DeleteWordLeft,"editor.DeleteWordLeft","删除左侧单词",false},
        {QsciCommand::DeleteWordRight,"editor.DeleteWordRight","删除右侧单词",false},
        {QsciCommand::DeleteWordRightEnd,"editor.DeleteWordRightEnd","删除到下一单词末尾",false},
        {QsciCommand::DeleteLineLeft,"editor.DeleteLineLeft","删除到行首",false},
        {QsciCommand::DeleteLineRight,"editor.DeleteLineRight","删除到行尾",false},
        {QsciCommand::LineDelete,"editor.LineDelete","删除当前行",false},
        {QsciCommand::LineCut,"editor.LineCut","剪切当前行",false},
        {QsciCommand::LineCopy,"editor.LineCopy","复制当前行",false},
        {QsciCommand::LineTranspose,"editor.LineTranspose","交换当前行与上一行",false},
        {QsciCommand::LineDuplicate,"editor.LineDuplicate","复制当前行到下一行",false},
        {QsciCommand::SelectAll,"editor.SelectAll","全选",false},
        {QsciCommand::MoveSelectedLinesUp,"editor.MoveSelectedLinesUp","上移选中行",false},
        {QsciCommand::MoveSelectedLinesDown,"editor.MoveSelectedLinesDown","下移选中行",false},
        {QsciCommand::SelectionDuplicate,"editor.SelectionDuplicate","复制选中文本或当前行",false},
        {QsciCommand::SelectionLowerCase,"editor.SelectionLowerCase","转为小写",false},
        {QsciCommand::SelectionUpperCase,"editor.SelectionUpperCase","转为大写",false},
        {QsciCommand::SelectionCut,"editor.SelectionCut","剪切",false},
        {QsciCommand::SelectionCopy,"editor.SelectionCopy","复制",false},
        {QsciCommand::Paste,"editor.Paste","粘贴",false},
        {QsciCommand::EditToggleOvertype,"editor.EditToggleOvertype","切换插入／覆盖模式",false},
        {QsciCommand::Newline,"editor.Newline","插入换行",true},
        {QsciCommand::Formfeed,"editor.Formfeed","插入换页符",true},
        {QsciCommand::Tab,"editor.Tab","增加缩进",false},
        {QsciCommand::Backtab,"editor.Backtab","减少缩进",false},
        {QsciCommand::Cancel,"editor.Cancel","取消当前编辑操作",true},
        {QsciCommand::Undo,"editor.Undo","撤销",false},
        {QsciCommand::Redo,"editor.Redo","重做",false},
        {QsciCommand::ReverseLines,"editor.ReverseLines","反转选中行顺序",false},
    };
    return values;
}
inline bool conflicts(const QKeySequence& a,const QKeySequence& b){
    return a.matches(b)!=QKeySequence::NoMatch||b.matches(a)!=QKeySequence::NoMatch;
}
inline void execute(QsciScintilla* view,QsciCommand::Command command){
    if(command!=QsciCommand::SelectionUpperCase&&command!=QsciCommand::SelectionLowerCase){
        view->SendScintilla(command);return;
    }
    if(view->isReadOnly()||!view->hasSelectedText())return;
    auto before=view->selectedText();
    auto after=command==QsciCommand::SelectionUpperCase?before.toUpper():before.toLower();
    if(before==after)return;
    int start=view->SendScintilla(QsciScintilla::SCI_GETSELECTIONSTART);
    bool backwards=view->SendScintilla(QsciScintilla::SCI_GETANCHOR)>view->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS);
    view->beginUndoAction();view->replaceSelectedText(after);view->endUndoAction();
    int end=start+after.toUtf8().size();
    view->SendScintilla(QsciScintilla::SCI_SETSEL,backwards?end:start,backwards?start:end);
}
inline void registerActions(QWidget* owner,QMenu* editMenu,std::function<QsciScintilla*()> active){
    QsciScintilla defaults;
    QList<QKeySequence> claimed;
    for(auto action:shortcuts::commands(owner)){claimed<<action->shortcuts();claimed<<shortcuts::parse(action->property("defaultShortcuts"));}
    // Resolve built-in overlaps in favour of the application's explicit actions.
    // Keep raw defaults captured before clearing any per-editor bindings.
    for(const auto& definition:definitions()){
        auto native=defaults.standardCommands()->find(definition.command);
        if(!native)continue;
        QList<QKeySequence> keys;
        for(int key:{native->key(),native->alternateKey()})if(key){
            QKeySequence sequence(key);
            bool used=false;for(const auto& existing:claimed)if(conflicts(sequence,existing)){used=true;break;}
            if(!used){keys<<sequence;claimed<<sequence;}
        }
        auto action=new QAction(QString::fromUtf8(definition.title),owner);
        action->setShortcutContext(Qt::WidgetShortcut);
        action->setProperty("editorCommand",int(definition.command));
        action->setProperty("commandAdvanced",definition.navigation);
        action->setShortcuts(keys);
        shortcuts::bind(action,QString::fromUtf8(definition.id),definition.navigation?"光标与选区":"编辑器");
        QObject::connect(action,&QAction::triggered,owner,[active,command=definition.command]{
            QsciScintilla* view=nullptr;
            for(auto focus=QApplication::focusWidget();focus;focus=focus->parentWidget())
                if((view=qobject_cast<QsciScintilla*>(focus)))break;
            if(!view)view=active();
            if(view)execute(view,command);
        });
        if(editMenu&&(definition.command==QsciCommand::SelectionUpperCase||definition.command==QsciCommand::SelectionLowerCase))
            editMenu->addAction(action);
    }
}
inline void apply(QsciScintilla* view,QWidget* window){
    auto actions=shortcuts::commands(window);
    bool registered=false;for(auto action:actions)registered|=action->property("editorCommand").isValid();
    if(!registered)return;
    auto native=view->standardCommands();native->clearKeys();native->clearAlternateKeys();
    for(auto action:actions){
        if(!action->property("editorCommand").isValid())continue;
        auto command=native->find(QsciCommand::Command(action->property("editorCommand").toInt()));
        if(!command)continue;
        auto keys=action->shortcuts();
        const bool unicodeCase=command->command()==QsciCommand::SelectionUpperCase||command->command()==QsciCommand::SelectionLowerCase;
        bool fallback=unicodeCase&&!keys.isEmpty();
        for(int i=0;i<keys.size();++i){
            if(unicodeCase)continue;
            auto key=keys[i];int combined=key[0].toCombined();
            if(key.count()==1&&QsciCommand::validKey(combined)){
                if(i==0)command->setKey(combined);else if(i==1)command->setAlternateKey(combined);
            }else fallback=true;
        }
        // Native keys keep input-method and navigation behaviour intact. Chords
        // and keys the component cannot bind use a widget-scoped Qt action.
        if(fallback)view->addAction(action);else view->removeAction(action);
    }
}
} // namespace editorcommands
