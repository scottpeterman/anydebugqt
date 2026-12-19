// tests/test_language.cpp
//
// The language server against a real jedi-language-server: started under the
// project's interpreter, kept in step with edits, and asked where things are
// defined and used. tests/fixtures/lspproj is a two-file project: main.py
// calls helpers.greet and json.dumps.
#include <QAction>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcess>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <ostream>

#include "aced/document.h"
#include "mainwindow.h"
#include "testutil.h"

using acedqt::EditorWidget;

namespace {

struct LspProject {
    QTemporaryDir dir;
    MainWindow *w = nullptr;
    EditorWidget *main = nullptr;
    bool ok = false;
    LspProject() {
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
        ok = main && waitFor([&] { return w->languageService()->isReady(); }, 60000);
    }
    ~LspProject() { delete w; }
    QString path(const char *f) const { return QDir(dir.path()).canonicalPath() + "/" + f; }
};

QString currentPath(MainWindow *w) { return w->currentEditor() ? w->pathOf(w->currentEditor()) : QString(); }

}  // namespace

TEST(the_language_server_starts_under_the_project_interpreter) {
    LspProject p;
    CHECK(p.ok);
    if (!p.ok) {
        std::fprintf(stderr, "lsp: %s\n", qUtf8Printable(p.w->languageService()->client()->lastError()));
        return;
    }
    LspClient *c = p.w->languageService()->client();
    CHECK(c->positionEncoding() == "utf-8");
    CHECK(c->rootDir() == QDir(p.dir.path()).canonicalPath() || c->rootDir() == p.dir.path());
    CHECK(p.w->findChild<QLabel *>("languageServerStatus")->text().startsWith("Python LS"));
}

TEST(go_to_definition_opens_the_target_and_back_returns) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    // Row 5 is `    message = greet("peer1")`; column 15 is inside greet.
    p.w->goToDefinition(p.main, {5, 15});
    CHECK(waitFor([&] { return currentPath(p.w) == p.path("helpers.py"); }, 15000));
    CHECK(p.w->currentEditor() && p.w->currentEditor()->cursor().row == 0);
    CHECK(p.w->navigateBack());
    CHECK(currentPath(p.w) == p.path("main.py"));
    CHECK(p.main->cursor().row == 5);
}

TEST(go_to_definition_reaches_the_standard_library) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    // Row 7 is `    return json.dumps({"m": message})`; column 17 is in dumps.
    p.w->goToDefinition(p.main, {7, 17});
    CHECK(waitFor([&] { return currentPath(p.w).endsWith("json/__init__.py"); }, 15000));
    EditorWidget *ed = p.w->currentEditor();
    CHECK(ed && QString::fromStdString(ed->document()->line(ed->cursor().row)).contains("def dumps"));
}

TEST(cmd_click_goes_to_definition) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    // Where on screen row 5 column 16 is: the caret's own rectangle.
    p.main->setCursor({5, 16});
    // inputMethodQuery is protected on EditorWidget and public on QWidget.
    const QRectF r = static_cast<QWidget *>(p.main)->inputMethodQuery(Qt::ImCursorRectangle).toRectF();
    const QPointF pt(r.center().x() + 1, r.center().y());
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, pt, p.main->viewport()->mapToGlobal(pt), Qt::LeftButton,
                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                      Qt::ControlModifier);
        QCoreApplication::sendEvent(p.main->viewport(), &e);
    }
    CHECK(waitFor([&] { return currentPath(p.w) == p.path("helpers.py"); }, 15000));
}

TEST(find_references_lists_every_use_by_file) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    EditorWidget *helpers = p.w->openPath(p.dir.filePath("helpers.py"));
    if (!helpers) { CHECK(false); return; }
    p.w->findReferences(helpers, {0, 5});  // `def greet`
    QTreeWidget *refs = p.w->referencesView();
    CHECK(waitFor([&] { return refs->topLevelItemCount() == 2; }, 15000));
    CHECK(p.w->bottomPanel()->currentWidget() == refs);
    int uses = 0;
    bool sawCall = false;
    for (int i = 0; i < refs->topLevelItemCount(); ++i)
        for (int j = 0; j < refs->topLevelItem(i)->childCount(); ++j) {
            ++uses;
            if (refs->topLevelItem(i)->child(j)->text(1).contains("greet(\"peer1\")")) sawCall = true;
        }
    CHECK(uses >= 3);  // the def, the import, the call
    CHECK(sawCall);
    // The tab closes.
    Q_EMIT p.w->bottomPanel()->tabCloseRequested(p.w->bottomPanel()->indexOf(refs));
    CHECK(p.w->bottomPanel()->indexOf(refs) < 0);
}

