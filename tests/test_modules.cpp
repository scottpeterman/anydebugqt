// tests/test_modules.cpp
//
// ROADMAP Phase 7, run as module: python -m for Run and Debug. A package
// whose __main__.py uses a relative import -- which only works when it runs
// as a module, never as a plain script -- started from the runners, the
// window, the tree and Edit Configurations, and kept in project.json.
//
//   netpkg/__init__.py
//   netpkg/helper.py     1 def answer(): / 2 value = 40 / 3 return value + 2
//   netpkg/__main__.py   from .helper import answer; prints __name__,
//                        __package__, answer() and its arguments
#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTemporaryDir>

#include <ostream>

#include "debugsession.h"
#include "mainwindow.h"
#include "project.h"
#include "projecttree.h"
#include "runconfigdialog.h"
#include "runprocess.h"
#include "testutil.h"
#include "venvutil.h"

using acedqt::EditorWidget;
using LM = acedqt::EditorWidget::LineMarker;

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

void put(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(data);
}

struct Pkg {
    QTemporaryDir t;
    QString root, main, helper;
    Pkg() {
        root = QDir(t.path()).canonicalPath();
        main = root + "/netpkg/__main__.py";
        helper = root + "/netpkg/helper.py";
        put(root + "/netpkg/__init__.py", "");
        put(helper, "def answer():\n    value = 40\n    return value + 2\n");
        put(main,
            "import sys\n"
            "from .helper import answer\n"
            "print('module:', __name__, __package__)\n"
            "print('answer:', answer())\n"
            "print('args:', sys.argv[1:])\n");
    }
};

QJsonObject projectJson(const QString &root) {
    QFile f(root + "/.pybenchide/project.json");
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                       : QJsonObject();
}

struct Window {
    Pkg pkg;
    SettingsFile settings;
    MainWindow *w = nullptr;
    bool ok = false;
    Window() {
        settings.write(toolsJson(testPython()));
        w = new MainWindow();
        w->resize(1280, 820);
        w->show();
        if (!w->openProject(pkg.root)) return;
        w->pythonField()->setText(testPython());
        Q_EMIT w->pythonField()->editingFinished();
        ok = true;
    }
    ~Window() {
        if (!w) return;
        w->stopAll();
        waitFor([&] { return !w->isRunning(); }, 15000);
        delete w;
    }
    QString out(const QString &key) const {
        RunInstance *r = w->runFor(key);
        return r && r->console ? r->console->toPlainText() : QString();
    }
};

}  // namespace

// --- the module name -------------------------------------------------------------

TEST(module_for_a_packages_main_is_its_dotted_name) {
    const QString r = "/p/root";
    CHECK_EQ(Project::moduleFor(r, r + "/sc2/__main__.py"), QString("sc2"));
    CHECK_EQ(Project::moduleFor(r, r + "/a/b/__main__.py"), QString("a.b"));
    CHECK(Project::moduleFor(r, r + "/__main__.py").isEmpty());      // no package
    CHECK(Project::moduleFor(r, r + "/sc2/app.py").isEmpty());       // not a __main__
    CHECK(Project::moduleFor(r, r + "/my-pkg/__main__.py").isEmpty());  // not importable
    CHECK(Project::moduleFor(r, "/elsewhere/x/__main__.py").isEmpty());  // outside
    CHECK(Project::moduleFor(QString(), r + "/sc2/__main__.py").isEmpty());
}

// --- the runners ----------------------------------------------------------------

TEST(module_run_process_runs_python_dash_m_in_the_working_directory) {
    Pkg pkg;
    RunProcess p;
    p.setPython(testPython());
    QString out;
    int code = -2;
    QObject::connect(&p, &RunProcess::output, [&](const QString &t, bool) { out += t; });
    QObject::connect(&p, &RunProcess::terminated, [&](int c, bool) { code = c; });
    CHECK(p.startModule("netpkg", {"--flag", "x"}, pkg.root));
    CHECK(waitFor([&] { return code != -2; }, 20000));
    CHECK_EQ(code, 0);
    CHECK(out.contains("module: __main__ netpkg"));  // the relative import worked
    CHECK(out.contains("answer: 42"));
    CHECK(out.contains("args: ['--flag', 'x']"));
}

