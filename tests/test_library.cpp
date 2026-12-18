// tests/test_library.cpp
//
// Stepping into library code. libmod.py sits in a bare venv's site-packages,
// the project's script calls it, and the tools interpreter runs debugpy:
//
//   main.py                     libmod.py (site-packages)
//   1 import libmod             1 def work(n):
//   2 x = libmod.work(2)        2     doubled = n * 2
//   3 print("result", x)        3     return doubled + 1
//
// With Step Into Library Code off (justMyCode), Step Into on line 2 goes to
// line 3. With it on, it goes into libmod.py, which opens read-only behind
// the library bar, its frame greyed in the Call Stack.
#include <QAction>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QTemporaryDir>

#include <ostream>

#include "mainwindow.h"
#include "recents.h"
#include "testutil.h"
#include "venvutil.h"

using acedqt::EditorWidget;
using LM = acedqt::EditorWidget::LineMarker;

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

constexpr int kLibraryRole = Qt::UserRole + 8;  // as in mainwindow.cpp

struct LibraryRun {
    BareVenv venv;
    SettingsFile settings;
    QTemporaryDir root;
    QString script, libmod;
    MainWindow *w = nullptr;
    EditorWidget *main = nullptr;
    bool ok = false;

    explicit LibraryRun(bool stepIntoLibraries) {
        if (!venv.ok) return;
        libmod = venv.sitePackages + "/libmod.py";
        put(libmod, "def work(n):\n    doubled = n * 2\n    return doubled + 1\n");
        script = QDir(root.path()).canonicalPath() + "/main.py";
        put(script, "import libmod\nx = libmod.work(2)\nprint(\"result\", x)\n");
        settings.write(QStringLiteral("{\"tools\": {\"python\": \"%1\"}}").arg(testPython()).toUtf8());
        qputenv("SHELL", "/bin/sh");
        w = new MainWindow();
        w->resize(1280, 820);
        w->show();
        if (!w->openProject(root.path())) return;
        w->pythonField()->setText(venv.python);
        Q_EMIT w->pythonField()->editingFinished();
        action("stepIntoLibraries")->setChecked(stepIntoLibraries);
        main = w->openPath(script);
        if (!main) return;
        w->toggleBreakpoint(main, 1);
        action("start")->trigger();
        ok = waitFor([&] { return paused() && main->lineMarkerRows(LM::ExecutionPoint).size() == 1; },
                     30000);
    }
    ~LibraryRun() {
        if (!w) return;
        action("stepIntoLibraries")->setChecked(false);  // QSettings: not left on for later cases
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

TEST(library_paths_are_site_packages_or_outside_the_project) {
    QTemporaryDir root;
    QDir(root.path()).mkpath(".venv/lib/python3.12/site-packages/pkg");
    const QString r = QDir(root.path()).canonicalPath();
    auto *w = new MainWindow();
    if (!w->openProject(r)) { CHECK(false); delete w; return; }
    CHECK(!w->isLibraryPath(r + "/main.py"));
    CHECK(!w->isLibraryPath(r + "/sub/dir/tool.py"));
    CHECK(w->isLibraryPath(r + "/.venv/lib/python3.12/site-packages/pkg/mod.py"));
    CHECK(w->isLibraryPath("/usr/lib/python3/dist-packages/apt/cache.py"));
    CHECK(w->isLibraryPath("/usr/lib/python3.12/json/__init__.py"));
    delete w;
}

TEST(step_into_stays_in_user_code_by_default) {
    LibraryRun run(false);
    CHECK(run.ok);
    if (!run.ok) return;
    run.action("stepInto")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.main, 2); }, 15000));
    CHECK(run.w->editorForPath(run.libmod) == nullptr);
    CHECK(!run.w->libraryBar()->isVisible());
}

TEST(step_into_library_code_opens_it_read_only_behind_the_bar) {
    LibraryRun run(true);
    CHECK(run.ok);
    if (!run.ok) return;
    run.action("stepInto")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.w->editorForPath(run.libmod), 1); }, 15000));
    EditorWidget *lib = run.w->editorForPath(run.libmod);
    if (!lib) return;

    // Read-only, flagged, and the bar says where we are.
    CHECK(lib->isReadOnly());
    CHECK(run.w->isLibraryEditor(lib));
    CHECK(run.w->currentEditor() == lib);
    CHECK(run.w->libraryBar()->isVisible());
    CHECK(run.w->libraryBar()->findChild<QLabel *>("libraryBarText")->text().contains("libmod.py"));
    // ANYDEBUG_SHOT=/tmp/shot writes /tmp/shot-library.png: paused in libmod.
    const QString shot = qEnvironmentVariable("ANYDEBUG_SHOT");
    if (!shot.isEmpty()) {
        pump(300);
        run.w->grab().save(shot + "-library.png");
    }
    const QString before = lib->text();
    QKeyEvent k(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, "x");
    QCoreApplication::sendEvent(lib, &k);
    CHECK_EQ(lib->text(), before);
    CHECK(!recents::files().contains(run.w->pathOf(lib)));

    // The library frame is greyed, the user's is not.
    QListWidget *stack = run.w->stackView();
    CHECK(stack->count() >= 2);
    if (stack->count() >= 2) {
        CHECK(stack->item(0)->data(kLibraryRole).toBool());
        CHECK(!stack->item(1)->data(kLibraryRole).toBool());
    }

    // Back out to main.py: the bar goes with the tab.
    run.action("stepOut")->trigger();
    CHECK(waitFor([&] { return run.stoppedAt(run.main, 1) || run.stoppedAt(run.main, 2); }, 15000));
    CHECK(run.w->currentEditor() == run.main);
    CHECK(!run.w->libraryBar()->isVisible());

    // Not part of the workspace: it was where the run went, not a file the
    // user opened.
    // Toggling Run in Terminal saves the settings, the workspace included.
    // It is enabled only when idle, so the run is stopped first.
    run.w->stopDebugging();
    CHECK(waitFor([&] { return !run.w->session()->isActive(); }, 10000));
    run.action("runInTerminal")->toggle();
    run.action("runInTerminal")->toggle();
    bool listed = false;
    for (const auto &f : run.w->project()->openFiles) listed = listed || f.path == run.w->pathOf(lib);
    CHECK(!listed);

    // Edit Anyway unlocks it.
    run.w->openPath(run.libmod);
    CHECK(run.w->libraryBar()->isVisible());
    run.w->libraryBar()->findChild<QPushButton *>("editAnyway")->click();
    CHECK(!lib->isReadOnly());
    CHECK(!run.w->isLibraryEditor(lib));
    CHECK(!run.w->libraryBar()->isVisible());
    QCoreApplication::sendEvent(lib, &k);
    CHECK(lib->text() != before);
}
