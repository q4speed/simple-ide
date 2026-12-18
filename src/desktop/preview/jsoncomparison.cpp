// SPDX-License-Identifier: GPL-3.0-only
#include "common/horizontalscroll.h"
#include "jsoncomparison.h"
#include "jsonfile.h"
#include "latesttask.h"
#include "jsontext.h"
#include "common/theme.h"
#include "layout/layoutstate.h"
#include <QtConcurrent>

namespace previews {
namespace {
using namespace jsonview;
struct Request {
    QString path;
    std::optional<QString> draft;
    Document current;
};
struct Result {
    QString file;
    Document before;
    QVector<Change> changes;
};
class Comparison final : public QAbstractTableModel {
    Document current;
    Result result;
  public:
    explicit Comparison(QObject *owner) : QAbstractTableModel(owner) {}
    void start(Document doc) { current = std::move(doc); install({}); }
    void install(Result value) {
        beginResetModel();
        result = std::move(value);
        endResetModel();
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : result.changes.size();
    }
    int columnCount(const QModelIndex &parent) const override { return parent.isValid() ? 0 : 3; }
    QVariant headerData(int column, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) return {};
        return QStringList{"路径", "所选文件", "当前内容"}.at(column);
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid()) return {};
        const auto [a, b] = result.changes[index.row()];
        if (role == Qt::ForegroundRole)
            return QColor(a < 0 ? theme::diffAdded : b < 0 ? theme::diffRemoved : theme::diffModified);
        if (role != Qt::DisplayRole) return {};
        if (index.column() == 0) return b < 0 ? result.before.path(a) : current.path(b);
        const auto &doc = index.column() == 1 ? result.before : current;
        const int id = index.column() == 1 ? a : b;
        if (id < 0) return QString("—");
        return doc.raw(id).left(2048).replace('\n', ' ');
    }
    QString details(int row) const {
        const auto [a, b] = result.changes[row];
        return QString("所选文件\n") + (a < 0 ? "—" : result.before.formatted(a)) +
               "\n\n当前内容\n" + (b < 0 ? "—" : current.formatted(b));
    }
};
} // namespace

JsonComparison::JsonComparison() {
    setObjectName("jsonComparison");
    setAttribute(Qt::WA_StyledBackground);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status->setAlignment(Qt::AlignCenter);
    layout->addWidget(status, 0, Qt::AlignBottom);
    auto open = new QPushButton("选择文件");
    open->setObjectName("jsonChooseComparison");
    connect(open, &QPushButton::clicked, this, [this] { if (choose) choose(); });
    layout->addWidget(open, 0, Qt::AlignHCenter | Qt::AlignTop);
    auto table = new QTreeView;
    table->setObjectName("jsonDifferences");
    auto model = new Comparison(table);
    table->setModel(model);
    table->setRootIsDecorated(false);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    HorizontalScroll::install(table);
    table->setUniformRowHeights(true);
    table->setProperty("role", "panelMain");
    layoutstate::header(table->header(), "preview.json.compare", {}, 2);
    if (!layoutstate::customized(table->header())) {
        table->setColumnWidth(0, 300);
        table->setColumnWidth(1, 280);
    }
    auto details = new JsonText;
    details->setReadOnly(true);
    details->setAcceptDrops(false);
    auto split = new QSplitter(Qt::Vertical);
    split->addWidget(table);
    split->addWidget(details);
    layoutstate::splitter(split, "preview.json.details", [](const QSplitter &) {
        return QList<int>{3, 2};
    });
    layout->addWidget(split, 1);
    QObject::connect(table->selectionModel(), &QItemSelectionModel::currentChanged, table,
                     [details, model](QModelIndex index) {
        if (index.isValid()) details->setPlainText(model->details(index.row()));
    });
    auto task = new LatestTask<Request, Result>(this, QThreadPool::globalInstance(),
        [](Request request, processes::Cancellation token) {
            Result result;
            result.file = QFileInfo(request.path).fileName();
            auto input = request.draft ? JsonFile{*request.draft, {}} : readJsonFile(request.path);
            if (!input.error.isEmpty()) result.before.error = input.error;
            else result.before = parse(std::move(input.text));
            if (result.before.error.isEmpty() && !token->load())
                result.changes = compare(result.before, request.current);
            return result;
        });
    task->completed = [=](Result result) {
        if (!result.before.error.isEmpty()) {
            status->setText(result.file + " · " + result.before.error + "，请重新选择或拖入文件");
            open->show();
            return;
        }
        const auto file = result.file;
        model->install(std::move(result));
        status->setText(QString("%1 · %2 处差异 · 拖入其他文件可重新对比").arg(file).arg(model->rowCount()));
        split->setVisible(model->rowCount() > 0);
        open->setVisible(!model->rowCount());
        if (model->rowCount()) table->setCurrentIndex(model->index(0, 0));
    };
    cancel = [=] {
        task->invalidate();
        model->start({});
        details->clear();
        split->hide();
        open->show();
        status->setText("从项目树或系统文件管理器拖入 JSON 文件，与当前内容对比");
    };
    load = [=](QString path, std::optional<QString> draft, Document current) {
        model->start(current);
        details->clear();
        split->hide();
        open->hide();
        status->setText("正在对比…");
        task->submit({std::move(path), std::move(draft), std::move(current)});
    };
    reset();
}

void JsonComparison::reset() { cancel(); }
void JsonComparison::highlight(bool active) {
    setStyleSheet(active ? "QWidget#jsonComparison { background:#243b56; }" : "");
}
} // namespace previews
