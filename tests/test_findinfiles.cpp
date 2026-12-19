// tests/test_findinfiles.cpp
//
// ROADMAP Phase 10, Find in Files: the search on its own (what is found, what
// is skipped, open tabs searched as the editor holds them), then the Find tab
// in the window.
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <atomic>
#include <ostream>

#include "aced/document.h"
#include "findinfiles.h"
#include "fsutil.h"
#include "mainwindow.h"
#include "project.h"
#include "testutil.h"

using acedqt::EditorWidget;

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

void write(const QString &path, const QByteArray &bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly | QIODevice::Truncate);
    f.write(bytes);
}

QString rootOf(const QTemporaryDir &t) { return QFileInfo(t.path()).canonicalFilePath(); }

findfiles::Result run(const QString &root, const findfiles::Query &q,
                      const QHash<QString, QString> &open = {},
                      const findfiles::Limits &limits = {}) {
    std::atomic<bool> cancel{false};
    return findfiles::search(root, Project::defaultExcludes(), q, open, cancel, limits);
}

findfiles::Query query(const QString &text) {
    findfiles::Query q;
    q.text = text;
    return q;
}

QStringList names(const findfiles::Result &r, const QString &root) {
    QStringList out;
    for (const auto &f : r.files) out << QDir(root).relativeFilePath(f.path);
    return out;
}

// A small project: two modules, a package, and everything that should be
// left out.
void makeProject(const QString &root) {
    write(root + "/main.py", "import helpers\nconn = helpers.connect()\nprint(conn)\n");
    write(root + "/helpers.py", "def connect():\n    return 'conn'\n");
    write(root + "/pkg/__init__.py", "");
    write(root + "/pkg/util.py", "CONN_TIMEOUT = 5\n");
    write(root + "/notes.txt", "remember to close conn\n");
    write(root + "/.git/config", "conn = git\n");
    write(root + "/venv/lib/site.py", "conn = venv\n");
    write(root + "/env39/pyvenv.cfg", "home = /usr/bin\n");
    write(root + "/env39/lib/x.py", "conn = env39\n");
    write(root + "/__pycache__/main.cpython-313.pyc", "conn\0\0\0");
    write(root + "/image.bin", QByteArray("conn\0binary", 11));
}

}  // namespace

TEST(findfiles_binary_check_is_a_nul_in_the_first_8k) {
    CHECK(fsutil::looksBinary(QByteArray("ab\0cd", 5)));
    CHECK(!fsutil::looksBinary(QByteArray("plain text\n")));
    QByteArray late(fsutil::kBinarySniffBytes, 'a');
    late.append('\0');
    CHECK(!fsutil::looksBinary(late));  // past the sniff window
}

TEST(findfiles_name_filter_takes_names_and_globs) {
    const fsutil::NameFilter f({".git", "*.pyc"});
    CHECK(f.matches(".git"));
    CHECK(f.matches("x.pyc"));
    CHECK(!f.matches("x.py"));
    CHECK(!f.matches("git"));
}

TEST(findfiles_finds_every_match_folders_first_in_tree_order) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    const auto r = run(root, query("conn"));
    CHECK(r.error.isEmpty());
    // Case-insensitive by default: CONN_TIMEOUT is found too.
    CHECK_EQ(names(r, root).join(","), QString("pkg/util.py,helpers.py,main.py,notes.txt"));
    CHECK_EQ(r.matches, 1 + 2 + 3 + 1);
    const auto &main = r.files[2];
    CHECK_EQ(main.hits[0].row, 1);
    CHECK_EQ(main.hits[0].column, 0);
    CHECK_EQ(main.hits[0].length, 4);
    CHECK_EQ(main.hits[0].line, QString("conn = helpers.connect()"));
}

TEST(findfiles_skips_exclusions_venvs_by_marker_and_binaries) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    const auto r = run(root, query("conn"));
    for (const QString &n : names(r, root)) {
        CHECK(!n.startsWith(".git"));
        CHECK(!n.startsWith("venv"));
        CHECK(!n.startsWith("env39"));  // no exclusion names it; pyvenv.cfg does
        CHECK(!n.startsWith("__pycache__"));
        CHECK(n != "image.bin");
    }
    CHECK_EQ(r.skippedBinary, 1);
    CHECK(findfiles::summary(r).contains("skipped 1 binary file"));
}

