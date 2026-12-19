// src/launchenv.h
//
// The packaged Linux tree starts pybenchide through a launcher script
// (scripts/bundle-linux.sh) that sets LD_LIBRARY_PATH, QT_PLUGIN_PATH and
// QT_QPA_PLATFORM so the binary finds the Qt shipped beside it. Those are for
// pybenchide alone. Left in place, every program it starts inherits them --
// a script run or debugged, a terminal tab, the language server -- and a
// script with its own Qt (PySide6, PyQt6) then loads pybenchide's instead:
//
//   ImportError: .../dist/pybenchide/lib/libQt6DBus.so.6: undefined symbol:
//   _ZN14QObjectPrivateC2E16QtPrivate_6_10_2, version Qt_6_PRIVATE_API
//
// So the launcher also records what the three were before it touched them
// (PYBENCHIDE_OUTER_<NAME>, absent when the variable was unset) and marks the
// start with PYBENCHIDE_LAUNCHER=1, and main() calls restoreOuterEnvironment()
// once Qt is up. That is late enough: the dynamic loader read LD_LIBRARY_PATH
// when the process started and keeps that search list for later dlopen()s,
// Qt has already chosen its platform plugin, and its plugin paths are cached
// (main() asks for them first). From then on the process's environment is the
// desktop's again, and every child gets that.
//
// Started any other way (a development build, the macOS bundle, Windows),
// PYBENCHIDE_LAUNCHER is not set and nothing is changed.
#pragma once

#include <QStringList>

namespace launchenv {

// The variables the launcher sets and gives back.
QStringList launcherVariables();

// Puts back what the launcher replaced, and removes its own markers. Returns
// the names it restored or unset; empty when not started by the launcher.
QStringList restoreOuterEnvironment();

}  // namespace launchenv
