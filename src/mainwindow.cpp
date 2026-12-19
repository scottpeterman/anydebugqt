// src/mainwindow.cpp
#include "mainwindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QPushButton>
#include <QHBoxLayout>
#include <QFrame>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QComboBox>
#include <QListWidget>
#include <QComboBox>
#include <QMouseEvent>
#include <QMap>
#include <QToolTip>
#include <QClipboard>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QShortcut>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>
#include <optional>

#include "aced/document.h"
#include "aced/grammar.h"
#include "editcommands.h"
#include "findbar.h"
#include "grammarpath.h"
#include "projecttree.h"
#include "recents.h"
#include "runconfigdialog.h"
#include "toolicons.h"
#include "terminaltab.h"

#ifndef PYBENCHIDE_VERSION
#define PYBENCHIDE_VERSION "dev"
#endif

using acedqt::EditorWidget;
using LM = acedqt::EditorWidget::LineMarker;

namespace {

constexpr int kRefRole = Qt::UserRole + 1;
constexpr int kLoadedRole = Qt::UserRole + 2;
constexpr int kFrameRole = Qt::UserRole + 3;
constexpr int kExprRole = Qt::UserRole + 4;
constexpr int kPathRole = Qt::UserRole + 5;  // Problems and References rows
constexpr int kRowRole = Qt::UserRole + 6;
constexpr int kColRole = Qt::UserRole + 7;  // evaluateName, or the expression
constexpr int kLibraryRole = Qt::UserRole + 8;  // Call Stack: a library frame
// The run configuration box's special entries, as item data. A configuration's
// own entry carries its name, which can be neither of these.
// "\x01" "..." as two literals: a hex escape runs on through every hex digit
// after it, so "\x01current" and "\x01edit" are one out-of-range escape each,
// which MSVC refuses (C7744) and GCC and Clang only warn about.
const QString kCurrentFileItem = QStringLiteral("\x01" "current-file");
const QString kEditConfigsItem = QStringLiteral("\x01" "edit");
const char *kPlaceholder = "\u2026";  // the dummy child that makes an item expandable

bool rowHas(const EditorWidget *ed, LM kind, int row) {
    const std::vector<int> rows = ed->lineMarkerRows(kind);
    return std::binary_search(rows.begin(), rows.end(), row);
}

// Any kind of breakpoint on the row: verified, unverified or disabled.
bool hasBreakpointAt(const EditorWidget *ed, int row) {
    return rowHas(ed, LM::Breakpoint, row) || rowHas(ed, LM::UnverifiedBreakpoint, row) ||
           rowHas(ed, LM::DisabledBreakpoint, row);
}

}  // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setObjectName("pybenchide");
    resize(1280, 820);

    grammar_ = std::make_unique<aced::Grammar>();
    const QString corpus = findGrammarCorpus();
    if (corpus.isEmpty() || !grammar_->loadFile(corpus.toStdString())) grammar_.reset();

    auto *central = new QWidget(this);
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    // PyCharm's banner over a library file: where the debugger has taken you,
    // that it is not yours to edit, and the way to edit it anyway.
    libraryBar_ = new QFrame(central);
    libraryBar_->setObjectName("libraryBar");
    auto *barLayout = new QHBoxLayout(libraryBar_);
    barLayout->setContentsMargins(8, 4, 8, 4);
    libraryBarText_ = new QLabel(libraryBar_);
    libraryBarText_->setObjectName("libraryBarText");
    libraryBarText_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    barLayout->addWidget(libraryBarText_, 1);
    auto *editAnyway = new QPushButton(tr("Edit Anyway"), libraryBar_);
    editAnyway->setObjectName("editAnyway");
    connect(editAnyway, &QPushButton::clicked, this,
            [this] { unlockLibraryEditor(currentEditor()); });
    barLayout->addWidget(editAnyway);
    libraryBar_->hide();
    centralLayout->addWidget(libraryBar_);
    // The file under the tab changed or went on disk. Same place and look as
    // the library bar; the two never apply to one tab at once in practice,
    // and if they do both show.
    diskBar_ = new QFrame(central);
    diskBar_->setObjectName("diskBar");
    auto *diskLayout = new QHBoxLayout(diskBar_);
    diskLayout->setContentsMargins(8, 4, 8, 4);
    diskBarText_ = new QLabel(diskBar_);
    diskBarText_->setObjectName("diskBarText");
    diskBarText_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diskLayout->addWidget(diskBarText_, 1);
    diskTake_ = new QPushButton(diskBar_);
    diskTake_->setObjectName("diskTake");
    diskKeep_ = new QPushButton(diskBar_);
    diskKeep_->setObjectName("diskKeep");
    connect(diskTake_, &QPushButton::clicked, this,
            [this] { resolveDiskBar(currentEditor(), true); });
    connect(diskKeep_, &QPushButton::clicked, this,
            [this] { resolveDiskBar(currentEditor(), false); });
    diskLayout->addWidget(diskTake_);
    diskLayout->addWidget(diskKeep_);
    diskBar_->hide();
    centralLayout->addWidget(diskBar_);
    connect(&fileWatch_, &FileWatch::changed, this, &MainWindow::onDiskChanged);
    connect(&fileWatch_, &FileWatch::removed, this, &MainWindow::onDiskRemoved);
    // Back at the front: check everything, as PyCharm syncs on activation.
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState st) {
                if (st == Qt::ApplicationActive) fileWatch_.recheckAll();
            });
    tabs_ = new QTabWidget(central);
    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    centralLayout->addWidget(tabs_, 1);
    // Under the text, as in anyeditqt (and Sublime, Qt Creator): one bar for
    // every tab, following whichever is in front. A sibling of the tabs, not
    // a toolbar, so it cannot be dragged off somewhere it makes no sense.
    findBar_ = new FindBar(central);
    findBar_->setObjectName("findBar");
    findBar_->hide();
    centralLayout->addWidget(findBar_);
    connect(findBar_, &FindBar::statusChanged, this, [this](const QString &t) {
        statusBar()->showMessage(t, t.isEmpty() ? 1 : 4000);
    });
    setCentralWidget(central);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(tabs_, &QTabWidget::currentChanged, this, [this] {
        updateTitle();
        updateActions();
        updateLibraryBar();
        updateDiskBar();
        if (findBar_) {
            findBar_->setEditor(currentEditor());
            if (findBar_->isVisible()) findBar_->refresh();
        }
        // The tree follows the editor, as PyCharm's Always Select Opened File.
        if (project_ && !restoring_)
            if (EditorWidget *ed = currentEditor()) tree_->revealPath(pathOf(ed));
    });
    defaultPython_ = DebugSession().python();
    confirmRerun_ = [this](const QString &title) {
        return QMessageBox::question(this, tr("Already running"),
                                     tr("'%1' is running. Stop it and start it again?").arg(title),
                                     QMessageBox::Yes | QMessageBox::Cancel,
                                     QMessageBox::Yes) == QMessageBox::Yes;
    };

    bpTimer_.setSingleShot(true);
    bpTimer_.setInterval(150);
    connect(&bpTimer_, &QTimer::timeout, this, &MainWindow::flushBreakpoints);

    // Before any editor exists, so the first tab already has the right
    // colours.
    appearance_ = appearance::saved();
    dark_ = appearance::apply(qApp, appearance_);
    palette_ = dark_ ? acedqt::Palette::tomorrowNight() : acedqt::Palette::dayfold();

    // Fonts before any widget exists, so nothing is laid out twice.
    baseUiFont_ = QApplication::font();
    QString settingsError;
    const bool settingsOk = settings_.load(&settingsError);
    QApplication::setFont(AppSettings::resolve(settings_.uiFontSpec(), baseUiFont_));
    connect(&settings_, &AppSettings::changed, this, [this] {
        applyFonts();
        // A new tools interpreter takes over the language server at once; the
        // debugger picks it up at the next run.
        if (settings_.toolsPython() != lspToolsPython_ &&
            lang_.state() != LspClient::State::Stopped)
            restartLanguageServer();
        statusBar()->showMessage(tr("Settings reloaded"), 4000);
    });
    connect(&settings_, &AppSettings::loadFailed, this, [this](const QString &m) {
        appendConsole(tr("[pybenchide] settings not applied: %1\n").arg(m), true);
        statusBar()->showMessage(tr("settings.json not applied; see the Console"), 8000);
    });

    buildActions();
    buildDocks();
    if (!settingsOk)
        appendConsole(tr("[pybenchide] settings not applied: %1\n").arg(settingsError), true);

    assist_ = new CodeAssist(&lang_, [this] { return session(); },
                             [this] { return currentFrameId_; }, this);
    lspLabel_ = new QLabel(this);
    lspLabel_->setObjectName("languageServerStatus");
    statusBar()->addPermanentWidget(lspLabel_);
    stateLabel_ = new QLabel(tr("Idle"), this);
    statusBar()->addPermanentWidget(stateLabel_);
    connect(&lang_, &LanguageService::stateChanged, this, [this](LspClient::State s) {
        updateLanguageStatus();
        if (s == LspClient::State::Failed && !lang_.client()->lastError().isEmpty())
            appendConsole(tr("[pybenchide] language server: %1\n").arg(lang_.client()->lastError()),
                          true);
    });
    diagTimer_.setSingleShot(true);
    diagTimer_.setInterval(900);
    connect(&diagTimer_, &QTimer::timeout, this, [this] {
        refreshProblems();
        for (EditorWidget *ed : std::as_const(editors_)) showDiagnosticBands(ed);
        updateLanguageStatus();
    });
    connect(&lang_, &LanguageService::diagnosticsChanged, this, [this] { diagTimer_.start(); });
    if (!grammar_) statusBar()->showMessage(tr("No grammar corpus found: no syntax colouring"));

    loadSettings();
    updateActions();
    updateTitle();
}

MainWindow::~MainWindow() {
    // The runs' processes must not outlive the window, and their signals must
    // not reach widgets that are being torn down.
    for (RunInstance *inst : std::as_const(runs_)) {
        inst->disconnect(this);
        if (DebugSession *d = inst->anyDebugSession()) d->disconnect(this);
        if (inst->repl) inst->repl->disconnect(this);
    }
    current_ = nullptr;
    bpTimer_.stop();
    // ~QWidget closes the window AFTER this class's members are gone, and
    // closing moves focus: a Python or Args field with the cursor in it then
    // emits editingFinished, and saveSettings() would read the destroyed
    // editor map. The same for the project tree's signals.
    for (QObject *o : {static_cast<QObject *>(pythonEdit_), static_cast<QObject *>(argsEdit_),
                       static_cast<QObject *>(tree_), static_cast<QObject *>(tabs_),
                       static_cast<QObject *>(panel_), static_cast<QObject *>(&lang_)})
        if (o) o->disconnect(this);
}

// --- construction ----------------------------------------------------------

void MainWindow::buildActions() {
    QMenu *file = menuBar()->addMenu(tr("&File"));
    openAct_ = file->addAction(tr("&Open..."), this, &MainWindow::openDialog);
    openAct_->setShortcut(QKeySequence::Open);
    openFolderAct_ = file->addAction(tr("Open &Folder..."), this, &MainWindow::openFolderDialog);
    openFolderAct_->setObjectName("openFolder");
    openFolderAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    recentMenu_ = file->addMenu(tr("Open &Recent"));
    recentMenu_->setObjectName("recentMenu");
    connect(recentMenu_, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
    rebuildRecentMenu();  // so the menu is not empty, and disabled, before first use
    closeProjectAct_ = file->addAction(tr("&Close Project"), this, [this] { closeProject(); });
    closeProjectAct_->setObjectName("closeProject");
    QAction *reopen = file->addAction(tr("Reopen Last Project at Startup"));
    reopen->setObjectName("reopenLastProject");
    reopen->setCheckable(true);
    reopen->setChecked(recents::reopenLastProject());
    connect(reopen, &QAction::toggled, this, [](bool on) { recents::setReopenLastProject(on); });
    file->addSeparator();
    saveAct_ = file->addAction(tr("&Save"), this, [this] {
        if (EditorWidget *ed = currentEditor()) saveEditor(ed);
    });
    saveAct_->setShortcut(QKeySequence::Save);
    file->addSeparator();
    QAction *quit = file->addAction(tr("&Quit"), this, &QWidget::close);
    quit->setShortcut(QKeySequence::Quit);

    buildEditMenu();

    QMenu *debug = menuBar()->addMenu(tr("&Debug"));
    auto add = [&](QAction **slot, const QString &text, const QString &name,
                   const QKeySequence &key, auto fn) {
        *slot = debug->addAction(text, this, fn);
        (*slot)->setObjectName(name);
        (*slot)->setShortcut(key);
        (*slot)->setShortcutContext(Qt::ApplicationShortcut);
    };
    // Run: Ctrl+F5, VS Code's Run Without Debugging. On a Mac Qt::CTRL is
    // Command, and Cmd+F5 is VoiceOver, so there it is PyCharm's Ctrl+R.
#ifdef Q_OS_MACOS
    const QKeySequence runKey(Qt::META | Qt::Key_R);
#else
    const QKeySequence runKey(Qt::CTRL | Qt::Key_F5);
#endif
    // Debug: PyCharm's keys, Shift+F9, or Ctrl+D on a Mac. Run and Debug
    // always start what the toolbar's box shows, paused runs or not; Resume
    // is its own item, as in PyCharm's Run menu.
#ifdef Q_OS_MACOS
    const QKeySequence debugKey(Qt::META | Qt::Key_D);
    const QKeySequence resumeKey(Qt::CTRL | Qt::ALT | Qt::Key_R);  // Cmd+Option+R
#else
    const QKeySequence debugKey(Qt::SHIFT | Qt::Key_F9);
    const QKeySequence resumeKey;  // F9 is Toggle Breakpoint here; F5 resumes
#endif
    add(&runAct_, tr("&Run"), "run", runKey, [this] { launch(RunInstance::Mode::Run); });
    add(&debugAct_, tr("&Debug"), "debug", debugKey, [this] { launch(RunInstance::Mode::Debug); });
    add(&resumeAct_, tr("&Resume"), "resume", resumeKey, [this] {
        if (DebugSession *d = pausedSession()) d->resume();
    });
    // F5 as in VS Code: resume the selected run if it is paused and is what
    // the box shows, otherwise debug what the box shows. A key, not a menu
    // item: the menu has Debug and Resume for the two things it does.
    startAct_ = new QAction(tr("&Debug"), this);
    startAct_->setObjectName("start");
    startAct_->setShortcut(QKeySequence(Qt::Key_F5));
    startAct_->setShortcutContext(Qt::ApplicationShortcut);
    connect(startAct_, &QAction::triggered, this, [this] { startOrContinue(); });
    addAction(startAct_);
    add(&pauseAct_, tr("&Pause"), "pause", QKeySequence(Qt::Key_F6),
        [this] { if (DebugSession *d = session()) d->pause(); });
    add(&stopAct_, tr("S&top"), "stop", QKeySequence(Qt::SHIFT | Qt::Key_F5),
        [this] { stopDebugging(); });
    stopAllAct_ = debug->addAction(tr("Stop &All"), this, [this] { stopAll(); });
    stopAllAct_->setObjectName("stopAll");
    // The toolbar's Stop drops down to the runs that can be stopped.
    stopMenu_ = new QMenu(this);
    stopMenu_->setObjectName("stopMenu");
    connect(stopMenu_, &QMenu::aboutToShow, this, &MainWindow::rebuildStopMenu);
    debug->addSeparator();
    // macOS takes F11 for Show Desktop, so a Mac keyboard never delivers it.
    // There the keys are PyCharm's macOS ones: F8 over, F7 into, Shift+F8 out.
#ifdef Q_OS_MACOS
    const QKeySequence overKey(Qt::Key_F8), intoKey(Qt::Key_F7), outKey(Qt::SHIFT | Qt::Key_F8);
#else
    const QKeySequence overKey(Qt::Key_F10), intoKey(Qt::Key_F11),
        outKey(Qt::SHIFT | Qt::Key_F11);
#endif
    add(&overAct_, tr("Step &Over"), "stepOver", overKey,
        [this] { if (DebugSession *d = session()) d->stepOver(); });
    add(&intoAct_, tr("Step &Into"), "stepInto", intoKey,
        [this] { if (DebugSession *d = session()) d->stepInto(); });
    add(&outAct_, tr("Step O&ut"), "stepOut", outKey,
        [this] { if (DebugSession *d = session()) d->stepOut(); });
    debug->addSeparator();
    editRunAct_ = debug->addAction(tr("Edit &Run Configurations..."), this,
                                   [this] { editRunConfigs(); });
    editRunAct_->setObjectName("editRunConfigs");
    debug->addSeparator();
    add(&bpAct_, tr("Toggle &Breakpoint"), "toggleBreakpoint", QKeySequence(Qt::Key_F9),
        [this] {
            if (EditorWidget *ed = currentEditor()) toggleBreakpoint(ed, ed->cursor().row);
        });
    debug->addSeparator();
    // PyCharm's Evaluate Expression: Option+F8. Qt::ALT is Option on a Mac.
    add(&evalAct_, tr("&Evaluate Expression..."), "evaluate", QKeySequence(Qt::ALT | Qt::Key_F8),
        [this] { openEvaluate(); });
    debug->addSeparator();
    raisedAct_ = debug->addAction(tr("Break on &Raised Exceptions"));
    raisedAct_->setCheckable(true);
    raisedAct_->setObjectName("breakOnRaised");
    // Every debug run at once, as breakpoints are; new runs read it at start.
    connect(raisedAct_, &QAction::toggled, this, [this](bool on) {
        for (DebugSession *d : liveDebugSessions())
            d->setExceptionFilters(on ? QStringList{"raised", "uncaught"}
                                      : QStringList{"uncaught"});
    });

    stepIntoLibAct_ = debug->addAction(tr("Step Into &Library Code"));
    stepIntoLibAct_->setObjectName("stepIntoLibraries");
    stepIntoLibAct_->setCheckable(true);
    stepIntoLibAct_->setToolTip(tr("Step Into goes into installed packages and the standard "
                                   "library, opened read-only. Break on Raised Exceptions then "
                                   "also stops inside them. Takes effect on the next run."));
    connect(stepIntoLibAct_, &QAction::toggled, this, [this] { saveSettings(); });

    runInTermAct_ = debug->addAction(tr("Run in &Terminal"));
    runInTermAct_->setObjectName("runInTerminal");
    runInTermAct_->setCheckable(true);
    runInTermAct_->setToolTip(tr("Run or debug the script in a terminal tab, so input(), "
                                 "getpass and curses work. Takes effect on the next start."));
    connect(runInTermAct_, &QAction::toggled, this, [this] { saveSettings(); });

    debug->addSeparator();
    trafficAct_ = debug->addAction(tr("&Log Debugger Traffic"));
    trafficAct_->setCheckable(true);
    trafficAct_->setObjectName("logTraffic");
    trafficAct_->setToolTip(tr("Show every DAP message in the Debugger log tab, and have "
                               "debugpy write its own logs"));
    connect(trafficAct_, &QAction::toggled, this, &MainWindow::setTrafficLogging);

    QMenu *nav = menuBar()->addMenu(tr("&Navigate"));
    nav->setObjectName("navigateMenu");
    gotoDefAct_ = nav->addAction(tr("Go to &Definition"), this, [this] {
        if (EditorWidget *ed = currentEditor()) goToDefinition(ed, ed->cursor());
    });
    gotoDefAct_->setObjectName("gotoDefinition");
    // F12 as VS Code, Cmd+B as PyCharm (Qt::CTRL is Cmd on a Mac).
    gotoDefAct_->setShortcuts({QKeySequence(Qt::Key_F12), QKeySequence(Qt::CTRL | Qt::Key_B)});
    refsAct_ = nav->addAction(tr("Find &References"), this, [this] {
        if (EditorWidget *ed = currentEditor()) findReferences(ed, ed->cursor());
    });
    refsAct_->setObjectName("findReferences");
    // Shift+F12 as VS Code, Option+F7 as PyCharm's Find Usages.
    refsAct_->setShortcuts({QKeySequence(Qt::SHIFT | Qt::Key_F12), QKeySequence(Qt::ALT | Qt::Key_F7)});
    QAction *docAct = nav->addAction(tr("Quick &Documentation"), this, [this] {
        if (EditorWidget *ed = currentEditor()) assist_->showDocumentation(ed, ed->cursor());
    });
    docAct->setObjectName("quickDocumentation");
    docAct->setShortcut(QKeySequence(Qt::Key_F1));  // PyCharm's, on a Mac
    backAct_ = nav->addAction(tr("&Back"), this, [this] { navigateBack(); });
    backAct_->setObjectName("navigateBack");
    // Cmd+[ on a Mac, Alt+Left elsewhere. NOT bare Backspace: Qt's Back on
    // Windows includes it (Explorer's binding), and as a window shortcut it
    // took every Backspace from the editor -- "Nowhere to go back to" instead
    // of deleting a character.
    QList<QKeySequence> backKeys = QKeySequence::keyBindings(QKeySequence::Back);
    backKeys.removeAll(QKeySequence(Qt::Key_Backspace));
    backAct_->setShortcuts(backKeys);
    nav->addSeparator();
    QAction *restartLs = nav->addAction(tr("Restart &Language Server"), this, [this] {
        lang_.client()->stop();
        restartLanguageServer();
    });
    restartLs->setObjectName("restartLanguageServer");

    QMenu *view = menuBar()->addMenu(tr("&View"));
    view->setObjectName("viewMenu");
    QMenu *look = view->addMenu(tr("&Appearance"));
    appearanceGroup_ = new QActionGroup(this);
    appearanceGroup_->setExclusive(true);
    const struct {
        const char *label;
        appearance::Mode mode;
        const char *name;
    } modes[] = {{"&System", appearance::Mode::System, "appearanceSystem"},
                 {"&Light", appearance::Mode::Light, "appearanceLight"},
                 {"&Dark", appearance::Mode::Dark, "appearanceDark"}};
    for (const auto &m : modes) {
        QAction *a = look->addAction(tr(m.label));
        a->setObjectName(m.name);
        a->setCheckable(true);
        a->setData(static_cast<int>(m.mode));
        a->setChecked(m.mode == appearance_);
        appearanceGroup_->addAction(a);
        const appearance::Mode mode = m.mode;
        connect(a, &QAction::triggered, this, [this, mode] { setAppearance(mode); });
    }
    QAction *openSettings = view->addAction(tr("Open &Settings File"), this,
                                            [this] { openPath(settings_.path()); });
    openSettings->setObjectName("openSettings");
    openSettings->setToolTip(tr("~/.pybenchide/settings.json: fonts for the app, the editor "
                                "and the terminals. Applied when saved."));
    newTermAct_ = view->addAction(tr("New &Terminal"), this, [this] { newTerminal(); });
    newTermAct_->setObjectName("newTerminal");
    // Control on every platform, as VS Code's: on a Mac Qt::CTRL would be
    // Command. Shift+` is ~ on a US keyboard, so both spellings are bound.
#ifdef Q_OS_MACOS
    const auto ctl = Qt::META;
#else
    const auto ctl = Qt::CTRL;
#endif
    newTermAct_->setShortcuts({QKeySequence(ctl | Qt::SHIFT | Qt::Key_QuoteLeft),
                               QKeySequence(ctl | Qt::SHIFT | Qt::Key_AsciiTilde)});
    newTermAct_->setShortcutContext(Qt::ApplicationShortcut);
    view->addSeparator();

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About pybenchide"), this, [this] {
        QMessageBox::about(
            this, tr("About pybenchide"),
            tr("<h3>pybenchide %1</h3>"
               "<p>A Qt front end for debugging Python, built on the anyeditqt "
               "editor widget and the Debug Adapter Protocol, with debugpy as "
               "the debugger.</p>"
               "<p>Copyright (C) 2026 Scott Peterman. GPLv3.</p>")
                .arg(QStringLiteral(PYBENCHIDE_VERSION)));
    });
    help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);

    QToolBar *tb = addToolBar(tr("Debug"));
    tb->setObjectName("debugToolbar");
    tb->setMovable(false);
    // Icons, as in every IDE; the names are in the tooltips and the menus.
    tb->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tb->setIconSize(QSize(18, 18));
    tb->addWidget(new QLabel(tr(" Python: "), tb));
    pythonEdit_ = new QLineEdit(tb);
    pythonEdit_->setObjectName("python");
    pythonEdit_->setPlaceholderText(defaultPython_);
    pythonEdit_->setToolTip(tr("Interpreter to run the script with. debugpy and "
                               "jedi-language-server come from tools.python in "
                               "settings.json when it is set, otherwise from this one."));
    pythonEdit_->setMaximumWidth(220);
    tb->addWidget(pythonEdit_);
    tb->addWidget(new QLabel(tr("  Args: "), tb));
    argsEdit_ = new QLineEdit(tb);
    argsEdit_->setObjectName("args");
    argsEdit_->setPlaceholderText(tr("script arguments"));
    argsEdit_->setMaximumWidth(260);
    tb->addWidget(argsEdit_);
    // With a project these are its settings, written to project.json as soon
    // as an edit is finished rather than only at exit.
    connect(pythonEdit_, &QLineEdit::editingFinished, this, &MainWindow::saveSettings);
    connect(argsEdit_, &QLineEdit::editingFinished, this, &MainWindow::saveSettings);
    // A new interpreter is a new language server: Jedi has to see its packages.
    connect(pythonEdit_, &QLineEdit::editingFinished, this, [this] {
        if (!restoring_ && lang_.state() != LspClient::State::Stopped) restartLanguageServer();
    });
    tb->addSeparator();
    runCombo_ = new QComboBox(tb);
    runCombo_->setObjectName("runConfig");
    runCombo_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    runCombo_->setMinimumContentsLength(12);
    runCombo_->setToolTip(tr("What Run and Debug start"));
    tb->addWidget(runCombo_);
    connect(runCombo_, &QComboBox::activated, this, [this](int i) {
        const QString d = runCombo_->itemData(i).toString();
        if (d == kEditConfigsItem) {
            // Not a selection: put the box back, then open the editor.
            rebuildRunCombo();
            editRunConfigs();
            return;
        }
        selectRunConfig(d == kCurrentFileItem ? QString() : d);
    });
    for (QAction *a : {runAct_, debugAct_, resumeAct_, pauseAct_, stopAct_}) tb->addAction(a);
    if (auto *b = qobject_cast<QToolButton *>(tb->widgetForAction(stopAct_))) {
        b->setMenu(stopMenu_);
        b->setPopupMode(QToolButton::MenuButtonPopup);
    }
    tb->addSeparator();
    for (QAction *a : {overAct_, intoAct_, outAct_}) tb->addAction(a);
    tb->addSeparator();
    tb->addAction(bpAct_);
    tb->addSeparator();
    tb->addAction(runInTermAct_);
    applyToolIcons();
}

