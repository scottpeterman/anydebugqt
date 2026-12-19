// tests/venvutil.h
//
// Helpers shared by the cases that need a project venv of their own
// (test_tools.cpp, test_library.cpp) or a settings.json of their own.
#pragma once

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>

#include "testutil.h"

namespace {

// A venv with no pip, no debugpy, no jedi-language-server, and one module of
// its own.
struct BareVenv {
    QTemporaryDir dir;
    QString python;
    QString sitePackages;
    bool ok = false;
    BareVenv() {
        QString base = qEnvironmentVariable("PYBENCHIDE_TARGET_PYTHON");
        if (base.isEmpty()) base = testPython();
        QProcess mk;
        mk.start(base, {"-m", "venv", "--without-pip", dir.path()});
        if (!mk.waitForFinished(60000) || mk.exitCode() != 0) return;
#ifdef Q_OS_WIN
        python = dir.filePath("Scripts/python.exe");
#else
        python = dir.filePath("bin/python");
#endif
        QProcess q;
        q.start(python, {"-c", "import sysconfig; print(sysconfig.get_paths()['purelib'])"});
        if (!q.waitForFinished(30000) || q.exitCode() != 0) return;
        sitePackages = QString::fromUtf8(q.readAllStandardOutput()).trimmed();
        QFile f(sitePackages + "/marker_pkg.py");
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write("WHERE = 'project venv'\n\n\ndef here():\n    return WHERE\n");
        ok = true;
    }
    // The venv's view of a module, asked of the venv's own Python.
    bool canImport(const char *module) const {
        QProcess p;
        p.start(python, {"-c", QStringLiteral("import %1").arg(QLatin1String(module))});
        return p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    }
};

// settings.json with tools.python set, built as JSON rather than pasted into
// a string: a Windows path pasted raw loses every backslash to JSON escaping
// ("C:\\hostedtoolcache\\..." read back as "C:hostedtoolcache...").
inline QByteArray toolsJson(const QString &python) {
    return QJsonDocument(QJsonObject{{"tools", QJsonObject{{"python", python}}}}).toJson();
}

// One settings file per case, as in test_settings.cpp.
struct SettingsFile {
    QTemporaryDir dir;
    QString path = dir.filePath("pybenchide/settings.json");
    QByteArray oldEnv = qgetenv("PYBENCHIDE_SETTINGS");
    QFont oldFont = QApplication::font();
    SettingsFile() { qputenv("PYBENCHIDE_SETTINGS", path.toUtf8()); }
    ~SettingsFile() {
        qputenv("PYBENCHIDE_SETTINGS", oldEnv);
        QApplication::setFont(oldFont);
    }
    void write(const QByteArray &json) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(json);
    }
    QByteArray read() const {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
};

}  // namespace