TEST(findfiles_skips_files_over_the_size_limit) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/small.py", "conn\n");
    write(root + "/big.log", QByteArray(4096, 'x') + "conn\n");
    findfiles::Limits lim;
    lim.maxFileBytes = 1024;
    const auto r = run(root, query("conn"), {}, lim);
    CHECK_EQ(names(r, root).join(","), QString("small.py"));
    CHECK_EQ(r.skippedLarge, 1);
    CHECK(findfiles::summary(r).contains("1 large"));
}

TEST(findfiles_mask_limits_the_files) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    auto q = query("conn");
    q.mask = "*.py";
    CHECK(!names(run(root, q), root).contains("notes.txt"));
    q.mask = "*.txt, *.cfg";
    CHECK_EQ(names(run(root, q), root).join(","), QString("notes.txt"));
}

TEST(findfiles_case_whole_word_and_regex_mean_what_the_find_bar_means) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    auto q = query("CONN");
    q.caseSensitive = true;
    CHECK_EQ(run(root, q).matches, 1);  // CONN_TIMEOUT only

    q = query("conn");
    q.wholeWord = true;
    // Not "connect" and not CONN_TIMEOUT; 'conn' in quotes and the bare names are.
    const auto words = run(root, q);
    CHECK_EQ(words.matches, 4);

    q = query("conn(ect)?\\(");
    q.regex = true;
    CHECK_EQ(run(root, q).matches, 2);  // helpers.connect( in main.py, def connect( in helpers.py
}

TEST(findfiles_an_invalid_regex_is_reported_and_nothing_is_searched) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    auto q = query("conn(");
    q.regex = true;
    const auto r = run(root, q);
    CHECK(!r.error.isEmpty());
    CHECK_EQ(r.searched, 0);
    CHECK(findfiles::check(query("")) == QString("Nothing to find"));
}

TEST(findfiles_open_tabs_are_searched_as_the_editor_holds_them) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/a.py", "nothing here\n");
    QHash<QString, QString> open;
    open.insert(root + "/a.py", "x = 1\nunsaved_name = 2\n");
    const auto r = run(root, query("unsaved_name"), open);
    CHECK_EQ(r.matches, 1);
    CHECK_EQ(r.files.value(0).hits.value(0).row, 1);
}

TEST(findfiles_columns_are_utf8_bytes_as_the_editor_counts) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/u.py", QString("café = target\n").toUtf8());
    const auto r = run(root, query("target"));
    CHECK_EQ(r.files.value(0).hits.value(0).column, 8);  // é is two bytes
}

TEST(findfiles_stops_at_the_match_limit_and_says_so) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    QByteArray many;
    for (int i = 0; i < 50; ++i) many += "hit\n";
    write(root + "/many.txt", many);
    findfiles::Limits lim;
    lim.maxMatches = 10;
    const auto r = run(root, query("hit"), {}, lim);
    CHECK_EQ(r.matches, 10);
    CHECK(r.truncated);
    CHECK(findfiles::summary(r).contains("stopped at 10"));
}

TEST(findfiles_a_set_cancel_returns_cancelled) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    std::atomic<bool> cancel{true};
    const auto r = findfiles::search(root, {}, query("conn"), {}, cancel);
    CHECK(r.cancelled);
    CHECK(r.files.isEmpty());
}

TEST(findfiles_a_long_line_is_shown_around_the_match) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/min.js", QByteArray(2000, 'a') + "needle" + QByteArray(2000, 'b') + "\n");
    const auto r = run(root, query("needle"));
    const QString shown = r.files.value(0).hits.value(0).line;
    CHECK(shown.contains("needle"));
    CHECK(shown.size() <= 302);
    CHECK(shown.startsWith(QChar(0x2026)));
}

// --- the window ----------------------------------------------------------------

