// src/mainwindow.h
//
// The debugger window: editor tabs from anyeditqt, a toolbar, the project
// tree on the left and four docks on the right and bottom (variables, watch,
// call stack, console). All protocol work goes through DebugSession; this
// class only turns its signals into widget state and user actions into its
// calls.
//
// Without a project, the interpreter, arguments and watches are app-wide, in
// QSettings. With one, they belong to the project: interpreter and arguments
// in .anydebugqt/project.json, watches with the open tabs in workspace.json.
#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <memory>

#include "acedqt/editorwidget.h"
#include "acedqt/palette.h"
#include "appearance.h"
#include "debugsession.h"
#include "project.h"

class QAction;
class QActionGroup;
class QDockWidget;
class QMenu;
class ProjectTree;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace aced {
class Grammar;
}

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Opens `path` in a tab, or brings its tab forward. Null if it cannot be
    // read.
    acedqt::EditorWidget *openPath(const QString &path);
    acedqt::EditorWidget *editorForPath(const QString &path) const;
    acedqt::EditorWidget *currentEditor() const;
    QString pathOf(acedqt::EditorWidget *ed) const;

    // Breakpoint rows (0-based) of one editor that are sent to the adapter:
    // enabled and unverified, not disabled.
    static QVector<int> breakpointLines(const acedqt::EditorWidget *ed);
    void toggleBreakpoint(acedqt::EditorWidget *ed, int row);

    void addWatch(const QString &expression);
    QStringList watchExpressions() const;

    // A folder as the project: its tree on the left, its root the working
    // directory for runs, its tabs and watches restored. Saves and closes the
    // project open now first; false if that was cancelled (unsaved changes)
    // or the folder cannot be used.
    bool openProject(const QString &dir);
    // False if cancelled over unsaved changes.
    bool closeProject();
    // At launch: the project open when the app last closed, if the setting
    // allows and the folder still exists.
    bool reopenLastProject();
    Project *project() const { return project_.get(); }
    ProjectTree *projectTree() const { return tree_; }
    // Opens path and starts debugging it. Right-click > Debug in the tree.
    void debugFile(const QString &path);

    // View > Appearance. Saved app-wide. The editor follows: the dark palette
    // (Tomorrow Night) on a dark result, the light one (Dayfold) on a light.
    void setAppearance(appearance::Mode m);
    appearance::Mode appearanceMode() const { return appearance_; }
    bool isDark() const { return dark_; }
    const acedqt::Palette &editorPalette() const { return palette_; }

    // F5: start the current tab's script, or continue if paused.
    void startOrContinue();
    void stopDebugging();

    DebugSession *session() { return &session_; }
    QTreeWidget *variablesTree() const { return vars_; }
    QTreeWidget *watchTree() const { return watch_; }
    QListWidget *stackView() const { return stack_; }
    QPlainTextEdit *consoleView() const { return console_; }
    QLineEdit *pythonField() const { return pythonEdit_; }
    QLineEdit *argsField() const { return argsEdit_; }
    QLineEdit *replField() const { return replInput_; }
    int currentFrameId() const { return currentFrameId_; }

protected:
    void closeEvent(QCloseEvent *e) override;
    // Follows the desktop while the appearance is System. Not
    // QStyleHints::colorSchemeChanged, which is Qt 6.5+: ApplicationPalette-
    // Change and ThemeChange are delivered on every Qt 6.
    bool event(QEvent *e) override;

