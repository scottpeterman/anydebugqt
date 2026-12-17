// tests/test_assist.cpp
//
// Completion, signature help and hover, typed and pointed the way a user
// does, against a real jedi-language-server (and debugpy for hover values).
// Fixture: tests/fixtures/lspproj, main.py calling helpers.greet.
#include <QAction>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <ostream>

#include "aced/document.h"
#include "mainwindow.h"
#include "testutil.h"

using acedqt::EditorWidget;

namespace {

struct AssistProject {
    QTemporaryDir dir;
    MainWindow *w = nullptr;
    EditorWidget *main = nullptr;
    CodeAssist *ca = nullptr;
    bool ok = false;
    AssistProject() {
        for (const char *f : {"helpers.py", "main.py"}) {
            QFile::copy(fixture((QStringLiteral("lspproj/") + f).toUtf8().constData()), dir.filePath(f));
            QFile(dir.filePath(f)).setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        }
        w = new MainWindow();
        w->pythonField()->setText(testPython());
        w->resize(1280, 820);
        w->show();
        if (!w->openProject(dir.path())) return;
        w->pythonField()->setText(testPython());
        // The project opened with the default interpreter; the box set after
        // it does not restart the server the way typing in it does, so restart
        // it here. Without this the server ran under whatever python3 is on
        // PATH, which only worked where that one had jedi-language-server too.
        w->restartLanguageServer();
        main = w->openPath(dir.filePath("main.py"));
        ca = w->codeAssist();
        ca->setAutoPopup(0, 0);  // off unless a case turns it on
        ok = main && waitFor([&] { return w->languageService()->isReady(); }, 60000);
    }
    ~AssistProject() {
        w->stopDebugging();
        waitFor([&] { return !w->session()->isActive(); }, 10000);
        delete w;
    }
    // A fresh indented line after row 6 (`    print(message)`), caret on it.
    void newLineInRun() {
        aced::Document *doc = main->document();
        const int end = static_cast<int>(doc->line(6).size());
        doc->insert({6, end}, "\n    ");
        main->setCursor({7, 4});
    }
    QString line(int row) const { return QString::fromStdString(main->document()->line(row)); }
};

void key(EditorWidget *ed, int k, const QString &text = QString(),
         Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent e(QEvent::KeyPress, k, mods, text);
    QCoreApplication::sendEvent(ed, &e);
    pump(20);
}

void type(EditorWidget *ed, const QString &s) {
    for (const QChar ch : s) key(ed, ch.toUpper().unicode(), QString(ch));
}

QStringList labels(QTreeWidget *list) {
    QStringList out;
    for (int i = 0; list && i < list->topLevelItemCount(); ++i) out << list->topLevelItem(i)->text(1);
    return out;
}

QPoint pointAt(EditorWidget *ed, aced::Position at) {
    ed->setCursor(at);
    const QRect r = static_cast<QWidget *>(ed)->inputMethodQuery(Qt::ImCursorRectangle).toRect();
    return QPoint(r.left() + 3, r.center().y());
}

}  // namespace

TEST(completion_after_a_dot_inserts_and_undoes_in_one_step) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.newLineInRun();
    type(p.main, "message.");
    CHECK(waitFor([&] { return p.ca->completionVisible(); }, 15000));
    CHECK(labels(p.ca->completionList()).contains("upper"));
    type(p.main, "up");
    CHECK(waitFor([&] { return labels(p.ca->completionList()).value(0) == "upper"; }, 5000));
    for (const QString &l : labels(p.ca->completionList())) CHECK(l.startsWith("up", Qt::CaseInsensitive));
    key(p.main, Qt::Key_Return);
    CHECK(!p.ca->completionVisible());
    CHECK(p.line(7) == "    message.upper");
    CHECK(p.main->cursor().column == 17);
    CHECK(p.main->undoEdit());
    CHECK(p.line(7) == "    message.up");
}

