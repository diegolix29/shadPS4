// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QRect>
#include <QString>

class QDialog;
struct ShelfTheme;

QString ShelfDialogStyle(const ShelfTheme& theme);

// Turns an existing dialog into a full-page console screen covering `geometry`. Only its looks and
// focus handling change: arrow keys and the D-pad move the focus to the nearest control.
void PrepareShelfDialog(QDialog& dialog, const QString& title, const ShelfTheme& theme,
                        const QRect& geometry);