private:
    void buildActions();
    void buildDocks();
    void loadSettings();
    void saveSettings();
    void loadAppRunSettings();
    void captureWorkspace();
    void restoreWorkspace();
    void setWatches(const QStringList &expressions);
    void updatePythonPlaceholder();
    void applyEditorColors(bool dark);
    void rebuildRecentMenu();
    void openFolderDialog();
    // Asks once about every modified tab; then closes them all.
    bool closeAllTabs();
    void forceCloseEditor(acedqt::EditorWidget *ed);
    void onPathRenamed(const QString &from, const QString &to);
    void onPathRemoved(const QString &path);
    void updateActions();
    void updateTitle();

    void onStateChanged(DebugSession::State s);
    void onStopped(const QString &reason, const QString &description,
                   const QVector<DebugSession::StackFrame> &frames);
    void onResumed();
    void onTerminated(int exitCode, bool killed);
    void setTrafficLogging(bool on);
    void onBreakpointsUpdated(const QString &path, const QVector<int> &requested,
                              const QVector<DebugSession::BreakpointResult> &results);
    void onMarkersChanged(acedqt::EditorWidget *ed);
    void flushBreakpoints();

    void selectFrame(int index);
    void clearExecution();
    void clearPausedViews();
    void refreshWatches();
    void evaluateWatch(QTreeWidgetItem *item);
    // A tree item whose children come from a variablesReference.
    void setLazyChildren(QTreeWidgetItem *item, int ref);
    void fillChildren(QTreeWidgetItem *item);
    void addVariableItems(QTreeWidgetItem *parent, const QVector<DebugSession::Variable> &vars);

    void appendConsole(const QString &text, bool isError);
    void appendConsoleColored(const QString &text, const QColor &color);
    void runRepl();
    bool saveEditor(acedqt::EditorWidget *ed);
    void openDialog();
    void closeTab(int index);
    void resetBreakpointKinds();

    DebugSession session_;
    std::unique_ptr<Project> project_;
    QString defaultPython_;  // the session's own default, before any setPython()
    bool restoring_ = false; // a project's state is being put back: don't save
    // Python and Args as the current run started with them. The fields are
    // read-only during a run; if either has changed by the time the run ends,
    // it is put back and the console says so.
    QString runPython_;
    QString runArgs_;
    bool runFieldsSet_ = false;
    appearance::Mode appearance_ = appearance::Mode::System;
    bool dark_ = false;      // what the appearance resolved to
    QActionGroup *appearanceGroup_ = nullptr;
    std::unique_ptr<aced::Grammar> grammar_;
    acedqt::Palette palette_;

    QTabWidget *tabs_ = nullptr;
    QListWidget *stack_ = nullptr;
    QTreeWidget *vars_ = nullptr;
    QTreeWidget *watch_ = nullptr;
    QLineEdit *watchInput_ = nullptr;
    QPlainTextEdit *console_ = nullptr;
    QLineEdit *replInput_ = nullptr;
    QLineEdit *pythonEdit_ = nullptr;
    QLineEdit *argsEdit_ = nullptr;
    QLabel *stateLabel_ = nullptr;
    ProjectTree *tree_ = nullptr;
    QDockWidget *treeDock_ = nullptr;
    QMenu *recentMenu_ = nullptr;

    QAction *openAct_ = nullptr;
    QAction *openFolderAct_ = nullptr;
    QAction *closeProjectAct_ = nullptr;
    QAction *saveAct_ = nullptr;
    QAction *startAct_ = nullptr;
    QAction *stopAct_ = nullptr;
    QAction *pauseAct_ = nullptr;
    QAction *overAct_ = nullptr;
    QAction *intoAct_ = nullptr;
    QAction *outAct_ = nullptr;
    QAction *bpAct_ = nullptr;

    // Normalized path -> editor. The path is what DAP speaks.
    QHash<QString, acedqt::EditorWidget *> editors_;

    QVector<DebugSession::StackFrame> frames_;
    int currentFrameId_ = 0;
    // One counter per tree, bumped before anything deletes items from it. A
    // variables or evaluate response that comes back under an older number is
    // for items that may be gone, and is dropped. Two counters, not one, so
    // adding a watch does not cancel the Locals that are still loading.
    int varsGen_ = 0;
    int watchGen_ = 0;

    // Execution decorations currently placed, so they can be taken down.
    struct Decoration {
        QPointer<acedqt::EditorWidget> editor;
        int markerId = 0;
        int highlightId = 0;
    };
    QVector<Decoration> decorations_;

    // Marker changes coalesce into one setBreakpoints per file.
    QTimer bpTimer_;
    QSet<acedqt::EditorWidget *> bpDirty_;
    // Set while this window itself rewrites markers in answer to the
    // adapter, so those edits are not sent straight back.
    bool syncingMarkers_ = false;

    QMetaObject::Connection trafficConn_;
    QAction *trafficAct_ = nullptr;
};