void MainWindow::applyToolIcons() {
    using toolicons::Kind;
    const bool continues = startContinues();
    const struct {
        QAction *a;
        Kind k;
    } icons[] = {{runAct_, Kind::Start},
                 {debugAct_, Kind::Debug},
                 {resumeAct_, Kind::Continue},
                 {startAct_, continues ? Kind::Continue : Kind::Debug},
                 {pauseAct_, Kind::Pause},
                 {stopAct_, Kind::Stop},
                 {overAct_, Kind::StepOver},
                 {intoAct_, Kind::StepInto},
                 {outAct_, Kind::StepOut},
                 {bpAct_, Kind::Breakpoint},
                 {runInTermAct_, Kind::Terminal},
                 {editRunAct_, Kind::RunConfigs}};
    for (const auto &i : icons) {
        if (!i.a) continue;
        i.a->setIcon(toolicons::icon(i.k, dark_));
        // "Step Into (F11)": the name the button no longer shows, and its key.
        QString t = i.a->text();
        t.remove(QLatin1Char('&'));
        if (t.endsWith(QLatin1String("..."))) t.chop(3);
        const QString key = i.a->shortcut().toString(QKeySequence::NativeText);
        if (i.a == runInTermAct_) continue;  // keeps its own, longer tooltip
        // Resume has no key of its own off the Mac; F5 does it there.
        const QString shown = key.isEmpty() && i.a == resumeAct_
                                  ? startAct_->shortcut().toString(QKeySequence::NativeText)
                                  : key;
        i.a->setToolTip(shown.isEmpty() ? t : QStringLiteral("%1 (%2)").arg(t, shown));
    }
}

void MainWindow::buildDocks() {
    QMenu *view = menuBar()->findChild<QMenu *>("viewMenu");
    const QFont mono = terminalFont();
    auto dock = [&](const QString &title, const QString &name, QWidget *w,
                    Qt::DockWidgetArea area) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(name);
        d->setWidget(w);
        // Vertical: docks added to the same side stack top to bottom, all
        // visible at once, rather than becoming tabs.
        addDockWidget(area, d, Qt::Vertical);
        if (view) view->addAction(d->toggleViewAction());
        return d;
    };

    stack_ = new QListWidget(this);
    stack_->setObjectName("callStack");
    connect(stack_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < frames_.size()) selectFrame(row);
    });

    vars_ = new QTreeWidget(this);
    vars_->setObjectName("variables");
    vars_->setColumnCount(3);
    vars_->setHeaderLabels({tr("Name"), tr("Value"), tr("Type")});
    vars_->header()->setStretchLastSection(false);
    vars_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    vars_->setUniformRowHeights(true);
    connect(vars_, &QTreeWidget::itemExpanded, this, &MainWindow::fillChildren);
    vars_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(vars_, &QTreeWidget::customContextMenuRequested, this,
            [this](const QPoint &p) { showVariableMenu(vars_, p); });

    auto *watchBox = new QWidget(this);
    auto *wl = new QVBoxLayout(watchBox);
    wl->setContentsMargins(0, 0, 0, 0);
    wl->setSpacing(2);
    watch_ = new QTreeWidget(watchBox);
    watch_->setObjectName("watch");
    watch_->setColumnCount(3);
    watch_->setHeaderLabels({tr("Expression"), tr("Value"), tr("Type")});
    watch_->header()->setStretchLastSection(false);
    watch_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    connect(watch_, &QTreeWidget::itemExpanded, this, &MainWindow::fillChildren);
    watch_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(watch_, &QTreeWidget::customContextMenuRequested, this,
            [this](const QPoint &p) { showVariableMenu(watch_, p); });
    connect(watch_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
        if (col == 0 && !it->parent()) evaluateWatch(it);
    });
    auto *del = new QShortcut(QKeySequence::Delete, watch_);
    del->setContext(Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, [this] {
        QTreeWidgetItem *it = watch_->currentItem();
        while (it && it->parent()) it = it->parent();
        if (!it) return;
        ++watchGen_;  // its answers may still be in flight
        delete it;
        saveSettings();
    });
    watchInput_ = new QLineEdit(watchBox);
    watchInput_->setObjectName("watchInput");
    watchInput_->setPlaceholderText(tr("Add watch expression and press Enter"));
    connect(watchInput_, &QLineEdit::returnPressed, this, [this] {
        addWatch(watchInput_->text());
        watchInput_->clear();
    });
    wl->addWidget(watch_);
    wl->addWidget(watchInput_);
    // Right column, top to bottom: what is in scope, what is being watched,
    // how execution got here.
    QDockWidget *varsDock = dock(tr("Variables"), "variablesDock", vars_, Qt::RightDockWidgetArea);
    QDockWidget *watchDock = dock(tr("Watch"), "watchDock", watchBox, Qt::RightDockWidgetArea);
    QDockWidget *stackDock = dock(tr("Call Stack"), "callStackDock", stack_, Qt::RightDockWidgetArea);

    // Messages: what pybenchide itself has to say (settings, the language
    // server, files it could not open). A program's output goes to its own
    // run tab.
    console_ = new QPlainTextEdit(this);
    console_->setObjectName("console");
    console_->setReadOnly(true);
    console_->setFont(mono);
    console_->setMaximumBlockCount(20000);

    debugLog_ = new QPlainTextEdit(this);
    debugLog_->setObjectName("debugLog");
    debugLog_->setReadOnly(true);
    debugLog_->setFont(mono);
    debugLog_->setMaximumBlockCount(20000);
    debugLog_->hide();  // a tab only while traffic logging is on

    // One dock with a tab widget, not tabified docks: those can be dragged
    // apart, and a tab widget has close buttons and a corner + button. The
    // dock keeps the console's object name, so a saved layout still applies.
    panel_ = new QTabWidget(this);
    panel_->setObjectName("bottomPanel");
    panel_->setDocumentMode(true);
    panel_->setTabsClosable(true);
    panel_->setMovable(false);
    panel_->addTab(console_, tr("Messages"));
    if (QWidget *b = panel_->tabBar()->tabButton(0, QTabBar::RightSide)) b->hide();
    panel_->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);

    // Problems: the language server's diagnostics, every open file's. Always
    // there, like the Console.
    problems_ = new QTreeWidget(this);
    problems_->setObjectName("problems");
    problems_->setColumnCount(3);
    problems_->setHeaderLabels({tr("Where"), tr("Problem"), tr("Source")});
    problems_->header()->setStretchLastSection(false);
    problems_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    problems_->header()->resizeSection(0, 260);
    panel_->addTab(problems_, tr("Problems"));
    panel_->tabBar()->setTabButton(1, QTabBar::RightSide, nullptr);
    // References: filled by Find References, closable.
    refs_ = new QTreeWidget(this);
    refs_->setObjectName("references");
    refs_->setColumnCount(2);
    refs_->setHeaderLabels({tr("Where"), tr("Line")});
    refs_->header()->setStretchLastSection(true);
    refs_->header()->resizeSection(0, 260);
    refs_->hide();
    for (QTreeWidget *t : {problems_, refs_}) {
        t->setUniformRowHeights(true);
        connect(t, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) {
            const QString path = it->data(0, kPathRole).toString();
            if (path.isEmpty()) return;
            jumpTo(path, {it->data(0, kRowRole).toInt(), it->data(0, kColRole).toInt()});
        });
    }
    auto *plus = new QToolButton(panel_);
    plus->setObjectName("newTerminalButton");
    plus->setText(QStringLiteral("+"));
    plus->setAutoRaise(true);
    plus->setToolTip(tr("New terminal"));
    connect(plus, &QToolButton::clicked, this, [this] { newTerminal(); });
    panel_->setCornerWidget(plus, Qt::TopRightCorner);
    connect(panel_, &QTabWidget::tabCloseRequested, this, &MainWindow::closePanelTab);
    // Bringing a run's tab forward (its output or its terminal) selects that
    // run, as clicking a session's tab in PyCharm's Debug window does.
    connect(panel_, &QTabWidget::currentChanged, this, [this](int i) {
        if (RunInstance *inst = runForWidget(panel_->widget(i))) selectRun(inst);
    });
    QDockWidget *panelDock = dock(tr("Output"), "consoleDock", panel_, Qt::BottomDockWidgetArea);
    panelDock->toggleViewAction()->setText(tr("Bottom Panel"));

    tree_ = new ProjectTree(this);
    treeDock_ = dock(tr("Project"), "projectDock", tree_, Qt::LeftDockWidgetArea);
    treeDock_->hide();  // until a project is open
    // Full height on the left, as PyCharm's Project window: the console
    // stops at its edge instead of running underneath it.
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    connect(tree_, &ProjectTree::fileOpenRequested, this, [this](const QString &p) {
        openPath(p);
    });
    connect(tree_, &ProjectTree::debugRequested, this, &MainWindow::debugFile);
    connect(tree_, &ProjectTree::runRequested, this, &MainWindow::runFile);
    connect(tree_, &ProjectTree::pathRenamed, this, &MainWindow::onPathRenamed);
    connect(tree_, &ProjectTree::pathRemoved, this, &MainWindow::onPathRemoved);
    connect(tree_, &ProjectTree::errorOccurred, this, [this](const QString &m) {
        appendConsole(tr("[pybenchide] %1\n").arg(m), true);
        statusBar()->showMessage(m, 8000);
    });
    resizeDocks({varsDock}, {460}, Qt::Horizontal);
    resizeDocks({varsDock, watchDock, stackDock}, {320, 160, 150}, Qt::Vertical);
}

void MainWindow::loadSettings() {
    QSettings s("pybenchide", "pybenchide");
    loadAppRunSettings();
    trafficAct_->setChecked(s.value("logTraffic", false).toBool());
    {
        const QSignalBlocker block(runInTermAct_);  // not a save mid-load
        runInTermAct_->setChecked(s.value("runInTerminal", false).toBool());
        const QSignalBlocker block2(stepIntoLibAct_);
        stepIntoLibAct_->setChecked(s.value("stepIntoLibraries", false).toBool());
    }
    if (s.contains("geometry")) restoreGeometry(s.value("geometry").toByteArray());
    if (s.contains("state")) restoreState(s.value("state").toByteArray());
    // The saved dock layout may show the Project dock; with no project yet,
    // it stays hidden.
    treeDock_->hide();
}

void MainWindow::loadAppRunSettings() {
    QSettings s("pybenchide", "pybenchide");
    restoring_ = true;
    pythonEdit_->setText(s.value("python").toString());
    argsEdit_->setText(s.value("args").toString());
    argsOwner_.clear();
    setWatches(s.value("watches").toStringList());
    restoring_ = false;
    if (runCombo_) rebuildRunCombo();
    updatePythonPlaceholder();
}

void MainWindow::saveSettings() {
    if (restoring_) return;  // half-restored state is not worth keeping
    QSettings s("pybenchide", "pybenchide");
    s.setValue("logTraffic", trafficAct_->isChecked());
    s.setValue("runInTerminal", runInTermAct_->isChecked());
    s.setValue("stepIntoLibraries", stepIntoLibAct_->isChecked());
    if (project_) {
        captureWorkspace();
        QString err;
        if (!project_->save(&err) && !err.isEmpty())
            appendConsole(tr("[pybenchide] cannot save project settings: %1\n").arg(err), true);
        return;
    }
    s.setValue("python", pythonEdit_->text());
    s.setValue("args", argsEdit_->text());
    s.setValue("watches", watchExpressions());
}

