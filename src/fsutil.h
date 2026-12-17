// src/fsutil.h
//
// Two helpers taken from anyfileqt (same author, GPLv3):
// naturalCompare() from core/src/naming.cpp and revealInFileManager() from
// app/platform/platform.cpp.
#pragma once

#include <QString>

namespace fsutil {

// Explorer's ordering (StrCmpLogicalW): runs of digits compare as numbers, so
// file2 sorts before file10; everything else compares case-insensitively and
// locale-aware. <0, 0, >0 like strcmp. Not QCollator numeric mode, which the
// C locale (LANG unset: tests, services) silently ignores.
int naturalCompare(const QString &a, const QString &b);

// Shows path selected in Finder, Explorer, or the desktop's file manager.
bool revealInFileManager(const QString &path);
QString fileManagerName();  // "Finder", "Explorer", "Files"

}  // namespace fsutil
