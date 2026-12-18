// tests/test_imported.cpp
//
// A project's second file, the way examples/test_scripts lays it out: the
// script that is run imports helpers.py, and the project's venv/ sits in the
// project root. debugpy comes from the tools interpreter.
//
//   main.py                                helpers.py
//   1 from helpers import work             1 def work(n):
//   2 x = work(2)                          2     doubled = n * 2
//   3 print("result", x)                   3     return doubled + 1
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMouseEvent>
#include <QToolBar>
#include <QToolButton>
#include <QProcess>
#include <QTemporaryDir>

#include "mainwindow.h"
#include "testutil.h"
#include "venvutil.h"

using acedqt::EditorWidget;
using LM = acedqt::EditorWidget::LineMarker;

namespace {

struct ImportRun {
    SettingsFile settings;
    QTemporaryDir root;
    QString dir, script, helpers;
    MainWindow *w = nullptr;
    EditorWidget *main = nullptr, *help = nullptr;
    bool ok = false;

    explicit ImportRun(bool inTerminal = false) {
        dir = QDir(root.path()).canonicalPath();
        script = dir + "/main.py";
        helpers = dir + "/helpers.py";
        put(script, "from helpers import work\nx = work(2)\nprint(\"result\", x)\n");
        put(helpers, "def work(n):\n    doubled = n * 2\n    return doubled + 1\n");
        QProcess mk;
        mk.start(testPython(), {"-m", "venv", "--without-pip", dir + "/venv"});
        if (!mk.waitForFinished(60000) || mk.exitCode() != 0) return;
        settings.write(QStringLiteral("{\"tools\": {\"python\": \"%1\"}}").arg(testPython()).toUtf8());
        qputenv("SHELL", "/bin/sh");
        w = new MainWindow();
        w->resize(1280, 820);
        w->show();
        if (!w->openProject(dir)) return;
        if (QAction *t = action("runInTerminal")) t->setChecked(inTerminal);
        help = w->openPath(helpers);
        main = w->openPath(script);  // main.py in front: it is what Start runs
        ok = main && help;
    }
    ~ImportRun() {
        if (!w) return;
        if (QAction *t = action("runInTerminal")) t->setChecked(false);
        w->stopDebugging();
        waitFor([&] { return !w->session()->isActive(); }, 10000);
        delete w;
    }
    static void put(const QString &path, const QByteArray &data) {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) f.write(data);
    }
    QAction *action(const char *name) const { return w->findChild<QAction *>(name); }
    bool paused() const { return w->session()->state() == DebugSession::State::Stopped; }
    bool stoppedAt(EditorWidget *ed, int row) const {
        if (!ed || !paused()) return false;
        const auto rows = ed->lineMarkerRows(LM::ExecutionPoint);
        return std::find(rows.begin(), rows.end(), row) != rows.end();
    }
};

}  // namespace

TEST(imported_breakpoint_hits_in_the_second_file) {
    ImportRun run;
    CHECK(run.ok);
    if (!run.ok) return;
    run.w->toggleBreakpoint(run.help, 1);
    run.action("start")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.help, 1); }, 30000));
    CHECK(run.w->currentEditor() == run.help);
}

TEST(imported_step_into_opens_the_second_file) {
    ImportRun run;
    CHECK(run.ok);
    if (!run.ok) return;
    run.w->toggleBreakpoint(run.main, 1);
    run.action("start")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.main, 1); }, 30000));
    run.action("stepInto")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.help, 1); }, 15000));
    CHECK(run.w->currentEditor() == run.help);
}

TEST(imported_breakpoint_hits_when_run_in_terminal) {
    ImportRun run(true);
    CHECK(run.ok);
    if (!run.ok) return;
    run.w->toggleBreakpoint(run.help, 1);
    run.action("start")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.help, 1); }, 30000));
}

TEST(imported_step_into_when_run_in_terminal) {
    ImportRun run(true);
    CHECK(run.ok);
    if (!run.ok) return;
    run.w->toggleBreakpoint(run.main, 1);
    run.action("start")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.main, 1); }, 30000));
    run.action("stepInto")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.help, 1); }, 15000));
}


TEST(imported_step_into_from_the_toolbar_button) {
    ImportRun run;
    CHECK(run.ok);
    if (!run.ok) return;
    run.w->toggleBreakpoint(run.main, 1);
    run.action("start")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.main, 1); }, 30000));
    auto *tb = run.w->findChild<QToolBar *>("debugToolbar");
    auto *btn = qobject_cast<QToolButton *>(tb->widgetForAction(run.action("stepInto")));
    CHECK(btn != nullptr);
    if (!btn) return;
    const QPoint c = btn->rect().center();
    QMouseEvent press(QEvent::MouseButtonPress, c, btn->mapToGlobal(c), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, c, btn->mapToGlobal(c), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(btn, &press);
    QApplication::sendEvent(btn, &release);
    CHECK(waitFor([&] { return run.stoppedAt(run.help, 1); }, 15000));
}
