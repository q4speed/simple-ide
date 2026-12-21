// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

namespace theme {
// Shared tokens for surfaces and controls. Syntax and version-status colours are independent.
inline constexpr auto canvas = "#171c22";
inline constexpr auto surface = "#20252c";
inline constexpr auto content = "#1c2229";
inline constexpr auto gutter = "#11161c";
inline constexpr auto raised = "#292f38";
inline constexpr auto border = "#38414d";
inline constexpr auto text = "#e0e5ec";
inline constexpr auto muted = "#939eab";
inline constexpr auto accent = "#7199cf";
namespace markdown {
inline constexpr auto codeBackground = "#2e3136";
inline constexpr auto text = "#c3c7cf";
inline constexpr auto heading = "#cdd1d9";
inline constexpr auto border = "#2b3037";
}
inline constexpr auto gitIgnored = "#caa171";
inline constexpr auto diffModified = "#719fe4";
inline constexpr auto diffAdded = "#73ba87";
inline constexpr auto diffRemoved = "#92989f";
inline constexpr auto diffModifiedBackground = "#263d54";
inline constexpr auto diffAddedBackground = "#253c30";
inline constexpr auto diffRemovedBackground = "#30353b";
inline constexpr int diffMarkerWidth = 6;
inline constexpr int diffBarWidth = 4;
inline constexpr int diffBarRadius = 2;
inline constexpr int diffBarInset = 2;
inline constexpr int tableCellPadding = 10;
inline constexpr int radius = 5;
inline constexpr int controlHeight = 30;
inline constexpr int spacing = 8;
inline constexpr int tooltipPaddingY = 1;
inline constexpr int tooltipPaddingX = 4;
inline constexpr int pagePadding = 24;

inline QPalette palette() {
    QPalette p;
    p.setColor(QPalette::Window,QColor(surface));p.setColor(QPalette::WindowText,QColor(text));
    p.setColor(QPalette::Base,QColor(canvas));p.setColor(QPalette::AlternateBase,QColor(raised));
    p.setColor(QPalette::Text,QColor(text));p.setColor(QPalette::Button,QColor(raised));p.setColor(QPalette::ButtonText,QColor(text));
    p.setColor(QPalette::Highlight,QColor("#365777"));p.setColor(QPalette::HighlightedText,QColor("#ffffff"));
    p.setColor(QPalette::PlaceholderText,QColor(muted));
    p.setColor(QPalette::Disabled,QPalette::Text,QColor("#687584"));
    p.setColor(QPalette::Disabled,QPalette::ButtonText,QColor("#687584"));
    return p;
}
inline QColor gitFileColor(char status){
    return QColor(status=='?'?"#d99086":status=='A'?"#8fd0a1":status=='D'?"#f18c90":status=='M'?"#80baff":"#e5e9ef");
}
inline QString stylesheet() {
    QString css = R"(
QDialog { background:@surface; }
QFrame[role="changeReview"]{background:@surface;border:1px solid @border;border-radius:5px;}
QLabel { color:@text; }
QLabel[role="dialogQuestion"] { font-weight:600; padding:0; }
QLabel[role="dialogEffect"] { color:@muted; padding:0; }
QLabel[role="heading"] { font-weight:600; padding-bottom:8px; }
QLabel[role="muted"] { color:@muted; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QKeySequenceEdit {
    background:@canvas; color:@text; border:1px solid @border;
    border-radius:@radiuspx; min-height:@heightpx; padding:0 9px;
    selection-background-color:#38587c; placeholder-text-color:@muted;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QKeySequenceEdit:focus { border-color:@accent; }
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { color:#687584; background:@surface; }
QKeySequenceEdit QLineEdit { border:0; padding:0; }
QKeySequenceEdit[role="shortcutBinding"] { border:0; padding:0; background:transparent; }
QKeySequenceEdit[role="shortcutBinding"] QLineEdit {
    background:@canvas; color:@text; border:1px solid @border;
    border-radius:@radiuspx; padding:0 9px; min-height:@heightpx;
}
QKeySequenceEdit[role="shortcutBinding"] QLineEdit:focus { border-color:@accent; }
QHeaderView::section { background:@surface; color:@muted; border:0; border-bottom:1px solid @border; padding:6px 8px; }
QComboBox { padding-right:28px; }
QComboBox::drop-down { border:0; width:26px; }
QComboBox::down-arrow { image:url(:/icons/controls/chevron-down.svg); width:12px; height:12px; }
QSpinBox, QDoubleSpinBox { padding-right:24px; }
QSpinBox::up-button, QDoubleSpinBox::up-button { subcontrol-origin:border; subcontrol-position:top right; width:22px; height:16px; border:0; background:transparent; }
QSpinBox::down-button, QDoubleSpinBox::down-button { subcontrol-origin:border; subcontrol-position:bottom right; width:22px; height:16px; border:0; background:transparent; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image:url(:/icons/controls/chevron-up.svg); width:12px; height:12px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image:url(:/icons/controls/chevron-down.svg); width:12px; height:12px; }
QComboBox QAbstractItemView { background:@raised; border:1px solid @border; padding:4px; selection-background-color:#35485f; outline:0; }
QAbstractItemView { outline:0; }
QAbstractItemView::item { padding-top:2px; padding-bottom:2px; }
QAbstractItemView::item:selected { background:#30445e; }
QAbstractItemView::item:hover:!selected { background:#252f3b; }
QPushButton {
    color:@text; background:@raised; border:1px solid @border; border-radius:@radiuspx;
    min-height:@heightpx; min-width:64px; padding:0 14px;
}
QPushButton:hover { background:#333c48; border-color:#566475; }
QPushButton:focus { border-color:@accent; }
QPushButton[primary="true"] { background:#375d8d; border-color:#5277a6; color:#f1f5fb; }
QPushButton[primary="true"]:hover { background:#436d9f; }
QPushButton:disabled { color:#697584; background:#252b33; border-color:#303843; }
QToolButton { color:@muted; border:0; border-radius:4px; padding:4px 6px; background:transparent; }
QToolButton:hover { color:@text; background:#333e4b; }
QToolButton:checked { background:#365b92; color:#f3f6fb; }
QToolButton:disabled { color:#56616e; }
QToolButton[role="shellSelector"]::menu-indicator { image:none; width:0px; }
QToolButton:focus { border:1px solid @accent; }
QCheckBox { spacing:8px; min-height:@heightpx; }
QScrollBar:vertical { background:@canvas; width:10px; margin:0; }
QScrollBar:horizontal { background:@canvas; height:10px; margin:0; }
QScrollBar::handle:vertical { background:#404b59; min-height:28px; border:2px solid @canvas; border-radius:4px; }
QScrollBar::handle:horizontal { background:#404b59; min-width:28px; border:2px solid @canvas; border-radius:4px; }
QScrollBar::handle:hover { background:#667587; }
QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; border:0; }
QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
QMenu { background:@surface; color:@text; border:1px solid @border; padding:5px; }
QMenu::item { padding:6px 24px 6px 12px; border-radius:3px; }
QMenu::item:selected { background:#354b65; }
QMenu::item:disabled { color:#687584; }
QMenu::separator { height:1px; background:@border; margin:5px; }
QToolTip {
    background:@raised; color:@text; border:1px solid @border;
    border-radius:@radiuspx; padding:@tipYpx @tipXpx; margin:0; font-size:@tipFontpt;
}
QSplitter[role="workspaceSplit"] { background:@gutter; }
QSplitter[role="workspaceSplit"]::handle { background:@gutter; }
QSplitter[role="workspaceSplit"]::handle:hover { background:@border; }
QSplitter[role="panelSplit"]::handle { background:@canvas; }
QSplitter[role="panelSplit"]::handle:hover { background:@border; }
QWidget[role="toolPanel"] { background:@canvas; border:0; border-radius:7px; }
QTreeView[role="panelView"] { background:@canvas; border:0; }
QTreeView[role="panelMain"] { background:@content; border:0; border-radius:4px; }
QTreeView[role="panelMain"]::item { padding:2px @cellPadpx; }
QTreeView[role="panelView"] QHeaderView::section { background:@canvas; border:0; padding:7px 8px; }
QTreeView[role="panelMain"] QHeaderView::section { background:@content; border:0; padding:7px @headingPadpx; }
QTabWidget::pane { border:0; }
QTabBar::tab { border:0; padding:6px 9px; background:@surface; color:@muted; }
QTabBar::tab:selected { background:@canvas; color:@text; }
QTabBar::tab:!selected:hover { background:@raised; }
QTabWidget[role="toolPanelTabs"]::pane { border:0; }
QTabBar[role="toolPanelTabs"] { background:@canvas; }
QTabBar[role="toolPanelTabs"]::tab { background:@canvas; margin:0 3px 5px 0; padding:5px 10px; border-radius:4px; }
QTabBar[role="toolPanelTabs"]::tab:selected { background:@raised; color:@text; }
QTabBar[role="toolPanelTabs"]::tab:!selected:hover { background:@surface; }

QTabBar[role="projects"] { background:@surface; border-bottom:1px solid @border; }
QTabBar[role="projects"]::tab { min-width:100px; padding:7px 12px; margin:3px 2px 0; border-radius:5px; }
QTabBar[role="projects"]::tab:selected { background:@raised; color:@text; border-bottom:2px solid @accent; }
QToolBar { spacing:6px; border:0; padding:4px; }
QToolButton[role="commitPrimary"] { background:#375d8d; color:#f1f5fb; border:1px solid #5277a6; border-radius:5px; min-height:32px; padding:0 38px 0 16px; }
QToolButton[role="commitPrimary"]:hover { background:#436d9f; }
QToolButton[role="commitPrimary"]:disabled { background:#252b33; color:#697584; border-color:#303843; }
QToolButton[role="commitPrimary"]::menu-button { border-left:1px solid #5277a6; width:26px; }
QToolButton[role="commitPrimary"]::menu-arrow { image:url(:/icons/controls/chevron-down.svg); width:12px; height:12px; }
QToolBar[role="projectHeader"] { background:@surface; border:0; border-bottom:1px solid @border; padding:3px 8px; spacing:12px; }
QToolButton[role="projectTitle"] { color:@text; font-weight:600; padding:3px 22px 3px 10px; }
QToolButton[role="projectTitle"]::menu-indicator { image:url(:/icons/controls/chevron-down.svg); width:12px; height:12px; subcontrol-origin:padding; subcontrol-position:right center; right:4px; }
QToolBar[role="activity"] { background:#1b2026; border-right:1px solid #353b43; padding:2px; }
QToolBar[role="activity"] QToolButton { padding:7px 6px; }
QPushButton:enabled:pressed, QToolButton:enabled:pressed {
    margin:1px; background:#425773; color:#f5f8fc; border-color:#607ea2;
}
QPushButton[primary="true"]:enabled:pressed, QToolButton[role="commitPrimary"]:enabled:pressed,
QToolButton:checked:enabled:pressed {
    background:#264774; border-color:#7199cf;
}
QProgressBar { border:0; background:#2a333f; border-radius:3px; }
QProgressBar::chunk { background:#5b85bc; border-radius:3px; }
QDockWidget::title { background:@surface; padding:6px 10px; border-bottom:1px solid @border; }
QStatusBar { background:@surface; border-top:1px solid #323943; }
QStatusBar::item { border:0; }
QListWidget[role="settingsNav"] { background:#1b2026; border:0; border-right:1px solid @border; padding:16px 8px; }
QListWidget[role="settingsNav"]::item { padding:9px 12px; border-radius:4px; }
QFrame[role="preview"] { background:@canvas; border:1px solid @border; border-radius:@radiuspx; }
QFrame[role="preview"] QLabel { background:transparent; }
)";
    // Item delegates add the style's focus-frame text inset after QSS padding;
    // headers do not. Compensate so both text origins align across platform styles.
    int textInset = (qApp ? qApp->style()->pixelMetric(QStyle::PM_FocusFrameHMargin) : 2) + 1;
    css.replace("@cellPad", QString::number(tableCellPadding));
    css.replace("@headingPad", QString::number(tableCellPadding + textInset));
    css.replace("@surface", surface).replace("@canvas", canvas).replace("@raised", raised);
    css.replace("@gutter", gutter).replace("@content", content);
    css.replace("@border", border).replace("@text", text).replace("@muted", muted).replace("@accent", accent);
    css.replace("@tipFont",QString::number(qBound(10,QSettings().value("appearance/fontPoints",15).toInt(),32)));
    css.replace("@tipY",QString::number(tooltipPaddingY)).replace("@tipX",QString::number(tooltipPaddingX));
    css.replace("@radius", QString::number(radius)).replace("@height", QString::number(controlHeight));
    return css;
}
}
