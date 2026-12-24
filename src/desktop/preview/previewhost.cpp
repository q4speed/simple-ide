// SPDX-License-Identifier: GPL-3.0-only
#include "previewhost.h"
#include "svgpreview.h"
#include "openapipreview.h"
#include "editor/markdownpreview.h"
#include "layout/layoutstate.h"

namespace previews {
namespace {
struct Provider {
    QString id;
    QStringList extensions;
    TextPreview *(*create)();
    bool (*accepts)(const QString &) = nullptr;
};
const Provider *providerFor(const QString &path) {
    static const Provider providers[] = {
        {"openapi", {"yml", "yaml"}, createOpenApiPreview, isOpenApiYaml},
        {"svg", {"svg"}, createSvgPreview},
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
    auto provider = providerFor(path);
    if (provider && provider->accepts && (!read || !provider->accepts(read()))) provider = nullptr;
    const QString next = provider ? provider->id : QString{};
    if (next != id) {
        if (viewer && viewer->sourceLinks() && updateLinks) updateLinks({});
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
        viewer->activateLink = [this](int line) { activateLink(line); };
        viewer->jumpToLine = [this](int line) { if (!dirty && jumpToLine) jumpToLine(line); };
        viewer->openLocal = [this](QString target) { if (openLocal) openLocal(target); };
        viewer->scrolled = [this] { if (requestSync) requestSync(false); };
        split = new QSplitter;
        split->setChildrenCollapsible(false);
        split->addWidget(source);
        split->addWidget(viewer);
        layout()->addWidget(split);
        layoutstate::splitter(split, "editor." + id, [](const QSplitter &) { return QList<int>{1, 1}; });
    }
    if (viewer) {
        dirty = true;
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

void Host::activateLink(int sourceLine) {
    if (dirty || !viewer || !viewer->sourceLinks()) return;
    const auto &links = *viewer->sourceLinks();
    if (!links.contains(sourceLine)) return;
    const auto link = links.value(sourceLine);
    if (!link.relativePath.isEmpty()) {
        if (openReference) openReference(link.relativePath, link.pointer);
    } else if (jumpToLine) {
        jumpToLine(link.targetLine);
    }
}

void Host::changed() {
    if (!viewer) return;
    dirty = true;
    if (mode || viewer->sourceLinks()) timer.start();
}

void Host::refresh() {
    if (!viewer || (!mode && !viewer->sourceLinks()) || !dirty) return;
    timer.stop();
    viewer->render(path, read());
    if (auto links = viewer->sourceLinks(); links && updateLinks) updateLinks(*links);
    dirty = false;
    if (mode == 2 && requestSync) requestSync(true);
}

void Host::applyFont() {
    if (viewer) viewer->applyFont();
}
void Host::syncFromSource(double line) {
    if (mode == 2 && viewer && !dirty) viewer->scrollFromSource(line);
}
std::optional<double> Host::sourceLine() {
    if (mode == 2 && viewer && !dirty) return viewer->sourceLine();
    return {};
}
} // namespace previews