QStringList MainWindow::watchExpressions() const {
    QStringList out;
    for (int i = 0; i < watch_->topLevelItemCount(); ++i) out << watch_->topLevelItem(i)->text(0);
    return out;
}

void MainWindow::setWatches(const QStringList &expressions) {
    const bool was = restoring_;
    restoring_ = true;  // addWatch() saves; not one entry at a time
    ++watchGen_;
    watch_->clear();
    for (const QString &w : expressions) addWatch(w);
    restoring_ = was;
}

void MainWindow::updatePythonPlaceholder() {
    // What runs when the field is empty: the project's venv, if it has one,
    // else the session's default.
    const QString venv = project_ ? project_->detectedPython() : QString();
    pythonEdit_->setPlaceholderText(venv.isEmpty() ? defaultPython_ : venv);
}

void MainWindow::setTrafficLogging(bool on) {
    // The runs' DAP traffic is connected once per session (wireEngines())
    // and checks the action as it goes; debugpy's own log directory is read
    // at each start.
    disconnect(lspTrafficConn_);
    const int logIndex = panel_->indexOf(debugLog_);
    if (on) {
        if (logIndex < 0)
            panel_->insertTab(panel_->indexOf(problems_) + 1, debugLog_, tr("Debugger Log"));
        lspTrafficConn_ = connect(lang_.client(), &LspClient::traffic, this,
                                  [this](bool out, const QByteArray &json) {
                                      appendLog(QString::fromUtf8(out ? "LSP >>> " : "LSP <<< ") +
                                                QString::fromUtf8(json) + "\n");
                                  });
    } else {
        if (logIndex >= 0) panel_->removeTab(logIndex);  // kept, with its text
    }
    saveSettings();
}

