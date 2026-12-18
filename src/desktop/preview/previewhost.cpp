// SPDX-License-Identifier: GPL-3.0-only
#include "previewhost.h"
#include "editor/markdownpreview.h"
#include "layout/layoutstate.h"

namespace previews {
namespace {
struct Provider {
    QString id;
    QStringList extensions;
    TextPreview *(*create)();
};
const Provider *providerFor(const QString &path) {
    static const Provider providers[] = {
        {"markdown", {"md", "markdown", "mdown"}, []() -> TextPreview * { return new MarkdownPane; }},
    };
    const auto ext = QFileInfo(path).suffix().toLower();
    for (const auto &provider : providers)
        if (provider.extensions.contains(ext))
            return &provider;
    return nullptr;
}
} // namespace

Host::Host() : source(new QWidget) {
    auto row = new QVBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    source->setObjectName("previewSource");
    row->addWidget(source);
    timer.setSingleShot(true);
    timer.setInterval(180);
    connect(&timer, &QTimer::timeout, this, &Host::refresh);
}

void Host::bind(const QString &file) {
    timer.stop();
    path = file;
    const auto provider = providerFor(path);
    const QString next = provider ? provider->id : QString{};
    if (next != id) {
        if (split) {
            source->setParent(this);
            viewer = nullptr;
            delete split;
            split = nullptr;
        }
        id = next;
        if (!provider) {
            layout()->addWidget(source);
            source->show();
            mode = 0;
            return;
        }
        viewer = provider->create();
        viewer->openLocal = [this](QString target) { if (openLocal) openLocal(target); };
        viewer->scrolled = [this] { if (requestSync) requestSync(false); };
        viewer->reveal = [this](int line, int column) { if (reveal) reveal(line, column); };
        split = new QSplitter;
        split->setChildrenCollapsible(false);
        split->addWidget(source);
        split->addWidget(viewer);
        layout()->addWidget(split);
        layoutstate::splitter(split, "editor." + id, [](const QSplitter &) { return QList<int>{1, 1}; });
    }
    if (viewer) {
        dirty = true;
        viewer->invalidate();
        setMode(QSettings().value("editor/" + id + "Mode", 2).toInt(), false);
    }
}

void Host::setMode(int value, bool remember) {
    if (!viewer) return;
    mode = qBound(0, value, 2);
    if (remember) QSettings().setValue("editor/" + id + "Mode", mode);
    source->setVisible(mode != 1);
    viewer->setVisible(mode != 0);
    refresh();
    if (mode == 2 && requestSync) requestSync(true);
}

void Host::changed() {
    if (!viewer) return;
    dirty = true;
    viewer->invalidate();
    if (mode) timer.start();
}

void Host::refresh() {
    if (!viewer || !mode || !dirty) return;
    timer.stop();
    viewer->render(path, read());
    dirty = false;
    if (mode == 2 && requestSync) requestSync(true);
}

void Host::applyFont() {
    if (viewer) viewer->applyFont();
}
bool Host::focusSearch() {
    auto focus = QApplication::focusWidget();
    if (!viewer || !mode || (mode == 2 && (!focus || !viewer->isAncestorOf(focus)))) return false;
    return viewer->focusSearch();
}
void Host::syncFromSource(double line) {
    if (mode == 2 && viewer && !dirty) viewer->scrollFromSource(line);
}
std::optional<double> Host::sourceLine() {
    if (mode == 2 && viewer && !dirty) return viewer->sourceLine();
    return {};
}
} // namespace previews
