// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "layout/layoutstate.h"
#include "runconfigurationdialog.h"
#include "common/activityicons.h"
#include "common/appearance.h"
#include "latesttask.h"
namespace {
QThreadPool &choicePool() {
    static QThreadPool pool;
    static bool set = [] {
        pool.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(set);
    return pool;
}
QString argumentsText(const QStringList &values) {
    QStringList out;
    for (auto value : values) {
        value.replace('"', "\"\"\"");
        if (value.contains(' '))
            value = '"' + value + '"';
        out << value;
    }
    return out.join(' ');
}
class ConfigurationDialog final : public QDialog {
    QString root;
    launches::Registry registry;
    launches::Store store;
    launches::Stored original;
    QList<launches::Config> configs;
    QString current;
    QTreeWidget *tree;
    QWidget *form;
    QVBoxLayout *formContainer;
    QLabel *error;
    QLineEdit *name, *cwd, *args;
    QPlainTextEdit *env;
    QCheckBox *multiple, *shared;
    QHash<QString, QWidget *> fields;
    bool updating = false;
    quint64 revision = 0;
    QTimer choicesTimer;
    struct ChoiceInput {
        launches::Registry registry;
        launches::Config config;
        QString root;
        quint64 revision;
    };
    struct ChoiceOutput {
        QHash<QString, QStringList> choices;
        QString error;
        quint64 revision;
    };
    LatestTask<ChoiceInput, ChoiceOutput> *choices;
    int index() const {
        for (int i = 0; i < configs.size(); ++i)
            if (configs[i].id == current)
                return i;
        return -1;
    }
    QWidget *pathRow(QLineEdit *edit, bool directory) {
        auto widget = new QWidget;
        auto row = new QHBoxLayout(widget);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        row->addWidget(edit, 1);
        auto browse = new QToolButton;
        row->addWidget(browse);
        browse->setIcon(activityIcon(Activity::Files));
        browse->setAutoRaise(true);
        browse->setToolTip(directory ? "选择目录" : "选择文件");
        connect(browse, &QToolButton::clicked, this, [this, edit, directory] {
            auto initial = launches::projectPath(root, edit->text());
            auto path = directory ? QFileDialog::getExistingDirectory(this, "Working directory", initial)
                                  : QFileDialog::getOpenFileName(this, "选择文件", initial);
            if (path.isEmpty())
                return;
            auto relative = QDir(root).relativeFilePath(path);
            edit->setText(relative.startsWith("../") ? path : relative);
        });
        return widget;
    }
    QJsonObject options() const {
        auto i = index();
        auto value = i < 0 ? QJsonObject{} : configs[i].options;
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            if (auto text = qobject_cast<QLineEdit *>(it.value()))
                value[it.key()] = text->text();
            else if (auto combo = qobject_cast<QComboBox *>(it.value()))
                value[it.key()] = combo->currentText();
            else if (auto check = qobject_cast<QCheckBox *>(it.value()))
                value[it.key()] = check->isChecked();
        }
        return value;
    }
    bool flush() {
        int i = index();
        if (i < 0 || !form)
            return true;
        auto &c = configs[i];
        QJsonObject variables;
        for (auto line : env->toPlainText().split('\n')) {
            if (line.trimmed().isEmpty())
                continue;
            auto at = line.indexOf('=');
            if (at <= 0) {
                error->setText("Environment 每行使用 KEY=value 格式。");
                return false;
            }
            auto key = line.left(at).trimmed();
            if (variables.contains(key)) {
                error->setText("重复的环境变量：" + key);
                return false;
            }
            variables[key] = line.mid(at + 1);
        }
        if (name->text().trimmed().isEmpty()) {
            error->setText("请填写 Name。");
            return false;
        }
        c.name = name->text().trimmed();
        c.cwd = cwd->text().trimmed();
        c.arguments = QProcess::splitCommand(args->text());
        c.environment = variables;
        c.options = options();
        c.multiple = multiple->isChecked();
        c.shared = shared->isChecked();
        return true;
    }
    void populate() {
        updating = true;
        tree->clear();
        QMap<QString, QTreeWidgetItem *> groups;
        QTreeWidgetItem *selected = nullptr;
        for (const auto &c : configs) {
            auto type = registry.type(c.type);
            QString group = type.id.isEmpty() ? "Missing provider · " + c.type : type.title;
            if (!groups.contains(group)) {
                auto item = new QTreeWidgetItem(tree, {group});
                item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
                item->setExpanded(true);
                groups[group] = item;
            }
            auto item = new QTreeWidgetItem(groups[group], {c.name});
            item->setData(0, Qt::UserRole, c.id);
            if (c.id == current)
                selected = item;
        }
        if (!selected && !configs.isEmpty()) {
            current = configs.first().id;
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole).toString() == current)
                    selected = *it;
        }
        tree->setCurrentItem(selected);
        updating = false;
        showForm();
    }
    void showForm() {
        ++revision;
        choices->invalidate();
        choicesTimer.stop();
        fields.clear();
        if (form) {
            formContainer->removeWidget(form);
            delete form;
            form = nullptr;
        }
        auto i = index();
        if (i < 0)
            return;
        const auto &c = configs[i];
        form = new QWidget;
        auto rows = new QFormLayout(form);
        rows->setContentsMargins(16, 12, 16, 12);
        rows->setSpacing(12);
        name = new QLineEdit(c.name);
        name->setObjectName("runName");
        rows->addRow("Name", name);
        shared = new QCheckBox("Store as project file");
        shared->setToolTip(store.projectFile());
        shared->setChecked(c.shared);
        rows->addRow(QString{}, shared);
        auto type = registry.type(c.type);
        if (type.id.isEmpty()) {
            auto missing = new QLabel("此配置的运行扩展尚未安装，配置内容将保留。\n" + c.type);
            missing->setWordWrap(true);
            rows->addRow(missing);
        } else
            for (auto f : type.fields) {
                QWidget *editor = nullptr;
                QWidget *row = nullptr;
                auto value = c.options.value(f.key);
                if (value.isUndefined())
                    value = f.initial;
                if (f.kind == "choice") {
                    auto combo = new QComboBox;
                    combo->setEditable(f.choices.isEmpty());
                    combo->addItems(f.choices);
                    if (!value.toString().isEmpty() && combo->findText(value.toString()) < 0)
                        combo->addItem(value.toString());
                    combo->setCurrentText(value.toString());
                    editor = row = combo;
                } else if (f.kind == "boolean") {
                    auto check = new QCheckBox;
                    check->setChecked(value.toBool());
                    editor = row = check;
                } else {
                    auto text = new QLineEdit(value.toString());
                    text->setClearButtonEnabled(true);
                    editor = text;
                    row = (f.kind == "file" || f.kind == "directory") ? pathRow(text, f.kind == "directory")
                                                                      : text;
                    connect(text, &QLineEdit::textChanged, this, [this] { choicesTimer.start(); });
                }
                editor->setObjectName("runField_" + f.key);
                editor->setToolTip(f.help);
                fields[f.key] = editor;
                rows->addRow(f.label, row);
            }
        cwd = new QLineEdit(c.cwd);
        cwd->setObjectName("runWorkingDirectory");
        cwd->setPlaceholderText("项目目录；npm 默认使用 package.json 所在目录");
        rows->addRow("Working directory", pathRow(cwd, true));
        args = new QLineEdit(argumentsText(c.arguments));
        args->setObjectName("runArguments");
        args->setToolTip("空格分隔参数，含空格的参数使用双引号。");
        rows->addRow("Arguments", args);
        env = new QPlainTextEdit;
        env->setObjectName("runEnvironment");
        env->setFont(appearance::codeFont());
        env->setMaximumHeight(110);
        env->setPlaceholderText("KEY=value，每行一项；继承系统环境");
        QStringList values;
        for (auto it = c.environment.begin(); it != c.environment.end(); ++it)
            values << it.key() + "=" + it.value().toString();
        env->setPlainText(values.join('\n'));
        rows->addRow("Environment", env);
        multiple = new QCheckBox("Allow multiple instances");
        multiple->setChecked(c.multiple);
        rows->addRow(QString{}, multiple);
        formContainer->insertWidget(0, form);
        choicesTimer.start();
    }
    void refreshChoices() {
        auto i = index();
        if (i < 0)
            return;
        auto c = configs[i];
        c.options = options();
        choices->submit({registry, c, root, revision});
    }
    bool persist() {
        if (!flush())
            return false;
        for (const auto &config : configs)
            for (const auto &field : registry.type(config.type).fields)
                if (field.required &&
                    config.options.value(field.key).toVariant().toString().trimmed().isEmpty()) {
                    error->setText(config.name + " · 请填写 " + field.label);
                    return false;
                }
        auto failure = store.save(original, configs);
        if (!failure.isEmpty()) {
            error->setText(failure);
            return false;
        }
        original = store.load();
        saved = true;
        error->clear();
        populate();
        return true;
    }

  public:
    bool saved = false;
    QString selected() const { return current; }
    ConfigurationDialog(QWidget *parent, QString directory, launches::Registry providers, QString selected,
                        std::optional<launches::Config> add)
        : QDialog(parent), root(directory), registry(std::move(providers)), store(root),
          original(store.load()), configs(original.configs), current(selected), form(nullptr) {
        setObjectName("runConfigurations");
        setWindowTitle("Run / Debug Configurations");
        resize(940, 690);
        auto layout = new QVBoxLayout(this);
        dialogui::arrange(layout);
        auto columns = new QSplitter;
        auto left = new QWidget;
        auto leftLayout = new QVBoxLayout(left);
        leftLayout->setContentsMargins(0, 0, 0, 0);
        auto actions = new QHBoxLayout;
        auto plus = new QToolButton;
        plus->setText("+");
        plus->setToolTip("新增运行配置");
        auto minus = new QToolButton;
        minus->setText("−");
        minus->setToolTip("删除所选配置");
        auto duplicate = new QToolButton;
        duplicate->setText("⧉");
        duplicate->setToolTip("复制所选配置");
        actions->addWidget(plus);
        actions->addWidget(minus);
        actions->addWidget(duplicate);
        actions->addStretch();
        leftLayout->addLayout(actions);
        tree = new QTreeWidget;
        tree->setObjectName("runConfigurationList");
        tree->setHeaderHidden(true);
        leftLayout->addWidget(tree);
        columns->addWidget(left);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto body = new QWidget;
        formContainer = new QVBoxLayout(body);
        formContainer->setContentsMargins(0, 0, 0, 0);
        formContainer->addStretch();
        scroll->setWidget(body);
        columns->addWidget(scroll);
        layoutstate::splitter(columns,"run.configurations",[](const QSplitter &s){return QList<int>{240,qMax(400,s.width()-240)};});
        columns->setStretchFactor(1, 1);
        layout->addWidget(columns, 1);
        error = new QLabel(original.error);
        error->setWordWrap(true);
        error->setTextFormat(Qt::PlainText);
        error->setProperty("role", "muted");
        layout->addWidget(error);
        auto buttons = dialogui::actions(*this, layout, "确认", "dialogPrimary", "应用");
        connect(buttons.primary, &QPushButton::clicked, this, [this] {
            if (persist())
                accept();
        });
        connect(buttons.secondary, &QPushButton::clicked, this, [this] { persist(); });
        choices = new LatestTask<ChoiceInput, ChoiceOutput>(this, &choicePool(), [](auto input, auto token) {
            ChoiceOutput out;
            out.revision = input.revision;
            auto type = input.registry.type(input.config.type);
            for (auto field : type.fields)
                if (field.kind == "choice" && field.choices.isEmpty()) {
                    QString error;
                    out.choices[field.key] =
                        input.registry.choices(input.config, input.root, field.key, error, token);
                    if (!error.isEmpty())
                        out.error = error;
                }
            return out;
        });
        choices->completed = [this](ChoiceOutput out) {
            if (out.revision != revision)
                return;
            for (auto it = out.choices.begin(); it != out.choices.end(); ++it)
                if (auto combo = qobject_cast<QComboBox *>(fields.value(it.key()))) {
                    auto current = combo->currentText();
                    QSignalBlocker blocker(combo);
                    combo->clear();
                    combo->addItems(it.value());
                    if (!current.isEmpty() && combo->findText(current) < 0)
                        combo->addItem(current);
                    if (!current.isEmpty())
                        combo->setCurrentText(current);
                }
            if (!out.error.isEmpty())
                error->setText(out.error);
        };
        choicesTimer.setSingleShot(true);
        choicesTimer.setInterval(220);
        connect(&choicesTimer, &QTimer::timeout, this, [this] { refreshChoices(); });
        connect(tree, &QTreeWidget::currentItemChanged, this, [this](auto item) {
            if (updating || !item || !item->data(0, Qt::UserRole).isValid())
                return;
            if (!flush()) {
                QSignalBlocker guard(tree);
                for (QTreeWidgetItemIterator it(tree); *it; ++it)
                    if ((*it)->data(0, Qt::UserRole).toString() == current)
                        tree->setCurrentItem(*it);
                return;
            }
            current = item->data(0, Qt::UserRole).toString();
            showForm();
        });
        connect(plus, &QToolButton::clicked, this, [this, plus] {
            QMenu menu(this);
            for (auto type : registry.types())
                menu.addAction(type.title, this, [this, type] {
                    if (!flush())
                        return;
                    launches::Config c;
                    c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                    c.name = type.title;
                    c.type = type.id;
                    for (auto field : type.fields)
                        c.options[field.key] = field.initial;
                    configs << c;
                    current = c.id;
                    populate();
                });
            menu.exec(plus->mapToGlobal(QPoint(0, plus->height())));
        });
        connect(minus, &QToolButton::clicked, this, [this] {
            auto i = index();
            if (i < 0)
                return;
            configs.removeAt(i);
            current.clear();
            populate();
        });
        connect(duplicate, &QToolButton::clicked, this, [this] {
            if (!flush() || index() < 0)
                return;
            auto c = configs[index()];
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            c.name += " copy";
            configs << c;
            current = c.id;
            populate();
        });
        if (add) {
            if (add->id.isEmpty())
                add->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            bool existing = false;
            for (auto c : configs)
                existing |= c.id == add->id;
            if (!existing)
                configs << *add;
            current = add->id;
        }
        populate();
    }
};
} // namespace
RunConfigurationResult editRunConfigurations(QWidget *parent, const QString &root,
                                             const launches::Registry &registry, QString selected,
                                             std::optional<launches::Config> add) {
    ConfigurationDialog dialog(parent, root, registry, selected, add);
    dialog.exec();
    return {dialog.saved, dialog.selected()};
}
