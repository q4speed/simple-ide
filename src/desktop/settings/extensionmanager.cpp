// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "extensionmanager.h"
#include "extensionstate.h"
#include "languageregistry.h"
#include "launchtypes.h"
#include "layout/layoutstate.h"
#include "pluginregistry.h"
namespace extensionmanager {
namespace {
const QStringList kinds{"languages", "plugins", "launchProviders"};
QString manifest(const QString &kind) {
    return kind == "languages" ? "language.json" : kind == "plugins" ? "plugin.json" : "launch.json";
}
QString title(const QString &kind) {
    return kind == "languages" || kind == "builtinLanguages" ? "语言支持"
           : kind == "plugins"                               ? "功能插件"
                                                             : "运行扩展";
}
QString validate(const QString &kind, const QStringList &directories) {
    if (kind == "languages") {
        languages::Registry candidate;
        return candidate.reload(directories, true).join("\n");
    }
    if (kind == "plugins") {
        plugins::Registry candidate;
        return candidate.reload(directories, true).join("\n");
    }
    return launches::Registry(directories).errors().join("\n");
}
QString identity(const Entry &entry) { return entry.kind + ":" + entry.identity(); }
void changed() {
    if (qApp)
        qApp->setProperty("extensionsRevision", qApp->property("extensionsRevision").toULongLong() + 1);
}
QString effective(const languages::Definition &definition) {
    QStringList result;
    for (const auto &suffix : definition.extensions)
        if (languages::registry().match("sample" + suffix).id == definition.id &&
            languages::registry().match("sample" + suffix).source == definition.source)
            result << suffix;
    for (const auto &name : definition.filenames)
        if (languages::registry().match(name).id == definition.id &&
            languages::registry().match(name).source == definition.source)
            result << name;
    return result.join(", ");
}
} // namespace
void reload() {
    languages::reload(true);
    plugins::reload(true);
    changed();
}
QList<Entry> entries() {
    languages::reload();
    plugins::reload();
    QList<Entry> result;
    for (const auto &definition : languages::builtinDefinitions()) {
        Entry entry;
        entry.kind = "builtinLanguages";
        entry.id = definition.id;
        entry.name = definition.name;
        entry.builtin = true;
        entry.enabled = extensionstate::enabled(entry.kind, entry.id);
        entry.version = QCoreApplication::applicationVersion();
        entry.directory = "随应用内置";
        entry.effective = effective(definition);
        result << entry;
    }
    for (const auto &kind : kinds) {
        const auto groupError = validate(kind, extensionstate::directories(kind));
        for (const auto &directory : QSettings().value(kind).toStringList()) {
            Entry entry;
            entry.kind = kind;
            entry.directory = directory;
            entry.enabled = extensionstate::enabled(kind, directory);
            QFile file(QDir(directory).filePath(manifest(kind)));
            QJsonObject object;
            if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024)
                entry.error = "无法读取扩展清单。";
            else {
                QJsonParseError parse;
                object = QJsonDocument::fromJson(file.readAll(), &parse).object();
                if (parse.error != QJsonParseError::NoError)
                    entry.error = parse.errorString();
            }
            entry.id = object["id"].toString();
            entry.name = object["name"].toString(entry.id);
            if (entry.name.isEmpty())
                entry.name = QFileInfo(directory).fileName();
            entry.version = object["version"].toString();
            if (entry.error.isEmpty())
                entry.error = validate(kind, {directory});
            if (entry.enabled && !groupError.isEmpty())
                entry.error = groupError;
            if (kind == "languages") {
                languages::Registry candidate;
                auto extensions = object["extensions"].toArray();
                auto filenames = object["filenames"].toArray();
                auto sample = !extensions.isEmpty()  ? "sample" + extensions.first().toString()
                              : !filenames.isEmpty() ? filenames.first().toString()
                                                     : QString{};
                if (candidate.reload({directory}).isEmpty())
                    entry.effective = effective(candidate.match(sample));
            }
            result << entry;
        }
    }
    return result;
}
QString setEnabled(const Entry &entry, bool on) {
    if (on && !entry.builtin) {
        auto candidate = extensionstate::directories(entry.kind);
        if (!candidate.contains(entry.directory))
            candidate << entry.directory;
        auto error = validate(entry.kind, candidate);
        if (!error.isEmpty())
            return error;
    }
    extensionstate::setEnabled(entry.kind, entry.identity(), on);
    reload();
    return {};
}
QString installDirectory(const QString &path) {
    const auto directory = QFileInfo(path).canonicalFilePath();
    if (directory.isEmpty() || !QFileInfo(directory).isDir())
        return "目录不存在。";
    QStringList found;
    for (const auto &kind : kinds)
        if (QFileInfo::exists(QDir(directory).filePath(manifest(kind))))
            found << kind;
    if (found.size() != 1)
        return "请选择包含一份 language.json、plugin.json 或 launch.json 清单的扩展目录。";
    auto kind = found.first();
    auto configured = QSettings().value(kind).toStringList();
    for (const auto &existing : configured)
        if (QFileInfo(existing).canonicalFilePath() == directory)
            return "此目录已注册。";
    configured << directory;
    QSettings().setValue(kind, configured);
    Entry entry;
    entry.kind = kind;
    entry.directory = directory;
    auto error = setEnabled(entry, true);
    if (!error.isEmpty()) {
        extensionstate::setEnabled(kind, directory, false);
        reload();
    }
    return error;
}
void remove(const Entry &entry) {
    if (entry.builtin)
        return;
    auto configured = QSettings().value(entry.kind).toStringList();
    configured.removeAll(entry.directory);
    QSettings().setValue(entry.kind, configured);
    extensionstate::setEnabled(entry.kind, entry.directory, true);
    reload();
}
Dialog::Dialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle("扩展管理");
    setObjectName("extensionManager");
    resize(900, 600);
    setMinimumSize(700, 450);
    auto outer = new QVBoxLayout(this);
    dialogui::arrange(outer);
    auto tools = new QHBoxLayout;
    auto add = new QPushButton("从目录添加…");
    add->setObjectName("extensionAdd");
    tools->addWidget(add);
    auto refresh = new QPushButton("重新加载");
    refresh->setObjectName("extensionReload");
    tools->addWidget(refresh);
    tools->addStretch();
    auto hint = new QLabel("本地扩展 · 立即生效");
    hint->setProperty("role", "muted");
    tools->addWidget(hint);
    outer->addLayout(tools);
    auto split = new QSplitter;
    outer->addWidget(split, 1);
    list = new QTreeWidget;
    list->setObjectName("extensionList");
    list->setHeaderLabels({"名称", "类型", "状态"});
    list->setFrameShape(QFrame::NoFrame);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setAllColumnsShowFocus(true);
    split->addWidget(list);
    auto detailPane = new QWidget;
    auto detailLayout = new QVBoxLayout(detailPane);
    detailLayout->setContentsMargins(16, 4, 4, 4);
    details = new QLabel;
    details->setObjectName("extensionDetails");
    details->setTextFormat(Qt::PlainText);
    details->setWordWrap(true);
    details->setAlignment(Qt::AlignTop);
    details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(details, 1);
    auto actions = new QHBoxLayout;
    toggle = new QPushButton;
    toggle->setObjectName("extensionToggle");
    actions->addWidget(toggle);
    removeButton = new QPushButton("移除");
    removeButton->setObjectName("extensionRemove");
    removeButton->setToolTip("取消注册，保留磁盘上的扩展文件");
    actions->addWidget(removeButton);
    actions->addStretch();
    detailLayout->addLayout(actions);
    split->addWidget(detailPane);
    layoutstate::splitter(split, "extensions.manager", [](const QSplitter &) { return QList<int>{3, 2}; });
    layoutstate::header(list->header(), "extensions.manager.columns", {}, 0);
    if (!layoutstate::customized(list->header())) {
        list->setColumnWidth(0, 240);
        list->setColumnWidth(1, 90);
        list->setColumnWidth(2, 120);
    }
    feedback = new QLabel;
    feedback->setObjectName("extensionFeedback");
    feedback->setWordWrap(true);
    feedback->setTextFormat(Qt::PlainText);
    feedback->setProperty("role", "muted");
    outer->addWidget(feedback);
    dialogui::cancelButton(*this, dialogui::actionRow(outer), "关闭");
    connect(add, &QPushButton::clicked, this, [this] {
        auto path = QFileDialog::getExistingDirectory(this, "选择扩展目录");
        if (!path.isEmpty())
            install(path);
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        auto selected = identity(current());
        reload();
        fill(selected);
        feedback->setText("已重新加载。错误详情显示在对应扩展中。");
    });
    connect(list, &QTreeWidget::itemSelectionChanged, this, [this] { select(); });
    connect(toggle, &QPushButton::clicked, this, [this] {
        auto entry = current();
        auto error = extensionmanager::setEnabled(entry, !entry.enabled);
        fill(identity(entry));
        feedback->setText(error);
    });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        auto entry = current();
        remove(entry);
        fill();
        feedback->setText("已移除注册，磁盘文件保留。");
    });
    fill();
}
Entry Dialog::current() const {
    auto item = list->currentItem();
    int index = item ? item->data(0, Qt::UserRole).toInt() : -1;
    return index >= 0 && index < rows.size() ? rows[index] : Entry{};
}
void Dialog::fill(QString selected) {
    QSignalBlocker blocker(list);
    rows = entries();
    list->clear();
    QTreeWidgetItem *chosen = nullptr;
    for (int i = 0; i < rows.size(); ++i) {
        const auto &entry = rows[i];
        QString state = !entry.enabled                               ? "已禁用"
                        : !entry.error.isEmpty()                     ? "加载错误"
                        : entry.builtin && entry.effective.isEmpty() ? "被外部包覆盖"
                                                                     : "已启用";
        auto item = new QTreeWidgetItem(list, {entry.name, title(entry.kind), state});
        item->setData(0, Qt::UserRole, i);
        item->setToolTip(0, entry.directory);
        if (identity(entry) == selected)
            chosen = item;
    }
    if (!chosen && list->topLevelItemCount())
        chosen = list->topLevelItem(0);
    list->setCurrentItem(chosen);
    select();
}
void Dialog::select() {
    const auto entry = current();
    bool present = !entry.kind.isEmpty();
    toggle->setEnabled(present);
    toggle->setText(entry.enabled ? "禁用" : "启用");
    removeButton->setEnabled(present && !entry.builtin);
    details->setText(
        present
            ? QString("%1\n\nID：%2\n版本：%3\n类型：%4\n来源：%5\n\n%6%7")
                  .arg(entry.name, entry.id, entry.version.isEmpty() ? "未声明" : entry.version,
                       title(entry.kind), entry.directory,
                       entry.effective.isEmpty() ? QString{} : "生效匹配：" + entry.effective + "\n\n",
                       entry.error.isEmpty() ? (entry.builtin ? "内置支持可禁用，不能移除。"
                                                              : "目录注册不会复制文件；重新加载后读取更新。")
                                             : "加载错误：\n" + entry.error)
            : "选择一个扩展查看详情。");
}
QString Dialog::install(const QString &path) {
    auto error = installDirectory(path);
    auto canonical = QFileInfo(path).canonicalFilePath();
    QString selection;
    for (const auto &kind : kinds)
        if (QSettings().value(kind).toStringList().contains(canonical))
            selection = kind + ":" + canonical;
    fill(selection);
    feedback->setText(error.isEmpty() ? "已添加并启用。" : "未启用：" + error);
    return error;
}
} // namespace extensionmanager
