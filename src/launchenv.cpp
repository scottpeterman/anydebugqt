// src/launchenv.cpp
#include "launchenv.h"

#include <QByteArray>
#include <QtGlobal>

namespace launchenv {

QStringList launcherVariables() {
    return {QStringLiteral("LD_LIBRARY_PATH"), QStringLiteral("QT_PLUGIN_PATH"),
            QStringLiteral("QT_QPA_PLATFORM")};
}

QStringList restoreOuterEnvironment() {
    if (qEnvironmentVariableIsEmpty("PYBENCHIDE_LAUNCHER")) return {};
    QStringList done;
    for (const QString &name : launcherVariables()) {
        const QByteArray var = name.toLatin1();
        const QByteArray outer = "PYBENCHIDE_OUTER_" + var;
        if (qEnvironmentVariableIsSet(outer.constData()))
            qputenv(var.constData(), qgetenv(outer.constData()));
        else
            qunsetenv(var.constData());
        qunsetenv(outer.constData());
        done << name;
    }
    qunsetenv("PYBENCHIDE_LAUNCHER");
    return done;
}

}  // namespace launchenv
