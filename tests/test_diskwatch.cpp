// tests/test_diskwatch.cpp
//
// Open files changed or deleted on disk (ROADMAP Phase 10, first item): the
// watcher on its own, then the window's handling of each case.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QTabWidget>
#include <QTemporaryDir>

#include <cstdio>
#include <ostream>

#include "aced/document.h"
#include "filewatch.h"
#include "mainwindow.h"
#include "projecttree.h"
#include "testutil.h"

using acedqt::EditorWidget;
using LM = acedqt::EditorWidget::LineMarker;

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

// QSignalSpy without linking QtTest: the paths a signal was sent with.
struct Spy {
    QStringList paths;
    int count() const { return int(paths.size()); }
    QString at(int i) const { return paths.value(i); }
};
void listen(FileWatch &fw, Spy &changed, Spy &removed) {
    QObject::connect(&fw, &FileWatch::changed, [&changed](const QString &p) { changed.paths << p; });
    QObject::connect(&fw, &FileWatch::removed, [&removed](const QString &p) { removed.paths << p; });
}

QString rootOf(const QTemporaryDir &t) { return QDir(t.path()).canonicalPath(); }

void write(const QString &path, const QByteArray &text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly | QIODevice::Truncate);
    f.write(text);
}

// What git and most editors do: a new file renamed over the old one, so the
// old inode (and an inotify watch on it) is gone.
// False if the save failed. On Windows a rename over a file fails while
// anyone holds it without FILE_SHARE_DELETE, and on a CI runner that is
// often the virus scanner, which opens every file just after it is written.
// Real tools (git, editors) retry for the same reason, so this does too, for
// up to two seconds, and says why if it still cannot.
bool replace(const QString &path, const QByteArray &text) {
    QString why;
    for (int attempt = 0; attempt < 40; ++attempt) {
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(text);
            if (f.commit()) return true;
        }
        why = f.errorString();
        pump(50);
    }
    std::fprintf(stderr, "    replace %s failed: %s\n", qUtf8Printable(path), qUtf8Printable(why));
    return false;
}

// QFile::remove() with the same allowance.
bool removeFile(const QString &path) {
    for (int attempt = 0; attempt < 40; ++attempt) {
        if (QFile::remove(path)) return true;
        pump(50);
    }
    std::fprintf(stderr, "    remove %s failed\n", qUtf8Printable(path));
    return false;
}

QByteArray lines(int n) {
    QByteArray b;
    for (int i = 1; i <= n; ++i) b += "x" + QByteArray::number(i) + " = " + QByteArray::number(i) + "\n";
    return b;
}

QString tabText(MainWindow &w, EditorWidget *ed) {
    for (QTabWidget *t : w.findChildren<QTabWidget *>()) {
        const int i = t->indexOf(ed);
        if (i >= 0) return t->tabText(i);
    }
    return QString();
}

struct Window {
    MainWindow w;
    Window() { w.fileWatch()->setSettleMs(20); }
};

}  // namespace

TEST(filewatch_reports_outside_changes_but_not_its_own_saves) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/a.py";
    write(f, "one\n");
    FileWatch fw;
    fw.setSettleMs(20);
    Spy changed, removed;
    listen(fw, changed, removed);
    fw.watch(f);

    // Our own save, announced: nothing.
    write(f, "ours\n");
    fw.noteSaved(f);
    pump(300);
    CHECK_EQ(changed.count(), 0);

    // Rewritten with the same bytes (a checkout that changed nothing): nothing.
    write(f, "ours\n");
    pump(300);
    CHECK_EQ(changed.count(), 0);

    // Someone else's write.
    write(f, "theirs\n");
    CHECK(waitFor([&] { return changed.count() == 1; }, 3000));
    CHECK_EQ(changed.at(0), f);

    // Replaced through a rename, twice: the second shows the watch came back.
    CHECK(replace(f, "replaced\n"));
    CHECK(waitFor([&] { return changed.count() == 2; }, 3000));
    CHECK(replace(f, "replaced again\n"));
    CHECK(waitFor([&] { return changed.count() == 3; }, 3000));

    // Deleted, then back.
    CHECK(removeFile(f));
    CHECK(waitFor([&] { return removed.count() == 1; }, 3000));
    write(f, "back\n");
    CHECK(waitFor([&] { return changed.count() == 4; }, 3000));
    CHECK_EQ(removed.count(), 1);
}

