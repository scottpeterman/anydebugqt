// src/main.cpp
//
//   anydebugqt [script.py ...]     open the files, first one current
//   anydebugqt --check             print what it found and exit (smoke test)
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QLibraryInfo>
#include <cstdio>

#include "aced/grammar.h"
#include "grammarpath.h"
#include "mainwindow.h"

#ifndef ANYDEBUG_VERSION
#define ANYDEBUG_VERSION "dev"
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("anydebugqt");
    QApplication::setOrganizationName("anydebugqt");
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

    MainWindow w;
    const QStringList files = cli.positionalArguments();
    for (const QString &f : files) w.openPath(f);
    if (!files.isEmpty()) w.openPath(files.first());
    w.show();
    return app.exec();
}
