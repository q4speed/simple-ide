// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include "menuhelp.h"
#include <algorithm>

namespace shortcuts {
inline QWidget* owner(QWidget* view){for(auto parent=view;parent;parent=parent->parentWidget())if(parent->property("commandScope").toBool())return parent;return view?view->window():nullptr;}

inline QStringList serialize(const QList<QKeySequence>& keys) {
    QStringList result;
    for(const auto& key:keys)if(!key.isEmpty())result<<key.toString(QKeySequence::PortableText);
    return result;
}
inline QList<QKeySequence> parse(const QVariant& value) {
    QList<QKeySequence> result;
    auto values=value.metaType().id()==QMetaType::QStringList?value.toStringList():QStringList{value.toString()};
    for(const auto& text:values)if(!text.isEmpty())result<<QKeySequence(text,QKeySequence::PortableText);
    return result;
}
// Stable command IDs also serve as settings keys. UI labels can change freely.
inline void bind(QAction* action,const QString& id,const QString& group) {
    action->setProperty("commandId",id);
    action->setProperty("commandGroup",group);
    menuhelp::apply(action);
    action->setProperty("defaultShortcuts",serialize(action->shortcuts()));
    auto stored=QSettings().value("shortcuts/"+id,action->property("defaultShortcuts"));
    action->setShortcuts(parse(stored));
}
inline QList<QAction*> commands(QWidget* window) {
    QList<QAction*> result;
    if(window)for(auto action:window->findChildren<QAction*>())
        if(action->property("commandId").isValid())result<<action;
    std::stable_sort(result.begin(),result.end(),[](auto a,auto b){
        auto left=a->property("commandGroup").toString(),right=b->property("commandGroup").toString();
        const QStringList order{"文件","编辑","编辑器","视图","导航","审阅","Git","运行","扩展","光标与选区"};
        return left==right?a->text()<b->text():order.indexOf(left)<order.indexOf(right);
    });
    return result;
}

// Repair a shipped default only when that exact old binding is still present and
// conflicts with another command. Preserve custom bindings and occupied replacements.
inline void migrateConflictingDefault(QWidget* window, QAction* action,
                                      const QList<QKeySequence>& previous) {
    if (action->shortcuts() != previous) return;
    auto conflicts = [](const QKeySequence& a, const QKeySequence& b) {
        return !a.isEmpty() && !b.isEmpty() &&
               (a.matches(b) != QKeySequence::NoMatch || b.matches(a) != QKeySequence::NoMatch);
    };
    const auto replacement = parse(action->property("defaultShortcuts"));
    bool oldConflict = false;
    for (auto other : window->findChildren<QAction*>()) {
        if (other == action) continue;
        for (const auto& key : other->shortcuts()) {
            for (const auto& candidate : replacement)
                if (conflicts(key, candidate)) return;
            for (const auto& old : previous) oldConflict |= conflicts(key, old);
        }
    }
    if (!oldConflict) return;
    action->setShortcuts(replacement);
    QSettings().setValue("shortcuts/" + action->property("commandId").toString(), serialize(replacement));
}

class SettingsEditor final : public QWidget {
    struct Row {QPointer<QAction> action;QKeySequenceEdit* edit;QKeySequenceEdit* alternate;QTreeWidgetItem* item;};
    QList<Row> rows;
    QWidget* window;
    QHash<QKeySequenceEdit*,QKeySequence> acceptedKeys;
    QHash<QKeySequenceEdit*,quint64> editOrder;
    QHash<QAction*,QList<QKeySequence>> externalDraft;
    quint64 changeCounter=0;
    bool resolving=false;
    static bool conflicting(const QKeySequence& a,const QKeySequence& b){
        return !a.isEmpty()&&!b.isEmpty()&&(a.matches(b)!=QKeySequence::NoMatch||b.matches(a)!=QKeySequence::NoMatch);
    }
    QList<QKeySequence> externalKeys(QAction* action)const{return externalDraft.value(action,action->shortcuts());}
    bool resolveEdit(QKeySequenceEdit* changed){
        if(resolving||changed->keySequence()==acceptedKeys.value(changed))return true;
        QScopedValueRollback<bool> guard(resolving,true);
        const auto key=changed->keySequence();
        QList<QKeySequenceEdit*> matches;
        QList<QAction*> externalMatches;
        QStringList names;
        QString target;
        for(const auto& row:rows){
            for(auto input:{row.edit,row.alternate}){
                if(input==changed){target=row.item->text(0);continue;}
                if(conflicting(key,input->keySequence())){
                    matches<<input;
                    names<<row.item->text(0)+QString(input==row.alternate?"（备用）":"")+" · "+input->keySequence().toString(QKeySequence::NativeText);
                }
            }
        }
        if(window)for(auto action:window->findChildren<QAction*>()){
            if(action->property("commandId").isValid())continue;
            for(const auto& existing:externalKeys(action))if(conflicting(key,existing)){
                if(!externalMatches.contains(action))externalMatches<<action;
                names<<action->text().remove('&')+" · "+existing.toString(QKeySequence::NativeText);
            }
        }
        if(!names.isEmpty()){
            QMessageBox prompt(QMessageBox::Question,"快捷键冲突",
                QString("%1 已用于以下操作：").arg(key.toString(QKeySequence::NativeText)),QMessageBox::NoButton,this);
            prompt.setObjectName("shortcutConflict");
            prompt.setOption(QMessageBox::Option::DontUseNativeDialog);
            auto visibleNames=names.mid(0,8);
            if(names.size()>8){visibleNames<<QString("另有 %1 项，请展开详情查看。").arg(names.size()-8);prompt.setDetailedText(names.join('\n'));}
            prompt.setInformativeText(visibleNames.join('\n')+QString("\n\n是否移除这些冲突绑定，改为绑定“%1”？\n其他未冲突的快捷键会保留，点击设置中的“保存”后生效。").arg(target));
            auto replace=prompt.addButton("替换绑定",QMessageBox::AcceptRole);replace->setProperty("primary",true);
            auto cancel=prompt.addButton("取消",QMessageBox::RejectRole);prompt.setDefaultButton(cancel);prompt.setEscapeButton(cancel);
            prompt.exec();
            if(prompt.clickedButton()!=replace){
                QSignalBlocker blocker(changed);changed->setKeySequence(acceptedKeys.value(changed));return false;
            }
            for(auto input:matches){QSignalBlocker blocker(input);input->clear();acceptedKeys[input]={};}
            for(auto action:externalMatches){
                auto keys=externalKeys(action);
                keys.erase(std::remove_if(keys.begin(),keys.end(),[&](const QKeySequence& existing){return conflicting(key,existing);}),keys.end());
                externalDraft[action]=keys;
            }
        }
        acceptedKeys[changed]=key;
        return true;
    }