TEST(module_run_process_refuses_without_a_name_or_a_folder) {
    RunProcess p;
    QString err;
    QObject::connect(&p, &RunProcess::errorOccurred, [&](const QString &m) { err = m; });
    CHECK(!p.startModule("netpkg", {}, QString()));
    CHECK(err.contains("working directory"));
    CHECK(!p.startModule("", {}, "/tmp"));
}

TEST(module_debug_session_stops_at_a_breakpoint_inside_the_package) {
    Pkg pkg;
    DebugSession s;
    s.setPython(testPython());
    QString out;
    int code = -2;
    QVector<DebugSession::StackFrame> frames;
    QObject::connect(&s, &DebugSession::output, [&](const QString &t, bool) { out += t; });
    QObject::connect(&s, &DebugSession::stopped,
                     [&](const QString &, const QString &,
                         const QVector<DebugSession::StackFrame> &f) { frames = f; });
    QObject::connect(&s, &DebugSession::terminated, [&](int c, bool) { code = c; });
    s.setBreakpoints(pkg.helper, {2});
    CHECK(s.startModule("netpkg", {}, pkg.root));
    CHECK(waitFor([&] { return !frames.isEmpty() || code != -2; }, 30000));
    CHECK(!frames.isEmpty());
    if (frames.isEmpty()) return;
    CHECK_EQ(DebugSession::normalizePath(frames.first().path), pkg.helper);
    CHECK_EQ(frames.first().line, 2);
    s.resume();
    CHECK(waitFor([&] { return code != -2; }, 30000));
    CHECK_EQ(code, 0);
    CHECK(out.contains("answer: 42"));
}

// --- project.json ------------------------------------------------------------------

TEST(module_configs_round_trip_through_project_json) {
    Pkg pkg;
    {
        Project p;
        CHECK(p.open(pkg.root));
        const int i = p.ensureModuleRunConfig("netpkg");
        p.runConfigs[i].args = "--verbose";
        CHECK(p.save());
    }
    const QJsonObject c = projectJson(pkg.root)
                              .value("run").toObject()
                              .value("configs").toArray().first().toObject();
    CHECK_EQ(c.value("module").toString(), QString("netpkg"));
    CHECK(!c.contains("script"));
    Project p;
    CHECK(p.open(pkg.root));
    CHECK_EQ(p.runConfigs.size(), 1);
    CHECK_EQ(p.runConfigs.value(0).module, QString("netpkg"));
    CHECK(p.runConfigs.value(0).script.isEmpty());
    CHECK_EQ(p.runConfigs.value(0).args, QString("--verbose"));
    // The package's __main__.py finds it; any other file is a script.
    CHECK_EQ(p.runIndexForFile(pkg.main), 0);
    CHECK_EQ(p.runIndexForFile(pkg.helper), -1);
}

// --- the window -------------------------------------------------------------------

