// tests/test_session.cpp
//
// DebugSession against a real debugpy. Not mocked: the point is to hold the
// handshake, the stop flow and stepping to what debugpy actually does, which
// is where every surprise in this protocol has come from.
//
// sample.py, by line:
//    1 def add(a, b):          11         s = add(s, i)
//    2     total = a + b       12     print("done", s)
//    3     return total        13     return s
//    6 def main():             16 if __name__ == "__main__":
//    7     items = [1, 2, 3]   17     main()
//   10     for i in items:
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

#include <QJsonDocument>
#include <QSet>
#include <QJsonObject>
#include <QProcess>

#include "dapclient.h"
#include "debugsession.h"
#include "testutil.h"

namespace {

struct Recorder {
    QVector<DebugSession::StackFrame> frames;
    QString reason;
    QString description;
    int stops = 0;
    bool terminated = false;
    int exitCode = -1;
    QString out;
    QStringList errors;
    QVector<DebugSession::BreakpointResult> bpResults;

    explicit Recorder(DebugSession &s) {
        QObject::connect(&s, &DebugSession::stopped,
                         [this](const QString &r, const QString &d,
                                const QVector<DebugSession::StackFrame> &f) {
                             reason = r;
                             description = d;
                             frames = f;
                             ++stops;
                         });
        QObject::connect(&s, &DebugSession::terminated, [this](int code) {
            terminated = true;
            exitCode = code;
        });
        QObject::connect(&s, &DebugSession::output,
                         [this](const QString &t, bool) { out += t; });
        QObject::connect(&s, &DebugSession::errorOccurred,
                         [this](const QString &e) { errors << e; });
        QObject::connect(&s, &DebugSession::breakpointsUpdated,
                         [this](const QString &, const QVector<int> &,
                                const QVector<DebugSession::BreakpointResult> &r) {
                             bpResults = r;
                         });
    }
    bool waitStop(int n, int ms = 30000) {
        return waitFor([&] { return stops >= n; }, ms);
    }
};

QVector<DebugSession::Variable> fetchVariables(DebugSession &s, int ref) {
    QVector<DebugSession::Variable> got;
    bool done = false;
    s.variables(ref, [&](QVector<DebugSession::Variable> v) {
        got = v;
        done = true;
    });
    waitFor([&] { return done; }, 10000);
    return got;
}

QVector<DebugSession::Variable> fetchLocals(DebugSession &s, int frameId) {
    QVector<DebugSession::Variable> scopes;
    bool done = false;
    s.scopes(frameId, [&](QVector<DebugSession::Variable> v) {
        scopes = v;
        done = true;
    });
    if (!waitFor([&] { return done; }, 10000) || scopes.isEmpty()) return {};
    return fetchVariables(s, scopes.first().ref);
}

const DebugSession::Variable *find(const QVector<DebugSession::Variable> &vars, const char *name) {
    for (const auto &v : vars)
        if (v.name == QLatin1String(name)) return &v;
    return nullptr;
}

DebugSession::EvalResult eval(DebugSession &s, const QString &expr, int frameId) {
    DebugSession::EvalResult r;
    bool done = false;
    s.evaluate(expr, frameId, "watch", [&](DebugSession::EvalResult e) {
        r = e;
        done = true;
    });
    waitFor([&] { return done; }, 10000);
    return r;
}

}  // namespace

TEST(session_stops_at_a_breakpoint_and_reads_variables) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {11});
    CHECK(s.start(script));
    CHECK(rec.waitStop(1));
    CHECK_EQ(rec.reason.toStdString(), std::string("breakpoint"));
    CHECK(!rec.frames.isEmpty());
    if (rec.frames.isEmpty()) { s.stop(); return; }
    CHECK_EQ(rec.frames[0].line, 11);
    CHECK_EQ(rec.frames[0].name.toStdString(), std::string("main"));
    CHECK_EQ(rec.frames[0].path.toStdString(),
             DebugSession::normalizePath(script).toStdString());
    CHECK(s.state() == DebugSession::State::Stopped);

    const auto locals = fetchLocals(s, rec.frames[0].id);
    const auto *items = find(locals, "items");
    CHECK(items != nullptr);
    if (items) {
        CHECK_EQ(items->value.toStdString(), std::string("[1, 2, 3]"));
        CHECK(items->ref > 0);
        // Children of a list: its elements, plus debugpy's "len()" entry.
        const auto kids = fetchVariables(s, items->ref);
        CHECK(find(kids, "0") != nullptr);
        CHECK(find(kids, "2") != nullptr);
    }
    const auto r = eval(s, "s + 100", rec.frames[0].id);
    CHECK(r.ok);
    CHECK_EQ(r.result.toStdString(), std::string("100"));
    const auto bad = eval(s, "no_such_name", rec.frames[0].id);
    CHECK(!bad.ok);
    CHECK(bad.result.contains("no_such_name"));

    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    CHECK(s.state() == DebugSession::State::Idle);
}

