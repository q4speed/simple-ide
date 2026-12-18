// SPDX-License-Identifier: GPL-3.0-only
#include "common/theme.h"
#include <QTest>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    QWidget host;
    QHBoxLayout row(&host);
    QPushButton regular("取消"), primary("确认");
    primary.setProperty("primary", true);
    QToolButton tool, checked, commit;
    tool.setIcon(app.style()->standardIcon(QStyle::SP_ArrowBack));
    checked.setText("树形");
    checked.setCheckable(true);
    checked.setChecked(true);
    commit.setProperty("role", "commitPrimary");
    commit.setText("提交");
    const QList<QAbstractButton *> buttons{&regular, &primary, &tool, &checked, &commit};
    for (auto button : buttons) {
        button->setFocusPolicy(Qt::NoFocus);
        row.addWidget(button);
    }
    host.show();
    QCoreApplication::processEvents();
    for (auto button : buttons) {
        const auto before = button->geometry();
        const auto normal = button->grab().toImage();
        QTest::mousePress(button, Qt::LeftButton);
        const auto pressed = button->grab().toImage();
        if (!button->isDown() || button->geometry() != before || normal == pressed)
            qFatal("Missing feedback or layout shift for %s", qPrintable(button->text()));
        QTest::mouseRelease(button, Qt::LeftButton);
        if (button->isDown() || button->geometry() != before || button->grab().toImage() == pressed)
            qFatal("Press state retained for %s", qPrintable(button->text()));
    }
}