TEST(ctrl_space_completes_a_name_and_escape_closes) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.newLineInRun();
    type(p.main, "gr");
    CHECK(!p.ca->completionVisible());  // auto popup is off in these cases
    key(p.main, Qt::Key_Space, QStringLiteral(" "), Qt::ControlModifier);
    CHECK(waitFor([&] { return p.ca->completionVisible(); }, 15000));
    CHECK(labels(p.ca->completionList()).contains("greet"));
    CHECK(p.line(7) == "    gr");  // the space was not typed
    key(p.main, Qt::Key_Escape);
    CHECK(!p.ca->completionVisible());
    key(p.main, Qt::Key_Space, QStringLiteral(" "), Qt::ControlModifier);
    CHECK(waitFor([&] { return p.ca->completionVisible(); }, 15000));
    key(p.main, Qt::Key_Tab);
    CHECK(p.line(7) == "    greet");
}

TEST(completion_opens_by_itself_after_two_letters) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.ca->setAutoPopup(2, 0);
    p.newLineInRun();
    type(p.main, "j");
    pump(300);
    CHECK(!p.ca->completionVisible());
    type(p.main, "s");
    CHECK(waitFor([&] { return labels(p.ca->completionList()).contains("json"); }, 15000));
    CHECK(p.ca->completionVisible());
    // A character that cannot be part of a name closes it.
    type(p.main, " ");
    CHECK(!p.ca->completionVisible());
}

TEST(signature_help_shows_the_parameter_being_typed) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.newLineInRun();
    type(p.main, "greet(");
    CHECK(waitFor([&] { return p.ca->signatureVisible(); }, 15000));
    QLabel *tip = p.ca->signatureTip();
    CHECK(tip->property("plain").toString().contains("name"));
    CHECK(tip->text().contains("<b>name</b>"));
    type(p.main, "\"x\")");
    CHECK(waitFor([&] { return !p.ca->signatureVisible(); }, 15000));
}

TEST(hover_shows_documentation_when_not_paused) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    // Row 5: `    message = greet("peer1")`; greet starts at column 14.
    const QPoint pt = pointAt(p.main, {5, 15});
    p.ca->hoverAt(p.main, pt, p.main->viewport()->mapToGlobal(pt));
    CHECK(waitFor([&] { return p.ca->lastHover().contains("greet"); }, 15000));
    CHECK(p.ca->lastHover().contains("name"));
    // Past the end of a line: nothing.
    const QPoint blank = pointAt(p.main, {2, 0});
    p.ca->hoverAt(p.main, blank, p.main->viewport()->mapToGlobal(blank));
    CHECK(waitFor([&] { return p.ca->lastHover().isEmpty(); }, 5000));
}

TEST(hover_shows_the_live_value_while_paused) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.w->toggleBreakpoint(p.main, 6);  // print(message)
    p.w->findChild<QAction *>("start")->trigger();
    CHECK(waitFor([&] { return p.w->session()->state() == DebugSession::State::Stopped &&
                               p.w->currentFrameId() != 0; }, 30000));
    // Row 6: `    print(message)`; message starts at column 10.
    const QPoint pt = pointAt(p.main, {6, 12});
    p.ca->hoverAt(p.main, pt, p.main->viewport()->mapToGlobal(pt));
    CHECK(waitFor([&] { return p.ca->lastHover().contains("message = 'hello peer1'"); }, 15000));
    CHECK(p.ca->lastHover().contains("(str)"));
}

TEST(hover_on_a_problem_row_shows_the_problem_first) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.main->document()->insert({6, 4}, "print(\n    ");
    CHECK(waitFor([&] { return p.w->problemsView()->topLevelItemCount() == 1; }, 15000));
    const auto diags = p.w->languageService()->diagnosticsFor(p.main);
    if (diags.isEmpty()) { CHECK(false); return; }
    const int row = diags.first().range.start.row;
    const QPoint pt = pointAt(p.main, {row, 5});
    p.ca->hoverAt(p.main, pt, p.main->viewport()->mapToGlobal(pt));
    CHECK(waitFor([&] { return p.ca->lastHover().startsWith("Error:"); }, 15000));
}

// ANYDEBUG_SHOT=/tmp/shot writes /tmp/shot-completion.png and
// /tmp/shot-signature.png.
TEST(assist_screenshot) {
    const QString shot = qEnvironmentVariable("ANYDEBUG_SHOT");
    if (shot.isEmpty()) return;
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.newLineInRun();
    type(p.main, "json.");
    waitFor([&] { return p.ca->completionVisible(); }, 15000);
    type(p.main, "d");
    pump(300);
    p.w->grab().save(shot + "-completion.png");
    type(p.main, "um");
    key(p.main, Qt::Key_Return);
    type(p.main, "(message, ");
    waitFor([&] { return p.ca->signatureVisible() && p.ca->signatureTip()->text().contains("<b>"); }, 15000);
    pump(300);
    p.w->grab().save(shot + "-signature.png");
}

