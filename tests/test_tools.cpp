// tests/test_tools.cpp
//
// The tools interpreter (settings.json tools.python): debugpy and
// jedi-language-server run from it, the script runs under the project's
// interpreter, and the project's venv has neither installed.
//
// Each case makes a bare venv (--without-pip, so nothing from the test
// interpreter's site-packages is visible in it) and drops marker_pkg.py into
// its site-packages: a module only that venv has. testPython() is the tools
// interpreter. ANYDEBUG_TARGET_PYTHON, when set, is the Python the bare venv
// is made from, to run the script under a different version than the tools.
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>

#include <ostream>

#include "appsettings.h"
#include "debugsession.h"
#include "lspclient.h"
#include "mainwindow.h"
#include "terminaltab.h"
#include "testutil.h"

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

// A venv with no pip, no debugpy, no jedi-language-server, and one module of
// its own.
struct BareVenv {
    QTemporaryDir dir;
    QString python;
    QString sitePackages;
    bool ok = false;
    BareVenv() {
        QString base = qEnvironmentVariable("ANYDEBUG_TARGET_PYTHON");
        if (base.isEmpty()) base = testPython();
        QProcess mk;
        mk.start(base, {"-m", "venv", "--without-pip", dir.path()});
        if (!mk.waitForFinished(60000) || mk.exitCode() != 0) return;
        python = dir.filePath("bin/python");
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

// A script that needs the venv's marker_pkg. Line 3 is the breakpoint.
QString writeScript(const QString &dir) {
    const QString path = dir + "/uses_marker.py";
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write("import sys\nimport marker_pkg\nvalue = marker_pkg.here()\nprint('got', value)\n");
    return path;
}

struct Run {
    QVector<DebugSession::StackFrame> frames;
    int stops = 0;
    bool terminated = false;
    int exitCode = -1;
    QString out;
    QStringList errors;
    explicit Run(DebugSession &s) {
        QObject::connect(&s, &DebugSession::stopped,
                         [this](const QString &, const QString &,
                                const QVector<DebugSession::StackFrame> &f) {
                             frames = f;
                             ++stops;
                         });
        QObject::connect(&s, &DebugSession::terminated, [this](int code) {
            terminated = true;
            exitCode = code;
        });
        QObject::connect(&s, &DebugSession::output, [this](const QString &t, bool) { out += t; });
        QObject::connect(&s, &DebugSession::errorOccurred, [this](const QString &e) { errors << e; });
    }
};

QString eval(DebugSession &s, const QString &expr, int frameId) {
    QString got;
    bool done = false;
    s.evaluate(expr, frameId, "repl", [&](DebugSession::EvalResult r) {
        got = r.ok ? r.result : QStringLiteral("<error> ") + r.result;
        done = true;
    });
    waitFor([&] { return done; }, 10000);
    return got;
}

QString unquote(QString v) {
    if (v.size() >= 2 && (v.startsWith('\'') || v.startsWith('"'))) v = v.mid(1, v.size() - 2);
    return v;
}

// One settings file per case, as in test_settings.cpp.
struct SettingsFile {
    QTemporaryDir dir;
    QString path = dir.filePath("anydebug/settings.json");
    QByteArray oldEnv = qgetenv("ANYDEBUG_SETTINGS");
    QFont oldFont = QApplication::font();
    SettingsFile() { qputenv("ANYDEBUG_SETTINGS", path.toUtf8()); }
    ~SettingsFile() {
        qputenv("ANYDEBUG_SETTINGS", oldEnv);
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

QByteArray toolsJson(const QString &python) {
    return QStringLiteral("{\"tools\": {\"python\": \"%1\"}}").arg(python).toUtf8();
}

MainWindow *makeWindow() {
    qputenv("SHELL", "/bin/sh");
    auto *w = new MainWindow();
    w->resize(1280, 820);
    w->show();
    return w;
}

QString interpreterOf(const QString &venvPython) {
    // What sys.executable reports: the venv's path, not the symlink target.
    return QFileInfo(venvPython).absoluteFilePath();
}

}  // namespace

TEST(tools_python_is_read_from_settings_json) {
    SettingsFile sf;
    AppSettings s;
    CHECK(s.load());
    CHECK(sf.read().contains("\"tools\""));  // in the defaults, to be found
    CHECK(s.toolsPython().isEmpty());
    sf.write(toolsJson("~/.anydebug/tools/bin/python"));
    CHECK(s.load());
    CHECK_EQ(s.toolsPython(), QDir::homePath() + "/.anydebug/tools/bin/python");
    sf.write("{\"tools\": {\"python\": 3}}");
    QString err;
    CHECK(!s.load(&err));
    CHECK(err.contains("tools.python"));
    // A failed load keeps what was in force.
    CHECK_EQ(s.toolsPython(), QDir::homePath() + "/.anydebug/tools/bin/python");
    sf.write("{\"fonts\": {}}");  // a file from before tools existed
    CHECK(s.load());
    CHECK(s.toolsPython().isEmpty());
}

TEST(a_project_python_without_debugpy_is_reported_without_tools) {
    BareVenv v;
    CHECK(v.ok);
    if (!v.ok) return;
    CHECK(!v.canImport("debugpy"));
    DebugSession s;
    s.setPython(v.python);
    Run run(s);
    QTemporaryDir dir;
    s.start(writeScript(dir.path()));
    CHECK(waitFor([&] { return run.terminated; }, 30000));
    CHECK(run.errors.join('\n').contains("debugpy is not installed for " + v.python));
}

TEST(the_tools_python_debugs_a_project_venv_without_debugpy) {
    BareVenv v;
    CHECK(v.ok);
    if (!v.ok) return;
    CHECK(!v.canImport("debugpy"));
    DebugSession s;
    s.setPython(v.python);
    s.setToolsPython(testPython());
    Run run(s);
    QTemporaryDir dir;
    const QString script = writeScript(dir.path());
    s.setBreakpoints(script, {3});
    CHECK(s.start(script));
    CHECK(waitFor([&] { return run.stops >= 1; }, 30000));
    if (run.frames.isEmpty()) { s.stop(); return; }
    CHECK_EQ(run.frames[0].line, 3);
    const int f = run.frames[0].id;
    // The script runs under the venv, sees the venv's own module, and has
    // none of the tools interpreter's site-packages on its path.
    CHECK_EQ(unquote(eval(s, "sys.executable", f)), interpreterOf(v.python));
    CHECK_EQ(unquote(eval(s, "marker_pkg.WHERE", f)), QStringLiteral("project venv"));
    CHECK_EQ(eval(s, "any('site-packages' in p and not p.startswith(sys.prefix) for p in sys.path)", f),
             QStringLiteral("False"));
    CHECK(run.out.contains("[anydebugqt] python: " + v.python));
    CHECK(run.out.contains("[anydebugqt] debugpy from: "));
    s.resume();
    CHECK(waitFor([&] { return run.terminated; }, 30000));
    CHECK(run.out.contains("got project venv"));
    CHECK_EQ(run.exitCode, 0);
}

TEST(the_tools_language_server_reads_the_project_venv) {
    BareVenv v;
    CHECK(v.ok);
    if (!v.ok) return;
    CHECK(!v.canImport("jedi_language_server"));
    QTemporaryDir root;
    const QString script = writeScript(root.path());
    LspClient c;
    c.start(DebugSession::interpreterPath(testPython()), root.path(), v.python);
    CHECK(waitFor([&] { return c.state() == LspClient::State::Ready; }, 60000));
    if (c.state() != LspClient::State::Ready) {
        std::fprintf(stderr, "lsp: %s\n", qUtf8Printable(c.lastError()));
        return;
    }
    CHECK_EQ(c.environment(), v.python);
    QFile f(script);
    f.open(QIODevice::ReadOnly);
    const QString uri = LspClient::uriForPath(script);
    c.notify("textDocument/didOpen",
             QJsonObject{{"textDocument", QJsonObject{{"uri", uri},
                                                      {"languageId", "python"},
                                                      {"version", 1},
                                                      {"text", QString::fromUtf8(f.readAll())}}}});
    QString target;
    bool done = false;
    // On "here" in "marker_pkg.here()", line 3 (0-based 2), column 19.
    c.request("textDocument/definition",
              QJsonObject{{"textDocument", QJsonObject{{"uri", uri}}},
                          {"position", QJsonObject{{"line", 2}, {"character", 19}}}},
              [&](const QJsonValue &result, const QJsonObject &) {
                  const QJsonArray a = result.isArray() ? result.toArray() : QJsonArray{result};
                  if (!a.isEmpty()) target = LspClient::pathForUri(a.first().toObject().value("uri").toString());
                  done = true;
              });
    CHECK(waitFor([&] { return done; }, 20000));
    CHECK_EQ(QFileInfo(target).canonicalFilePath(),
             QFileInfo(v.sitePackages + "/marker_pkg.py").canonicalFilePath());
    c.stop();
    waitFor([&] { return c.state() == LspClient::State::Stopped; }, 5000);
}

TEST(the_window_uses_tools_python_from_settings_json) {
    BareVenv v;
    CHECK(v.ok);
    if (!v.ok) return;
    SettingsFile sf;
    QTemporaryDir root;
    const QString script = writeScript(root.path());
    auto *w = makeWindow();
    if (!w->openProject(root.path())) { CHECK(false); delete w; return; }
    w->pythonField()->setText(v.python);
    Q_EMIT w->pythonField()->editingFinished();
    w->openPath(script);
    // No tools yet: the venv has no language server.
    CHECK(waitFor([&] { return w->languageService()->state() == LspClient::State::Failed; }, 30000));

    // Saving tools.python restarts the server under it, reading the venv.
    sf.write(toolsJson(testPython()));
    LspClient *c = w->languageService()->client();
    CHECK(waitFor([&] { return w->languageService()->isReady(); }, 60000));
    CHECK_EQ(c->python(), DebugSession::interpreterPath(testPython()));
    CHECK_EQ(c->environment(), v.python);
    CHECK(w->findChild<QLabel *>("languageServerStatus")->toolTip().contains("for " + v.python));

    // And a run in a terminal tab: debugpy's launcher, from the tools
    // install, started under the venv's Python.
    QAction *inTerm = w->findChild<QAction *>("runInTerminal");
    inTerm->setChecked(true);
    w->findChild<QAction *>("start")->trigger();
    CHECK(waitFor([&] {
        TerminalTab *t = w->runTerminal();
        return t && t->text().contains("got project venv");
    }, 30000));
    CHECK(waitFor([&] { return !w->session()->isActive(); }, 20000));
    CHECK(w->consoleView()->toPlainText().contains("exited with code 0"));
    CHECK(w->consoleView()->toPlainText().contains("debugpy from: "));
    inTerm->setChecked(false);
    w->stopDebugging();
    delete w;
}

TEST(a_missing_project_interpreter_is_reported_under_tools) {
    QTemporaryDir root;
    LspClient c;
    const QString missing = root.filePath("no-venv/bin/python");
    c.start(DebugSession::interpreterPath(testPython()), root.path(), missing);
    CHECK(c.state() == LspClient::State::Failed);
    CHECK(c.lastError().contains(missing));
}