TEST(module_debug_from_the_tree_runs_the_package_as_a_module) {
    Window win;
    CHECK(win.ok);
    if (!win.ok) return;
    MainWindow *w = win.w;
    EditorWidget *helper = w->openPath(win.pkg.helper);
    if (!helper) { CHECK(false); return; }
    helper->addLineMarker(1, LM::Breakpoint);  // value = 40
    w->debugFile(win.pkg.main);                // what the tree's Debug does
    const int i = w->project()->runIndexForModule("netpkg");
    CHECK(i >= 0);
    if (i < 0) return;
    CHECK(w->project()->runConfigs[i].script.isEmpty());
    RunInstance *r = w->runFor("netpkg");
    CHECK(r != nullptr);
    if (!r) return;
    CHECK_EQ(r->module(), QString("netpkg"));
    CHECK(waitFor([&] { return w->pausedSession() != nullptr; }, 30000));
    const auto rows = helper->lineMarkerRows(LM::ExecutionPoint);
    CHECK(std::find(rows.begin(), rows.end(), 1) != rows.end());
    w->startOrContinue();
    CHECK(waitFor([&] { return !w->isRunning(); }, 30000));
    CHECK(win.out("netpkg").contains("module: __main__ netpkg"));
    CHECK(win.out("netpkg").contains("exited with code 0"));
    const int tab = w->bottomPanel()->indexOf(r->box);
    CHECK_EQ(w->bottomPanel()->tabText(tab), QString("netpkg"));
    CHECK_EQ(w->bottomPanel()->tabToolTip(tab), QString("python -m netpkg"));
}

TEST(module_run_of_the_main_in_front_with_current_file) {
    Window win;
    CHECK(win.ok);
    if (!win.ok) return;
    MainWindow *w = win.w;
    w->openPath(win.pkg.main);
    w->selectRunConfig(QString());  // Current File
    w->launch(RunInstance::Mode::Run);
    CHECK(waitFor([&] { return w->runFor("netpkg") && !w->isRunning(); }, 30000));
    CHECK(win.out("netpkg").contains("answer: 42"));
    CHECK(win.out("netpkg").contains("exited with code 0"));
}

TEST(module_menus_name_the_module_for_a_packages_main) {
    Window win;
    CHECK(win.ok);
    if (!win.ok) return;
    MainWindow *w = win.w;
    ProjectTree *tree = w->projectTree();
    CHECK(waitFor([&] { return tree->isIdle() && tree->itemForPath(win.pkg.root + "/netpkg"); }));
    tree->revealPath(win.pkg.main);
    CHECK(waitFor([&] { return tree->itemForPath(win.pkg.main) != nullptr; }));
    QMenu *m = tree->buildContextMenu(tree->itemForPath(win.pkg.main));
    QAction *run = m->findChild<QAction *>("treeRun");
    CHECK(run && run->text() == "Run 'netpkg'");
    CHECK(run && run->toolTip() == "python -m netpkg");
    delete m;
    QMenu *h = tree->buildContextMenu(tree->itemForPath(win.pkg.helper));
    QAction *hrun = h->findChild<QAction *>("treeRun");
    CHECK(hrun && hrun->text() == "Run 'helper.py'");
    delete h;
    EditorWidget *ed = w->openPath(win.pkg.main);
    QMenu *em = w->buildEditorMenu(ed, QPoint(40, 10));
    QAction *dbg = em->findChild<QAction *>("menuDebugFile");
    CHECK(dbg && dbg->text() == "Debug 'netpkg'");
    delete em;
}

TEST(module_edit_configurations_switches_a_main_script_to_its_module) {
    Pkg pkg;
    Project p;
    CHECK(p.open(pkg.root));
    p.ensureRunConfig(pkg.main, QString());  // an old script configuration, as on the Mac
    RunConfigDialog d(p, QString());
    CHECK_EQ(d.kindBox()->currentIndex(), 0);
    CHECK(!d.moduleField()->isVisibleTo(&d));
    d.kindBox()->setCurrentIndex(1);
    CHECK_EQ(d.moduleField()->text(), QString("netpkg"));  // filled in from the script
    CHECK(d.moduleField()->isVisibleTo(&d));
    CHECK(!d.scriptField()->isVisibleTo(&d));
    CHECK(d.validate());
    CHECK_EQ(d.configs().value(0).module, QString("netpkg"));
    CHECK(d.configs().value(0).script.isEmpty());
    d.moduleField()->setText("my-pkg");
    emit d.moduleField()->textEdited("my-pkg");
    CHECK(!d.validate());
    CHECK(d.errorLabel()->text().contains("is not a module name"));
}
