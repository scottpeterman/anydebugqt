// tests/main.cpp
//
// One binary for all suites: a real QApplication on the offscreen platform,
// and settings redirected to a throwaway directory so a test run never reads
// or writes the user's ~/.config/anydebugqt.
#include <QApplication>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <algorithm>

#include "harness.h"

int main(int argc, char **argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir config;
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    QApplication app(argc, argv);
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, config.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    // Optional filter: run only cases whose name contains argv[1].
    if (argc > 1) {
        const std::string want = argv[1];
        auto &r = harness::registry();
        r.erase(std::remove_if(r.begin(), r.end(),
                               [&](const harness::Case &c) {
                                   return c.name.find(want) == std::string::npos;
                               }),
                r.end());
    }
    return harness::run();
}