TEST(filewatch_recheck_all_finds_what_no_event_reported) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/a.py";
    write(f, "one\n");
    FileWatch fw;
    Spy changed, removed;
    listen(fw, changed, removed);
    fw.watch(f);
    write(f, "two\n");
    // Straight away, before the event loop has delivered anything.
    fw.recheckAll();
    CHECK_EQ(changed.count(), 1);
    // The settled event that follows finds nothing new.
    pump(400);
    CHECK_EQ(changed.count(), 1);
}

TEST(filewatch_unwatched_and_closed_paths_are_quiet) {
    QTemporaryDir t;
    const QString a = rootOf(t) + "/a.py", b = rootOf(t) + "/b.py";
    write(a, "a\n");
    write(b, "b\n");
    FileWatch fw;
    fw.setSettleMs(20);
    Spy changed, removed;
    listen(fw, changed, removed);
    fw.watch(a);
    fw.watch(b);
    fw.unwatch(a);
    CHECK(!fw.isWatched(a));
    write(a, "a2\n");
    write(b, "b2\n");
    CHECK(waitFor([&] { return changed.count() == 1; }, 3000));
    pump(200);
    CHECK_EQ(changed.count(), 1);
    CHECK_EQ(changed.at(0), b);
}

TEST(disk_a_clean_tab_reloads_keeping_caret_and_breakpoints) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, lines(10));
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);
    CHECK(ed != nullptr);
    w.toggleBreakpoint(ed, 2);
    w.toggleBreakpoint(ed, 8);
    ed->setCursor({4, 3});

    // Shorter: the breakpoint on row 8 has no line left to sit on.
    write(f, "print('new')\n" + lines(5));
    CHECK(waitFor([&] { return ed->text().startsWith("print('new')"); }, 3000));
    CHECK(!ed->isModified());
    CHECK(!w.hasDiskConflict(ed));
    CHECK(w.diskBar()->isHidden());
    CHECK_EQ(MainWindow::breakpointLines(ed).size(), 1);
    CHECK_EQ(MainWindow::breakpointLines(ed).value(0), 2);
    CHECK_EQ(ed->cursor().row, 4);
    CHECK_EQ(ed->cursor().column, 3);
    CHECK_EQ(tabText(w, ed), QString("mod.py"));

    // The reloaded text is the known version: saving it raises nothing.
    pump(200);
    CHECK(w.diskBar()->isHidden());
}

TEST(disk_a_modified_tab_is_left_alone_and_offers_reload) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, "a = 1\n");
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);
    ed->document()->insert({0, 0}, "# mine\n");
    ed->setModified(true);

    write(f, "a = 2\n");
    CHECK(waitFor([&] { return w.hasDiskConflict(ed); }, 3000));
    CHECK(ed->text().startsWith("# mine"));
    CHECK(!w.diskBar()->isHidden());
    CHECK_EQ(w.diskBar()->findChild<QPushButton *>("diskTake")->text(), QString("Reload"));
    CHECK(w.diskBar()->findChild<QLabel *>("diskBarText")->text().contains("mod.py"));

    w.resolveDiskBar(ed, true);
    CHECK_EQ(ed->text(), QString("a = 2\n"));
    CHECK(!ed->isModified());
    CHECK(!w.hasDiskConflict(ed));
    CHECK(w.diskBar()->isHidden());
}

