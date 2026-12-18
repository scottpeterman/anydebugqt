// tests/test_editmenu.cpp
//
// ROADMAP Phase 10, the Edit menu: Toggle Comment, Duplicate Line, Go to
// Line on a bare EditorWidget, then the menu in the window.
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTabWidget>

#include <ostream>

#include "aced/document.h"
#include "aced/undo.h"
#include "editcommands.h"
#include "mainwindow.h"
#include "testutil.h"

using acedqt::EditorWidget;

inline std::ostream &operator<<(std::ostream &o, const QString &s) {
    return o << s.toStdString();
}

namespace {

void write(const QString &path, const QByteArray &text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly | QIODevice::Truncate);
    f.write(text);
}

QAction *action(MainWindow &w, const char *name) {
    return w.findChild<QAction *>(QString::fromLatin1(name));
}


}  // namespace

TEST(edit_comment_markers_follow_the_mode) {
    CHECK_EQ(editcmd::lineCommentFor("python"), QString("#"));
    CHECK_EQ(editcmd::lineCommentFor("cisco_ios"), QString("!"));
    CHECK_EQ(editcmd::lineCommentFor("javascript"), QString("//"));
    CHECK_EQ(editcmd::lineCommentFor("sql"), QString("--"));
    CHECK(editcmd::lineCommentFor("markdown").isEmpty());
    CHECK(editcmd::lineCommentFor("").isEmpty());
}

TEST(edit_toggle_comment_a_block_at_its_smallest_indent_and_back) {
    EditorWidget ed;
    const QString src = "def f():\n    if x:\n        y()\n\n    return 1\n";
    ed.setText(src);
    // Rows 1 to 4, the blank row 3 included.
    ed.setSelection({{1, 2}, {4, 5}});
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("def f():\n    # if x:\n    #     y()\n\n    # return 1\n"));
    CHECK(ed.isModified());
    // The selection follows its text.
    CHECK_EQ(ed.selection().start.column, 2);
    CHECK_EQ(ed.selection().end.column, 7);
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), src);
}

TEST(edit_toggle_comment_on_the_caret_line_moves_the_caret_with_the_text) {
    EditorWidget ed;
    ed.setText("a = 1\nb = 2\n");
    ed.setCursor({1, 2});
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("a = 1\n# b = 2\n"));
    CHECK_EQ(ed.cursor().row, 1);
    CHECK_EQ(ed.cursor().column, 4);
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("a = 1\nb = 2\n"));
    CHECK_EQ(ed.cursor().column, 2);
}

TEST(edit_toggle_comment_mixed_lines_comment_all_and_column_zero_end_is_left_out) {
    EditorWidget ed;
    ed.setText("# a\nb\nc\n");
    // Ends at column 0 of row 2: rows 0 and 1 only.
    ed.setSelection({{0, 0}, {2, 0}});
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("# # a\n# b\nc\n"));
}

TEST(edit_toggle_comment_is_one_undo_step_and_refuses_read_only) {
    EditorWidget ed;
    ed.setText("a\nb\nc\n");
    ed.selectAll();
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK(ed.undoEdit());
    CHECK_EQ(ed.text(), QString("a\nb\nc\n"));
    ed.setReadOnly(true);
    ed.selectAll();
    CHECK(!editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("a\nb\nc\n"));
    ed.setReadOnly(false);
    // Nothing but blank lines: nothing to do.
    ed.setText("\n   \n");
    ed.selectAll();
    CHECK(!editcmd::toggleComment(&ed, "#"));
}

TEST(edit_uncomment_takes_one_space_and_leaves_markers_without_one) {
    EditorWidget ed;
    ed.setText("    #x = 1\n    # y = 2\n");
    ed.selectAll();
    CHECK(editcmd::toggleComment(&ed, "#"));
    CHECK_EQ(ed.text(), QString("    x = 1\n    y = 2\n"));
}

