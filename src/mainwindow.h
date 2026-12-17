// src/mainwindow.h
//
// The debugger window: editor tabs from anyeditqt, a toolbar, and four docks
// (call stack, variables, watch, console). All protocol work goes through
// DebugSession; this class only turns its signals into widget state and user
// actions into its calls.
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
#include "debugsession.h"

class QAction;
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

    // F5: start the current tab's script, or continue if paused.
    void startOrContinue();
    void stopDebugging();

    DebugSession *session() { return &session_; }
    QTreeWidget *variablesTree() const { return vars_; }
    QTreeWidget *watchTree() const { return watch_; }
    QListWidget *stackView() const { return stack_; }
    QPlainTextEdit *consoleView() const { return console_; }
    QLineEdit *pythonField() const { return pythonEdit_; }
    QLineEdit *replField() const { return replInput_; }
    int currentFrameId() const { return currentFrameId_; }

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void buildActions();
    void buildDocks();
    void loadSettings();
    void saveSettings();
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

    QAction *openAct_ = nullptr;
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