void MainWindow::closeEvent(QCloseEvent *e) {
    QStringList dirty;
    for (int i = 0; i < tabs_->count(); ++i) {
        auto *ed = qobject_cast<EditorWidget *>(tabs_->widget(i));
        if (ed && ed->isModified()) dirty << tabs_->tabText(i);
    }
    if (!dirty.isEmpty()) {
        const auto b = QMessageBox::question(
            this, tr("Unsaved changes"),
            tr("Discard unsaved changes to %1?").arg(dirty.join(", ")),
            QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (b != QMessageBox::Discard) {
            e->ignore();
            return;
        }
    }
    stopAll();
    for (TerminalTab *t : terminals()) t->terminate();
    QSettings s("pybenchide", "pybenchide");
    s.setValue("geometry", saveGeometry());
    s.setValue("state", saveState());
    saveSettings();
    e->accept();
}

// --- files -----------------------------------------------------------------

EditorWidget *MainWindow::editorForPath(const QString &path) const {
    return editors_.value(DebugSession::normalizePath(path), nullptr);
}

EditorWidget *MainWindow::currentEditor() const {
    return qobject_cast<EditorWidget *>(tabs_->currentWidget());
}

QString MainWindow::pathOf(EditorWidget *ed) const { return editors_.key(ed); }

EditorWidget *MainWindow::openPath(const QString &path) {
    const QString key = DebugSession::normalizePath(path);
    if (EditorWidget *ed = editors_.value(key, nullptr)) {
        tabs_->setCurrentWidget(ed);
        return ed;
    }
    auto *ed = new EditorWidget(tabs_);
    ed->setEditorPalette(palette_);
    ed->setEditorFont(editorFont());
    if (grammar_) ed->setGrammar(grammar_.get());
    QString err;
    if (!ed->openFile(key, &err)) {
        delete ed;
        appendConsole(tr("[pybenchide] cannot open %1: %2\n").arg(path, err), true);
        return nullptr;
    }
    ed->setMarkerLaneVisible(true);
    editors_.insert(key, ed);
    fileWatch_.watch(key);
    // Cmd+click and diagnostic tooltips are read off the viewport.
    ed->viewport()->installEventFilter(this);
    lang_.addEditor(ed, key);
    assist_->attach(ed);
    if (LanguageService::isPythonPath(key) && (lang_.state() == LspClient::State::Stopped))
        restartLanguageServer();
    showDiagnosticBands(ed);
    if (!restoring_ && !openingLibrary_) recents::addFile(key);
    const int idx = tabs_->addTab(ed, QFileInfo(key).fileName());
    tabs_->setTabToolTip(idx, key);
    tabs_->setCurrentIndex(idx);

    // Typing pushes back diagnostics that are waiting to be shown.
    connect(ed, &EditorWidget::textChanged, this, [this, ed] {
        if (diagTimer_.isActive()) diagTimer_.start();
        // The bar's matches are ranges into text that just changed.
        // Scheduled, not immediate: a replace-all is one signal per match,
        // and refresh() scans the whole file (anyeditqt hung on 1M lines).
        if (findBar_ && findBar_->isVisible() && findBar_->editor() == ed)
            findBar_->scheduleRefresh();
    });
    connect(ed, &EditorWidget::markerLaneClicked, this,
            [this, ed](int row, Qt::KeyboardModifiers) { toggleBreakpoint(ed, row); });
    connect(ed, &EditorWidget::contextMenuRequested, this,
            [this, ed](const QPoint &viewportPos, const QPoint &globalPos) {
                std::unique_ptr<QMenu> menu(buildEditorMenu(ed, viewportPos));
                if (menu) menu->exec(globalPos);
            });
    connect(ed, &EditorWidget::lineMarkersChanged, this, [this, ed] { onMarkersChanged(ed); });
    connect(ed, &EditorWidget::modifiedChanged, this, [this, ed](bool) {
        updateTabLabel(ed);
        updateTitle();
    });
    updateActions();
    return ed;
}

void MainWindow::openDialog() {
    const QString start = currentEditor() ? QFileInfo(pathOf(currentEditor())).absolutePath()
                                          : QString();
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Open"), start, tr("Python (*.py *.pyw);;All files (*)"));
    for (const QString &f : files) openPath(f);
}

bool MainWindow::saveEditor(EditorWidget *ed) {
    const QString path = pathOf(ed);
    if (diskConflict_.contains(ed)) {
        // Keep Mine was never chosen: the file on disk is newer than this tab.
        const auto b = QMessageBox::question(
            this, tr("File changed on disk"),
            tr("%1 has changed on disk since it was opened. Overwrite it with this tab's text?")
                .arg(QFileInfo(path).fileName()),
            QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
        if (b != QMessageBox::Save) return false;
    }
    QString err;
    if (!ed->saveFile(path, &err)) {
        appendConsole(tr("[pybenchide] save failed: %1\n").arg(err), true);
        return false;
    }
    fileWatch_.noteSaved(path);
    diskConflict_.remove(ed);
    diskDeleted_.remove(ed);
    diskDeletedKept_.remove(ed);
    updateTabLabel(ed);
    updateDiskBar();
    lang_.editorSaved(ed);
    return true;
}

void MainWindow::closeTab(int index) {
    auto *ed = qobject_cast<EditorWidget *>(tabs_->widget(index));
    if (!ed) return;
    if (ed->isModified()) {
        const auto b = QMessageBox::question(
            this, tr("Unsaved changes"),
            tr("Discard unsaved changes to %1?").arg(tabs_->tabText(index)),
            QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (b != QMessageBox::Discard) return;
    }
    forceCloseEditor(ed);
}

void MainWindow::forceCloseEditor(EditorWidget *ed) {
    const int index = tabs_->indexOf(ed);
    const QString path = pathOf(ed);
    bpDirty_.remove(ed);
    if (findBar_ && findBar_->editor() == ed) findBar_->setEditor(nullptr);
    libraryEditors_.remove(ed);
    diskConflict_.remove(ed);
    diskDeleted_.remove(ed);
    diskDeletedKept_.remove(ed);
    fileWatch_.unwatch(path);
    editors_.remove(path);
    lang_.removeEditor(ed);
    assist_->detach(ed);
    diagBands_.remove(ed);
    // Its breakpoints go with it, on every adapter too.
    for (DebugSession *d : liveDebugSessions()) d->setBreakpoints(path, {});
    if (index >= 0) tabs_->removeTab(index);
    ed->deleteLater();
    updateActions();
    updateTitle();
}

bool MainWindow::closeAllTabs() {
    QStringList dirty;
    for (int i = 0; i < tabs_->count(); ++i) {
        auto *ed = qobject_cast<EditorWidget *>(tabs_->widget(i));
        if (ed && ed->isModified()) dirty << QFileInfo(pathOf(ed)).fileName();
    }
    if (!dirty.isEmpty()) {
        const auto b = QMessageBox::question(
            this, tr("Unsaved changes"),
            tr("Discard unsaved changes to %1?").arg(dirty.join(", ")),
            QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (b != QMessageBox::Discard) return false;
    }
    while (tabs_->count() > 0)
        if (auto *ed = qobject_cast<EditorWidget *>(tabs_->widget(0)))
            forceCloseEditor(ed);
        else
            tabs_->removeTab(0);
    return true;
}

// --- projects --------------------------------------------------------------

void MainWindow::openFolderDialog() {
    const QString start = project_ ? project_->root() : QDir::homePath();
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Open Folder"), start);
    if (!dir.isEmpty()) openProject(dir);
}

bool MainWindow::openProject(const QString &dir) {
    if (isRunning()) {
        statusBar()->showMessage(tr("Stop the running programs first"), 5000);
        return false;
    }
    const QString root = DebugSession::normalizePath(dir);
    if (!QFileInfo(root).isDir()) {
        appendConsole(tr("[pybenchide] not a folder: %1\n").arg(dir), true);
        return false;
    }
    if (project_ && project_->root() == root) {
        treeDock_->show();
        return true;
    }
    if (project_) {
        if (!closeProject()) return false;
    } else {
        // Loose tabs stay open and become part of the project's workspace;
        // the app-wide interpreter, arguments and watches are kept for when
        // no project is open again.
        saveSettings();
    }

    auto p = std::make_unique<Project>();
    QString err;
    if (!p->open(root, &err)) {
        appendConsole(tr("[pybenchide] cannot open project: %1\n").arg(err), true);
        statusBar()->showMessage(err, 8000);
        loadAppRunSettings();
        return false;
    }
    for (const QString &w : p->warnings()) appendConsole(tr("[pybenchide] %1\n").arg(w), true);
    project_ = std::move(p);
    recents::addProject(root);
    recents::setLastProject(root);
    restoreWorkspace();
    treeDock_->show();
    saveSettings();  // loose tabs into workspace.json
    updateActions();
    updateTitle();
    statusBar()->showMessage(tr("Project: %1").arg(QDir::toNativeSeparators(root)), 5000);
    restartLanguageServer();
    return true;
}

bool MainWindow::closeProject() {
    if (!project_) return true;
    if (isRunning()) {
        statusBar()->showMessage(tr("Stop the running programs first"), 5000);
        return false;
    }
    saveSettings();  // with the tabs still open, so they come back next time
    if (!closeAllTabs()) return false;
    project_.reset();
    recents::setLastProject(QString());
    tree_->setRoot(QString());
    treeDock_->hide();
    loadAppRunSettings();
    lang_.stop();  // its tabs are closed; the next Python file starts it again
    updateActions();
    updateTitle();
    return true;
}

bool MainWindow::reopenLastProject() {
    if (!recents::reopenLastProject()) return false;
    const QString last = recents::lastProject();
    if (last.isEmpty() || !QFileInfo(last).isDir()) return false;
    return openProject(last);
}

void MainWindow::captureWorkspace() {
    project_->interpreter = pythonEdit_->text().trimmed();
    storeArgs();
    project_->watches = watchExpressions();
    project_->openFiles.clear();
    for (int i = 0; i < tabs_->count(); ++i) {
        auto *ed = qobject_cast<EditorWidget *>(tabs_->widget(i));
        // Library tabs are where a debug run went, not files the user opened.
        if (!ed || libraryEditors_.contains(ed)) continue;
        const aced::Position c = ed->cursor();
        project_->openFiles.append({pathOf(ed), c.row, c.column});
    }
    project_->currentFile = currentEditor() && !libraryEditors_.contains(currentEditor())
                                ? pathOf(currentEditor())
                                : QString();
    if (tree_->root() == project_->root()) project_->expanded = tree_->expandedPaths();
}

void MainWindow::restoreWorkspace() {
    restoring_ = true;
    pythonEdit_->setText(project_->interpreter);
    rebuildRunCombo();
    loadArgs();
    setWatches(project_->watches);
    tree_->setRoot(project_->root(), project_->exclude, project_->expanded);
    for (const Project::OpenFile &f : std::as_const(project_->openFiles)) {
        if (!QFileInfo(f.path).isFile()) continue;  // gone since: dropped quietly
        if (EditorWidget *ed = openPath(f.path)) ed->setCursor({f.row, f.column});
    }
    if (!project_->currentFile.isEmpty() && editorForPath(project_->currentFile))
        openPath(project_->currentFile);
    restoring_ = false;
    updatePythonPlaceholder();
    if (EditorWidget *ed = currentEditor()) tree_->revealPath(pathOf(ed));
}

void MainWindow::rebuildRecentMenu() {
    recentMenu_->clear();
    const QStringList projects = recents::projects();
    const QStringList files = recents::files();
    const QString home = QDir::homePath() + QLatin1Char('/');
    const auto label = [&home](const QString &p) {
        QString l = p.startsWith(home) ? QStringLiteral("~/") + p.mid(home.size()) : p;
        l.replace(QLatin1Char('&'), QStringLiteral("&&"));
        return QDir::toNativeSeparators(l);
    };
    if (!projects.isEmpty()) {
        recentMenu_->addSection(tr("Projects"));
        for (const QString &p : projects)
            recentMenu_->addAction(label(p), this, [this, p] { openProject(p); })
                ->setData(p);
    }
    if (!files.isEmpty()) {
        recentMenu_->addSection(tr("Files"));
        for (const QString &f : files)
            recentMenu_->addAction(label(f), this, [this, f] { openPath(f); })->setData(f);
    }
    if (projects.isEmpty() && files.isEmpty()) {
        recentMenu_->addAction(tr("(none)"))->setEnabled(false);
        return;
    }
    recentMenu_->addSeparator();
    recentMenu_->addAction(tr("Clear Recent"), this, [] { recents::clear(); });
}

void MainWindow::onPathRenamed(const QString &from, const QString &to) {
    const QString f = QDir::cleanPath(from);
    const QString prefix = f + QLatin1Char('/');
    QList<QPair<QString, EditorWidget *>> moved;
    for (auto it = editors_.cbegin(); it != editors_.cend(); ++it)
        if (it.key() == f || it.key().startsWith(prefix)) moved.append({it.key(), it.value()});
    for (const auto &m : moved) {
        const QString newKey =
            DebugSession::normalizePath(QDir::cleanPath(to) + m.first.mid(f.size()));
        editors_.remove(m.first);
        editors_.insert(newKey, m.second);
        fileWatch_.unwatch(m.first);
        fileWatch_.watch(newKey);
        lang_.renameEditor(m.second, newKey);
        for (DebugSession *d : liveDebugSessions()) d->setBreakpoints(m.first, {});
        const int i = tabs_->indexOf(m.second);
        if (i >= 0) tabs_->setTabToolTip(i, newKey);
        updateTabLabel(m.second);
        // Its breakpoints, under the new name.
        bpDirty_.insert(m.second);
        bpTimer_.start();
    }
    const bool configs = project_ && project_->renamePath(f, to);
    if (configs) rebuildRunCombo();
    if (!moved.isEmpty() || configs) {
        updateTitle();
        saveSettings();
    }
}

void MainWindow::onPathRemoved(const QString &path) {
    const QString p = QDir::cleanPath(path);
    const QString prefix = p + QLatin1Char('/');
    QList<EditorWidget *> gone;
    for (auto it = editors_.cbegin(); it != editors_.cend(); ++it)
        if (it.key() == p || it.key().startsWith(prefix)) gone.append(it.value());
    for (EditorWidget *ed : gone) forceCloseEditor(ed);
    if (!gone.isEmpty()) saveSettings();
}

// --- breakpoints -----------------------------------------------------------

QVector<int> MainWindow::breakpointLines(const EditorWidget *ed) {
    QVector<int> rows;
    for (int r : ed->lineMarkerRows(LM::Breakpoint)) rows << r;
    for (int r : ed->lineMarkerRows(LM::UnverifiedBreakpoint)) rows << r;
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    return rows;
}

void MainWindow::toggleBreakpoint(EditorWidget *ed, int row) {
    if (!ed || row < 0) return;
    const bool has = rowHas(ed, LM::Breakpoint, row) || rowHas(ed, LM::UnverifiedBreakpoint, row)
                     || rowHas(ed, LM::DisabledBreakpoint, row);
    if (!has) {
        ed->addLineMarker(row, LM::Breakpoint);
        return;
    }
    // Every marker on the row except the execution arrow, which is ours.
    QSet<int> exec;
    for (const Decoration &d : decorations_)
        if (d.editor == ed && d.markerId) exec.insert(d.markerId);
    for (int id : ed->lineMarkersOnRow(row))
        if (!exec.contains(id)) ed->removeLineMarker(id);
}

void MainWindow::onMarkersChanged(EditorWidget *ed) {
    if (syncingMarkers_) return;
    bpDirty_.insert(ed);
    bpTimer_.start();
}

void MainWindow::flushBreakpoints() {
    const auto dirty = bpDirty_;
    bpDirty_.clear();
    for (EditorWidget *ed : dirty) {
        const QString path = pathOf(ed);
        if (path.isEmpty()) continue;
        QVector<int> lines;
        for (int r : breakpointLines(ed)) lines << r + 1;
        // To every debug run. Only the set of lines matters to an adapter.
        // Sending an unchanged set again (an edit moved no breakpoint, or an
        // execution arrow came and went) is harmless but noisy in a protocol
        // log, so skip it. Runs that are not going get theirs at their start.
        for (DebugSession *d : liveDebugSessions())
            if (d->breakpoints().value(path) != lines) d->setBreakpoints(path, lines);
    }
}

void MainWindow::onBreakpointsUpdated(const QString &path, const QVector<int> &requested,
                                      const QVector<DebugSession::BreakpointResult> &results) {
    EditorWidget *ed = editors_.value(path, nullptr);
    if (!ed) return;
    // Results answer the request that was sent; if the user has edited the
    // breakpoints since, a newer request is on its way and this one is stale.
    QVector<int> now;
    for (int r : breakpointLines(ed)) now << r + 1;
    if (now != requested) return;

    bool moved = false;
    syncingMarkers_ = true;
    for (int i = 0; i < requested.size() && i < results.size(); ++i) {
        const int row = requested[i] - 1;
        const auto &res = results[i];
        const LM kind = res.verified ? LM::Breakpoint : LM::UnverifiedBreakpoint;
        QVector<int> ids;
        for (int id : ed->lineMarkersOnRow(row)) {
            bool isExec = false;
            for (const Decoration &d : decorations_)
                if (d.editor == ed && d.markerId == id) isExec = true;
            if (!isExec) ids << id;
        }
        if (res.line > 0 && res.line != requested[i]) {
            // The adapter moved it (a blank line goes to the next statement).
            // Follow it, so the dot is where the debugger will stop.
            for (int id : ids) ed->removeLineMarker(id);
            const auto there = breakpointLines(ed);
            if (!std::binary_search(there.begin(), there.end(), res.line - 1))
                ed->addLineMarker(res.line - 1, kind);
            moved = true;
        } else {
            for (int id : ids) ed->setLineMarkerKind(id, kind);
        }
    }
    syncingMarkers_ = false;
    if (moved) onMarkersChanged(ed);
}

void MainWindow::resetBreakpointKinds() {
    syncingMarkers_ = true;
    for (EditorWidget *ed : std::as_const(editors_)) {
        for (int row : ed->lineMarkerRows(LM::UnverifiedBreakpoint))
            for (int id : ed->lineMarkersOnRow(row)) ed->setLineMarkerKind(id, LM::Breakpoint);
    }
    syncingMarkers_ = false;
}

// --- running ---------------------------------------------------------------

QString MainWindow::selectedKey() const {
    if (project_) {
        const int i = project_->runIndex(project_->currentRun);
        if (i >= 0) return project_->runConfigs[i].name;
    }
    // Current File: in a project Start turns it into a configuration, named
    // as ensureRunConfig() would name it; without one the key is the path.
    EditorWidget *ed = currentEditor();
    if (!ed) return QString();
    if (project_) {
        for (const Project::RunConfig &c : std::as_const(project_->runConfigs))
            if (DebugSession::normalizePath(c.script) == pathOf(ed)) return c.name;
        return QString();
    }
    return pathOf(ed);
}

bool MainWindow::resolveTarget(Target *t) {
    EditorWidget *ed = currentEditor();
    // What to run. With a project, the selected configuration; Current File
    // runs the tab in front and makes it the selection, as PyCharm does, so
    // the next start runs it again from whatever tab is in front then.
    std::optional<Project::RunConfig> config;
    if (project_) {
        storeArgs();
        if (project_->runIndex(project_->currentRun) < 0) {
            if (!ed) {
                statusBar()->showMessage(tr("Open a Python file to run"), 5000);
                return false;
            }
            const int i = project_->ensureRunConfig(pathOf(ed), argsEdit_->text());
            selectRunConfig(project_->runConfigs[i].name);
        }
        config = project_->runConfigs[project_->runIndex(project_->currentRun)];
        if (!QFileInfo(config->script).isFile()) {
            const QString m = tr("%1: no such script: %2")
                                  .arg(config->name, QDir::toNativeSeparators(config->script));
            appendConsole(tr("[pybenchide] %1\n").arg(m), true);
            statusBar()->showMessage(m, 8000);
            return false;
        }
    } else if (!ed) {
        statusBar()->showMessage(tr("Open a Python file to run"), 5000);
        return false;
    }

    // Run what is on screen. Python reads the file from disk, and a
    // breakpoint on a line that only exists in the buffer would never bind.
    for (EditorWidget *e : std::as_const(editors_))
        if (e->isModified() && !saveEditor(e)) return false;

    t->python = pythonEdit_->text().trimmed();
    t->args = argsEdit_->text();
    t->cwd.clear();
    if (project_) {
        saveSettings();  // the fields as typed, into project.json
        t->python = project_->effectivePython(*config);
        t->cwd = project_->effectiveCwd(*config);
        t->script = config->script;
        t->args = config->args;
        t->key = config->name;
        t->title = config->name;
    } else {
        t->script = pathOf(ed);
        t->key = t->script;
        t->title = QFileInfo(t->script).fileName();
    }
    if (t->python.isEmpty()) t->python = defaultPython_;
    return true;
}

QString MainWindow::targetTitle() const {
    if (project_) {
        const int i = project_->runIndex(project_->currentRun);
        if (i >= 0) return project_->runConfigs[i].name;
    }
    EditorWidget *ed = currentEditor();
    return ed ? QFileInfo(pathOf(ed)).fileName() : QString();
}

bool MainWindow::startContinues() const {
    // Continue only the run the toolbar's box is showing. With another
    // configuration chosen there, the button debugs that one, so a second
    // debug run can start while the first is paused. Without a project the
    // box always says Current File, and a paused run is continued.
    if (!pausedSession()) return false;
    return !project_ || selectedKey() == current_->key();
}

void MainWindow::startOrContinue() {
    if (startContinues()) {
        pausedSession()->resume();
        return;
    }
    launch(RunInstance::Mode::Debug);
}

void MainWindow::launch(RunInstance::Mode mode) {
    Target t;
    if (!resolveTarget(&t)) return;
    RunInstance *inst = runFor(t.key);
    if (inst && inst->isActive()) {
        // One instance per configuration, as PyCharm's default: starting it
        // again means stop, then start.
        if (!confirmRerun_ || !confirmRerun_(t.title)) return;
        QPointer<RunInstance> guard(inst);
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(inst, &RunInstance::terminated, this, [this, guard, conn, mode, t] {
            disconnect(*conn);
            // After the terminated handlers have run, so the old run is over
            // in every view before the new one starts.
            QTimer::singleShot(0, this, [this, guard, mode, t] {
                if (guard && !guard->closing && !guard->isActive()) startRun(guard, mode, t);
            });
        });
        inst->stop();
        return;
    }
    if (!inst) inst = createRun(t.key, t.title);
    startRun(inst, mode, t);
}

RunInstance *MainWindow::createRun(const QString &key, const QString &title) {
    auto *inst = new RunInstance(key, title, this);
    runs_ << inst;

    const QFont mono = terminalFont();
    inst->box = new QWidget(panel_);
    inst->box->setObjectName("runTab");
    auto *l = new QVBoxLayout(inst->box);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    inst->console = new QPlainTextEdit(inst->box);
    inst->console->setObjectName("runConsole");
    inst->console->setReadOnly(true);
    inst->console->setFont(mono);
    inst->console->setMaximumBlockCount(20000);
    inst->repl = new QLineEdit(inst->box);
    inst->repl->setObjectName("repl");
    inst->repl->setFont(mono);
    inst->repl->setPlaceholderText(tr("Evaluate in the selected frame (while paused)"));
    inst->repl->hide();  // a Debug run's
    l->addWidget(inst->console);
    l->addWidget(inst->repl);
    connect(inst->repl, &QLineEdit::returnPressed, this, [this, inst] { runRepl(inst); });
    {
        // Added without selecting it: startRun() does that once the run is
        // configured, so the panes never follow a run that has not started.
        const QSignalBlocker block(panel_);
        const int idx = panel_->addTab(inst->box, title);
        panel_->setTabToolTip(idx, key);
    }

    connect(inst, &RunInstance::stateChanged, this,
            [this, inst](DebugSession::State s) { onRunState(inst, s); });
    connect(inst, &RunInstance::output, this, [this, inst](const QString &text, bool isError) {
        appendRun(inst, text, isError);
        // The selected program's stderr is worth seeing even with a terminal
        // in front. Another run's is not a reason to take the panel away.
        if (isError && inst == current_ && panel_->currentWidget() != inst->box)
            panel_->setCurrentWidget(inst->box);
    });
    connect(inst, &RunInstance::errorOccurred, this, [this, inst](const QString &m) {
        appendRun(inst, tr("[pybenchide] %1\n").arg(m), true);
        statusBar()->showMessage(tr("%1: %2").arg(inst->title(), m), 8000);
    });
    connect(inst, &RunInstance::terminated, this,
            [this, inst](int code, bool killed) { onTerminated(inst, code, killed); });
    return inst;
}

void MainWindow::wireEngines(RunInstance *inst) {
    // Each engine once, the first time it is made.
    if (DebugSession *d = inst->anyDebugSession(); d && !d->property("wired").toBool()) {
        d->setProperty("wired", true);
        connect(d, &DebugSession::stopped, this,
                [this, inst](const QString &r, const QString &desc,
                             const QVector<DebugSession::StackFrame> &f) {
                    onStopped(inst, r, desc, f);
                });
        connect(d, &DebugSession::resumed, this, [this, inst] { onResumed(inst); });
        connect(d, &DebugSession::breakpointsUpdated, this, &MainWindow::onBreakpointsUpdated);
        d->setTerminalLauncher([this, inst](const QStringList &args, const QString &cwd,
                                            const QStringList &env, const QString &,
                                            QString *error) {
            return launchInTerminal(inst, args, cwd, env, error) != nullptr;
        });
        // Read as each message passes, so turning logging on or off reaches
        // runs already going. With more than one run, each line says whose.
        connect(d->client(), &DapClient::traffic, this,
                [this, inst](bool out, const QByteArray &json) {
                    if (!trafficAct_->isChecked()) return;
                    QString prefix = QString::fromUtf8(out ? ">>> " : "<<< ");
                    if (runs_.size() > 1) prefix = QStringLiteral("[%1] ").arg(inst->title()) + prefix;
                    appendLog(prefix + QString::fromUtf8(json) + "\n");
                });
    }
    if (RunProcess *r = inst->runProcess(); r && !r->property("wired").toBool()) {
        r->setProperty("wired", true);
        r->setTerminalLauncher([this, inst](const QStringList &args, const QString &cwd,
                                            const QStringList &env, const QString &,
                                            QString *error) {
            return launchInTerminal(inst, args, cwd, env, error);
        });
    }
}

void MainWindow::startRun(RunInstance *inst, RunInstance::Mode mode, const Target &t) {
    inst->prepare(mode);
    wireEngines(inst);
    inst->setTitle(t.title);
    inst->repl->setVisible(mode == RunInstance::Mode::Debug);

    if (DebugSession *d = inst->debugSession()) {
        // Every open file's breakpoints, as they are now. Later changes reach
        // it through flushBreakpoints(), with every other debug run's.
        for (auto it = editors_.cbegin(); it != editors_.cend(); ++it) {
            QVector<int> lines;
            for (int r : breakpointLines(it.value())) lines << r + 1;
            d->setBreakpoints(it.key(), lines);
        }
        d->setPython(t.python);
        d->setToolsPython(settings_.toolsPython());
        d->setRunInTerminal(runInTermAct_->isChecked());
        d->setJustMyCode(!stepIntoLibAct_->isChecked());
        d->setExceptionFilters(raisedAct_->isChecked() ? QStringList{"raised", "uncaught"}
                                                       : QStringList{"uncaught"});
        // AppLocalDataLocation: ~/Library/Application Support/pybenchide on a
        // Mac, ~/.local/share/pybenchide on Linux.
        d->setDebugpyLogDir(trafficAct_->isChecked()
                                ? QStandardPaths::writableLocation(
                                      QStandardPaths::AppLocalDataLocation) +
                                      "/debugpy-logs"
                                : QString());
    } else if (RunProcess *r = inst->runProcess()) {
        r->setPython(t.python);
        r->setRunInTerminal(runInTermAct_->isChecked());
    }

    // The cursor out of Python and Args before they turn read-only, so no
    // half-finished edit or input-method composition is left open in them.
    if (QWidget *f = QApplication::focusWidget(); f == pythonEdit_ || f == argsEdit_)
        if (EditorWidget *ed = currentEditor()) ed->setFocus(Qt::OtherFocusReason);
    inst->startPython = pythonEdit_->text();
    inst->startArgs = argsEdit_->text();
    inst->fieldsSet = true;

    const int idx = panel_->indexOf(inst->box);
    if (idx >= 0) panel_->setTabToolTip(idx, QDir::toNativeSeparators(t.script));
    selectRun(inst);
    appendRun(inst,
              tr("\n--- %1 %2 %3\n")
                  .arg(mode == RunInstance::Mode::Debug ? tr("debug") : tr("run"), t.title, t.args),
              false);
    inst->start(t.script, QProcess::splitCommand(t.args), t.cwd);
    updateRunTab(inst);
}

void MainWindow::debugFile(const QString &path) {
    if (!openPath(path)) return;
    if (project_) {
        storeArgs();
        const int i = project_->ensureRunConfig(DebugSession::normalizePath(path), QString());
        selectRunConfig(project_->runConfigs[i].name);
    }
    launch(RunInstance::Mode::Debug);
}

void MainWindow::runFile(const QString &path) {
    if (!openPath(path)) return;
    if (project_) {
        storeArgs();
        const int i = project_->ensureRunConfig(DebugSession::normalizePath(path), QString());
        selectRunConfig(project_->runConfigs[i].name);
    }
    launch(RunInstance::Mode::Run);
}

RunInstance *MainWindow::runFor(const QString &key) const {
    if (key.isEmpty()) return nullptr;
    for (RunInstance *inst : runs_)
        if (inst->key() == key && !inst->closing) return inst;
    return nullptr;
}

RunInstance *MainWindow::runForWidget(QWidget *w) const {
    if (!w) return nullptr;
    for (RunInstance *inst : runs_)
        if (!inst->closing && (w == inst->box || w == inst->terminal.data())) return inst;
    return nullptr;
}

bool MainWindow::isRunning() const { return activeRunCount() > 0; }

int MainWindow::activeRunCount() const {
    int n = 0;
    for (RunInstance *inst : runs_)
        if (inst->isActive()) ++n;
    return n;
}

QList<DebugSession *> MainWindow::liveDebugSessions() const {
    QList<DebugSession *> out;
    for (RunInstance *inst : runs_)
        if (DebugSession *d = inst->debugSession(); d && d->isActive()) out << d;
    return out;
}

void MainWindow::selectRun(RunInstance *inst) {
    if (inst && inst->closing) inst = nullptr;
    if (inst != current_) {
        if (current_) current_->selectedFrame = std::max(0, stack_->currentRow());
        clearExecution();
        clearPausedViews();
        current_ = inst;
        // The box shows the selected run's configuration, so Debug, Run and
        // Args all mean the run being looked at.
        if (inst && project_ && project_->runIndex(inst->key()) >= 0 &&
            project_->currentRun != inst->key())
            selectRunConfig(inst->key());
        if (inst && inst->debugSession() &&
            inst->debugSession()->state() == DebugSession::State::Stopped && !inst->frames.isEmpty())
            showPaused(inst);
        // The other run's Evaluate result means nothing here.
        if (evalDialog_) evalDialog_->resultTree()->clear();
    }
    if (inst && inst->box && panel_->currentWidget() != inst->box &&
        panel_->currentWidget() != inst->terminal.data())
        panel_->setCurrentWidget(inst->box);
    applyToolIcons();
    updateStateLabel();
    updateActions();
    updateTitle();
}

void MainWindow::removeRun(RunInstance *inst) {
    if (!inst) return;
    if (inst == current_) {
        clearExecution();
        clearPausedViews();
        current_ = nullptr;
    }
    runs_.removeAll(inst);
    const int i = panel_->indexOf(inst->box);
    if (i >= 0) panel_->removeTab(i);
    inst->disconnect(this);
    if (DebugSession *d = inst->anyDebugSession()) d->disconnect(this);
    if (inst->box) inst->box->deleteLater();
    inst->deleteLater();
    // The run tab that comes forward in its place selects its run; with none,
    // the most recent run still there.
    if (!current_) {
        RunInstance *next = runForWidget(panel_->currentWidget());
        if (!next && !runs_.isEmpty()) next = runs_.last();
        if (next) {
            const QSignalBlocker block(panel_);  // keep the tab the user is on
            selectRun(next);
        }
    }
    updateStateLabel();
    updateActions();
    updateTitle();
}

void MainWindow::updateRunTab(RunInstance *inst) {
    const int i = panel_->indexOf(inst->box);
    if (i < 0) return;
    using toolicons::Kind;
    const auto s = inst->state();
    QIcon icon;
    if (s == DebugSession::State::Stopped)
        icon = toolicons::icon(Kind::Pause, dark_);
    else
        icon = toolicons::icon(inst->isDebug() ? Kind::Debug : Kind::Start, dark_);
    if (s == DebugSession::State::Idle)
        // Greyed: there, with its output, but not running.
        icon = QIcon(icon.pixmap(QSize(16, 16), devicePixelRatioF(), QIcon::Disabled));
    panel_->setTabIcon(i, icon);
    panel_->setTabText(i, inst->title());
}

void MainWindow::rebuildStopMenu() {
    stopMenu_->clear();
    for (RunInstance *inst : std::as_const(runs_)) {
        if (!inst->isActive()) continue;
        QAction *a = stopMenu_->addAction(tr("Stop '%1'").arg(inst->title()), this,
                                          [inst] { inst->stop(); });
        a->setIcon(toolicons::icon(inst->isDebug() ? toolicons::Kind::Debug
                                                   : toolicons::Kind::Start,
                                   dark_));
    }
    if (stopMenu_->isEmpty()) {
        stopMenu_->addAction(tr("(nothing running)"))->setEnabled(false);
        return;
    }
    stopMenu_->addSeparator();
    stopMenu_->addAction(stopAllAct_);
}

void MainWindow::rebuildRunCombo() {

    const QSignalBlocker block(runCombo_);
    runCombo_->clear();
    if (project_) {
        for (const Project::RunConfig &c : std::as_const(project_->runConfigs)) {
            runCombo_->addItem(c.name, c.name);
            const int i = runCombo_->count() - 1;
            const bool missing = !QFileInfo(c.script).isFile();
            runCombo_->setItemData(i,
                                   missing ? tr("%1 (missing)").arg(QDir::toNativeSeparators(c.script))
                                           : QDir::toNativeSeparators(project_->relative(c.script)),
                                   Qt::ToolTipRole);
        }
        if (!project_->runConfigs.isEmpty()) runCombo_->insertSeparator(runCombo_->count());
    }
    runCombo_->addItem(tr("Current File"), kCurrentFileItem);
    runCombo_->setItemData(runCombo_->count() - 1, tr("The tab in front"), Qt::ToolTipRole);
    if (project_) {
        runCombo_->insertSeparator(runCombo_->count());
        runCombo_->addItem(tr("Edit Configurations..."), kEditConfigsItem);
    }
    const int cur = project_ ? project_->runIndex(project_->currentRun) : -1;
    runCombo_->setCurrentIndex(cur >= 0 ? runCombo_->findData(project_->currentRun)
                                        : runCombo_->findData(kCurrentFileItem));
}

void MainWindow::storeArgs() {
    if (!project_) return;
    const int i = project_->runIndex(argsOwner_);
    if (i >= 0)
        project_->runConfigs[i].args = argsEdit_->text();
    else
        project_->args = argsEdit_->text();
}

void MainWindow::loadArgs() {
    if (!project_) return;
    const int i = project_->runIndex(project_->currentRun);
    argsOwner_ = i >= 0 ? project_->currentRun : QString();
    const bool was = restoring_;
    restoring_ = true;
    argsEdit_->setText(i >= 0 ? project_->runConfigs[i].args : project_->args);
    argsEdit_->setPlaceholderText(i >= 0 ? tr("arguments for %1").arg(project_->currentRun)
                                         : tr("script arguments"));
    restoring_ = was;
}

void MainWindow::selectRunConfig(const QString &name) {
    if (!project_) return;
    storeArgs();  // the field's text to the configuration it belonged to
    project_->currentRun = project_->runIndex(name) >= 0 ? name : QString();
    rebuildRunCombo();
    loadArgs();
    saveSettings();
    updateActions();
}

bool MainWindow::editRunConfigs() {
    if (!project_) return false;
    storeArgs();
    EditorWidget *ed = currentEditor();
    const QString newScript =
        ed && !libraryEditors_.contains(ed) ? pathOf(ed) : QString();
    RunConfigDialog dlg(*project_, newScript, this);
    if (dlg.exec() != QDialog::Accepted) return false;
    const auto configs = dlg.configs();
    const QString sel = dlg.selectedName();
    if (configs == project_->runConfigs && sel == project_->currentRun) return false;
    project_->runConfigs = configs;
    // The one selected in the dialog becomes the one Start runs; with none
    // left, Current File.
    project_->currentRun = project_->runIndex(sel) >= 0 ? sel : QString();
    rebuildRunCombo();
    loadArgs();
    saveSettings();
    updateActions();
    return true;
}

void MainWindow::stopDebugging() {
    RunInstance *target = current_ && current_->isActive() ? current_.data() : nullptr;
    if (!target && activeRunCount() == 1)
        for (RunInstance *inst : std::as_const(runs_))
            if (inst->isActive()) target = inst;
    if (target) target->stop();
}

void MainWindow::stopAll() {
    for (RunInstance *inst : std::as_const(runs_)) inst->stop();
}

void MainWindow::onRunState(RunInstance *inst, DebugSession::State s) {
    if (s == DebugSession::State::Idle && inst->fieldsSet) {
        inst->fieldsSet = false;
        // The fields are read-only while their configuration runs. If they
        // changed anyway, put them back -- but only while they still show
        // this run's configuration; another's are not this run's to touch.
        if (selectedKey() == inst->key()) {
            const auto check = [this, inst](QLineEdit *f, const QString &was, const char *name) {
                if (f->text() == was) return;
                appendRun(inst,
                          tr("[pybenchide] %1 changed during the run (\"%2\" became \"%3\"); "
                             "put back\n")
                              .arg(QLatin1String(name), was, f->text()),
                          true);
                f->setText(was);
            };
            check(pythonEdit_, inst->startPython, "Python");
            check(argsEdit_, inst->startArgs, "Args");
            saveSettings();
        }
    }
    updateRunTab(inst);
    if (inst == current_) applyToolIcons();
    updateStateLabel();
    updateActions();
    updateTitle();
}

void MainWindow::updateStateLabel() {
    static const char *names[] = {"Idle", "Starting", "Running", "Paused"};
    const RunInstance *cur = current_;
    QString t = tr(names[static_cast<int>(cur ? cur->state() : DebugSession::State::Idle)]);
    if (cur) t = QStringLiteral("%1: %2").arg(cur->title(), t);
    const int others = activeRunCount() - (cur && cur->isActive() ? 1 : 0);
    if (others > 0) t += tr(" (+%1 running)").arg(others);
    stateLabel_->setText(t);
}

void MainWindow::updateActions() {
    const RunInstance *cur = current_;
    const DebugSession *d = session();
    const auto s = d ? d->state() : DebugSession::State::Idle;
    const bool paused = s == DebugSession::State::Stopped;
    const bool continues = startContinues();
    const bool any = isRunning();
    const bool haveTarget =
        currentEditor() || (project_ && project_->runIndex(project_->currentRun) >= 0);
    startAct_->setEnabled(haveTarget || continues);
    runAct_->setEnabled(haveTarget);
    debugAct_->setEnabled(haveTarget);
    resumeAct_->setEnabled(paused);
    // Run 'name' and Debug 'name', as PyCharm's menu says what they start.
    const QString title = targetTitle();
    const QString runText = title.isEmpty() ? tr("&Run") : tr("&Run '%1'").arg(title);
    const QString debugText = title.isEmpty() ? tr("&Debug") : tr("&Debug '%1'").arg(title);
    const QString startText = continues ? tr("&Continue") : tr("&Debug");
    if (startAct_->text() != startText || runAct_->text() != runText ||
        debugAct_->text() != debugText) {
        startAct_->setText(startText);
        runAct_->setText(runText);
        debugAct_->setText(debugText);
        applyToolIcons();  // F5's icon and every tooltip follow
    }
    stopAct_->setEnabled((cur && cur->isActive()) || activeRunCount() == 1);
    stopAllAct_->setEnabled(any);
    pauseAct_->setEnabled(s == DebugSession::State::Running);
    for (QAction *a : {overAct_, intoAct_, outAct_, evalAct_}) a->setEnabled(paused);
    bpAct_->setEnabled(currentEditor() != nullptr);
    // Read-only rather than disabled while their configuration runs.
    // Disabling a field that has the cursor makes Qt move focus and, on
    // macOS, reset the input method, and a field that is merely read-only
    // keeps its text out of all that. Another configuration's run leaves
    // them editable: they are not its settings.
    const RunInstance *target = runFor(selectedKey());
    const bool targetRunning = target && target->isActive();
    pythonEdit_->setReadOnly(targetRunning || (!project_ && any));
    argsEdit_->setReadOnly(targetRunning);
    if (runCombo_) runCombo_->setEnabled(project_ != nullptr);
    if (editRunAct_) editRunAct_->setEnabled(project_ != nullptr);
    // Switching projects mid-run would take the runs' files away from them.
    openFolderAct_->setEnabled(!any);
    closeProjectAct_->setEnabled(!any && project_);
    recentMenu_->setEnabled(!any);
}

void MainWindow::updateTitle() {
    QString t = QStringLiteral("pybenchide");
    if (project_) t = project_->name() + " - " + t;
    if (EditorWidget *ed = currentEditor())
        t = QFileInfo(pathOf(ed)).fileName() + (ed->isModified() ? " *" : "") + " - " + t;
    const auto s = current_ ? current_->state() : DebugSession::State::Idle;
    if (s == DebugSession::State::Stopped) t += tr(" [paused]");
    else if (s != DebugSession::State::Idle) t += tr(" [running]");
    setWindowTitle(t);
}

void MainWindow::onStopped(RunInstance *inst, const QString &reason, const QString &description,
                           const QVector<DebugSession::StackFrame> &frames) {
    inst->frames = frames;
    inst->selectedFrame = 0;
    QString msg = tr("Paused: %1").arg(reason);
    if (!description.isEmpty() && description != reason) msg += " - " + description;
    if (reason == "exception") appendRun(inst, msg + "\n", true);
    updateRunTab(inst);
    // A run that pauses takes the panes, as in PyCharm, unless the one
    // selected now is paused too: that one is being looked at, so this one
    // only says so.
    const bool keepCurrent = current_ && current_ != inst && current_->debugSession() &&
                             current_->debugSession()->state() == DebugSession::State::Stopped;
    if (keepCurrent) {
        statusBar()->showMessage(tr("%1 paused too: %2").arg(inst->title(), msg), 8000);
        updateStateLabel();
        return;
    }
    if (inst != current_) {
        selectRun(inst);  // shows its frames
    } else {
        clearExecution();
        clearPausedViews();
        showPaused(inst);
    }
    statusBar()->showMessage(runs_.size() > 1 ? QStringLiteral("%1: %2").arg(inst->title(), msg)
                                              : msg);
    raise();
    activateWindow();
}

void MainWindow::showPaused(RunInstance *inst) {
    const auto &frames = inst->frames;
    frames_ = frames;
    {
        const QSignalBlocker block(stack_);
        stack_->clear();
        for (int i = 0; i < frames.size(); ++i) {
            const auto &f = frames[i];
            const QString where = f.path.isEmpty()
                                      ? tr("(no source)")
                                      : QStringLiteral("%1:%2").arg(QFileInfo(f.path).fileName())
                                            .arg(f.line);
            auto *item = new QListWidgetItem(QStringLiteral("%1    %2").arg(f.name, where), stack_);
            item->setData(kFrameRole, f.id);
            // Library frames greyed, as PyCharm does, so the user's own stand
            // out in a deep stack.
            if (f.path.isEmpty() || isLibraryPath(f.path)) {
                item->setForeground(stack_->palette().color(QPalette::Disabled, QPalette::Text));
                item->setData(kLibraryRole, true);
            }
            item->setToolTip(f.path);
        }
    }
    if (frames.isEmpty()) return;
    const int row = std::clamp(inst->selectedFrame, 0, int(frames.size()) - 1);
    {
        const QSignalBlocker block(stack_);
        stack_->setCurrentRow(row);  // blocked: selectFrame below, once
    }
    selectFrame(row);
}

void MainWindow::onResumed(RunInstance *inst) {
    inst->frames.clear();
    updateRunTab(inst);
    if (inst != current_) return;
    clearExecution();
    clearPausedViews();
    statusBar()->clearMessage();
}

void MainWindow::onTerminated(RunInstance *inst, int exitCode, bool killed) {
    inst->frames.clear();
    if (inst == current_) {
        clearExecution();
        clearPausedViews();
    }
    // Unverified dots go back to plain ones once no debugger is left to say.
    if (liveDebugSessions().isEmpty()) resetBreakpointKinds();
    if (inst->closing) {
        removeRun(inst);
        return;
    }
    // A killed run's "exit code" is the signal number, not the script's
    // answer; printing it as one read like the script had failed.
    const QString msg = killed ? tr("stopped (killed by pybenchide)")
                               : tr("exited with code %1").arg(exitCode);
    appendRun(inst, QStringLiteral("--- %1\n").arg(msg), !killed && exitCode != 0);
    const QString status = msg.left(1).toUpper() + msg.mid(1);
    statusBar()->showMessage(runs_.size() > 1 ? QStringLiteral("%1: %2").arg(inst->title(), msg)
                                              : status,
                             8000);
    updateRunTab(inst);
}

void MainWindow::clearExecution() {
    syncingMarkers_ = true;
    for (const Decoration &d : decorations_) {
        if (!d.editor) continue;
        if (d.markerId) d.editor->removeLineMarker(d.markerId);
        if (d.highlightId) d.editor->removeRowHighlight(d.highlightId);
    }
    syncingMarkers_ = false;
    decorations_.clear();
}

void MainWindow::clearPausedViews() {
    ++varsGen_;
    ++watchGen_;
    ++evalGen_;
    // The result's children came from references that end with the pause.
    if (evalDialog_) evalDialog_->resultTree()->clear();
    frames_.clear();
    currentFrameId_ = 0;
    {
        const QSignalBlocker block(stack_);
        stack_->clear();
    }
    vars_->clear();
    const QSignalBlocker block(watch_);
    for (int i = 0; i < watch_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = watch_->topLevelItem(i);
        qDeleteAll(it->takeChildren());
        it->setText(1, QString());
        it->setText(2, QString());
    }
}

bool MainWindow::isLibraryPath(const QString &path) const {
    if (path.isEmpty()) return false;
    const QString p = QDir::fromNativeSeparators(DebugSession::normalizePath(path));
    if (p.contains(QLatin1String("/site-packages/")) || p.contains(QLatin1String("/dist-packages/")))
        return true;
    QString root = project_ ? project_->root()
                            : (!current_ || current_->script().isEmpty()
                                   ? QString()
                                   : QFileInfo(DebugSession::normalizePath(current_->script()))
                                                          .absolutePath());
    if (root.isEmpty()) return false;
    root = QDir::fromNativeSeparators(root);
    if (!root.endsWith('/')) root += '/';
    return !p.startsWith(root);
}

EditorWidget *MainWindow::openFramePath(const QString &path) {
    const bool wasOpen = editorForPath(path) != nullptr;
    const bool library = !wasOpen && isLibraryPath(path);
    openingLibrary_ = library;
    EditorWidget *ed = openPath(path);
    openingLibrary_ = false;
    if (ed && library) {
        ed->setReadOnly(true);
        libraryEditors_.insert(ed);
        const int i = tabs_->indexOf(ed);
        if (i >= 0) {
            tabs_->tabBar()->setTabTextColor(
                i, tabs_->palette().color(QPalette::Disabled, QPalette::WindowText));
            tabs_->setTabToolTip(i, tr("Library code, read-only: %1")
                                        .arg(QDir::toNativeSeparators(pathOf(ed))));
        }
        updateLibraryBar();
    }
    return ed;
}

void MainWindow::unlockLibraryEditor(EditorWidget *ed) {
    if (!ed || !libraryEditors_.remove(ed)) return;
    ed->setReadOnly(false);
    const int i = tabs_->indexOf(ed);
    if (i >= 0) {
        tabs_->tabBar()->setTabTextColor(i, QColor());
        tabs_->setTabToolTip(i, pathOf(ed));
    }
    updateLibraryBar();
    ed->setFocus(Qt::OtherFocusReason);
}

void MainWindow::updateLibraryBar() {
    if (!libraryBar_) return;
    EditorWidget *ed = currentEditor();
    const bool show = ed && libraryEditors_.contains(ed);
    if (show) {
        libraryBarText_->setText(
            tr("Library code, opened read-only by the debugger: %1")
                .arg(QDir::toNativeSeparators(pathOf(ed))));
        // Amber, light or dark to suit the appearance. Not the palette's
        // highlight: this has to read as a warning in both.
        libraryBar_->setStyleSheet(
            dark_ ? QStringLiteral("QFrame#libraryBar { background: #4a3f14; }"
                                   " QLabel#libraryBarText { color: #f0e0a0; }")
                  : QStringLiteral("QFrame#libraryBar { background: #fff4c2; }"
                                   " QLabel#libraryBarText { color: #3d3000; }"));
    }
    libraryBar_->setVisible(show);
}

// --- Edit menu -------------------------------------------------------------
//
// Undo, Redo, Cut, Copy, Paste and Select All, Indent and Unindent are keys
// the editor already handles itself, and other widgets have their own (the
// REPL line, the Python and Args boxes, the terminals). A window-wide shortcut
// would win over the focused widget, so Cmd+V in the REPL line would paste
// into the editor, and Ctrl+C in a terminal tab would copy instead of
// interrupting. So these actions SHOW their keys and never take them: a
// WidgetShortcut on an action that is on no widget but a menu can never fire.
// anyeditqt's own Edit menu does the same. Chosen from the menu, they act on
// the focused line edit if there is one, otherwise on the editor in front.
//
// Toggle Comment, Duplicate Line and Go to Line are new keys, and they are
// bound to the editor area alone (WidgetWithChildrenShortcut on the tab
// widget): Ctrl+D in a Linux terminal is still end-of-file.

void MainWindow::buildEditMenu() {
    QMenu *edit = menuBar()->addMenu(tr("&Edit"));
    edit->setObjectName("editMenu");
    connect(edit, &QMenu::aboutToShow, this, &MainWindow::syncEditActions);

    // The line edit with the focus, if the focus is in one: the menu then
    // edits what the person is typing in, not the editor behind it.
    auto focusedLine = []() -> QLineEdit * {
        return qobject_cast<QLineEdit *>(QApplication::focusWidget());
    };
    auto label = [&](QAction **slot, const QString &text, const char *name,
                     const QList<QKeySequence> &keys, auto onLine, auto onEditor) {
        auto *a = edit->addAction(text);
        a->setObjectName(QString::fromLatin1(name));
        a->setShortcuts(keys);
        a->setShortcutContext(Qt::WidgetShortcut);
        connect(a, &QAction::triggered, this, [this, focusedLine, onLine, onEditor] {
            if (QLineEdit *le = focusedLine()) {
                onLine(le);
                return;
            }
            if (EditorWidget *ed = currentEditor()) {
                onEditor(ed);
                ed->setFocus(Qt::OtherFocusReason);
            }
        });
        *slot = a;
    };
    label(&undoAct_, tr("&Undo"), "undo", QKeySequence::keyBindings(QKeySequence::Undo),
          [](QLineEdit *le) { le->undo(); }, [](EditorWidget *ed) { ed->undoEdit(); });
    label(&redoAct_, tr("&Redo"), "redo", QKeySequence::keyBindings(QKeySequence::Redo),
          [](QLineEdit *le) { le->redo(); }, [](EditorWidget *ed) { ed->redoEdit(); });
    edit->addSeparator();
    label(&cutAct_, tr("Cu&t"), "cut", QKeySequence::keyBindings(QKeySequence::Cut),
          [](QLineEdit *le) { le->cut(); }, [](EditorWidget *ed) { ed->cut(); });
    label(&copyAct_, tr("&Copy"), "copy", QKeySequence::keyBindings(QKeySequence::Copy),
          [](QLineEdit *le) { le->copy(); }, [](EditorWidget *ed) { ed->copy(); });
    label(&pasteAct_, tr("&Paste"), "paste", QKeySequence::keyBindings(QKeySequence::Paste),
          [](QLineEdit *le) { le->paste(); }, [](EditorWidget *ed) { ed->paste(); });
    label(&selectAllAct_, tr("Select &All"), "selectAll",
          QKeySequence::keyBindings(QKeySequence::SelectAll),
          [](QLineEdit *le) { le->selectAll(); }, [](EditorWidget *ed) { ed->selectAll(); });
    edit->addSeparator();
    // Tab and Shift+Tab, as PyCharm's menu shows them. Not Cmd+] / Cmd+[ as
    // in anyeditqt: here Cmd+[ is Navigate → Back.
    label(&indentAct_, tr("&Indent"), "indent", {QKeySequence(Qt::Key_Tab)},
          [](QLineEdit *) {}, [](EditorWidget *ed) {
              if (!ed->isReadOnly()) ed->indentSelection();
          });
    label(&unindentAct_, tr("U&nindent"), "unindent", {QKeySequence(Qt::SHIFT | Qt::Key_Tab)},
          [](QLineEdit *) {}, [](EditorWidget *ed) {
              if (!ed->isReadOnly()) ed->unindentSelection();
          });

    auto bound = [&](QAction **slot, const QString &text, const char *name,
                     const QKeySequence &key, auto fn) {
        auto *a = edit->addAction(text, this, fn);
        a->setObjectName(QString::fromLatin1(name));
        a->setShortcut(key);
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        tabs_->addAction(a);
        *slot = a;
    };
    // Cmd+/ and Cmd+D are PyCharm's and VS Code's (Qt::CTRL is Cmd on a Mac).
    bound(&commentAct_, tr("Toggle &Comment"), "toggleComment",
          QKeySequence(Qt::CTRL | Qt::Key_Slash), [this] {
              EditorWidget *ed = currentEditor();
              if (!ed) return;
              const QString marker = editcmd::lineCommentFor(ed->mode());
              if (marker.isEmpty()) {
                  statusBar()->showMessage(
                      tr("No line comment for %1").arg(ed->mode().isEmpty() ? tr("plain text")
                                                                            : ed->mode()),
                      3000);
                  return;
              }
              editcmd::toggleComment(ed, marker);
          });
    bound(&duplicateAct_, tr("&Duplicate Line or Selection"), "duplicate",
          QKeySequence(Qt::CTRL | Qt::Key_D), [this] {
              if (EditorWidget *ed = currentEditor()) editcmd::duplicate(ed);
          });
    edit->addSeparator();
    // Find keys work with the focus in the editor tabs or in the bar itself,
    // so F3 steps from the search field too; nowhere else (Ctrl+F in a
    // terminal is the shell's forward-char).
    auto findAction = [&](QAction **slot, const QString &text, const char *name,
                          const QList<QKeySequence> &keys, auto fn) {
        auto *a = edit->addAction(text, this, fn);
        a->setObjectName(QString::fromLatin1(name));
        a->setShortcuts(keys);
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        tabs_->addAction(a);
        findBar_->addAction(a);
        *slot = a;
    };
    findAction(&findAct_, tr("&Find..."), "find", {QKeySequence(Qt::CTRL | Qt::Key_F)},
               [this] { showFind(false); });
    // PyCharm's Replace: Cmd+R on a Mac, Ctrl+R elsewhere.
    findAction(&replaceAct_, tr("R&eplace..."), "replace", {QKeySequence(Qt::CTRL | Qt::Key_R)},
               [this] { showFind(true); });
    // F3 / Shift+F3 everywhere, and the Mac's own Cmd+G / Cmd+Shift+G. Not
    // Qt's FindNext, which is Ctrl+G on Linux: that is Go to Line here.
    QList<QKeySequence> nextKeys{QKeySequence(Qt::Key_F3)};
    QList<QKeySequence> prevKeys{QKeySequence(Qt::SHIFT | Qt::Key_F3)};
#ifdef Q_OS_MACOS
    nextKeys << QKeySequence(Qt::CTRL | Qt::Key_G);
    prevKeys << QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G);
#endif
    findAction(&findNextAct_, tr("Find &Next"), "findNext", nextKeys, [this] {
        if (findBar_->searchText().isEmpty()) {
            showFind(false);
            return;
        }
        findBar_->setEditor(currentEditor());
        findBar_->show();
        findBar_->findNext();
    });
    findAction(&findPrevAct_, tr("Find Pre&vious"), "findPrevious", prevKeys, [this] {
        if (findBar_->searchText().isEmpty()) {
            showFind(false);
            return;
        }
        findBar_->setEditor(currentEditor());
        findBar_->show();
        findBar_->findPrevious();
    });
    edit->addSeparator();
    // PyCharm's: Cmd+L on a Mac, Ctrl+G elsewhere (also VS Code's).
#ifdef Q_OS_MACOS
    const QKeySequence lineKey(Qt::CTRL | Qt::Key_L);
#else
    const QKeySequence lineKey(Qt::CTRL | Qt::Key_G);
#endif
    bound(&goToLineAct_, tr("&Go to Line..."), "goToLine", lineKey,
          [this] { goToLineDialog(); });
}

QString MainWindow::expressionAtCaret(EditorWidget *ed) const {
    if (!ed) return QString();
    if (ed->hasSelection()) {
        const aced::Range r = ed->selection();
        if (r.start.row != r.end.row) return QString();  // a watch is one line
        return QString::fromStdString(ed->document()->textInRange(r)).trimmed();
    }
    const aced::Position c = ed->cursor();
    if (c.row < 0 || c.row >= ed->document()->lineCount()) return QString();
    return expressionAt(ed->document()->line(c.row), c.column);
}

QMenu *MainWindow::buildEditorMenu(EditorWidget *ed, const QPoint &viewportPos) {
    if (!ed) return nullptr;
    auto *menu = new QMenu(this);
    menu->setObjectName("editorMenu");
    const QString path = pathOf(ed);
    const bool library = libraryEditors_.contains(ed);
    const DebugSession *paused = pausedSession();

    // The marker lane: the row's breakpoint, and nothing that acts on text.
    const int laneRow = ed->markerLaneRowAt(QPointF(viewportPos));
    if (laneRow >= 0) {
        const bool has = hasBreakpointAt(ed, laneRow);
        QAction *bp = menu->addAction(has ? tr("Remove Breakpoint") : tr("Add Breakpoint"), this,
                                      [this, ed, laneRow] { toggleBreakpoint(ed, laneRow); });
        bp->setObjectName("menuLaneBreakpoint");
        bp->setIcon(toolicons::icon(toolicons::Kind::Breakpoint, dark_));
        return menu;
    }

    // Act on what was clicked: inside the selection keeps it; anywhere else
    // puts the caret there first, as PyCharm and VS Code do.
    const aced::Position at = ed->positionForPoint(QPointF(viewportPos));
    if (!(ed->hasSelection() && ed->selection().contains(at))) ed->setCursor(at);
    if (tabs_->currentWidget() != ed) tabs_->setCurrentWidget(ed);
    ed->setFocus(Qt::OtherFocusReason);
    syncEditActions();  // the clipboard entries' state, for this editor
    updateActions();

    // Run and Debug this file, as the tree's menu does: its configuration,
    // added if it has none, becomes the selected one.
    if (LanguageService::isPythonPath(path)) {
        const QString name = QFileInfo(path).fileName();
        QAction *run = menu->addAction(tr("Run '%1'").arg(name), this,
                                       [this, path] { runFile(path); });
        run->setObjectName("menuRunFile");
        run->setIcon(toolicons::icon(toolicons::Kind::Start, dark_));
        QAction *dbg = menu->addAction(tr("Debug '%1'").arg(name), this,
                                       [this, path] { debugFile(path); });
        dbg->setObjectName("menuDebugFile");
        dbg->setIcon(toolicons::icon(toolicons::Kind::Debug, dark_));
        // Library code is not this project's to run.
        run->setEnabled(!library);
        dbg->setEnabled(!library);
        menu->addSeparator();
    }

    // The Edit menu's own actions, so keys, state and behaviour match.
    for (QAction *a : {cutAct_, copyAct_, pasteAct_}) menu->addAction(a);
    menu->addSeparator();
    menu->addAction(selectAllAct_);
    menu->addAction(commentAct_);

    if (LanguageService::isPythonPath(path)) {
        menu->addSeparator();
        const bool ls = lang_.state() == LspClient::State::Ready;
        QAction *def = menu->addAction(gotoDefAct_->text(), this, [this, ed] {
            goToDefinition(ed, ed->cursor());
        });
        def->setObjectName("menuGoToDefinition");
        def->setShortcut(gotoDefAct_->shortcut());
        def->setEnabled(ls);
        QAction *refs = menu->addAction(refsAct_->text(), this, [this, ed] {
            findReferences(ed, ed->cursor());
        });
        refs->setObjectName("menuFindReferences");
        refs->setShortcut(refsAct_->shortcut());
        refs->setEnabled(ls);
    }

    menu->addSeparator();
    const int row = ed->cursor().row;
    const bool hasBp = hasBreakpointAt(ed, row);
    QAction *bp = menu->addAction(hasBp ? tr("Remove Breakpoint") : tr("Add Breakpoint"), this,
                                  [this, ed, row] { toggleBreakpoint(ed, row); });
    bp->setObjectName("menuToggleBreakpoint");
    bp->setShortcut(bpAct_->shortcut());
    bp->setIcon(toolicons::icon(toolicons::Kind::Breakpoint, dark_));

    // The expression these two act on, in their text, so it is clear what
    // was picked up; cut short when long.
    const QString expr = expressionAtCaret(ed);
    const QString shown = expr.size() > 40 ? expr.left(37) + QStringLiteral("...") : expr;
    QAction *eval = menu->addAction(
        expr.isEmpty() ? tr("Evaluate Expression...") : tr("Evaluate '%1'...").arg(shown), this,
        [this] { openEvaluate(); });
    eval->setObjectName("menuEvaluate");
    eval->setShortcut(evalAct_->shortcut());
    eval->setEnabled(paused != nullptr);  // the dialog takes it from the caret
    QAction *watch = menu->addAction(
        expr.isEmpty() ? tr("Add to Watches") : tr("Add '%1' to Watches").arg(shown), this,
        [this, expr] {
            addWatch(expr);
            statusBar()->showMessage(tr("Added to Watches: %1").arg(expr), 4000);
        });
    watch->setObjectName("menuAddWatch");
    watch->setEnabled(!expr.isEmpty());  // a watch can wait for the next pause
    return menu;
}

// Greyed out says something: Cut with nothing selected would do nothing.
void MainWindow::syncEditActions() {
    if (QLineEdit *le = qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
        const bool rw = !le->isReadOnly();
        undoAct_->setEnabled(rw && le->isUndoAvailable());
        redoAct_->setEnabled(rw && le->isRedoAvailable());
        cutAct_->setEnabled(rw && le->hasSelectedText());
        copyAct_->setEnabled(le->hasSelectedText());
        pasteAct_->setEnabled(rw && !QApplication::clipboard()->text().isEmpty());
        selectAllAct_->setEnabled(!le->text().isEmpty());
        for (QAction *a : {indentAct_, unindentAct_, commentAct_, duplicateAct_, goToLineAct_})
            a->setEnabled(false);
        // The search field is a line edit too: F3 from it still steps.
        const bool have = currentEditor() != nullptr;
        for (QAction *a : {findAct_, replaceAct_, findNextAct_, findPrevAct_}) a->setEnabled(have);
        return;
    }
    EditorWidget *ed = currentEditor();
    const bool have = ed != nullptr;
    const bool rw = have && !ed->isReadOnly();
    const bool sel = have && ed->hasSelection();
    undoAct_->setEnabled(rw && ed->canUndo());
    redoAct_->setEnabled(rw && ed->canRedo());
    cutAct_->setEnabled(rw && sel);
    copyAct_->setEnabled(sel);
    pasteAct_->setEnabled(rw && !QApplication::clipboard()->text().isEmpty());
    selectAllAct_->setEnabled(have);
    indentAct_->setEnabled(rw);
    unindentAct_->setEnabled(rw);
    commentAct_->setEnabled(rw && !editcmd::lineCommentFor(ed->mode()).isEmpty());
    duplicateAct_->setEnabled(rw);
    goToLineAct_->setEnabled(have);
    findAct_->setEnabled(have);
    replaceAct_->setEnabled(rw);
    findNextAct_->setEnabled(have);
    findPrevAct_->setEnabled(have);
}

void MainWindow::showFind(bool withReplace) {
    EditorWidget *ed = currentEditor();
    if (!ed) return;
    findBar_->setEditor(ed);
    findBar_->activate(withReplace);
}

bool MainWindow::goToLine(EditorWidget *ed, const QString &spec) {
    int row = 0, column = 0;
    if (!ed || !editcmd::parseLineSpec(spec, &row, &column)) return false;
    // A jump, so Navigate → Back returns from it.
    back_.push_back({pathOf(ed), ed->cursor()});
    if (back_.size() > 100) back_.remove(0);
    showPosition(ed, ed->document()->clamp({std::min(row, ed->document()->lineCount() - 1), column}));
    return true;
}

void MainWindow::goToLineDialog() {
    EditorWidget *ed = currentEditor();
    if (!ed) return;
    const aced::Position c = ed->cursor();
    const QString current = QStringLiteral("%1:%2").arg(c.row + 1).arg(c.column + 1);
    bool ok = false;
    const QString spec = QInputDialog::getText(
        this, tr("Go to Line"),
        tr("[Line] [:column] (1 to %1):").arg(ed->document()->lineCount()), QLineEdit::Normal,
        current, &ok);
    if (!ok || spec.trimmed().isEmpty()) return;
    if (!goToLine(ed, spec)) statusBar()->showMessage(tr("Not a line number: %1").arg(spec), 3000);
}

// --- files changed on disk -------------------------------------------------

void MainWindow::updateTabLabel(EditorWidget *ed) {
    const int i = tabs_->indexOf(ed);
    if (i < 0) return;
    QString text = QFileInfo(pathOf(ed)).fileName();
    if (ed->isModified()) text += QStringLiteral(" *");
    if (diskDeleted_.contains(ed)) text += tr(" (deleted)");
    tabs_->setTabText(i, text);
}

void MainWindow::onDiskChanged(const QString &path) {
    EditorWidget *ed = editorForPath(path);
    if (!ed) return;
    diskDeleted_.remove(ed);
    diskDeletedKept_.remove(ed);
    if (ed->isModified()) {
        diskConflict_.insert(ed);
        statusBar()->showMessage(
            tr("%1 changed on disk; the tab has unsaved changes").arg(QFileInfo(path).fileName()),
            5000);
    } else {
        diskConflict_.remove(ed);
        reloadFromDisk(ed);
    }
    updateTabLabel(ed);
    updateDiskBar();
}

void MainWindow::onDiskRemoved(const QString &path) {
    EditorWidget *ed = editorForPath(path);
    if (!ed) return;
    // Nothing on disk to conflict with any more; the text in the tab is now
    // the only copy, so it stays.
    diskConflict_.remove(ed);
    diskDeleted_.insert(ed);
    diskDeletedKept_.remove(ed);
    updateTabLabel(ed);
    updateDiskBar();
}

bool MainWindow::reloadFromDisk(EditorWidget *ed) {
    if (!ed) return false;
    const QString path = pathOf(ed);
    // openFile() clears markers and puts the caret at the top: note them by
    // row first. The execution arrow is the session's, not the file's, but it
    // belongs on the same line of the new text until the next stop moves it.
    struct Mark {
        int row;
        LM kind;
    };
    QVector<Mark> marks;
    for (LM k : {LM::Breakpoint, LM::UnverifiedBreakpoint, LM::DisabledBreakpoint,
                 LM::ExecutionPoint})
        for (int r : ed->lineMarkerRows(k)) marks.append({r, k});
    const aced::Position caret = ed->cursor();
    const int top = ed->firstVisibleRow();
    const bool readOnly = ed->isReadOnly();
    const QString mode = ed->mode();
    QString err;
    if (!ed->openFile(path, &err)) {
        appendConsole(tr("[pybenchide] cannot reload %1: %2\n").arg(path, err), true);
        return false;
    }
    // openFile() picks the mode from the name again; keep whatever the tab had.
    if (ed->mode() != mode) ed->setMode(mode);
    ed->setReadOnly(readOnly);
    const int rows = ed->document()->lineCount();
    // A breakpoint past the new end is dropped rather than piled onto the
    // last line, where it would stop somewhere nobody put it.
    for (const Mark &m : marks)
        if (m.row < rows) ed->addLineMarker(m.row, m.kind);
    ed->setCursor(ed->document()->clamp(caret));
    ed->scrollToRow(std::min(top, rows - 1));
    fileWatch_.accept(path);
    diskConflict_.remove(ed);
    showDiagnosticBands(ed);
    updateTabLabel(ed);
    updateDiskBar();
    statusBar()->showMessage(tr("Reloaded %1 from disk").arg(QFileInfo(path).fileName()), 4000);
    return true;
}

void MainWindow::resolveDiskBar(EditorWidget *ed, bool takeDisk) {
    if (!ed) return;
    if (diskConflict_.contains(ed)) {
        if (takeDisk) {
            reloadFromDisk(ed);
        } else {
            // Keep Mine: the disk's version is now the one this tab knows
            // about, so Save overwrites it without asking again.
            diskConflict_.remove(ed);
            fileWatch_.accept(pathOf(ed));
        }
    } else if (diskDeleted_.contains(ed)) {
        if (takeDisk) {
            // Close: what the file's deletion asked for. Unsaved edits still
            // get closeTab()'s question.
            const int i = tabs_->indexOf(ed);
            if (i >= 0) closeTab(i);
            return;
        }
        diskDeletedKept_.insert(ed);
    }
    updateTabLabel(ed);
    updateDiskBar();
}

void MainWindow::updateDiskBar() {
    if (!diskBar_) return;
    EditorWidget *ed = currentEditor();
    const bool conflict = ed && diskConflict_.contains(ed);
    const bool deleted = ed && diskDeleted_.contains(ed) && !diskDeletedKept_.contains(ed);
    if (conflict || deleted) {
        const QString name = QDir::toNativeSeparators(pathOf(ed));
        if (conflict) {
            diskBarText_->setText(
                tr("Changed on disk, and this tab has unsaved changes: %1").arg(name));
            diskTake_->setText(tr("Reload"));
            diskTake_->setToolTip(tr("Discard this tab's changes and load the file from disk"));
            diskKeep_->setText(tr("Keep Mine"));
            diskKeep_->setToolTip(tr("Keep this tab's text; Save will overwrite the file"));
        } else {
            diskBarText_->setText(tr("Deleted on disk: %1").arg(name));
            diskTake_->setText(tr("Close"));
            diskTake_->setToolTip(tr("Close the tab"));
            diskKeep_->setText(tr("Keep"));
            diskKeep_->setToolTip(tr("Keep the tab open; Save will recreate the file"));
        }
        diskBar_->setStyleSheet(
            dark_ ? QStringLiteral("QFrame#diskBar { background: #4a3f14; }"
                                   " QLabel#diskBarText { color: #f0e0a0; }")
                  : QStringLiteral("QFrame#diskBar { background: #fff4c2; }"
                                   " QLabel#diskBarText { color: #3d3000; }"));
    }
    diskBar_->setVisible(conflict || deleted);
}

void MainWindow::selectFrame(int index) {
    if (index < 0 || index >= frames_.size()) return;
    ++varsGen_;
    ++watchGen_;
    const auto &frame = frames_[index];
    currentFrameId_ = frame.id;

    clearExecution();
    syncingMarkers_ = true;
    // The arrow marks where execution is: the top frame, whichever frame is
    // selected. The band marks the frame being looked at.
    const auto &top = frames_.first();
    if (!top.path.isEmpty() && QFileInfo(top.path).isFile()) {
        if (EditorWidget *ed = (index == 0) ? openFramePath(top.path) : editorForPath(top.path)) {
            Decoration d;
            d.editor = ed;
            d.markerId = ed->addLineMarker(top.line - 1, LM::ExecutionPoint);
            decorations_ << d;
        }
    }
    if (!frame.path.isEmpty() && QFileInfo(frame.path).isFile()) {
        if (EditorWidget *ed = openFramePath(frame.path)) {
            Decoration d;
            d.editor = ed;
            d.highlightId = ed->addRowHighlight(frame.line - 1, palette_.executionLineColor());
            decorations_ << d;
            const int row = frame.line - 1;
            ed->revealRow(row);
            ed->setCursor({row, 0});
            const int first = ed->firstVisibleRow();
            const int visible = ed->visibleRowCount();
            if (row < first || row >= first + visible - 1)
                ed->scrollToRow(std::max(0, row - visible / 3));
        }
    }
    syncingMarkers_ = false;

    // Variables: one top-level item per scope, Locals opened.
    vars_->clear();
    const int gen = varsGen_;
    DebugSession *d = session();
    if (!d) return;
    d->scopes(frame.id, [this, gen](QVector<DebugSession::Variable> scopes) {
        if (gen != varsGen_) return;
        for (int i = 0; i < scopes.size(); ++i) {
            auto *item = new QTreeWidgetItem(vars_, QStringList{scopes[i].name});
            QFont f = item->font(0);
            f.setBold(true);
            item->setFont(0, f);
            setLazyChildren(item, scopes[i].ref);
            if (i == 0) item->setExpanded(true);  // fillChildren via itemExpanded
        }
    });
    refreshWatches();
}

// --- variables and watches -------------------------------------------------

void MainWindow::setLazyChildren(QTreeWidgetItem *item, int ref) {
    item->setData(0, kRefRole, ref);
    item->setData(0, kLoadedRole, false);
    qDeleteAll(item->takeChildren());
    if (ref > 0) new QTreeWidgetItem(item, QStringList{QString::fromUtf8(kPlaceholder)});
}

void MainWindow::fillChildren(QTreeWidgetItem *item) {
    const int ref = item->data(0, kRefRole).toInt();
    if (ref <= 0 || item->data(0, kLoadedRole).toBool()) return;
    item->setData(0, kLoadedRole, true);
    QTreeWidget *tree = item->treeWidget();
    int *counter = (tree == watch_) ? &watchGen_
                   : (evalDialog_ && tree == evalDialog_->resultTree()) ? &evalGen_
                                                                        : &varsGen_;
    const int gen = *counter;
    DebugSession *d = pausedSession();
    if (!d) return;
    d->variables(ref, [this, gen, counter, item, tree](QVector<DebugSession::Variable> vars) {
        // The generation check is what makes `item` safe to touch: every path
        // that deletes items of this tree bumps its counter first.
        if (gen != *counter) return;
        const QSignalBlocker block(tree);
        qDeleteAll(item->takeChildren());
        addVariableItems(item, vars);
    });
}

void MainWindow::addVariableItems(QTreeWidgetItem *parent,
                                  const QVector<DebugSession::Variable> &vars) {
    for (const auto &v : vars) {
        auto *child = new QTreeWidgetItem(parent, QStringList{v.name, v.value, v.type});
        child->setToolTip(1, v.value);
        child->setData(0, kExprRole, v.evaluateName);
        setLazyChildren(child, v.ref);
    }
}

void MainWindow::addWatch(const QString &expression) {
    const QString e = expression.trimmed();
    if (e.isEmpty()) return;
    QTreeWidgetItem *item;
    {
        const QSignalBlocker block(watch_);
        item = new QTreeWidgetItem(watch_, QStringList{e});
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    evaluateWatch(item);
    saveSettings();
}

void MainWindow::evaluateWatch(QTreeWidgetItem *item) {
    const QSignalBlocker block(watch_);
    qDeleteAll(item->takeChildren());
    DebugSession *d = pausedSession();
    if (!d) {
        item->setText(1, QString());
        item->setText(2, QString());
        return;
    }
    // Re-evaluating rebuilds this item's children; anything still loading
    // under it must not land.
    ++watchGen_;
    const int gen = watchGen_;
    d->evaluate(item->text(0), currentFrameId_, "watch",
                      [this, gen, item](DebugSession::EvalResult r) {
                          if (gen != watchGen_) return;
                          const QSignalBlocker b(watch_);
                          item->setText(1, r.result);
                          item->setText(2, r.ok ? r.type : QString());
                          item->setForeground(1, r.ok ? QBrush() : QBrush(Qt::darkRed));
                          item->setToolTip(1, r.result);
                          setLazyChildren(item, r.ok ? r.ref : 0);
                      });
}

void MainWindow::refreshWatches() {
    // One generation for the whole refresh, taken after any bump, so that the
    // watches do not invalidate each other's answers -- or the variables'.
    const QSignalBlocker block(watch_);
    const int gen = watchGen_;
    DebugSession *d = pausedSession();
    for (int i = 0; i < watch_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = watch_->topLevelItem(i);
        qDeleteAll(item->takeChildren());
        if (!d) continue;
        d->evaluate(item->text(0), currentFrameId_, "watch",
                          [this, gen, item](DebugSession::EvalResult r) {
                              if (gen != watchGen_) return;
                              const QSignalBlocker b(watch_);
                              item->setText(1, r.result);
                              item->setText(2, r.ok ? r.type : QString());
                              item->setForeground(1, r.ok ? QBrush() : QBrush(Qt::darkRed));
                              item->setToolTip(1, r.result);
                              setLazyChildren(item, r.ok ? r.ref : 0);
                          });
    }
}

// --- console ---------------------------------------------------------------

void MainWindow::appendConsole(const QString &text, bool isError) {
    appendTo(console_, text, isError);
}

void MainWindow::appendRun(RunInstance *inst, const QString &text, bool isError) {
    if (inst && inst->console) appendTo(inst->console, text, isError);
}

void MainWindow::appendTo(QPlainTextEdit *view, const QString &text, bool isError) {
    QTextCursor c(view->document());
    c.movePosition(QTextCursor::End);
    QTextCharFormat fmt;
    // A red that reads on either background.
    if (isError) fmt.setForeground(dark_ ? QColor(0xff, 0x6b, 0x6b) : QColor(0xc6, 0x28, 0x28));
    c.insertText(text, fmt);
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
}

void MainWindow::appendLog(const QString &text) {
    QTextCursor c(debugLog_->document());
    c.movePosition(QTextCursor::End);
    c.insertText(text);
    debugLog_->verticalScrollBar()->setValue(debugLog_->verticalScrollBar()->maximum());
}

// --- terminals ---------------------------------------------------------------

QList<TerminalTab *> MainWindow::terminals() const {
    QList<TerminalTab *> out;
    for (int i = 0; i < panel_->count(); ++i)
        if (auto *t = qobject_cast<TerminalTab *>(panel_->widget(i))) out << t;
    return out;
}

void MainWindow::applyTerminalColors(TerminalTab *t) {
    t->setColors(palette_, dark_);
    t->setTerminalFont(terminalFont());
}

TerminalTab *MainWindow::newTerminal() {
    QString shell;
    QStringList args;
    TerminalTab::defaultShell(&shell, &args);
    const QString dir = project_ ? project_->root() : QDir::homePath();

    // "Terminal N": one more than the highest open, so closing the last one
    // starts the count again.
    int n = 0;
    for (int i = 0; i < panel_->count(); ++i) {
        if (!qobject_cast<TerminalTab *>(panel_->widget(i)) ||
            panel_->widget(i)->property("runTerminal").toBool())
            continue;
        n = std::max(n, panel_->widget(i)->property("terminalNumber").toInt());
    }
    auto *t = new TerminalTab(panel_);
    t->setProperty("terminalNumber", n + 1);
    applyTerminalColors(t);
    const QString name = tr("Terminal %1").arg(n + 1);
    const int idx = panel_->addTab(t, name);
    panel_->setTabToolTip(idx, QDir::toNativeSeparators(dir));
    panel_->setCurrentIndex(idx);
    QString err;
    if (!t->start(shell, args, {}, dir, &err)) {
        appendConsole(tr("[pybenchide] cannot start %1: %2\n").arg(shell, err), true);
        panel_->removeTab(panel_->indexOf(t));
        delete t;
        panel_->setCurrentWidget(console_);
        return nullptr;
    }
    connect(t, &TerminalTab::finished, this, [this, t, name](int code) {
        const int i = panel_->indexOf(t);
        if (i >= 0) panel_->setTabText(i, tr("%1 (exited %2)").arg(name).arg(code));
    });
    // The project's venv, activated the way its own activate script does it,
    // as VS Code does. PATH set in the environment alone does not last on a
    // Mac: the login shell's /etc/zprofile runs path_helper, which puts
    // /usr/bin back in front of the venv.
    if (project_) {
        const QString cmd = TerminalTab::activationCommand(
            shell, TerminalTab::venvForPython(project_->effectivePython()));
        if (!cmd.isEmpty()) t->send(cmd.toUtf8() + "\r");
    }
    t->setFocus(Qt::OtherFocusReason);
    return t;
}

TerminalTab *MainWindow::launchInTerminal(RunInstance *inst, const QStringList &args,
                                          const QString &cwd, const QStringList &env,
                                          QString *error) {
    if (args.isEmpty()) {
        *error = tr("no command");
        return nullptr;
    }
    auto *t = new TerminalTab(panel_);
    t->setProperty("runTerminal", true);
    applyTerminalColors(t);
    const QString name =
        inst->script().isEmpty() ? inst->title() : QFileInfo(inst->script()).fileName();
    int idx;
    // The run's last tab is reused: its place in the panel, not its process.
    if (TerminalTab *old = inst->terminal) {
        idx = panel_->indexOf(old);
        const QSignalBlocker block(panel_);  // selection follows below, once
        panel_->insertTab(idx, t, name);
        panel_->removeTab(idx + 1);
        old->deleteLater();  // ends its process, if it somehow outlived its run
    } else {
        // Next to the run's own tab.
        const QSignalBlocker block(panel_);
        idx = panel_->insertTab(panel_->indexOf(inst->box) + 1, t, name);
    }
    inst->terminal = t;
    panel_->setTabToolTip(idx, QDir::toNativeSeparators(cwd));
    panel_->setCurrentIndex(idx);
    if (!t->start(args.first(), args.mid(1), env, cwd, error)) return nullptr;
    QPointer<RunInstance> guard(inst);
    connect(t, &TerminalTab::finished, this, [this, t, guard, name](int code) {
        const int i = panel_->indexOf(t);
        // After Stop, debugpy's launcher ends with the script's SIGKILL status
        // (247 on Unix), which read like a crash.
        if (i >= 0)
            panel_->setTabText(i, guard && guard->stopRequested && t == guard->terminal
                                      ? tr("%1 (stopped)").arg(name)
                                      : tr("%1 (exited %2)").arg(name).arg(code));
    });
    t->setFocus(Qt::OtherFocusReason);  // so input() can be answered at once
    return t;
}

void MainWindow::closePanelTab(int index) {
    QWidget *w = panel_->widget(index);
    if (w == console_) return;
    // A run's output tab: closing it while the run goes on stops the run,
    // and the tab is gone at once; the instance follows when the run ends.
    for (RunInstance *inst : std::as_const(runs_)) {
        if (w != inst->box || inst->closing) continue;
        if (inst->isActive()) {
            inst->closing = true;
            panel_->removeTab(index);
            if (inst == current_) {
                clearExecution();
                clearPausedViews();
                current_ = nullptr;
                if (RunInstance *next = runForWidget(panel_->currentWidget())) selectRun(next);
                else selectRun(nullptr);
            }
            inst->stop();
        } else {
            removeRun(inst);
        }
        return;
    }
    if (w == problems_) return;
    if (w == refs_) {
        panel_->removeTab(index);
        return;
    }
    if (w == debugLog_) {
        trafficAct_->setChecked(false);  // removes the tab
        return;
    }
    if (auto *t = qobject_cast<TerminalTab *>(w)) {
        panel_->removeTab(index);
        t->terminate();
        t->deleteLater();
    }
}

// --- fonts -------------------------------------------------------------------

QFont MainWindow::editorFont() const {
    return AppSettings::resolve(settings_.editorFontSpec(),
                                QFontDatabase::systemFont(QFontDatabase::FixedFont));
}

QFont MainWindow::terminalFont() const {
    return AppSettings::resolve(settings_.terminalFontSpec(),
                                QFontDatabase::systemFont(QFontDatabase::FixedFont));
}

void MainWindow::applyFonts() {
    QApplication::setFont(AppSettings::resolve(settings_.uiFontSpec(), baseUiFont_));
    const QFont ed = editorFont();
    for (EditorWidget *e : std::as_const(editors_)) e->setEditorFont(ed);
    const QFont term = terminalFont();
    for (QWidget *w : {static_cast<QWidget *>(console_), static_cast<QWidget *>(debugLog_)})
        w->setFont(term);
    for (RunInstance *inst : std::as_const(runs_)) {
        if (inst->console) inst->console->setFont(term);
        if (inst->repl) inst->repl->setFont(term);
    }
    for (TerminalTab *t : terminals()) t->setTerminalFont(term);
}

// --- evaluate expression ---------------------------------------------------

QString MainWindow::expressionAt(const std::string &line, int column) {
    const int n = static_cast<int>(line.size());
    column = std::clamp(column, 0, n);
    // Bytes of a Python identifier: ASCII letters, digits and _, plus every
    // byte of a multi-byte UTF-8 sequence (non-ASCII identifiers).
    const auto ident = [](char ch) {
        const auto c = static_cast<unsigned char>(ch);
        return c == '_' || std::isalnum(c) || c >= 0x80;
    };
    int end = column;
    // In a name or just after one: "data|" gives data, as in PyCharm.
    if ((end >= n || !ident(line[end])) && end > 0 && ident(line[end - 1])) --end;
    if (end >= n || !ident(line[end])) return QString();
    int start = end;
    while (end < n && ident(line[end])) ++end;
    // Leftwards through dots too, so the qualifier comes along: a caret on
    // "host" in "self.conn.host" gives the whole reference.
    while (start > 0 && (ident(line[start - 1]) || line[start - 1] == '.')) --start;
    // Not ".x" or "3.x": a name starts with a letter or _.
    while (start < end && (line[start] == '.' || std::isdigit(static_cast<unsigned char>(line[start]))))
        ++start;
    return QString::fromUtf8(line.data() + start, end - start);
}

EvaluateDialog *MainWindow::openEvaluate(const QString &expression) {
    if (!pausedSession()) {
        statusBar()->showMessage(tr("Evaluate needs a paused program"), 4000);
        return nullptr;
    }
    if (!evalDialog_) {
        evalDialog_ = new EvaluateDialog(this);
        evalDialog_->setHistory(QSettings("pybenchide", "pybenchide")
                                    .value("evaluateHistory").toStringList());
        QTreeWidget *rt = evalDialog_->resultTree();
        connect(rt, &QTreeWidget::itemExpanded, this, &MainWindow::fillChildren);
        rt->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(rt, &QTreeWidget::customContextMenuRequested, this,
                [this, rt](const QPoint &p) { showVariableMenu(rt, p); });
        connect(evalDialog_, &EvaluateDialog::evaluateRequested, this,
                &MainWindow::evaluateInDialog);
        connect(evalDialog_, &EvaluateDialog::addWatchRequested, this, [this](const QString &e) {
            if (e.isEmpty()) return;
            addWatch(e);
            statusBar()->showMessage(tr("Added to Watches: %1").arg(e), 4000);
        });
    }
    if (!expression.trimmed().isEmpty()) {
        evalDialog_->setExpression(expression.trimmed());
        evalDialog_->show();
        evalDialog_->raise();
        evalDialog_->activateWindow();
        evaluateInDialog(expression);
        return evalDialog_;
    }
    QString prefill;
    if (EditorWidget *ed = currentEditor()) {
        // The dialog takes a selection over several lines too: statements run.
        prefill = ed->hasSelection()
                      ? QString::fromStdString(ed->document()->textInRange(ed->selection())).trimmed()
                      : expressionAtCaret(ed);
    }
    // Keep what is there when the editor offers nothing, as PyCharm does.
    if (!prefill.isEmpty() || evalDialog_->expression().isEmpty())
        evalDialog_->setExpression(prefill);
    evalDialog_->show();
    evalDialog_->raise();
    evalDialog_->activateWindow();
    evalDialog_->expressionBox()->setFocus(Qt::OtherFocusReason);
    return evalDialog_;
}

void MainWindow::evaluateInDialog(const QString &expression) {
    if (!evalDialog_) return;
    const QString e = expression.trimmed();
    if (e.isEmpty()) return;
    evalDialog_->remember(e);
    QSettings("pybenchide", "pybenchide").setValue("evaluateHistory", evalDialog_->history());
    QTreeWidget *tree = evalDialog_->resultTree();
    ++evalGen_;
    tree->clear();
    auto *item = new QTreeWidgetItem(tree, QStringList{e});
    item->setData(0, kExprRole, e);
    DebugSession *d = pausedSession();
    if (!d) {
        item->setText(1, tr("not paused"));
        return;
    }
    item->setText(1, tr("evaluating..."));
    const int gen = evalGen_;
    // "repl", as PyCharm's dialog: statements are allowed as well as
    // expressions, and their side effects happen.
    d->evaluate(e, currentFrameId_, "repl", [this, gen, item, tree](DebugSession::EvalResult r) {
        if (gen != evalGen_) return;
        {
            const QSignalBlocker b(tree);
            item->setText(1, r.result);
            item->setText(2, r.ok ? r.type : QString());
            item->setToolTip(1, r.result);
            item->setForeground(1, r.ok ? QBrush()
                                        : QBrush(dark_ ? QColor(0xff, 0x6b, 0x6b)
                                                       : QColor(0xc6, 0x28, 0x28)));
            setLazyChildren(item, r.ok ? r.ref : 0);
        }
        // Opened one level, as PyCharm shows a result; itemExpanded loads it.
        if (r.ok && r.ref > 0) item->setExpanded(true);
    });
}

// --- language server ---------------------------------------------------------

void MainWindow::restartLanguageServer() {
    QString root;
    QString python;
    if (project_) {
        root = project_->root();
        python = project_->effectivePython();
    } else {
        // Loose files: the folder of the current Python file, or of any open.
        if (EditorWidget *ed = currentEditor(); ed && LanguageService::isPythonPath(pathOf(ed)))
            root = QFileInfo(pathOf(ed)).absolutePath();
        for (auto it = editors_.cbegin(); root.isEmpty() && it != editors_.cend(); ++it)
            if (LanguageService::isPythonPath(it.key())) root = QFileInfo(it.key()).absolutePath();
        // Without a project the server keeps the folder it started in, rather
        // than restarting at every tab switch.
        if (lang_.state() == LspClient::State::Ready || lang_.state() == LspClient::State::Starting)
            root = lang_.client()->rootDir();
    }
    if (root.isEmpty()) {
        lang_.stop();
        return;
    }
    if (python.isEmpty()) python = pythonEdit_->text().trimmed();
    if (python.isEmpty()) python = defaultPython_;
    const QString project = DebugSession::interpreterPath(python);
    lspToolsPython_ = settings_.toolsPython();
    if (lspToolsPython_.isEmpty())
        lang_.start(project, root);
    else
        lang_.start(DebugSession::interpreterPath(lspToolsPython_), root, project);
    updateLanguageStatus();
}

void MainWindow::updateLanguageStatus() {
    const LspClient *c = lang_.client();
    int errors = 0, warnings = 0;
    for (const QString &p : lang_.pathsWithDiagnostics())
        for (const auto &d : lang_.diagnostics(p)) {
            if (d.severity == 1) ++errors;
            else if (d.severity == 2) ++warnings;
        }
    QString text;
    switch (c->state()) {
    case LspClient::State::Stopped:
        break;
    case LspClient::State::Starting:
        text = tr("Python LS: starting");
        break;
    case LspClient::State::Ready:
        text = tr("Python LS");
        if (errors || warnings)
            text += QStringLiteral(" \u00b7 ") +
                    (errors == 1 ? tr("1 error") : tr("%1 errors").arg(errors)) +
                    (warnings ? QStringLiteral(", ") +
                                    (warnings == 1 ? tr("1 warning") : tr("%1 warnings").arg(warnings))
                              : QString());
        break;
    case LspClient::State::Failed:
        text = tr("Python LS: off");
        break;
    }
    lspLabel_->setText(text);
    lspLabel_->setVisible(!text.isEmpty());
    lspLabel_->setToolTip(c->state() == LspClient::State::Failed
                              ? c->lastError()
                              : c->environment() == c->python()
                              ? tr("jedi-language-server under %1\nin %2")
                                    .arg(c->python(), QDir::toNativeSeparators(c->rootDir()))
                              : tr("jedi-language-server under %1\nfor %2\nin %3")
                                    .arg(c->python(), c->environment(),
                                         QDir::toNativeSeparators(c->rootDir())));
    const int total = errors + warnings;
    const int i = panel_->indexOf(problems_);
    if (i >= 0)
        panel_->setTabText(i, total ? tr("Problems (%1)").arg(total) : tr("Problems"));
}

void MainWindow::refreshProblems() {
    problems_->clear();
    for (const QString &path : lang_.pathsWithDiagnostics()) {
        const auto list = lang_.diagnostics(path);
        auto *file = new QTreeWidgetItem(problems_, QStringList{
            QStringLiteral("%1 (%2)").arg(QFileInfo(path).fileName()).arg(list.size())});
        file->setToolTip(0, path);
        QFont f = file->font(0);
        f.setBold(true);
        file->setFont(0, f);
        auto sorted = list;
        std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
            return a.range.start < b.range.start;
        });
        for (const auto &d : sorted) {
            auto *row = new QTreeWidgetItem(file, QStringList{
                QStringLiteral("line %1, col %2").arg(d.range.start.row + 1).arg(d.range.start.column + 1),
                d.message,
                d.code.isEmpty() ? d.source : QStringLiteral("%1 %2").arg(d.source, d.code)});
            row->setToolTip(1, d.message);
            row->setData(0, kPathRole, path);
            row->setData(0, kRowRole, d.range.start.row);
            row->setData(0, kColRole, d.range.start.column);
            if (d.severity <= 2)
                row->setForeground(1, d.severity == 1
                                          ? (dark_ ? QColor(0xff, 0x6b, 0x6b) : QColor(0xc6, 0x28, 0x28))
                                          : (dark_ ? QColor(0xe5, 0xc0, 0x7b) : QColor(0x9a, 0x6a, 0x00)));
        }
        file->setExpanded(true);
    }
}

void MainWindow::showDiagnosticBands(EditorWidget *ed) {
    for (int id : diagBands_.take(ed)) ed->removeRowHighlight(id);
    // One band per row, for its worst problem: errors red, warnings amber.
    // Squiggles under the exact range need an anyeditqt API; until then the
    // row says where, and its tooltip and the Problems tab say what.
    QHash<int, int> worst;
    for (const auto &d : lang_.diagnostics(pathOf(ed))) {
        if (d.severity > 2) continue;
        const int row = d.range.start.row;
        worst[row] = worst.contains(row) ? std::min(worst[row], d.severity) : d.severity;
    }
    QVector<int> ids;
    for (auto it = worst.cbegin(); it != worst.cend(); ++it) {
        const QColor c = it.value() == 1 ? (dark_ ? QColor(0x4a, 0x24, 0x24) : QColor(0xfd, 0xe4, 0xe4))
                                         : (dark_ ? QColor(0x45, 0x3c, 0x1f) : QColor(0xfd, 0xf3, 0xd4));
        if (const int id = ed->addRowHighlight(it.key(), c)) ids << id;
    }
    if (!ids.isEmpty()) diagBands_.insert(ed, ids);
}

void MainWindow::showPosition(EditorWidget *ed, aced::Position at) {
    const int row = std::clamp(at.row, 0, ed->document()->lineCount() - 1);
    ed->revealRow(row);
    ed->setCursor({row, at.column});
    const int first = ed->firstVisibleRow();
    const int visible = ed->visibleRowCount();
    if (row < first || row >= first + visible - 1) ed->scrollToRow(std::max(0, row - visible / 3));
    ed->setFocus(Qt::OtherFocusReason);
}

EditorWidget *MainWindow::jumpTo(const QString &path, aced::Position at) {
    if (EditorWidget *cur = currentEditor()) {
        back_.push_back({pathOf(cur), cur->cursor()});
        if (back_.size() > 100) back_.remove(0);
    }
    EditorWidget *ed = openPath(path);
    if (ed) showPosition(ed, at);
    return ed;
}

bool MainWindow::navigateBack() {
    while (!back_.isEmpty()) {
        const NavPoint p = back_.takeLast();
        if (!QFileInfo::exists(p.path)) continue;
        if (EditorWidget *ed = openPath(p.path)) {
            showPosition(ed, p.at);
            return true;
        }
    }
    statusBar()->showMessage(tr("Nowhere to go back to"), 3000);
    return false;
}

void MainWindow::goToDefinition(EditorWidget *ed, aced::Position at) {
    if (!ed) return;
    if (!lang_.isReady()) {
        statusBar()->showMessage(lang_.state() == LspClient::State::Starting
                                     ? tr("The language server is still starting")
                                     : tr("No language server: %1").arg(lang_.client()->lastError()),
                                 5000);
        return;
    }
    const QString word = at.row < ed->document()->lineCount()
                             ? expressionAt(ed->document()->line(at.row), at.column)
                             : QString();
    // The caret to where it was asked from, as PyCharm does on Cmd+click, so
    // Back returns to that spot.
    if (ed->cursor() != at) ed->setCursor(at);
    QPointer<EditorWidget> guard(ed);
    lang_.definition(ed, at, [this, guard, word](const QVector<LanguageService::Location> &locs,
                                                 const QString &err) {
        if (!err.isEmpty()) {
            statusBar()->showMessage(err, 5000);
            return;
        }
        if (locs.isEmpty()) {
            statusBar()->showMessage(tr("No definition found for %1").arg(word), 4000);
            return;
        }
        if (locs.size() == 1) {
            jumpTo(locs.first().path, locs.first().range.start);
            return;
        }
        showReferences(tr("Definitions of %1").arg(word), locs);
    });
}

void MainWindow::findReferences(EditorWidget *ed, aced::Position at) {
    if (!ed) return;
    if (!lang_.isReady()) {
        statusBar()->showMessage(tr("No language server"), 4000);
        return;
    }
    QString word = at.row < ed->document()->lineCount()
                       ? expressionAt(ed->document()->line(at.row), at.column)
                       : QString();
    word = word.section(QLatin1Char('.'), -1);
    lang_.references(ed, at, [this, word](const QVector<LanguageService::Location> &locs,
                                          const QString &err) {
        if (!err.isEmpty()) {
            statusBar()->showMessage(err, 5000);
            return;
        }
        showReferences(tr("References to %1").arg(word), locs);
        statusBar()->showMessage((locs.size() == 1 ? tr("1 reference to %1")
                                                   : tr("%1 references to %2").arg(locs.size()))
                                     .arg(word),
                                 5000);
    });
}

void MainWindow::showReferences(const QString &title,
                                const QVector<LanguageService::Location> &locs) {
    if (panel_->indexOf(refs_) < 0) panel_->addTab(refs_, tr("References"));
    refs_->clear();
    refs_->setHeaderLabels({title, tr("Line")});
    // The line's text, from the open editor or the file.
    QHash<QString, QStringList> files;
    const auto lineText = [&](const QString &path, int row) -> QString {
        if (EditorWidget *ed = editorForPath(path))
            return row < ed->document()->lineCount()
                       ? QString::fromStdString(ed->document()->line(row)) : QString();
        auto it = files.find(path);
        if (it == files.end()) {
            QFile f(path);
            QStringList lines;
            if (f.open(QIODevice::ReadOnly)) lines = QString::fromUtf8(f.readAll()).split('\n');
            it = files.insert(path, lines);
        }
        return row < it->size() ? it->at(row) : QString();
    };
    QMap<QString, QVector<LanguageService::Location>> byFile;
    for (const auto &l : locs) byFile[l.path].push_back(l);
    for (auto it = byFile.cbegin(); it != byFile.cend(); ++it) {
        auto *file = new QTreeWidgetItem(refs_, QStringList{
            QStringLiteral("%1 (%2)").arg(QFileInfo(it.key()).fileName()).arg(it.value().size())});
        file->setToolTip(0, it.key());
        QFont f = file->font(0);
        f.setBold(true);
        file->setFont(0, f);
        auto list = it.value();
        std::sort(list.begin(), list.end(),
                  [](const auto &a, const auto &b) { return a.range.start < b.range.start; });
        for (const auto &l : list) {
            auto *row = new QTreeWidgetItem(file, QStringList{
                QStringLiteral("line %1").arg(l.range.start.row + 1),
                lineText(l.path, l.range.start.row).trimmed()});
            row->setFont(1, terminalFont());
            row->setData(0, kPathRole, l.path);
            row->setData(0, kRowRole, l.range.start.row);
            row->setData(0, kColRole, l.range.start.column);
        }
        file->setExpanded(true);
    }
    panel_->setCurrentWidget(refs_);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    auto *ed = watched ? qobject_cast<EditorWidget *>(watched->parent()) : nullptr;
    if (!ed || !editors_.values().contains(ed)) return QMainWindow::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease: {
        // Cmd+click (Ctrl+click off the Mac): go to definition, as PyCharm and
        // VS Code. Qt reports Cmd as ControlModifier on a Mac.
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() != Qt::LeftButton || !(me->modifiers() & Qt::ControlModifier) ||
            !LanguageService::isPythonPath(pathOf(ed)))
            break;
        if (event->type() == QEvent::MouseButtonPress)
            goToDefinition(ed, ed->positionForPoint(me->position()));
        return true;
    }
    // Tooltips (diagnostics, hover values and docs) are CodeAssist's.
    default:
        break;
    }
    return QMainWindow::eventFilter(watched, event);
}

