#!/usr/bin/env python3
"""Fast dependency checks for the native core. Run without a configured build."""
from pathlib import Path
import re
import sys
root = Path(__file__).resolve().parents[1]
cmake = (root / "CMakeLists.txt").read_text()
allowed = {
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
    "ide_layout": {"Qt6::Widgets"},
    "ide_tasks": {"Qt6::Concurrent", "ide_process"},
}
errors = []
for target, permitted in allowed.items():
    actual = set()
    for body in re.findall(r"target_link_libraries\(\s*" + target + r"\s+([^)]*)\)", cmake):
        actual.update(token for token in body.split() if token not in {"PUBLIC", "PRIVATE", "INTERFACE"})
    if actual != permitted:
        errors.append(f"{target}: expected {sorted(permitted)}, found {sorted(actual)}")
for file in (root / "src").rglob("*"):
    if file.suffix not in {".h", ".cpp"}:
        continue
    text = file.read_text()
    if re.search(r"#include\s*[<\"][^>\"]*(?:QtWidgets|QtGui|Qsci|apps/desktop)", text):
        errors.append(f"Core imports UI: {file.relative_to(root)}")
    if "sqlite3.h" in text and file.parent.name != "history":
        errors.append(f"SQLite escaped history repository: {file.relative_to(root)}")
if "--smoke-test" in (root / "apps/desktop/main.cpp").read_text():
    errors.append("Development test switches leaked into production startup")
# Every adjustable split is registered once with the shared layout service.
for file in (root / "apps/desktop").glob("*.cpp"):
    source = file.read_text()
    created = len(re.findall(r"new\s+QSplitter\b", source))
    registered = len(re.findall(r"layoutstate::splitter\s*\(", source))
    if created != registered:
        errors.append(f"Unmanaged split layout: {file.relative_to(root)} ({created} created, {registered} registered)")
if errors:
    print("\n".join(errors), file=sys.stderr)
    sys.exit(1)
print("Architecture dependency boundaries passed")