TEST(edit_duplicate_line_and_selection) {
    EditorWidget ed;
    ed.setText("a = 1\nb = 2\n");
    ed.setCursor({0, 3});
    CHECK(editcmd::duplicate(&ed));
    CHECK_EQ(ed.text(), QString("a = 1\na = 1\nb = 2\n"));
    CHECK_EQ(ed.cursor().row, 1);
    CHECK_EQ(ed.cursor().column, 3);
    CHECK(ed.undoEdit());
    CHECK_EQ(ed.text(), QString("a = 1\nb = 2\n"));

    // The last line, which has no newline after it.
    ed.setText("x\ny");
    ed.setCursor({1, 1});
    CHECK(editcmd::duplicate(&ed));
    CHECK_EQ(ed.text(), QString("x\ny\ny"));
    CHECK_EQ(ed.cursor().row, 2);

    // A selection across a line break: the copy follows it and is selected.
    ed.setText("one two\nthree\n");
    ed.setSelection({{0, 4}, {1, 2}});
    CHECK(editcmd::duplicate(&ed));
    CHECK_EQ(ed.text(), QString("one two\nthtwo\nthree\n"));
    CHECK(ed.selection().start == aced::Position({1, 2}));
    CHECK(ed.selection().end == aced::Position({2, 2}));

    ed.setReadOnly(true);
    CHECK(!editcmd::duplicate(&ed));
}

TEST(edit_line_spec_parsing) {
    int r = -1, c = -1;
    CHECK(editcmd::parseLineSpec("42", &r, &c));
    CHECK_EQ(r, 41);
    CHECK_EQ(c, 0);
    CHECK(editcmd::parseLineSpec(" 3:7 ", &r, &c));
    CHECK_EQ(r, 2);
    CHECK_EQ(c, 6);
    CHECK(editcmd::parseLineSpec("3,7", &r, &c));
    CHECK_EQ(c, 6);
    CHECK(editcmd::parseLineSpec("0", &r, &c));
    CHECK_EQ(r, 0);
    CHECK(!editcmd::parseLineSpec("", &r, &c));
    CHECK(!editcmd::parseLineSpec("abc", &r, &c));
    CHECK(!editcmd::parseLineSpec("-3", &r, &c));
    CHECK(!editcmd::parseLineSpec("99999999999999", &r, &c));
}

TEST(edit_menu_has_its_entries_and_go_to_line_jumps_and_goes_back) {
    QTemporaryDir t;
    const QString f = QDir(t.path()).canonicalPath() + "/mod.py";
    QByteArray text;
    for (int i = 1; i <= 50; ++i) text += "x" + QByteArray::number(i) + " = " + QByteArray::number(i) + "\n";
    write(f, text);
    MainWindow w;
    QMenu *edit = w.findChild<QMenu *>("editMenu");
    CHECK(edit != nullptr);
    for (const char *name : {"undo", "redo", "cut", "copy", "paste", "selectAll", "indent",
                             "unindent", "toggleComment", "duplicate", "goToLine"})
        CHECK(action(w, name) != nullptr);

    EditorWidget *ed = w.openPath(f);
    CHECK(w.goToLine(ed, "30:3"));
    CHECK_EQ(ed->cursor().row, 29);
    CHECK_EQ(ed->cursor().column, 2);
    // Past the end: the last line.
    CHECK(w.goToLine(ed, "9999"));
    CHECK_EQ(ed->cursor().row, ed->document()->lineCount() - 1);
    CHECK(!w.goToLine(ed, "nope"));
    CHECK(w.navigateBack());
    CHECK_EQ(ed->cursor().row, 29);
}