// --- variable context menu and View Value ----------------------------------

QString MainWindow::expressionOf(QTreeWidgetItem *item) const {
    if (!item) return QString();
    // A watch's own row is its expression; it is edited in place, so the
    // text is the truth rather than anything stored when it was added.
    if (item->treeWidget() == watch_ && !item->parent()) return item->text(0).trimmed();
    return item->data(0, kExprRole).toString();
}

void MainWindow::showVariableMenu(QTreeWidget *tree, const QPoint &pos) {
    QTreeWidgetItem *item = tree->itemAt(pos);
    if (!item || item->text(0) == QString::fromUtf8(kPlaceholder)) return;
    const QString expr = expressionOf(item);
    const bool paused = pausedSession() != nullptr;
    const bool inDialog = evalDialog_ && tree == evalDialog_->resultTree();

    QMenu menu(tree);
    QAction *eval = menu.addAction(inDialog ? tr("Evaluate Here") : tr("Evaluate Expression..."));
    eval->setObjectName("menuEvaluate");
    eval->setEnabled(paused && !expr.isEmpty());
    eval->setToolTip(expr);
    connect(eval, &QAction::triggered, this, [this, expr] { openEvaluate(expr); });

    QAction *view = menu.addAction(tr("View Value"));
    view->setObjectName("menuViewValue");
    view->setEnabled(!item->text(1).isEmpty() || (paused && !expr.isEmpty()));
    connect(view, &QAction::triggered, this, [this, item] { viewValue(item); });

    menu.addSeparator();
    QAction *copyValue = menu.addAction(tr("Copy Value"));
    copyValue->setEnabled(!item->text(1).isEmpty());
    connect(copyValue, &QAction::triggered, this, [this, item, expr] {
        // Whole, through the clipboard context, when it can be evaluated.
        if (DebugSession *d = pausedSession(); d && !expr.isEmpty()) {
            d->evaluate(expr, currentFrameId_, "clipboard", [](DebugSession::EvalResult r) {
                if (r.ok) QApplication::clipboard()->setText(r.result);
            });
        } else {
            QApplication::clipboard()->setText(item->text(1));
        }
    });
    QAction *copyName = menu.addAction(tr("Copy Name"));
    connect(copyName, &QAction::triggered, this, [item, expr] {
        QApplication::clipboard()->setText(expr.isEmpty() ? item->text(0) : expr);
    });
    if (tree != watch_ || item->parent()) {
        QAction *watch = menu.addAction(tr("Add to Watches"));
        watch->setObjectName("menuAddWatch");
        watch->setEnabled(!expr.isEmpty());
        connect(watch, &QAction::triggered, this, [this, expr] { addWatch(expr); });
    }
    menu.exec(tree->viewport()->mapToGlobal(pos));
}