TEST(disk_keep_mine_keeps_the_tab_and_lets_save_overwrite) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, "a = 1\n");
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);
    ed->document()->insert({0, 0}, "# mine\n");
    ed->setModified(true);

    write(f, "a = 2\n");
    CHECK(waitFor([&] { return w.hasDiskConflict(ed); }, 3000));
    w.resolveDiskBar(ed, false);
    CHECK(!w.hasDiskConflict(ed));
    CHECK(w.diskBar()->isHidden());
    CHECK(ed->text().startsWith("# mine"));
    CHECK(ed->isModified());

    // A save now writes without the overwrite question (which would block
    // here), and the save itself is not reported back as a change.
    CHECK(ed->saveFile(w.pathOf(ed)));
    w.fileWatch()->noteSaved(w.pathOf(ed));
    pump(300);
    CHECK(!w.hasDiskConflict(ed));
    QFile in(f);
    in.open(QIODevice::ReadOnly);
    CHECK(in.readAll().startsWith("# mine"));
}

TEST(disk_a_deleted_file_marks_its_tab_and_coming_back_clears_it) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, "a = 1\n");
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);

    CHECK(removeFile(f));
    CHECK(waitFor([&] { return w.isDeletedOnDisk(ed); }, 3000));
    CHECK_EQ(tabText(w, ed), QString("mod.py (deleted)"));
    CHECK(!w.diskBar()->isHidden());
    CHECK_EQ(w.diskBar()->findChild<QPushButton *>("diskTake")->text(), QString("Close"));
    CHECK_EQ(ed->text(), QString("a = 1\n"));

    // Keep: the bar goes, the mark stays.
    w.resolveDiskBar(ed, false);
    CHECK(w.diskBar()->isHidden());
    CHECK_EQ(tabText(w, ed), QString("mod.py (deleted)"));

    // Back, as switching to a branch that has it: reloaded, unmarked.
    write(f, "a = 3\n");
    CHECK(waitFor([&] { return !w.isDeletedOnDisk(ed); }, 3000));
    CHECK(waitFor([&] { return ed->text() == QString("a = 3\n"); }, 3000));
    CHECK_EQ(tabText(w, ed), QString("mod.py"));
}

TEST(disk_close_on_a_deleted_file_closes_its_tab) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, "a = 1\n");
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);
    CHECK(removeFile(f));
    CHECK(waitFor([&] { return w.isDeletedOnDisk(ed); }, 3000));
    w.resolveDiskBar(ed, true);
    CHECK(w.editorForPath(f) == nullptr);
    CHECK(!w.fileWatch()->isWatched(f));
}

TEST(disk_a_replaced_file_reloads_every_time) {
    QTemporaryDir t;
    const QString f = rootOf(t) + "/mod.py";
    write(f, "v = 0\n");
    Window win;
    MainWindow &w = win.w;
    EditorWidget *ed = w.openPath(f);
    for (int i = 1; i <= 3; ++i) {
        const QByteArray text = "v = " + QByteArray::number(i) + "\n";
        CHECK(replace(f, text));
        CHECK(waitFor([&] { return ed->text() == QString::fromUtf8(text); }, 3000));
    }
}

TEST(disk_a_tab_renamed_in_the_tree_is_watched_under_its_new_name) {
    QTemporaryDir t;
    const QString r = rootOf(t);
    write(r + "/pkg/mod.py", "a = 1\n");
    Window win;
    MainWindow &w = win.w;
    CHECK(w.openProject(r));
    EditorWidget *ed = w.openPath(r + "/pkg/mod.py");
    QString err;
    CHECK(!w.projectTree()->renamePath(r + "/pkg/mod.py", "other.py", &err).isEmpty());
    CHECK(w.fileWatch()->isWatched(r + "/pkg/other.py"));
    CHECK(!w.fileWatch()->isWatched(r + "/pkg/mod.py"));
    pump(300);
    // The rename is not a deletion of the tab's file.
    CHECK(!w.isDeletedOnDisk(ed));
    write(r + "/pkg/other.py", "a = 2\n");
    CHECK(waitFor([&] { return ed->text() == QString("a = 2\n"); }, 3000));
}