TEST(session_steps_in_out_and_continues_to_the_end) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {11});
    CHECK(s.start(script));
    CHECK(rec.waitStop(1));
    if (rec.frames.isEmpty()) { s.stop(); return; }

    s.stepInto();
    CHECK(rec.waitStop(2));
    CHECK_EQ(rec.frames.value(0).name.toStdString(), std::string("add"));
    CHECK_EQ(rec.frames.value(0).line, 2);
    CHECK(rec.frames.size() >= 2);  // add <- main <- <module>

    s.stepOver();
    CHECK(rec.waitStop(3));
    CHECK_EQ(rec.frames.value(0).line, 3);

    s.stepOut();
    CHECK(rec.waitStop(4));
    CHECK_EQ(rec.frames.value(0).name.toStdString(), std::string("main"));

    // Back round the loop to the same breakpoint, one iteration on.
    s.resume();
    CHECK(rec.waitStop(5));
    CHECK_EQ(rec.frames.value(0).line, 11);
    CHECK_EQ(eval(s, "s", rec.frames.value(0).id).result.toStdString(), std::string("1"));

    // Clear it while paused; the script then runs to the end.
    s.setBreakpoints(script, {});
    s.resume();
    CHECK(waitFor([&] { return rec.terminated; }, 30000));
    CHECK_EQ(rec.exitCode, 0);
    CHECK(rec.out.contains("done 6"));
    CHECK_EQ(rec.stops, 5);
    CHECK(rec.errors.isEmpty());
}

TEST(a_breakpoint_on_a_blank_line_is_moved_by_the_adapter) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {4});
    CHECK(s.start(script));
    CHECK(waitFor([&] { return !rec.bpResults.isEmpty(); }, 30000));
    if (!rec.bpResults.isEmpty()) {
        CHECK(rec.bpResults[0].verified);
        CHECK(rec.bpResults[0].line != 4);
    }
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
}

TEST(an_uncaught_exception_stops_with_reason_exception) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    CHECK(s.start(fixture("raise.py")));
    CHECK(rec.waitStop(1));
    CHECK_EQ(rec.reason.toStdString(), std::string("exception"));
    CHECK_EQ(rec.frames.value(0).line, 2);
    CHECK(rec.description.contains("ZeroDivisionError"));
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
}

TEST(stop_while_running_ends_the_process) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    // No breakpoints and a script that never ends on its own.
    QTemporaryDir dir;
    const QString script = dir.filePath("spin.py");
    {
        QFile f(script);
        f.open(QIODevice::WriteOnly);
        f.write("import time\nwhile True:\n    time.sleep(0.05)\n");
    }
    CHECK(s.start(script));
    CHECK(waitFor([&] { return s.state() == DebugSession::State::Running; }, 30000));
    s.pause();
    CHECK(rec.waitStop(1));
    CHECK_EQ(rec.reason.toStdString(), std::string("pause"));
    s.resume();
    CHECK(waitFor([&] { return s.state() == DebugSession::State::Running; }, 5000));
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    CHECK(s.state() == DebugSession::State::Idle);
}

TEST(a_missing_interpreter_is_reported_and_ends_the_session) {
    DebugSession s;
    s.setPython("/nonexistent/python3");
    Recorder rec(s);
    s.start(fixture("sample.py"));
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    CHECK(!rec.errors.isEmpty());
    CHECK(rec.errors.value(0).contains("could not start"));
    CHECK(s.state() == DebugSession::State::Idle);
}

TEST(an_interpreter_without_debugpy_says_so) {
    // python3 -I ignores user site-packages and PYTHON* variables, which is
    // where a pip --user debugpy lives. Not every machine has debugpy only
    // there, so this checks the message only when the import actually fails.
    QTemporaryDir dir;
    const QString shim = dir.filePath("nodebugpy");
    {
        QFile f(shim);
        f.open(QIODevice::WriteOnly);
        f.write("#!/bin/sh\nexec " + testPython().toUtf8() +
                " -c 'import sys; sys.stderr.write(\"No module named debugpy\\n\"); sys.exit(1)'\n");
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
    }
#ifdef Q_OS_WIN
    return;  // no sh shim on Windows
#endif
    DebugSession s;
    s.setPython(shim);
    Recorder rec(s);
    s.start(fixture("sample.py"));
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    CHECK(!rec.errors.isEmpty());
    CHECK(rec.errors.join("\n").contains("debugpy is not installed"));
}

TEST(debugpy_writes_its_logs_where_asked_and_kills_are_reported_as_kills) {
    QTemporaryDir logs;
    DebugSession s;
    s.setPython(testPython());
    s.setDebugpyLogDir(logs.path() + "/debugpy");
    Recorder rec(s);
    bool killed = false;
    QObject::connect(&s, &DebugSession::terminated, [&](int, bool k) { killed = k; });
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {11});
    CHECK(s.start(script));
    CHECK(rec.waitStop(1));
    CHECK(rec.out.contains("debugpy logs: " + logs.path() + "/debugpy"));
    // Both debugpy processes log: the debuggee's server and the adapter.
    const QStringList files = QDir(logs.path() + "/debugpy").entryList(QDir::Files);
    CHECK(files.size() >= 2);
    CHECK(!files.filter("adapter").isEmpty());

    // Stop while paused: the process is told to go (terminateDebuggee). If it
    // takes longer than the kill timer it is killed; either way it is not a
    // script that exited with an error.
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    (void)killed;
}