namespace {

// Python that turns the string `py` evaluates to into base64. Its repr is
// plain ASCII with nothing to escape and nothing for debugpy to shorten, so
// the text comes back whole and exactly as it is. Capped, so one enormous
// object cannot stall the adapter.
constexpr int kViewMax = 2000000;
QString base64Of(const QString &py) {
    return QStringLiteral("__import__('base64').b64encode((%1)[:%2]"
                          ".encode('utf-8', 'surrogatepass')).decode('ascii')")
        .arg(py)
        .arg(kViewMax + 1);
}

// The answer to base64Of(), decoded; empty optional if it is not one.
std::optional<QString> fromBase64Result(const DebugSession::EvalResult &r) {
    if (!r.ok) return std::nullopt;
    QString s = r.result.trimmed();
    if (s.size() >= 2 && (s.front() == '\'' || s.front() == '"')) s = s.mid(1, s.size() - 2);
    const auto bytes =
        QByteArray::fromBase64Encoding(s.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!bytes) return std::nullopt;
    QString out = QString::fromUtf8(*bytes);
    if (out.size() > kViewMax)
        out = out.left(kViewMax) +
              QCoreApplication::translate("MainWindow", "\n\n[cut at %L1 characters]").arg(kViewMax);
    return out;
}

}  // namespace

