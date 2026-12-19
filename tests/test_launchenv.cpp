// tests/test_launchenv.cpp
//
// The packaged Linux launcher's environment given back: what it replaced is
// restored, what was unset is unset again, its markers go, and a program
// started afterwards inherits the desktop's values, not the bundled tree's.
// A start without the launcher changes nothing.
#include <QProcess>
#include <QStandardPaths>

#include <ostream>

#include "launchenv.h"
#include "testutil.h"

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

// Saves and puts back every variable a case touches.
struct EnvGuard {
    QStringList names;
    QHash<QString, QByteArray> values;
    QSet<QString> wasSet;
    EnvGuard() {
        names = launchenv::launcherVariables();
        names << "PYBENCHIDE_LAUNCHER";
        for (const QString &n : launchenv::launcherVariables()) names << "PYBENCHIDE_OUTER_" + n;
        for (const QString &n : names) {
            if (qEnvironmentVariableIsSet(n.toLatin1().constData())) {
                wasSet.insert(n);
                values.insert(n, qgetenv(n.toLatin1().constData()));
            }
        }
    }
    ~EnvGuard() {
        for (const QString &n : names) {
            if (wasSet.contains(n)) qputenv(n.toLatin1().constData(), values.value(n));
            else qunsetenv(n.toLatin1().constData());
        }
    }
};

// What the launcher does, for a desktop where LD_LIBRARY_PATH was set,
// QT_PLUGIN_PATH was not, and QT_QPA_PLATFORM was set to something.
void launch(const QString &tree) {
    qputenv("LD_LIBRARY_PATH", "/opt/desktop/lib");
    qunsetenv("QT_PLUGIN_PATH");
    qputenv("QT_QPA_PLATFORM", "xcb");
    qputenv("PYBENCHIDE_LAUNCHER", "1");
    qputenv("PYBENCHIDE_OUTER_LD_LIBRARY_PATH", "/opt/desktop/lib");
    qputenv("PYBENCHIDE_OUTER_QT_QPA_PLATFORM", "xcb");
    qputenv("LD_LIBRARY_PATH", (tree + "/lib:/opt/desktop/lib").toUtf8());
    qputenv("QT_PLUGIN_PATH", (tree + "/plugins").toUtf8());
    qputenv("QT_QPA_PLATFORM", "wayland;xcb");
}

}  // namespace

TEST(launchenv_restores_what_the_launcher_replaced) {
    EnvGuard g;
    launch("/home/me/dist/pybenchide/bin/..");
    const QStringList done = launchenv::restoreOuterEnvironment();
    CHECK_EQ(done.join(','), QString("LD_LIBRARY_PATH,QT_PLUGIN_PATH,QT_QPA_PLATFORM"));
    CHECK_EQ(qEnvironmentVariable("LD_LIBRARY_PATH"), QString("/opt/desktop/lib"));
    CHECK(!qEnvironmentVariableIsSet("QT_PLUGIN_PATH"));  // unset before: unset again
    CHECK_EQ(qEnvironmentVariable("QT_QPA_PLATFORM"), QString("xcb"));
    CHECK(!qEnvironmentVariableIsSet("PYBENCHIDE_LAUNCHER"));
    CHECK(!qEnvironmentVariableIsSet("PYBENCHIDE_OUTER_LD_LIBRARY_PATH"));
    CHECK(launchenv::restoreOuterEnvironment().isEmpty());  // once only
}

// Not on Windows: there an empty value removes the variable (_putenv("X=")),
// so "set but empty" does not exist to keep. The launcher is Linux-only anyway.
#ifndef Q_OS_WIN
TEST(launchenv_an_empty_outer_value_stays_empty_not_unset) {
    EnvGuard g;
    qputenv("PYBENCHIDE_LAUNCHER", "1");
    qputenv("PYBENCHIDE_OUTER_LD_LIBRARY_PATH", "");
    qputenv("LD_LIBRARY_PATH", "/tree/lib:");
    launchenv::restoreOuterEnvironment();
    CHECK(qEnvironmentVariableIsSet("LD_LIBRARY_PATH"));
    CHECK(qEnvironmentVariable("LD_LIBRARY_PATH").isEmpty());
}
#endif

TEST(launchenv_without_the_launcher_nothing_changes) {
    EnvGuard g;
    qunsetenv("PYBENCHIDE_LAUNCHER");
    qputenv("LD_LIBRARY_PATH", "/mine/lib");
    qputenv("QT_PLUGIN_PATH", "/mine/plugins");
    CHECK(launchenv::restoreOuterEnvironment().isEmpty());
    CHECK_EQ(qEnvironmentVariable("LD_LIBRARY_PATH"), QString("/mine/lib"));
    CHECK_EQ(qEnvironmentVariable("QT_PLUGIN_PATH"), QString("/mine/plugins"));
}

#ifndef Q_OS_WIN
TEST(launchenv_a_program_started_afterwards_sees_the_desktops_values) {
    EnvGuard g;
    launch("/home/me/dist/pybenchide/bin/..");
    launchenv::restoreOuterEnvironment();
    // As RunProcess and DebugSession build a run's environment.
    QProcess p;
    p.setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    p.start("/bin/sh", {"-c", "echo \"$LD_LIBRARY_PATH|${QT_PLUGIN_PATH-unset}\""});
    CHECK(p.waitForFinished(10000));
    CHECK_EQ(QString::fromUtf8(p.readAllStandardOutput()).trimmed(),
             QString("/opt/desktop/lib|unset"));
}
#endif