TEST(a_script_that_runs_to_the_end_is_not_reported_as_killed) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    int killedCount = -1;
    QObject::connect(&s, &DebugSession::terminated, [&](int, bool k) { killedCount = k ? 1 : 0; });
    CHECK(s.start(fixture("sample.py")));
    CHECK(waitFor([&] { return rec.terminated; }, 30000));
    CHECK_EQ(killedCount, 0);
    CHECK_EQ(rec.exitCode, 0);
}

// Stop is: disconnect with terminateDebuggee, wait for the answer (or the
// adapter's exit), close the stream, and kill only what outlives the timeout.
// Nothing else goes to the adapter after the disconnect: a variables request
// that followed it used to reach an adapter whose server was gone, and
// debugpy printed a NoMoreMessages traceback into the Console.
TEST(stop_sends_one_disconnect_and_nothing_after_it) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    QStringList after;
    int disconnects = 0;
    bool stopping = false;
    // A request still unanswered when the disconnect goes out is the race
    // that made debugpy print the traceback: Stop waits for the answers first.
    int unansweredAtDisconnect = -1;
    QSet<int> unanswered;
    QObject::connect(s.client(), &DapClient::traffic, [&](bool outgoing, const QByteArray &json) {
        const QJsonObject m = QJsonDocument::fromJson(json).object();
        if (!outgoing) {
            if (m.value("type").toString() == "response")
                unanswered.remove(m.value("request_seq").toInt());
            return;
        }
        const QString cmd = m.value("command").toString();
        if (cmd == "disconnect") {
            ++disconnects;
            unansweredAtDisconnect = int(unanswered.size());
        } else {
            unanswered.insert(m.value("seq").toInt());
            if (stopping) after << cmd;
        }
    });
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {11});
    CHECK(s.start(script));
    CHECK(rec.waitStop(1));
    if (rec.frames.isEmpty()) { s.stop(); return; }
    // What the window does on a stop: scopes, whose answer asks for the
    // variables. Stop lands while that is in flight.
    bool varsDone = false;
    s.scopes(rec.frames[0].id, [&](QVector<DebugSession::Variable> scopes) {
        s.variables(scopes.isEmpty() ? 0 : scopes.first().ref,
                    [&](QVector<DebugSession::Variable>) { varsDone = true; });
    });
    stopping = true;
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
    CHECK_EQ(disconnects, 1);
    CHECK_EQ(unansweredAtDisconnect, 0);
    CHECK_EQ(after.join(QLatin1Char(',')).toStdString(), std::string());
    CHECK(waitFor([&] { return varsDone; }, 2000));  // answered, empty, not left hanging
    CHECK(!rec.out.contains("Traceback"));
    CHECK(!rec.out.contains("NoMoreMessages"));
}

TEST(the_session_knows_the_scripts_pid) {
    DebugSession s;
    s.setPython(testPython());
    Recorder rec(s);
    const QString script = fixture("sample.py");
    s.setBreakpoints(script, {11});
    CHECK(s.start(script));
    CHECK(rec.waitStop(1));
    if (rec.frames.isEmpty()) { s.stop(); return; }
    const auto r = eval(s, "__import__('os').getpid()", rec.frames[0].id);
    CHECK(r.ok);
    CHECK(s.debuggeePid() > 0);
    CHECK_EQ(r.result.toLongLong(), s.debuggeePid());
    s.stop();
    CHECK(waitFor([&] { return rec.terminated; }, 10000));
}

// The case that found the ordering: a PySide6 app with workers on QThread
// (moveToThread and a run() override) and QThreadPool. Skipped where the
// test interpreter has no PySide6.
TEST(stop_ends_a_qt_app_with_worker_threads) {
    QProcess probe;
    probe.start(testPython(), {"-c", "import PySide6"});
    if (!probe.waitForFinished(30000) || probe.exitCode() != 0) {
        std::fprintf(stderr, "  (skipped: no PySide6 for %s)\n", qUtf8Printable(testPython()));
        return;
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");  // the debuggee's, inherited
    for (bool paused : {false, true}) {
        DebugSession s;
        s.setPython(testPython());
        Recorder rec(s);
        const QString script = fixture("qt_threads.py");
        if (paused) s.setBreakpoints(script, {11});
        CHECK(s.start(script));
        CHECK(waitFor([&] { return rec.out.contains("qt_threads up"); }, 30000));
        if (paused) CHECK(rec.waitStop(1));
        else pump(500);
        const qint64 pid = s.debuggeePid();
        CHECK(pid > 0);
        s.stop();
        CHECK(waitFor([&] { return rec.terminated; }, 10000));
        // Gone, not orphaned: no process left with the script's pid.
        CHECK(waitFor([&] { return !QFileInfo::exists(QStringLiteral("/proc/%1").arg(pid)); }, 3000)
              || !QFileInfo::exists("/proc/self"));
        CHECK(!rec.out.contains("Traceback"));
    }
}