ValueViewer *MainWindow::viewValue(QTreeWidgetItem *item) {
    if (!item) return nullptr;
    const QString expr = expressionOf(item);
    const QString shown = item->text(1);
    const bool isStr = item->text(2) == QLatin1String("str");
    const QString name = expr.isEmpty() ? item->text(0) : expr;
    DebugSession *d = pausedSession();
    const bool canEval = d && !expr.isEmpty();
    if (!canEval && shown.isEmpty()) return nullptr;
    auto *v = new ValueViewer(name, this);
    v->setFont(terminalFont());
    v->show();
    if (!canEval) {
        v->setValue(shown);
        return v;
    }
    // Built by Python, not taken from the variables view or debugpy's
    // clipboard context: both shorten long values ("58, ...]"), which is the
    // case this window is for. A str is shown as text (its line breaks as
    // line breaks) and as its repr; anything else pretty-printed, nested
    // dicts indented, and as its repr. The expression is evaluated again,
    // so a call in it runs again, as in PyCharm.
    const QString x = QStringLiteral("(%1)").arg(expr);
    // Pretty-printed to the window's width in characters, so its lines are
    // not wrapped a second time by the view.
    const int cols = std::max(40, (v->width() - 48) /
                                      std::max(1, QFontMetrics(v->view()->font()).horizontalAdvance('x')) - 4);
    const QString first = isStr ? x
                                : QStringLiteral("__import__('pprint').pformat(%1, width=%2, "
                                                 "compact=True, sort_dicts=False)")
                                      .arg(x)
                                      .arg(cols);
    const QString label = isStr ? tr("Show as text") : tr("Pretty-print");
    QPointer<ValueViewer> guard(v);
    const int frame = currentFrameId_;
    auto parts = std::make_shared<std::pair<std::optional<QString>, std::optional<QString>>>();
    auto done = std::make_shared<int>(0);
    const auto finish = [guard, parts, done, shown, label] {
        if (!guard || ++*done < 2) return;
        const QString repr = parts->second.value_or(shown);
        if (parts->first) guard->setValues(*parts->first, repr, label);
        else guard->setValue(repr);
    };
    d->evaluate(base64Of(first), frame, "clipboard",
                      [parts, finish](DebugSession::EvalResult r) {
                          parts->first = fromBase64Result(r);
                          finish();
                      });
    d->evaluate(base64Of(QStringLiteral("repr(%1)").arg(x)), frame, "clipboard",
                      [parts, finish](DebugSession::EvalResult r) {
                          parts->second = fromBase64Result(r);
                          finish();
                      });
    return v;
}