TEST(hover_docstrings_are_reflowed_into_paragraphs) {
    const QString text = QStringLiteral(
        "def send_command(self, command_string: str, expect_string: str=None) -> str\n"
        "---\n"
        "Execute command_string on the SSH channel using a pattern-based mechanism. Generally\n"
        "used for show commands. By default this method will keep waiting to receive data until the\n"
        "network device prompt is detected.\n"
        "\n"
        ":param command_string: The command to be executed on the remote device.\n"
        "\n"
        ":param expect_string: Regular expression pattern to use for determining end of output.\n"
        "    If left blank will default to being based on router prompt.\n"
        "- one\n"
        "- two\n"
        "Full name: netmiko.base_connection.BaseConnection.send_command");
    const CodeAssist::HoverDoc d = CodeAssist::parseHover(text, false);
    CHECK(d.signature.startsWith("def send_command(self"));
    CHECK(d.fullName == "netmiko.base_connection.BaseConnection.send_command");
    CHECK_EQ(d.paragraphs.size(), 3);
    CHECK(d.paragraphs.value(0) == "Execute command_string on the SSH channel using a pattern-based "
                                   "mechanism. Generally used for show commands. By default this method "
                                   "will keep waiting to receive data until the network device prompt is "
                                   "detected.");
    // The indented continuation joins its :param; list items keep their lines.
    CHECK(d.paragraphs.value(2) == ":param expect_string: Regular expression pattern to use for "
                                   "determining end of output. If left blank will default to being "
                                   "based on router prompt.\n- one\n- two");
    const QString brief = CodeAssist::hoverPlain(d, true);
    CHECK(brief.contains("Execute command_string"));
    CHECK(!brief.contains(":param"));
    CHECK(brief.endsWith("F1: full documentation"));
    CHECK(CodeAssist::hoverHtml(d, false).contains("netmiko.base_connection"));
}

TEST(hover_is_brief_and_f1_opens_the_whole_docstring) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    // Row 7: `    return json.dumps({"m": message})`; dumps at column 16.
    const QPoint pt = pointAt(p.main, {7, 18});
    p.ca->hoverAt(p.main, pt, p.main->viewport()->mapToGlobal(pt));
    CHECK(waitFor([&] { return p.ca->lastHover().contains("Serialize"); }, 15000));
    CHECK(p.ca->lastHover().contains("F1: full documentation"));
    CHECK(!p.ca->lastHover().contains("skipkeys`` is true"));
    // F1, with the caret on dumps.
    p.main->setCursor({7, 18});
    p.w->findChild<QAction *>("quickDocumentation")->trigger();
    CHECK(waitFor([&] { return p.ca->lastDocWindow() != nullptr; }, 15000));
    auto *v = qobject_cast<ValueViewer *>(p.ca->lastDocWindow());
    CHECK(v && v->windowTitle().contains("dumps"));
    // One paragraph, its hand-wrapped lines joined.
    CHECK(v && v->text().contains("If ``skipkeys`` is true then ``dict`` keys that are not basic types "
                                  "(``str``"));
    CHECK(v && v->text().contains("Full name: json.dumps"));
}

TEST(diagnostics_wait_until_typing_pauses) {
    AssistProject p;
    if (!p.ok) { CHECK(false); return; }
    p.w->setDiagnosticsDelay(700);
    aced::Document *doc = p.main->document();
    doc->insert({6, 4}, "print(\n    ");
    // Keep typing elsewhere, every 200 ms, for 1.6 s: nothing shown yet.
    QTreeWidget *problems = p.w->problemsView();
    bool shownWhileTyping = false;
    for (int i = 0; i < 8; ++i) {
        doc->insert({0, 0}, "#");
        Q_EMIT p.main->textChanged();
        pump(200);
        if (problems->topLevelItemCount()) shownWhileTyping = true;
    }
    CHECK(!shownWhileTyping);
    CHECK(waitFor([&] { return !p.w->languageService()->diagnosticsFor(p.main).isEmpty(); }, 5000));
    CHECK(waitFor([&] { return problems->topLevelItemCount() == 1; }, 5000));
}
