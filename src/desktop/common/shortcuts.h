// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "dialogui.h"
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

// Show matches on the first stroke, before Qt finishes recording a two-stroke shortcut.
class KeyFilter final : public QKeySequenceEdit {
  public:
    std::function<void()> preview;
#ifdef Q_OS_MACOS
    QToolButton *command = new QToolButton(this);
    void focusOutEvent(QFocusEvent *event) override {
        command->setChecked(false);
        QKeySequenceEdit::focusOutEvent(event);
    }
#endif
  protected:
    void keyPressEvent(QKeyEvent *event) override {
#ifdef Q_OS_MACOS
        if (command->isChecked()) {
            const auto key = static_cast<Qt::Key>(event->key());
            event->accept();
            if (event->isAutoRepeat() || key == Qt::Key_Control || key == Qt::Key_Meta ||
                key == Qt::Key_Alt || key == Qt::Key_Shift || key == Qt::Key_unknown)
                return;
            command->setChecked(false);
            if (key != Qt::Key_Escape)
                setKeySequence(QKeySequence(QKeyCombination(event->modifiers() | Qt::ControlModifier, key)));
            return;
        }
#endif
        const auto before = keySequence();
        QKeySequenceEdit::keyPressEvent(event);
        if (preview && before != keySequence())
            preview();
    }
};

class SettingsEditor final : public QWidget {
    struct Row {QPointer<QAction> action;QKeySequenceEdit* edit;QKeySequenceEdit* alternate;QTreeWidgetItem* item;};
    QList<Row> rows;
    KeyFilter *keys = new KeyFilter;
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
            auto visibleNames = names.mid(0, 8);
            if (names.size() > 8)
                visibleNames << QString("另有 %1 项，请展开详情查看。").arg(names.size() - 8);
            dialogui::Prompt prompt(
                this, "快捷键冲突",
                QString("确认将 %1 绑定到“%2”吗？").arg(key.toString(QKeySequence::NativeText), target),
                "保存设置后，将移除以下操作的冲突绑定，其他快捷键不变。\n" + visibleNames.join('\n'));
            prompt.setObjectName("shortcutConflict");
            if (names.size() > 8)
                prompt.setDetailedText(names.join('\n'));
            if (!prompt.confirmed()) {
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
    KeyFilter *keyFilter() const { return keys; }
    explicit SettingsEditor(QWidget* owner,QWidget* parent=nullptr):QWidget(parent),window(owner) {
        auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(12);
        auto filters = new QHBoxLayout;
        auto filter = new QLineEdit;
        filter->setPlaceholderText("筛选操作");
        filter->setClearButtonEnabled(true);
        filters->addWidget(filter, 1);
        filter->setObjectName("shortcutTextFilter");
#ifdef Q_OS_MACOS
        filter->setPlaceholderText("筛选操作或输入 Cmd+L");
        filter->setToolTip("系统占用的快捷键可直接输入名称，例如 Command+L");
#endif
        keys->setObjectName("shortcutKeyFilter");
        keys->setAccessibleName("按键搜索");
        keys->setToolTip("点击后按下快捷键，可连续输入两组按键。点击 × 清除搜索。");
        keys->setMaximumSequenceLength(2);
        keys->setClearButtonEnabled(true);
        if (auto field = keys->findChild<QLineEdit *>())
            field->setPlaceholderText("点击后按下快捷键");
        auto keyLabel = new QLabel("按键搜索");
        keyLabel->setBuddy(keys);
        filters->addWidget(keyLabel);
#ifdef Q_OS_MACOS
        auto command = keys->command;
        command->setObjectName("shortcutSearchCommand");
        command->setText("⌘");
        command->setAccessibleName("组合 Command 键");
        command->setToolTip("点亮后单按 L 即可搜索 ⌘L，按 Esc 取消");
        command->setCheckable(true);
        command->setFocusPolicy(Qt::NoFocus);
        connect(command, &QToolButton::clicked, keys, [this] { keys->setFocus(Qt::MouseFocusReason); });
        filters->addWidget(command);
#endif
        filters->addWidget(keys, 1);
        layout->addLayout(filters);
        auto advanced=new QCheckBox("显示光标与选区操作");advanced->setObjectName("advancedShortcuts");
        auto tree=new QTreeWidget;tree->setObjectName("shortcutCommands");tree->setColumnCount(3);
        tree->setHeaderLabels({"操作","快捷键","备用"});tree->setRootIsDecorated(false);tree->setIndentation(0);
        tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        for(int column:{1,2}){tree->header()->setSectionResizeMode(column,QHeaderView::Fixed);tree->setColumnWidth(column,180);}
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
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
        auto count = new QLabel;
        count->setProperty("role", "muted");
        auto options = new QHBoxLayout;
        options->addWidget(advanced);
        options->addStretch();
        options->addWidget(count);
        layout->addLayout(options);
        layout->addWidget(tree, 1);
        auto updateFilter = [this, filter, advanced, count] {
            const auto text = filter->text().trimmed();
            auto keyText = text;
#ifdef Q_OS_MACOS
            static const QRegularExpression command(R"(\b(?:cmd|command)\s*\+\s*)",
                                                     QRegularExpression::CaseInsensitiveOption);
            keyText.replace(command, "Ctrl+");
#endif
            const auto sequence = keys->keySequence();
            const bool searching = !text.isEmpty() || !sequence.isEmpty();
            int visible = 0;
            for (const auto &row : rows) {
                bool matchesText = row.item->text(0).contains(text, Qt::CaseInsensitive);
                bool matchesKey = sequence.isEmpty();
                for (const auto &key : selected(row)) {
                    matchesKey |= sequence.matches(key) != QKeySequence::NoMatch;
                    if (!matchesText)
                        matchesText = key.toString(QKeySequence::NativeText).contains(text, Qt::CaseInsensitive) ||
                                      key.toString(QKeySequence::PortableText).contains(keyText, Qt::CaseInsensitive);
                }
                const bool hideAdvanced = !searching && !advanced->isChecked() && row.action &&
                                          row.action->property("commandAdvanced").toBool();
                const bool show = matchesText && matchesKey && !hideAdvanced;
                row.item->setHidden(!show);
                visible += show;
            }
            count->setText(!searching ? QString{} : visible ? QString("%1 个操作").arg(visible) : "没有匹配的操作");
        };
        keys->preview = updateFilter;
        connect(keys, &QKeySequenceEdit::keySequenceChanged, this, updateFilter);
        connect(filter, &QLineEdit::textChanged, this, updateFilter);
        connect(advanced, &QCheckBox::toggled, this, updateFilter);
        for (const auto &row : rows)
            for (auto input : {row.edit, row.alternate})
                connect(input, &QKeySequenceEdit::editingFinished, this, updateFilter, Qt::QueuedConnection);
        updateFilter();
        auto footer=new QHBoxLayout;
        auto note=new QLabel("支持修改、清空和组合快捷键，保存后生效。");note->setWordWrap(true);footer->addWidget(note,1);
        auto reset=new QPushButton("恢复默认");footer->addWidget(reset);layout->addLayout(footer);
        connect(reset,&QPushButton::clicked,this,[this,updateFilter]{
            QScopedValueRollback<bool> guard(resolving,true);externalDraft.clear();
            for (auto &row : rows) {
                if (!row.action) continue;
                auto defaults = parse(row.action->property("defaultShortcuts"));
                row.edit->setKeySequence(defaults.value(0));
                row.alternate->setKeySequence(defaults.value(1));
                acceptedKeys[row.edit] = defaults.value(0);
                acceptedKeys[row.alternate] = defaults.value(1);
            }
            updateFilter();
        });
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
