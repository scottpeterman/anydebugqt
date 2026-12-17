// src/main.cpp
//
//   anydebugqt [script.py ...]     open the files, first one current
//   anydebugqt --check             print what it found and exit (smoke test)
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QLibraryInfo>
#include <cstdio>

#include "aced/grammar.h"
#include "grammarpath.h"
#include "mainwindow.h"

#ifndef ANYDEBUG_VERSION
#define ANYDEBUG_VERSION "dev"
#endif

namespace {

// macOS delivers "Open With", a drop on the Dock icon and a double-click on a
// .py the app is registered for as QFileOpenEvent, not as argv -- and can do
// it before the window exists. Held until there is a window to open them in.
class FileOpenFilter : public QObject {
public:
    MainWindow *window = nullptr;
    QStringList pending;
    bool eventFilter(QObject *obj, QEvent *e) override {
        if (e->type() != QEvent::FileOpen) return QObject::eventFilter(obj, e);
        const QString f = static_cast<QFileOpenEvent *>(e)->file();
        if (window) window->openPath(f);
        else pending << f;
        return true;
    }
};

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("anydebugqt");
    // No organization name: Qt puts per-app data under <org>/<app>, and with
    // both "anydebugqt" the debugpy logs landed in anydebugqt/anydebugqt/.
    // Settings are unaffected -- MainWindow names them explicitly.
    QApplication::setApplicationVersion(QStringLiteral(ANYDEBUG_VERSION));

    QCommandLineParser cli;
    cli.setApplicationDescription("Qt front end for debugging Python with debugpy");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption check("check", "Print the grammar corpus and Qt version, then exit.");
    cli.addOption(check);
    cli.addPositionalArgument("files", "Python files to open.", "[files...]");
    cli.process(app);

    if (cli.isSet(check)) {
        // No event loop: this is what a packaging smoke test runs.
        const QString corpus = findGrammarCorpus();
        aced::Grammar g;
        const bool ok = !corpus.isEmpty() && g.loadFile(corpus.toStdString());
        std::printf("grammars: %s\n", corpus.isEmpty() ? "(none)" : qPrintable(corpus));
        std::printf("modes: %d\n", ok ? static_cast<int>(g.modes().size()) : 0);
        std::printf("qt: %s\n", qVersion());
        return ok ? 0 : 1;
    }

    FileOpenFilter fileOpen;
    app.installEventFilter(&fileOpen);

    MainWindow w;
    fileOpen.window = &w;
    for (const QString &f : std::as_const(fileOpen.pending)) w.openPath(f);
    const QStringList files = cli.positionalArguments();
    for (const QString &f : files) w.openPath(f);
    if (!files.isEmpty()) w.openPath(files.first());
    w.show();
    return app.exec();
}
