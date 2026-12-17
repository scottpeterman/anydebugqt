// src/appearance.h
//
// View > Appearance: System, Light or Dark. Not themes -- one light and one
// dark look, and the desktop's own when following the system.
//
// Taken from anyeditqt's app/theme.{h,cpp} (same author, GPLv3), for the same
// reasons it gives there:
//
// WHY A HAND-BUILT QPALETTE AND NOT QStyleHints::setColorScheme(). That call
// arrived in Qt 6.8. The sandbox builds against 6.4, the Mac runs 6.10, and a
// code path that only compiles on one of them only gets tested on one of them.
// A QPalette is the same on every version back to 6.2.
//
// WHY FUSION FOR AN EXPLICIT CHOICE. The macOS and Windows native styles paint
// much of their chrome from the system appearance and ignore the application
// palette, so "dark" on a light desktop comes out half dark. Fusion honours the
// palette everywhere. System changes neither the style nor the palette, so the
// native look is kept for anyone who leaves it on System.
#pragma once

#include <QPalette>
#include <QString>

class QApplication;

namespace appearance {

enum class Mode { System, Light, Dark };

QString toString(Mode m);
Mode fromString(const QString &s);

// Saved in the app's QSettings; System by default.
Mode saved();
void save(Mode m);

// Applies m to the application and returns whether the result is dark, which
// is what the editor's colours are then chosen by.
bool apply(QApplication *app, Mode m);

// What the desktop is using: QStyleHints::colorScheme() on Qt 6.5+, else (or
// when that says Unknown) the lightness of the application's window colour.
bool systemIsDark();

QPalette darkPalette();
QPalette lightPalette();

}  // namespace appearance
