// SPDX-License-Identifier: GPL-3.0-only
#include "runcontroller.h"
#include "activityicons.h"
#include "configstore.h"
#include "extensionstate.h"
#include "latesttask.h"
#include "runconfigurationdialog.h"
#include "systemmessages.h"
namespace {
QThreadPool &preparePool() {
    static QThreadPool p;
    static bool set = [] {
        p.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(set);
    return p;
}
launches::Registry providers() { return launches::Registry(extensionstate::directories("launchProviders")); }
} // namespace
struct RunController::Impl {
    RunController *api;
    QWidget *owner;
    QComboBox *combo;
    QString root, currentFile, firstLine, lastSelected = "@file";
    launches::Registry registry;
    QList<launches::Config> configs;
    std::optional<launches::Config> temporary;
    bool updating = false;
    quint64 revision = 0;
    struct Input {
        launches::Registry registry;
        QString root;
        launches::Config config;
        bool debug;
        quint64 revision;
    };
    struct Output {
        launches::Plan plan;
        launches::Config config;
        quint64 revision;
    };
    LatestTask<Input, Output> *task;
    Impl(RunController *controller, QWidget *widget) : api(controller), owner(widget) {
        combo = new QComboBox(widget);
        combo->setObjectName("runConfigurationSelector");
        combo->setMinimumWidth(160);
        combo->setMaximumWidth(260);
        combo->setToolTip("Run / Debug configuration");
        task = new LatestTask<Input, Output>(api, &preparePool(), [](auto input, auto token) {
            return Output{input.registry.resolve(input.root, input.config, input.debug, token), input.config,
                          input.revision};
        });
        task->completed = [this](Output out) {
            combo->setEnabled(true);
            if (out.revision != revision)
                return;
            if (!out.plan.error.isEmpty()) {
                systemmessages::center().publish("Run", out.config.name, systemmessages::State::Error,
                                                 out.plan.error, root);
                QMessageBox::warning(owner, "Run / Debug", out.plan.error);
                return;
            }
            rememberSelection();
            if (api->execute)
                api->execute(out.config, out.plan);
        };
        QObject::connect(combo, &QComboBox::activated, api, [this](int row) {
            if (updating)
                return;
            if (combo->itemData(row).toString() == "@edit") {
                combo->setCurrentIndex(qMax(0, combo->findData(lastSelected)));
                api->edit();
                return;
            }
            task->invalidate();
            ++revision;
            auto id = combo->currentData().toString();
            lastSelected = id;
            if (api->stateChanged)
                api->stateChanged();
            rememberSelection();
        });
    }
    QString selectionKey() const {
        return "launchSelected/" +
               QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
    }
    void rememberSelection() const {
        auto id = combo->currentData().toString();
        if (!id.isEmpty() && id != "@edit" && id != "@temporary")
            QSettings().setValue(selectionKey(), id);
    }
    void remember(const launches::Config &config) {
        bool generated = (temporary && temporary->id == config.id) ||
                         (combo->currentData() == "@file" && config.id.startsWith("current-file:"));
        if (!generated) {
            rememberSelection();
            return;
        }
        launches::Store store(root);
        auto stored = store.load();
        bool found = false;
        for (const auto &existing : stored.configs)
            found |= existing.id == config.id;
        auto saved = stored.configs;
        if (!found)
            saved << config;
        auto error = found ? QString{} : store.saveLocal(stored, saved);
        if (!error.isEmpty()) {
            systemmessages::center().publish(
                "Run", config.name + " · 配置未保存", systemmessages::State::Warning,
                error + "\n当前会话仍可使用此配置，重启前请在 Edit Configurations 中保存。", root);
            return;
        }
        temporary.reset();
        reload(config.id);
        rememberSelection();
    }
    launches::Config current() const {
        auto id = combo->currentData().toString();
        if (id == "@temporary" && temporary)
            return *temporary;
        if (id == "@file")
            return fileConfig();
        for (auto c : configs)
            if (c.id == id)
                return c;
        return {};
    }
    launches::Config fileConfig() const {
        auto c = launches::currentFileConfig(currentFile, firstLine);
        if (c.type.isEmpty())
            return {};
        for (const auto &saved : configs)
            if (saved.id.startsWith("current-file:") && registry.matchesEntry(root, saved, c))
                return saved;
        for (const auto &saved : configs)
            if (saved.id == c.id) {
                c.id += ":" + c.type;
                break;
            }
        return c;
    }
    void reload(QString chosen = {}) {
        registry.retainDirectories(extensionstate::directories("launchProviders"));
        auto candidate = providers();
        if (candidate.errors().isEmpty())
            registry = std::move(candidate);
        else
            systemmessages::center().publish("Run", "运行扩展加载失败", systemmessages::State::Warning,
                                             candidate.errors().join("\n"), root);
        updating = true;
        auto stored = launches::Store(root).load();
        configs = stored.configs;
        auto old = chosen.isEmpty() ? combo->currentData().toString() : chosen;
        if (old.isEmpty())
            old = QSettings().value(selectionKey()).toString();
        combo->clear();
        combo->addItem("Current File", "@file");
        for (auto c : configs)
            combo->addItem(c.name, c.id);
        if (temporary)
            combo->addItem(temporary->name + " · temporary", "@temporary");
        combo->insertSeparator(combo->count());
        combo->addItem("Edit Configurations…", "@edit");
        auto i = combo->findData(old);
        combo->setCurrentIndex(i < 0 ? 0 : i);
        lastSelected = combo->currentData().toString();
        updating = false;
        if (api->stateChanged)
            api->stateChanged();
        combo->setToolTip(stored.error.isEmpty() ? "Run / Debug configuration" : stored.error);
    }
    void start(launches::Config c, bool debug) {
        if (root.isEmpty())
            return;
        if (c.type.isEmpty()) {
            api->edit();
            return;
        }
        task->invalidate();
        ++revision;
        combo->setEnabled(true);
        if (api->beforeRun && !api->beforeRun())
            return;
        remember(c);
        combo->setEnabled(false);
        task->submit({registry, root, c, debug, revision});
    }
};
RunController::RunController(QWidget *owner) : QObject(owner), impl(std::make_unique<Impl>(this, owner)) {}
RunController::~RunController() = default;
QWidget *RunController::selector() const { return impl->combo; }
void RunController::setProject(QString root) {
    impl->task->invalidate();
    ++impl->revision;
    impl->root = QDir(root).absolutePath();
    impl->currentFile.clear();
    impl->firstLine.clear();
    impl->temporary.reset();
    impl->combo->setEnabled(true);
    impl->combo->clear();
    impl->lastSelected = "@file";
    impl->reload();
}
void RunController::setCurrentFile(QString path, QString firstLine) {
    if (impl->currentFile == path && impl->firstLine == firstLine)
        return;
    impl->firstLine = firstLine;
    impl->currentFile = path;
    if (stateChanged)
        stateChanged();
}
void RunController::run(bool debug) { impl->start(impl->current(), debug); }
void RunController::edit() {
    impl->task->invalidate();
    ++impl->revision;
    impl->combo->setEnabled(true);
    auto previous = impl->combo->currentData().toString();
    auto add = previous == "@temporary" ? impl->temporary : std::optional<launches::Config>{};
    auto result = editRunConfigurations(impl->owner, impl->root, impl->registry, impl->current().id, add);
    impl->reload(result.saved ? result.selected : previous);
    if (result.saved)
        impl->rememberSelection();
}
void RunController::entry(const launches::Entry &entry, launches::EntryAction action) {
    launches::Config c;
    c.id = "entry:" + QString(QCryptographicHash::hash((entry.type + entry.file + entry.id).toUtf8(),
                                                       QCryptographicHash::Sha256)
                                  .toHex());
    c.name = entry.name;
    c.type = entry.type;
    c.options = entry.options;
    for (auto field : impl->registry.type(c.type).fields)
        if (field.kind == "file" || field.kind == "directory") {
            auto value = c.options[field.key].toString();
            if (QDir::isAbsolutePath(value)) {
                auto relative = QDir(impl->root).relativeFilePath(value);
                if (!relative.startsWith("../"))
                    c.options[field.key] = relative;
            }
        }

    const auto source = c;
    const auto preferred = impl->current().id;
    bool existing = false, collision = false;
    for (const auto &saved : impl->configs) {
        collision |= saved.id == source.id;
        if (impl->registry.matchesEntry(impl->root, saved, source) && (!existing || saved.id == preferred)) {
            c = saved;
            existing = true;
        }
    }
    if (!existing && collision)
        c.id += ":" + QUuid::createUuid().toString(QUuid::WithoutBraces);

    if (action == launches::EntryAction::Save) {
        auto previous = impl->combo->currentData().toString();
        auto result = editRunConfigurations(impl->owner, impl->root, impl->registry, {}, c);
        impl->reload(result.saved ? result.selected : previous);
        if (result.saved)
            impl->rememberSelection();
        return;
    }
    if (existing) {
        impl->reload(c.id);
        impl->start(c, action == launches::EntryAction::Debug);
        return;
    }
    impl->temporary = c;
    impl->reload("@temporary");
    impl->start(c, action == launches::EntryAction::Debug);
}

bool RunController::canRun() const { return !impl->registry.type(impl->current().type).id.isEmpty(); }
bool RunController::canDebug() const { return impl->registry.type(impl->current().type).debug; }
void RunController::renamed(const QString &before, const QString &after) {
    impl->task->invalidate();
    ++impl->revision;
    impl->combo->setEnabled(true);
    launches::Store store(impl->root);
    auto stored = store.load();
    auto updated = stored.configs;
    bool changed = false;
    QStringList shared;
    for (auto &config : updated) {
        if (!impl->registry.renamePaths(config, impl->root, before, after))
            continue;
        if (config.shared)
            shared << config.name;
        else
            changed = true;
    }
    if (impl->temporary)
        impl->registry.renamePaths(*impl->temporary, impl->root, before, after);
    auto error = changed ? store.saveLocal(stored, updated) : stored.error;
    if (!shared.isEmpty())
        error += "请手动更新共享配置：" + shared.join("、");
    if (!error.isEmpty())
        systemmessages::center().publish("Run", "请核对重命名后的运行配置", systemmessages::State::Warning,
                                         error, impl->root);
    impl->reload();
}

void RunController::refreshProviders() {
    impl->task->invalidate();
    ++impl->revision;
    impl->combo->setEnabled(true);
    impl->reload();
}

QString RunController::selectedId() const { return impl->current().id; }
