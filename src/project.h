// src/project.h
//
// A project is a folder, as in VS Code and PyCharm. Its settings live in
// <root>/.anydebugqt/, created the first time the folder is opened:
//
//   project.json     shareable: interpreter, script arguments, tree exclusions
//   workspace.json   per user: open tabs and carets, watches, expanded folders
//   .gitignore       lists workspace.json, so committing the folder shares
//                    only project.json
//
// Breakpoints are deliberately not saved. They last as long as their tab.
//
// Paths inside the project are stored relative to the root with forward
// slashes; a file outside it (opened with File > Open) keeps its absolute
// path. The root itself is canonical, as DebugSession::normalizePath() makes
// every editor path, so the two compare directly.
//
// A file that exists but does not parse is reported and then left alone:
// save() does not overwrite it, so a hand edit with a stray comma is not
// replaced by defaults.
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

class Project {
public:
    static constexpr const char *kDirName = ".anydebugqt";

    struct OpenFile {
        QString path;  // absolute
        int row = 0;
        int column = 0;
        bool operator==(const OpenFile &o) const {
            return path == o.path && row == o.row && column == o.column;
        }
    };

    // Loads or creates <root>/.anydebugqt/. False only when the folder does
    // not exist or the settings folder cannot be created. A settings file that
    // does not parse is not a failure: its fields keep their defaults and
    // warnings() says why.
    bool open(const QString &root, QString *error = nullptr);
    bool save(QString *error = nullptr) const;

    QString root() const { return root_; }
    QString name() const;
    QString settingsDir() const;
    QStringList warnings() const { return warnings_; }

    // project.json
    QString interpreter;  // as typed: empty, a name on PATH, or a path
    QString args;
    QStringList exclude = defaultExcludes();

    // workspace.json
    QVector<OpenFile> openFiles;
    QString currentFile;    // absolute
    QStringList watches;
    QStringList expanded;   // absolute folder paths

    static QStringList defaultExcludes();

    // A venv in the root: .venv first, then venv. Empty if neither has an
    // interpreter.
    QString detectedPython() const;
    // What a run should use: the interpreter from project.json made absolute
    // against the root when it is a relative path, else the detected venv,
    // else empty (the caller's default).
    QString effectivePython() const;

    QString relative(const QString &absolute) const;
    QString absolute(const QString &stored) const;
    bool contains(const QString &absolute) const;

private:
    QString root_;
    QStringList warnings_;
    bool projectReadable_ = true;    // false: project.json exists but is broken
    bool workspaceReadable_ = true;
};