TEST(edit_menu_actions_act_on_the_editor_and_follow_the_mode) {
    QTemporaryDir t;
    const QString r = QDir(t.path()).canonicalPath();
    write(r + "/mod.py", "a = 1\n");
    write(r + "/notes.md", "hello\n");
    MainWindow w;
    EditorWidget *py = w.openPath(r + "/mod.py");
    py->setCursor({0, 0});
    action(w, "toggleComment")->trigger();
    CHECK_EQ(py->text(), QString("# a = 1\n"));
    action(w, "duplicate")->trigger();
    CHECK_EQ(py->text(), QString("# a = 1\n# a = 1\n"));
    action(w, "undo")->trigger();
    CHECK_EQ(py->text(), QString("# a = 1\n"));
    action(w, "redo")->trigger();
    CHECK_EQ(py->text(), QString("# a = 1\n# a = 1\n"));

    // Markdown has no line comment: nothing happens, and the entry is grey.
    EditorWidget *md = w.openPath(r + "/notes.md");
    md->setFocus();
    action(w, "toggleComment")->trigger();
    CHECK_EQ(md->text(), QString("hello\n"));
    QMetaObject::invokeMethod(w.findChild<QMenu *>("editMenu"), "aboutToShow");
    CHECK(!action(w, "toggleComment")->isEnabled());
    CHECK(action(w, "duplicate")->isEnabled());
}

TEST(edit_menu_clipboard_entries_never_take_keys_from_other_widgets) {
    MainWindow w;
    // Shown beside the entry, but never bound: a window-wide Ctrl+V would
    // paste into the editor while the REPL line has the focus.
    for (const char *name : {"undo", "redo", "cut", "copy", "paste", "selectAll", "indent",
                             "unindent"}) {
        QAction *a = action(w, name);
        CHECK(!a->shortcut().isEmpty());
        CHECK(a->shortcutContext() == Qt::WidgetShortcut);
    }
    // The new keys only in the editor area.
    for (const char *name : {"toggleComment", "duplicate", "goToLine"})
        CHECK(action(w, name)->shortcutContext() == Qt::WidgetWithChildrenShortcut);
}

TEST(edit_menu_from_a_focused_line_edit_edits_that_line) {
    QTemporaryDir t;
    const QString f = QDir(t.path()).canonicalPath() + "/mod.py";
    write(f, "a = 1\n");
    MainWindow w;
    w.show();
    EditorWidget *ed = w.openPath(f);
    QLineEdit *args = nullptr;
    for (QLineEdit *le : w.findChildren<QLineEdit *>())
        if (le->placeholderText().contains("argument", Qt::CaseInsensitive)) args = le;
    CHECK(args != nullptr);
    if (!args) return;
    QApplication::clipboard()->setText("--verbose");
    args->setFocus();
    QApplication::setActiveWindow(&w);
    CHECK(waitFor([&] { return QApplication::focusWidget() == args; }, 2000));
    action(w, "paste")->trigger();
    CHECK_EQ(args->text(), QString("--verbose"));
    CHECK_EQ(ed->text(), QString("a = 1\n"));
}

TEST(edit_new_keys_are_bound_on_the_editor_tabs) {
    QTemporaryDir t;
    const QString f = QDir(t.path()).canonicalPath() + "/mod.py";
    write(f, "a = 1\n");
    MainWindow w;
    EditorWidget *ed = w.openPath(f);
    // The tab widget holding the editor carries the actions, so their keys
    // work with the focus anywhere inside it and nowhere else (a terminal tab
    // keeps Ctrl+D).
    QTabWidget *tabs = nullptr;
    for (QTabWidget *tw : w.findChildren<QTabWidget *>())
        if (tw->indexOf(ed) >= 0) tabs = tw;
    CHECK(tabs != nullptr);
    if (!tabs) return;
    const auto key = [&](const char *name) {
        QAction *a = action(w, name);
        return tabs->actions().contains(a) ? a->shortcut() : QKeySequence();
    };
    CHECK(key("toggleComment") == QKeySequence(Qt::CTRL | Qt::Key_Slash));
    CHECK(key("duplicate") == QKeySequence(Qt::CTRL | Qt::Key_D));
#ifdef Q_OS_MACOS
    CHECK(key("goToLine") == QKeySequence(Qt::CTRL | Qt::Key_L));
#else
    CHECK(key("goToLine") == QKeySequence(Qt::CTRL | Qt::Key_G));
#endif
}
