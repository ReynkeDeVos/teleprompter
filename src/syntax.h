#pragma once

#include <QColor>
#include <QHash>

bool hasCodeTheme(const QString &folder);
void applySyntaxColors(QHash<QString, QColor> &colors, const QString &folder, const QString &base,
                       const QString &home, const QString &omarchy);