TEST(findfiles_window_menu_opens_the_find_tab_and_a_selection_searches_at_once) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    MainWindow w;
    CHECK(w.openProject(root));
    EditorWidget *ed = w.openPath(root + "/main.py");
    CHECK(ed != nullptr);
    ed->setSelection({{1, 0}, {1, 4}});  // "conn"
    QAction *act = w.findChild<QAction *>("findInFiles");
    CHECK(act != nullptr);
    CHECK(act->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    act->trigger();
    FindInFilesPanel *p = w.findInFilesPanel();
    CHECK(p != nullptr);
    CHECK(w.bottomPanel()->currentWidget() == p);
    CHECK_EQ(p->searchText(), QString("conn"));
    CHECK(waitFor([&] { return !p->isSearching(); }, 10000));
    CHECK_EQ(p->results()->topLevelItemCount(), 4);
    CHECK(p->status().startsWith("7 matches in 4 files"));
    const QString shot = qEnvironmentVariable("PYBENCHIDE_SHOT");
    if (!shot.isEmpty()) {
        w.resize(1300, 800);
        w.show();
        pump(300);
        w.grab().save(shot + "-findinfiles.png");
    }
}

TEST(findfiles_window_activating_a_result_opens_it_with_the_match_selected) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    MainWindow w;
    CHECK(w.openProject(root));
    w.showFindInFiles();
    FindInFilesPanel *p = w.findInFilesPanel();
    p->setSearchText("CONN_TIMEOUT");
    CHECK(p->start());
    CHECK(waitFor([&] { return !p->isSearching(); }, 10000));
    QTreeWidgetItem *file = p->results()->topLevelItem(0);
    CHECK(file != nullptr);
    if (!file) return;
    emit p->results()->itemActivated(file->child(0), 0);
    EditorWidget *ed = w.currentEditor();
    CHECK(ed != nullptr);
    CHECK_EQ(w.pathOf(ed), root + "/pkg/util.py");
    CHECK(ed->hasSelection());
    CHECK_EQ(QString::fromStdString(ed->document()->textInRange(ed->selection())),
             QString("CONN_TIMEOUT"));
}

TEST(findfiles_window_without_a_project_searches_the_files_folder) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/one.py", "marker\n");
    write(root + "/two.py", "marker\n");
    MainWindow w;
    w.showFindInFiles();
    FindInFilesPanel *p = w.findInFilesPanel();
    p->setSearchText("marker");
    CHECK(!p->start());  // nothing open, no project
    CHECK_EQ(p->status(), QString("Open a project or a file to search"));
    w.openPath(root + "/one.py");
    w.showFindInFiles();
    CHECK_EQ(w.searchRoot(), root);
    CHECK(p->start());
    CHECK(waitFor([&] { return !p->isSearching(); }, 10000));
    CHECK_EQ(p->results()->topLevelItemCount(), 2);
}

TEST(findfiles_window_the_find_tab_closes_and_comes_back) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    MainWindow w;
    CHECK(w.openProject(root));
    w.showFindInFiles();
    QTabWidget *panel = w.bottomPanel();
    FindInFilesPanel *p = w.findInFilesPanel();
    const int at = panel->indexOf(p);
    CHECK(at >= 0);
    emit panel->tabCloseRequested(at);
    CHECK_EQ(panel->indexOf(p), -1);
    w.showFindInFiles();
    CHECK(panel->indexOf(p) >= 0);
    CHECK(w.findInFilesPanel() == p);  // the same panel, its last search kept
}

TEST(findfiles_window_a_newer_search_replaces_one_still_running) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    makeProject(root);
    MainWindow w;
    CHECK(w.openProject(root));
    w.showFindInFiles();
    FindInFilesPanel *p = w.findInFilesPanel();
    p->setSearchText("conn");
    CHECK(p->start());
    p->setSearchText("remember");
    CHECK(p->start());
    CHECK(waitFor([&] { return !p->isSearching(); }, 10000));
    pump(200);  // anything the first search might still post
    CHECK_EQ(p->results()->topLevelItemCount(), 1);
    CHECK(p->status().startsWith("1 match in 1 file"));
}

TEST(findfiles_window_unsaved_edits_are_what_is_searched) {
    QTemporaryDir t;
    const QString root = rootOf(t);
    write(root + "/a.py", "old_name = 1\n");
    MainWindow w;
    CHECK(w.openProject(root));
    EditorWidget *ed = w.openPath(root + "/a.py");
    ed->setText("new_name = 1\n");  // not saved
    w.showFindInFiles();
    FindInFilesPanel *p = w.findInFilesPanel();
    p->setSearchText("new_name");
    CHECK(p->start());
    CHECK(waitFor([&] { return !p->isSearching(); }, 10000));
    CHECK_EQ(p->results()->topLevelItemCount(), 1);
}