void MainWindow::runRepl(RunInstance *inst) {
    const QString expr = inst->repl->text().trimmed();
    if (expr.isEmpty()) return;
    inst->repl->clear();
    appendRun(inst, QStringLiteral(">>> %1\n").arg(expr), false);
    DebugSession *d = inst->debugSession();
    if (!d || d->state() != DebugSession::State::Stopped) {
        appendRun(inst, tr("not paused\n"), true);
        return;
    }
    // The frame selected in the call stack, when this run is the one shown;
    // its top frame otherwise.
    const int frame = inst == current_ ? currentFrameId_
                                       : (inst->frames.isEmpty() ? 0 : inst->frames.first().id);
    QPointer<RunInstance> guard(inst);
    d->evaluate(expr, frame, "repl", [this, guard](DebugSession::EvalResult r) {
        if (guard && !r.result.isEmpty()) appendRun(guard, r.result + "\n", !r.ok);
    });
}

// --- appearance --------------------------------------------------------------

void MainWindow::setAppearance(appearance::Mode m) {
    appearance_ = m;
    appearance::save(m);
    for (QAction *a : appearanceGroup_->actions())
        a->setChecked(a->data().toInt() == static_cast<int>(m));
    applyEditorColors(appearance::apply(qApp, m));
}

void MainWindow::applyEditorColors(bool dark) {
    dark_ = dark;
    updateLibraryBar();
    updateDiskBar();
    applyToolIcons();
    palette_ = dark ? acedqt::Palette::tomorrowNight() : acedqt::Palette::dayfold();
    for (EditorWidget *ed : std::as_const(editors_)) ed->setEditorPalette(palette_);
    for (TerminalTab *t : terminals()) applyTerminalColors(t);
    for (EditorWidget *ed : std::as_const(editors_)) showDiagnosticBands(ed);
    // The band behind the line the debugger stopped on is the palette's too.
    for (Decoration &d : decorations_) {
        if (!d.editor || !d.highlightId) continue;
        const int row = d.editor->rowHighlightRow(d.highlightId);
        d.editor->removeRowHighlight(d.highlightId);
        d.highlightId = row >= 0 ? d.editor->addRowHighlight(row, palette_.executionLineColor()) : 0;
    }
}

bool MainWindow::event(QEvent *e) {
    if ((e->type() == QEvent::ApplicationPaletteChange || e->type() == QEvent::ThemeChange) &&
        appearance_ == appearance::Mode::System) {
        // Only while following the desktop: with Light or Dark the palette
        // change came from apply() itself.
        const bool now = appearance::systemIsDark();
        if (now != dark_) applyEditorColors(now);
    }
    return QMainWindow::event(e);
}