    QList<QKeySequence> selected(const Row& row)const {
        QList<QKeySequence> result;
        for(auto edit:{row.edit,row.alternate})if(!edit->keySequence().isEmpty())result<<edit->keySequence();
        return result;
    }

public:
    explicit SettingsEditor(QWidget* owner,QWidget* parent=nullptr):QWidget(parent),window(owner) {
        auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(12);
        auto filter=new QLineEdit;filter->setPlaceholderText("筛选操作");layout->addWidget(filter);
        auto advanced=new QCheckBox("显示光标与选区操作");advanced->setObjectName("advancedShortcuts");layout->addWidget(advanced);
        auto tree=new QTreeWidget;tree->setObjectName("shortcutCommands");tree->setColumnCount(3);
        tree->setHeaderLabels({"操作","快捷键","备用"});tree->setRootIsDecorated(false);tree->setIndentation(0);
        tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        for(int column:{1,2}){tree->header()->setSectionResizeMode(column,QHeaderView::Fixed);tree->setColumnWidth(column,180);}
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);layout->addWidget(tree,1);
        for(auto action:commands(owner)) {
            auto name=action->property("commandGroup").toString()+" · "+action->text().remove('&');
            auto item=new QTreeWidgetItem(tree,{name});item->setSizeHint(0,QSize(0,40));
            auto makeInput=[&](int index,int column){
                auto edit=new QKeySequenceEdit(action->shortcuts().value(index));edit->setMaximumSequenceLength(2);
                edit->setClearButtonEnabled(true);edit->setProperty("role","shortcutBinding");
                if(auto input=edit->findChild<QLineEdit*>())input->setPlaceholderText("点击设置");
                edit->setObjectName(action->property("commandId").toString()+(index?".alternate":""));
                edit->setToolTip("按下新快捷键；清空可取消绑定");tree->setItemWidget(item,column,edit);return edit;
            };
            auto primary=makeInput(0,1),alternate=makeInput(1,2);
            item->setToolTip(0,name);
            rows.append({action,primary,alternate,item});
        }
        for(const auto& row:rows)for(auto input:{row.edit,row.alternate}){
            acceptedKeys[input]=input->keySequence();
            connect(input,&QKeySequenceEdit::keySequenceChanged,this,[this,input]{if(!resolving)editOrder[input]=++changeCounter;});
            connect(input,&QKeySequenceEdit::editingFinished,this,[this,input]{resolveEdit(input);});
        }
        auto updateFilter=[this,filter,advanced]{
            auto text=filter->text();
            for(auto& row:rows){
                bool matched=row.item->text(0).contains(text,Qt::CaseInsensitive);
                for(const auto& key:selected(row))matched|=key.toString(QKeySequence::NativeText).contains(text,Qt::CaseInsensitive)
                    ||key.toString(QKeySequence::PortableText).contains(text,Qt::CaseInsensitive);
                bool hiddenAdvanced=text.isEmpty()&&!advanced->isChecked()&&row.action->property("commandAdvanced").toBool();
                row.item->setHidden(!matched||hiddenAdvanced);
            }
        };
        connect(filter,&QLineEdit::textChanged,this,updateFilter);
        connect(advanced,&QCheckBox::toggled,this,updateFilter);updateFilter();
        auto footer=new QHBoxLayout;
        auto note=new QLabel("支持修改、清空和组合快捷键，保存后生效。");note->setWordWrap(true);footer->addWidget(note,1);
        auto reset=new QPushButton("恢复默认");footer->addWidget(reset);layout->addLayout(footer);
        connect(reset,&QPushButton::clicked,this,[this]{
            QScopedValueRollback<bool> guard(resolving,true);externalDraft.clear();
            for(auto& row:rows){
            auto keys=parse(row.action->property("defaultShortcuts"));
            row.edit->setKeySequence(keys.value(0));row.alternate->setKeySequence(keys.value(1));
            acceptedKeys[row.edit]=keys.value(0);acceptedKeys[row.alternate]=keys.value(1);
        }});
    }
    bool resolvePendingConflicts(){
        QList<QKeySequenceEdit*> pending;
        for(const auto& row:rows)for(auto input:{row.edit,row.alternate})
            if(input->keySequence()!=acceptedKeys.value(input))pending<<input;
        std::stable_sort(pending.begin(),pending.end(),[this](auto a,auto b){return editOrder.value(a)>editOrder.value(b);});
        for(auto input:pending)if(!resolveEdit(input))return false;
        return true;
    }
    QString validationError()const {
        struct Binding {QKeySequence key;QString name;};QList<Binding> bindings;
        auto conflicts=[](const QKeySequence& a,const QKeySequence& b){
            return a.matches(b)!=QKeySequence::NoMatch||b.matches(a)!=QKeySequence::NoMatch;
        };
        bool editorCommands=false;
        for(const auto& row:rows)if(row.action&&row.action->property("editorCommand").isValid())editorCommands=true;
        for(const auto& row:rows) {
            if(!row.action)continue;
            for(const auto& key:selected(row)) {
                for(const auto& binding:bindings)if(conflicts(key,binding.key))
                    return QString("%1 与 %2 的快捷键冲突：%3").arg(row.action->text(),binding.name,key.toString(QKeySequence::NativeText));
                // Clipboard and basic text-editing keys belong to the focused editor.
                if(!editorCommands&&!row.action->property("editorCommand").isValid())for(auto standard:{QKeySequence::Copy,QKeySequence::Cut,QKeySequence::Paste,QKeySequence::Undo,QKeySequence::Redo,QKeySequence::SelectAll})
                    for(const auto& reserved:QKeySequence::keyBindings(standard))if(conflicts(key,reserved))
                        return QString("%1 是系统文本编辑快捷键，请选择其他组合。").arg(key.toString(QKeySequence::NativeText));
                if(window)for(auto action:window->findChildren<QAction*>()){
                    if(action->property("commandId").isValid())continue;
                    for(const auto& existing:externalKeys(action))if(conflicts(key,existing))
                        return QString("此快捷键已用于：%1").arg(action->text());
                }
                bindings.append({key,row.action->text()});
            }
        }
        return {};
    }
    bool save() {
        if(!resolvePendingConflicts())return false;
        for(const auto& row:rows)if(row.action){
            auto keys=selected(row);auto id=row.action->property("commandId").toString();
            QSettings().setValue("shortcuts/"+id,serialize(keys));row.action->setShortcuts(keys);
        }
        for(auto it=externalDraft.cbegin();it!=externalDraft.cend();++it)it.key()->setShortcuts(it.value());
        return true;
    }
};
} // namespace shortcuts
