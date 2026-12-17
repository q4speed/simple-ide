// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "workbench.h"
#include "common/appearance.h"
#include "common/shortcuts.h"
#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#include <ApplicationServices/ApplicationServices.h>
#endif
namespace {
#ifdef Q_OS_MACOS
// Limit the system hotkey request to the search field, keeping accessibility shortcuts available.
class SearchHotKeyScope final : public QObject {
    void *token = nullptr;
    void restore() {
        if (token) {
            PopSymbolicHotKeyMode(token);
            token = nullptr;
        }
    }
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::FocusIn && !token)
            token = PushSymbolicHotKeyMode(kHIHotKeyModeAllDisabledExceptUniversalAccess);
        if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide)
            restore();
        return false;
    }
  public:
    explicit SearchHotKeyScope(QWidget *field) { field->installEventFilter(this); }
    ~SearchHotKeyScope() override { restore(); }
};
#endif

class WorkbenchStyle : public QProxyStyle {
  public:
    WorkbenchStyle() : QProxyStyle("Fusion") {}
    void drawPrimitive(PrimitiveElement element, const QStyleOption *opt, QPainter *p,
                       const QWidget *w = nullptr) const override {
        if (element == PE_IndicatorCheckBox) {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            auto rect = QRectF(opt->rect).adjusted(1.5, 1.5, -1.5, -1.5);
            bool checked = opt->state & State_On;
            p->setPen(QPen(QColor(checked ? "#8db2e4" : "#627185"), 1));
            p->setBrush(QColor(checked ? "#5b85bc" : "#171c22"));
            p->drawRoundedRect(rect, 3, 3);
            if (checked) {
                p->setPen(QPen(Qt::white, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p->drawPolyline(QPolygonF{QPointF(rect.left() + 3, rect.center().y()),
                                          QPointF(rect.center().x() - 1, rect.bottom() - 3),
                                          QPointF(rect.right() - 2, rect.top() + 3)});
            }
            p->restore();
            return;
        }
        if (element != PE_IndicatorTabClose) {
            QProxyStyle::drawPrimitive(element, opt, p, w);
            return;
        }
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        auto c = QRectF(opt->rect).center();
        bool hover = opt->state & State_MouseOver;
        if (hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor("#40474f"));
            p->drawRoundedRect(QRectF(c.x() - 8, c.y() - 8, 16, 16), 4, 4);
        }
        p->setPen(QPen(QColor(hover ? "#eef0f2" : "#9aa3ad"), 1.45, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(c - QPointF(3, 3), c + QPointF(3, 3));
        p->drawLine(c + QPointF(3, -3), c + QPointF(-3, 3));
        p->restore();
    }
};
} // namespace
void workbench::applyStyle(QApplication &app) {
    menuhelp::install(app);
    app.setStyle(new WorkbenchStyle);
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
}
void workbench::settings(QWidget *parent, SettingsPage page, std::function<void(int)> applyFont) {
    QDialog dlg(parent);
    dlg.setWindowTitle("设置");
    dlg.resize(800, 590);
    dlg.setMinimumWidth(680);
    QVBoxLayout layout(&dlg);
    dialogui::arrange(&layout);
    QWidget content;
    QHBoxLayout contentLayout(&content);
    contentLayout.setContentsMargins(0, 0, 0, 0);
    contentLayout.setSpacing(0);
    QListWidget navigation;
    navigation.setProperty("role", "settingsNav");
    navigation.setFixedWidth(148);
    navigation.addItems({"外观", page.title, "快捷键"});
    for (int i = 0; i < navigation.count(); ++i)
        navigation.item(i)->setSizeHint(QSize(120, 40));
    contentLayout.addWidget(&navigation);
    QTabWidget pages;
    pages.tabBar()->hide();
    contentLayout.addWidget(&pages, 1);
    layout.addWidget(&content, 1);
    QObject::connect(&navigation, &QListWidget::currentRowChanged, &pages, &QTabWidget::setCurrentIndex);
    navigation.setCurrentRow(0);
    QWidget appearancePage, extraPage, shortcutPage;
    pages.addTab(&appearancePage, "外观");
    pages.addTab(&extraPage, page.title);
    pages.addTab(&shortcutPage, "快捷键");
    QVBoxLayout shortcutLayout(&shortcutPage);
    shortcutLayout.setContentsMargins(theme::pagePadding, theme::pagePadding, theme::pagePadding,
                                      theme::pagePadding);
    shortcuts::SettingsEditor shortcutEditor(parent);
    shortcutLayout.addWidget(&shortcutEditor);
#ifdef Q_OS_MACOS
    SearchHotKeyScope capture(shortcutEditor.keyFilter());
    auto hint = new QLabel("系统占用组合键时，可点击 ⌘ 再单按 L 搜索 ⌘L。");
    hint->setWordWrap(true);
    auto access = new QToolButton;
    access->setText("允许辅助功能…");
    access->setToolTip("可选。允许 IDE 在按键搜索期间请求暂停系统快捷键。");
    auto help = new QHBoxLayout;
    help->addWidget(hint, 1);
    help->addWidget(access);
    shortcutLayout.addLayout(help);
    auto refreshAccess = [access] { access->setVisible(!AXIsProcessTrusted()); };
    refreshAccess();
    QObject::connect(qApp, &QApplication::applicationStateChanged, access, refreshAccess);
    QObject::connect(access, &QToolButton::clicked, access, [] {
        const void *keys[] = {kAXTrustedCheckOptionPrompt};
        const void *values[] = {kCFBooleanTrue};
        auto options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                          &kCFTypeDictionaryValueCallBacks);
        AXIsProcessTrustedWithOptions(options);
        CFRelease(options);
    });
#endif
    QFormLayout visual(&appearancePage);
    auto configureForm = [](QFormLayout &form) {
        form.setContentsMargins(theme::pagePadding, theme::pagePadding, theme::pagePadding,
                                theme::pagePadding);
        form.setVerticalSpacing(14);
        form.setHorizontalSpacing(18);
        form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form.setFormAlignment(Qt::AlignTop);
        form.setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    };
    configureForm(visual);
    QLabel visualTitle("字体与编辑器");
    visualTitle.setProperty("role", "heading");
    visual.addRow(&visualTitle);
    QComboBox uiFont, codeFont;
    uiFont.setObjectName("uiFont");
    codeFont.setObjectName("codeFont");
    auto populate = [](QComboBox &box, const QString &key, bool code) {
        box.setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box.setMinimumContentsLength(20);
        box.addItem("系统默认", QString{});
        auto families = QFontDatabase::families();
        if (code)
            std::stable_sort(families.begin(), families.end(), [](const QString &a, const QString &b) {
                return QFontDatabase::isFixedPitch(a) > QFontDatabase::isFixedPitch(b);
            });
        for (auto family : families)
            box.addItem(family, family);
        auto selected = box.findData(QSettings().value(key).toString());
        box.setCurrentIndex(qMax(0, selected));
        box.setToolTip(code ? "本机已安装字体，等宽字体优先排列" : "本机已安装字体");
    };
    populate(uiFont, "appearance/uiFamily", false);
    populate(codeFont, "appearance/codeFamily", true);
    visual.addRow("界面字体", &uiFont);
    visual.addRow("代码与终端字体", &codeFont);
    QSpinBox size;
    size.setRange(10, 32);
    size.setSuffix(" pt");
    size.setValue(appearance::points());
    visual.addRow("界面与代码字号", &size);
    QDoubleSpinBox lineSpacing;
    lineSpacing.setObjectName("lineSpacing");
    lineSpacing.setRange(1.0, 2.0);
    lineSpacing.setDecimals(2);
    lineSpacing.setSingleStep(0.05);
    lineSpacing.setSuffix(" 倍");
    lineSpacing.setValue(appearance::lineSpacing());
    visual.addRow("代码行距", &lineSpacing);
    QFrame previewBox;
    previewBox.setProperty("role", "preview");
    QLabel preview("界面预览  文件 · 搜索 · Settings");
    preview.setWordWrap(true);
    QTextEdit codePreview;
    codePreview.setObjectName("codeFontPreview");
    codePreview.setReadOnly(true);
    codePreview.setFrameShape(QFrame::NoFrame);
    codePreview.setFixedHeight(100);
    codePreview.setPlainText("const value = 42;\n// 中文注释：行距预览\nconsole.log(value);");
    QVBoxLayout previewLayout(&previewBox);
    previewLayout.setContentsMargins(12, 10, 12, 10);
    previewLayout.setSpacing(8);
    previewLayout.addWidget(&preview);
    previewLayout.addWidget(&codePreview);
    visual.addRow(&previewBox);
    auto updatePreview = [&] {
        auto ui = appearance::systemUiFont();
        if (!uiFont.currentData().toString().isEmpty())
            ui.setFamily(uiFont.currentData().toString());
        ui.setPointSize(size.value());
        preview.setFont(ui);
        auto code = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if (!codeFont.currentData().toString().isEmpty())
            code.setFamily(codeFont.currentData().toString());
        code.setPointSize(size.value());
        codePreview.setFont(code);
        auto cursor = codePreview.textCursor();
        cursor.select(QTextCursor::Document);
        QTextBlockFormat block;
        block.setLineHeight(lineSpacing.value() * 100, QTextBlockFormat::ProportionalHeight);
        cursor.mergeBlockFormat(block);
    };
    QObject::connect(&uiFont, &QComboBox::currentIndexChanged, &dlg, updatePreview);
    QObject::connect(&codeFont, &QComboBox::currentIndexChanged, &dlg, updatePreview);
    QObject::connect(&size, &QSpinBox::valueChanged, &dlg, updatePreview);
    QObject::connect(&lineSpacing, &QDoubleSpinBox::valueChanged, &dlg, updatePreview);
    updatePreview();
    QSpinBox indent;
    indent.setRange(1, 12);
    indent.setValue(QSettings().value("editor/tabWidth", 4).toInt());
    visual.addRow("Tab 宽度（空格）", &indent);
    QCheckBox wrap("自动换行");
    wrap.setChecked(QSettings().value("editor/wrap", false).toBool());
    visual.addRow("长行显示", &wrap);
    QFormLayout form(&extraPage);
    configureForm(form);
    auto savePage = page.build(form);
    auto buttons = dialogui::actions(dlg, &layout, "保存");
    QObject::connect(buttons.primary, &QPushButton::clicked, &dlg, [&] {
        if (!shortcutEditor.resolvePendingConflicts())
            return;
        auto shortcutError = shortcutEditor.validationError();
        if (!shortcutError.isEmpty()) {
            dialogui::notice(&dlg, "快捷键冲突", shortcutError);
            return;
        }
        if (!savePage())
            return;
        shortcutEditor.save();
        QSettings().setValue("editor/lineSpacing", lineSpacing.value());
        QSettings().setValue("editor/tabWidth", indent.value());
        QSettings().setValue("editor/wrap", wrap.isChecked());
        QSettings().setValue("appearance/uiFamily", uiFont.currentData().toString());
        QSettings().setValue("appearance/codeFamily", codeFont.currentData().toString());
        applyFont(size.value());
        dlg.accept();
    });
    dlg.exec();
}
