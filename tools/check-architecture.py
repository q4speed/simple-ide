#!/usr/bin/env python3
"""Fast dependency checks for the native core. Run without a configured build."""
from pathlib import Path
import re
import sys
root = Path(__file__).resolve().parents[1]
core_dir = root / "src/core"
desktop_dir = root / "src/desktop"
cmake = (root / "CMakeLists.txt").read_text()
for module in sorted((root / "cmake").glob("*.cmake")):
    cmake += "\n" + module.read_text()
desktop_headers = {path.relative_to(desktop_dir).as_posix() for path in desktop_dir.rglob("*.h")}
allowed = {
    "ide_json_ui": {"ide_json", "ide_layout", "ide_tasks", "Qt6::Widgets"},
    "ide_json": {"Qt6::Core"},
    "ide_review": set(),
    "ide_changelists": {"Qt6::Core"},
    "ide_navigation": {"ide_process", "ide_languages", "Qt6::Core"},
    "ide_extension_state": {"Qt6::Core"},
    "ide_file_tree": {"Qt6::Core"},
    "ide_terminal": {"ide_process", "Qt6::Core", "util"},
    "ide_launch": {"ide_process", "Qt6::Core"},
    "ide_process": {"Qt6::Core"},
    "ide_git_core": {"ide_process", "Qt6::Core"},
    "ide_extensions": {"ide_process", "ide_extension_state", "Qt6::Core"},
    "ide_languages": {"ide_extension_state", "Qt6::Core"},
    "ide_history": {"Qt6::Core", "SQLite3::SQLite3"},
    "ide_documents": {"Qt6::Core"},
    "ide_comparison": {"ide_git_core", "Qt6::Core"},
    "ide_workspace": {"ide_history", "ide_git_core", "Qt6::Core"},
    "ide_workbench": {"Qt6::Widgets", "${CARBON_FRAMEWORK}", "${APPLICATION_SERVICES_FRAMEWORK}"},
    "ide_layout": {"Qt6::Widgets"},
    "ide_tasks": {"Qt6::Concurrent", "ide_process"},
}
# Every new project library needs a classification, including INTERFACE targets.
desktop = {"ide_editor", "ide_projects", "ide_messages", "ide_file_tree_ui", "ide_git_ui",
           "ide_terminal_ui", "ide_image_preview", "ide_project_ui"}
third_party = {"ide_vterm"}


def inventory_errors(source):
    targets = set(re.findall(r"^\s*add_library\s*\(\s*(ide_\w+)", source, re.M | re.I))
    known = set(allowed) | desktop | third_party
    return [f"Unclassified library: {name}" for name in sorted(targets - known)] + [
        f"Missing library: {name}" for name in sorted(known - targets)]


def imports_ui(source):
    for header in re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)', source, re.M):
        if "desktop" in header.split("/") or header in desktop_headers or re.search(r"(?:^|/)(?:QtGui|QtWidgets|Qsci)", header):
            return True
        if re.fullmatch(r"Q(?:Widget|Dialog|MainWindow|Application|Painter|Pixmap|Icon|Color|Font|Label|Menu|Action|Window|PushButton|TreeView|LineEdit|TextEdit|ComboBox|TabWidget|Splitter|Layout)", header, re.I):
            return True
    return False


errors = inventory_errors(cmake)
if not inventory_errors(cmake + "\nadd_library(ide_example src/example.cpp)"):
    errors.append("Architecture self-check failed for an unclassified library")
if not all(imports_ui(f"#include <{h}>") for h in ["QWidget", "QPainter", "QtWidgets/QDialog", "editor/editor.h"]):
    errors.append("Architecture self-check failed for GUI headers")
for target, permitted in allowed.items():
    actual = set()
    for body in re.findall(r"target_link_libraries\(\s*" + target + r"\s+([^)]*)\)", cmake):
        actual.update(token for token in body.split() if token not in {"PUBLIC", "PRIVATE", "INTERFACE"})
    if actual != permitted:
        errors.append(f"{target}: expected {sorted(permitted)}, found {sorted(actual)}")
for folder in (core_dir, desktop_dir):
    if not folder.is_dir():
        errors.append(f"Missing source tree: {folder.relative_to(root)}")
for file in (root / "src").rglob("*.cpp"):
    path = file.relative_to(root).as_posix()
    if not path.startswith(("src/core/", "src/desktop/")):
        errors.append(f"Source outside core or desktop: {path}")
    if path not in cmake:
        errors.append(f"Source missing from CMake: {path}")
for file in core_dir.rglob("*"):
    if file.suffix not in {".h", ".cpp"}:
        continue
    text = file.read_text()
    if imports_ui(text):
        errors.append(f"Core imports UI: {file.relative_to(root)}")
    if "sqlite3.h" in text and file.parent.name != "history":
        errors.append(f"SQLite escaped history repository: {file.relative_to(root)}")
if "--smoke-test" in (desktop_dir / "main.cpp").read_text():
    errors.append("Development test switches leaked into production startup")
# Interactive questions share cancellation, button labels and text formatting.
for file in desktop_dir.rglob("*"):
    if file.suffix not in {".cpp", ".h"} or file.name == "dialogui.h":
        continue
    if re.search(r"QMessageBox::(?:question|information|warning|critical)\s*\(|QMessageBox::Question\b|QInputDialog::get|\bQDialogButtonBox\b", file.read_text()):
        errors.append(f"Use dialogui.h for dialog layouts and actions: {file.relative_to(root)}")
# Every adjustable split is registered once with the shared layout service.
for file in desktop_dir.rglob("*.cpp"):
    source = file.read_text()
    created = len(re.findall(r"new\s+QSplitter\b", source))
    registered = len(re.findall(r"layoutstate::splitter\s*\(", source))
    if created != registered:
        errors.append(f"Unmanaged split layout: {file.relative_to(root)} ({created} created, {registered} registered)")
if errors:
    print("\n".join(errors), file=sys.stderr)
    sys.exit(1)
print("Architecture dependency boundaries passed")