TEST(edits_reach_the_server_incrementally) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    aced::Document *doc = p.main->document();
    // A new function above run(), and a call to it inside run().
    doc->insert({4, 0}, "def added():\n    return 1\n\n\n");
    doc->insert({10, 4}, "added()\n    ");
    CHECK(QString::fromStdString(doc->line(10)).trimmed() == "added()");
    p.w->goToDefinition(p.main, {10, 6});
    CHECK(waitFor([&] { return p.main->cursor().row == 4; }, 15000));
    // And a removal: take the call out again, then ask about greet, whose
    // line has moved back up by one.
    doc->remove({{10, 4}, {11, 4}});
    p.w->goToDefinition(p.main, {9, 15});
    CHECK(waitFor([&] { return currentPath(p.w) == p.path("helpers.py"); }, 15000));
}

TEST(a_syntax_error_is_listed_in_problems_and_cleared_when_fixed) {
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    aced::Document *doc = p.main->document();
    const int rows = doc->lineCount();
    doc->insert({rows - 1, static_cast<int>(doc->line(rows - 1).size())}, "\ndef broken(:\n");
    QTreeWidget *problems = p.w->problemsView();
    CHECK(waitFor([&] { return problems->topLevelItemCount() == 1; }, 15000));
    CHECK(problems->topLevelItemCount() && problems->topLevelItem(0)->text(0).startsWith("main.py"));
    CHECK(p.w->bottomPanel()->tabText(1).startsWith("Problems ("));
    CHECK(p.w->findChild<QLabel *>("languageServerStatus")->text().contains("error"));
    // Fixed: gone from the list.
    doc->remove({{rows - 1, static_cast<int>(doc->line(rows - 1).size())}, {doc->lineCount() - 1, 0}});
    CHECK(waitFor([&] { return problems->topLevelItemCount() == 0; }, 15000));
    CHECK(p.w->bottomPanel()->tabText(1) == "Problems");
}

TEST(a_python_without_jedi_language_server_is_reported) {
    QTemporaryDir venv;
    QProcess mk;
    mk.start(testPython(), {"-m", "venv", "--without-pip", venv.path()});
    if (!mk.waitForFinished(60000) || mk.exitCode() != 0) { CHECK(false); return; }
    QTemporaryDir dir;
    QFile::copy(fixture("lspproj/main.py"), dir.filePath("main.py"));
    auto *w = new MainWindow();
    w->resize(1280, 820);
    w->show();
#ifdef Q_OS_WIN
    const QString venvPython = venv.filePath("Scripts/python.exe");
#else
    const QString venvPython = venv.filePath("bin/python");
#endif
    w->pythonField()->setText(venvPython);
    w->openProject(dir.path());
    w->pythonField()->setText(venvPython);
    Q_EMIT w->pythonField()->editingFinished();
    w->openPath(dir.filePath("main.py"));
    CHECK(waitFor([&] { return w->languageService()->state() == LspClient::State::Failed; }, 30000));
    CHECK(w->languageService()->client()->lastError().contains("pip install jedi-language-server"));
    CHECK(w->findChild<QLabel *>("languageServerStatus")->text().contains("off"));
    CHECK(w->consoleView()->toPlainText().contains("jedi-language-server is not installed"));
    delete w;
}

// PYBENCHIDE_SHOT=/tmp/shot writes /tmp/shot-problems.png (a syntax error: the
// row band and the Problems tab) and /tmp/shot-references.png.
TEST(language_screenshot) {
    const QString shot = qEnvironmentVariable("PYBENCHIDE_SHOT");
    if (shot.isEmpty()) return;
    LspProject p;
    if (!p.ok) { CHECK(false); return; }
    aced::Document *doc = p.main->document();
    doc->insert({6, 0}, "    print(message\n");
    waitFor([&] { return p.w->problemsView()->topLevelItemCount() == 1; }, 15000);
    p.w->bottomPanel()->setCurrentWidget(p.w->problemsView());
    pump(400);
    p.w->grab().save(shot + "-problems.png");
    doc->remove({{6, 0}, {7, 0}});
    waitFor([&] { return p.w->problemsView()->topLevelItemCount() == 0; }, 15000);
    EditorWidget *helpers = p.w->openPath(p.dir.filePath("helpers.py"));
    p.w->findReferences(helpers, {0, 5});
    waitFor([&] { return p.w->referencesView()->topLevelItemCount() == 2; }, 15000);
    pump(400);
    p.w->grab().save(shot + "-references.png");
}
