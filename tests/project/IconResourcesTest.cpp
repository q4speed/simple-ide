// SPDX-License-Identifier: GPL-3.0-only
#include "common/treeappearance.h"

namespace {
bool visible(const QIcon &icon) {
    for (int scale : {1, 2}) {
        const auto image = icon.pixmap(QSize(18, 18), scale).toImage().convertToFormat(QImage::Format_ARGB32);
        if (image.size() != QSize(18, 18) * scale) return false;
        QImage empty(image.size(), image.format());
        empty.fill(Qt::transparent);
        if (image == empty) return false;
    }
    return true;
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    for (int i = 0; i < static_cast<int>(Activity::Count); ++i)
        if (!visible(activityIcon(static_cast<Activity>(i)))) {
            qCritical() << "Missing activity icon" << i;
            return 1;
        }
    if (!visible(projectIcon("file.vue", false))) return 2;
    for (auto path : {":/icons/controls/chevron-up.svg", ":/icons/controls/chevron-down.svg",
                      ":/icons/controls/minimize.svg"})
        if (!visible(QIcon(path))) return 3;
    return 0;
}
