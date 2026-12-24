// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>

namespace previews {
class TextPreview;
int yamlPointerLine(const QString &text, const QString &pointer);
bool isOpenApiYaml(const QString &text);
TextPreview *createOpenApiPreview();
} // namespace previews
