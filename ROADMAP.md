# Roadmap

PyCharm's debugger is the reference for how anydebugqt should feel. For every feature below, debugpy already does the work: the `initialize` response captured on the work Mac (debugpy 1.8.22) advertises each capability named here. What's left in each case is UI.

Status as of 0.1.0+: breakpoints in the gutter, stepping, call stack, variables, watches, a REPL line, exception stops with type and message, Python run through `debugpy.adapter` over stdio, and a macOS bundle. Verified end to end on the work Mac against a live Arista through netmiko. Phase 1 (projects and recents) is built and tested in the sandbox; not yet tried on the Mac.

## Phase 1: Projects and recents (done)

Make testing easier first: open a folder as a project, and get straight back to recent files and projects. VS Code (`.vscode/`) and PyCharm (`.idea/`) both work this way.

| Feature | Model | Notes |
|---|---|---|
| Open Folder as a project | File → Open Folder... (PyCharm: Open) | The project is the folder. Its root is the tree's root and the working directory for runs. Loose tabs open at the time stay open and join the project's workspace. |
| `.anydebugqt/` in the project | `.idea/`, `.vscode/` | Created on first open. `project.json` holds shareable settings: interpreter, script arguments and the tree's exclusions, and run configurations when Phase 5 lands. `workspace.json` holds per-user state: open tabs and caret positions, the current tab, watches, expanded tree folders. A `.anydebugqt/.gitignore` listing `workspace.json` is written alongside, so committing the folder shares only the settings. A file that doesn't parse is reported and never overwritten. |
| Watches per project | Both IDEs | In `workspace.json` while a project is open; the app-wide QSettings list applies with no project. |
| Breakpoints | n/a | Not saved, by choice: they last as long as their tab. |
| Interpreter and args from the project | Project interpreter (PyCharm), selected interpreter (VS Code) | The toolbar's Python and Args boxes are the project's `interpreter` and `args`, saved as soon as an edit is finished. With the box empty, a `.venv/` or `venv/` in the root is the default, shown as the placeholder. A relative path is resolved against the root. Pulled forward from Phase 5. |
| Recent files and projects | File → Open Recent | Two lists in QSettings, 10 entries each, with missing paths dropped when the menu opens. The last project reopens at launch (PyCharm's default) unless File → Reopen Last Project at Startup is off; Close Project forgets it. A folder on the command line, or dropped on the Dock icon, opens as the project. |
| Project tree | Project tool window (PyCharm), Explorer (VS Code) | A left dock, full height, adapted from anyfileqt's `NavPane`; see below. |
| Debug from the tree | Right-click → Debug 'x.py' | Opens the file and starts it. F5 still runs the current tab: a remembered run target waits for Phase 5's run configurations. |

### Project tree: what comes from anyfileqt

`app/navpane.{h,cpp}` in anyfileqt (about 760 lines) is copied and adapted as `src/projecttree.{h,cpp}`, not linked: anyfileqt is an application, not a library. The provenance is noted in the file header, and the licence is the same (GPLv3, same author). If a third app needs this tree, extracting a shared library becomes worth it.

Kept as is, because these are the hard parts:
- Listing on a worker thread in two passes: names first, then a look-ahead for subfolders. A slow folder or a macOS privacy prompt shows one "Loading..." row instead of freezing the window.
- `QFileSystemWatcher` changes merged into the existing rows, so the tree follows edits on disk without collapsing what was open.
- `revealPath()`: expands down to a path and selects it. Here it follows the active editor tab, like PyCharm's Always Select Opened File.
- Natural sort, and results delivered through a `QPointer`, so a listing that finishes after the pane has gone does nothing.

Changed:
- Files as well as folders, folders first. The `.py` files get a distinct icon.
- One root, the project folder. Quick access and This PC are dropped, along with volume watching.
- An exclusion list, editable in `project.json`: `.git`, `__pycache__`, `.venv`, `venv`, `node_modules`, `.anydebugqt`, `*.pyc`, `.DS_Store`, `.idea`, `.vscode`, `.mypy_cache`, `.pytest_cache`. A folder holding only excluded entries has no arrow.
- Hidden files are shown (a project's `.env` and `.gitignore` are worth seeing); the exclusion list does the hiding, so anyfileqt's hidden-file toggle is dropped.
- Double-click opens the file. The context menu offers: Debug 'x.py', Open, New File, New Folder, Rename, Delete (to the trash, `QFile::moveToTrash`), Copy Path, Reveal in Finder / Explorer. Renaming or deleting a file or folder with open tabs moves or closes those tabs.
- Drag and drop file operations are dropped.
- Takes along two anyfileqt helpers, in `src/fsutil.*`: natural sort and Reveal in Finder / Explorer.

Tests: anyfileqt's `navtree_*` cases (reveal, natural sort, following changes without collapsing, a stalled look-ahead, an unreadable folder) are ported. New cases cover exclusions, file rows, file operations, restoring expanded folders, `.anydebugqt/` round trips, broken settings files, venv detection, the recent lists, and the window restoring a project, following renames and deletes, and debugging from the tree with the root as working directory.

### Also in Phase 1: light and dark

View → Appearance: System, Light, Dark, taken from anyeditqt's `app/theme.*`. Not themes: one light and one dark look. Hand-built `QPalette`s and Fusion for an explicit choice, because `QStyleHints::setColorScheme()` is Qt 6.8+ and the sandbox builds against 6.4. System follows the desktop through `ApplicationPaletteChange`/`ThemeChange`, which every Qt 6 delivers, rather than the 6.5+ `colorSchemeChanged`. The editor switches between Dayfold and Tomorrow Night with it.

## Phase 2: Evaluate and variables

| Feature | PyCharm | DAP | Notes |
|---|---|---|---|
| Evaluate Expression dialog | Option+F8 opens a modal with an expression field, a result tree and history | `evaluate` (context `repl`) | The result tree reuses the variables model, expanding lazily. Keep a history of expressions, and support Add to Watches (Shift+Cmd+Enter in PyCharm). |
| Evaluate selected text | Selecting text in the editor and pressing Option+F8 pre-fills the dialog | `evaluate` | Use the editor selection, or the word under the caret if nothing is selected. |
| Variables context menu | Right-click: Evaluate Expression, Set Value, Copy Value, Copy Name, Add to Watches, Inspect | `evaluate`, `setVariable`, `evaluate` (context `clipboard`) | Evaluate pre-fills the dialog with the item's `evaluateName`. Copy Value uses the `clipboard` context, which debugpy supports, so long values are copied whole rather than cut short. |
| Set Value | F2 on a variable, edited in place | `setVariable` (or `setExpression` for a watch) | After setting, refresh the scope, since other values may depend on the one changed. |
| Evaluate / add watch bar | A field above Variables: Enter evaluates, Shift+Cmd+Enter adds a watch | `evaluate` | Replaces the separate Watch input line. |
| Type shown with the name | `name = {type} value`, type greyed | already in `variables` | Layout only: PyCharm's single-column form instead of three columns. |
| Hover values | Hovering a name while paused shows its value, expandable | `evaluate` (context `hover`) | Needs the hover signal on anyeditqt's `EditorWidget`, item 4 left out of PR #3. |
| Inline values | `app: <PyQt6...QApplication object>` written after the line in the editor | `variables` of the current frame | Needs end-of-line decorations in `EditorWidget`. This is the larger anyeditqt change. |
| View long values | "View as..." opens a long string or repr in its own window | `evaluate` (context `clipboard`) | A plain read-only text window is enough to start. |
| Debugger log out of the console | Not in PyCharm | n/a | Move Log Debugger Traffic into its own dock, so the JSON never floods the console. |

## Phase 3: Breakpoints

| Feature | PyCharm | DAP | Notes |
|---|---|---|---|
| Breakpoint properties | Right-click the dot: condition, Suspend on/off, log message, Remove once hit | `setBreakpoints` with `condition`, `hitCondition`, `logMessage` | debugpy supports conditional breakpoints, hit-count conditions and logpoints. Each kind needs its own marker look: a dot with a `?`, a diamond for a logpoint. |
| Breakpoints window | Cmd+Shift+F8: every breakpoint, with enable/disable and its properties | n/a, client side | List the breakpoints across files and jump to each one. |
| Mute breakpoints | One toggle disables them all | `setBreakpoints` with empty lists | Keep the markers in the editor and send nothing. |
| Exception breakpoints | Configured in the breakpoints window | `setExceptionBreakpoints`, `exceptionOptions` | Build the list from `exceptionBreakpointFilters` in the initialize response: raised, uncaught, userUnhandled. Later, add per-exception-type filters. |
| Function breakpoints | Break on a function by name | `setFunctionBreakpoints` | Low priority. |

## Phase 4: Run control

| Feature | PyCharm | DAP | Notes |
|---|---|---|---|
| PyCharm keymap | Step Over F8, Step Into F7, Smart Step Into Shift+F7, Step Out Shift+F8, Resume Cmd+Option+R, Toggle Breakpoint Cmd+F8, Run to Cursor Option+F9, Evaluate Option+F8 | n/a | Offer both keymaps; today's are VS Code's (F5, F10, F11). Make PyCharm's the default if that's what you use. Check each binding against PyCharm's own keymap before shipping. |
| Run to Cursor | Option+F9 | temporary breakpoint, then `continue` | DAP has no request for this; it's the standard workaround. Remove the temporary breakpoint when execution stops, wherever it stops. |
| Smart Step Into | Choose which call on the line to step into | `stepInTargets`, then `stepIn` with `targetId` | debugpy supports both. |
| Step Into My Code | Skips library frames | `justMyCode` (already on) | Add a toggle; turning `justMyCode` off makes plain Step Into reach library code. |
| Set Next Statement | Drag the arrow, or Jump to Line | `gotoTargets`, then `goto` | debugpy supports both. Moving to a line can skip code, so it should look and feel like a deliberate act. |
| Return values | After stepping out, the returned value is shown in Variables | launch `showReturnValue: true` | One launch option, plus showing the value. |
| Rerun | One button | `disconnect`, then launch again | Keep breakpoints and watches. |
| Restart frame | Drop Frame | `restartFrame` | debugpy doesn't advertise `supportsRestartFrame`. Skip it unless that changes. |

## Phase 5: Run configurations

| Feature | PyCharm | DAP | Notes |
|---|---|---|---|
| Named configurations | Script or module, parameters, interpreter, working directory, environment variables, kept per project | launch: `program` or `module`, `args`, `python`, `cwd`, `env` | Replaces the Python and Args boxes on the toolbar. Stored in `.anydebugqt/project.json` (Phase 1). |
| `~` and quoting in parameters | Handled like a shell | n/a | Today `~/.ssh/id_rsa` reaches the script literally (seen in the netmiko run). |
| Interpreter picker | Lists project venvs and system interpreters | n/a | Phase 1 already defaults to the project root's venv. Add a picker listing it, others beside the script, and those on `PATH`, and check each for debugpy with `-c "import debugpy"`. Offer `pip install debugpy` when it's missing. |
| Run as module | `-m package` | launch `module` | For `python -m sc2.ui` style entry points, like seccart2's `__main__`. |
| Interactive stdin | The Run/Debug console accepts input | launch `console: integratedTerminal`, answered with `runInTerminal` | Today `internalConsole` closes stdin, so `input()` and `getpass` get EOF. Answering `runInTerminal` with an embedded anytermqt terminal would give real input, colours and curses. |
| Django, Flask, pytest | Run configuration types | launch `django: true`, `jinja: true`, or `module: pytest` | Later. |

## Phase 6: Threads, processes, attach

| Feature | PyCharm | DAP | Notes |
|---|---|---|---|
| Thread selector | Dropdown above the frames | `threads`, `stackTrace` per thread | `thread` events are tracked already; the selector isn't. |
| Subprocesses | Attaches to child processes automatically | launch `subProcess: true`, answered with `startDebugging` | Needs more than one session in the UI. |
| Attach to process | Attach to Process by PID | attach `processId` | debugpy injects itself into the process; on macOS that is subject to SIP. |
| Remote attach | Remote debug server configuration | attach with `connect: {host, port}` | `DapClient`'s TCP transport is kept for this. For example, a debugpy listening inside a container on the jump host. |

## Phase 7: Packaging and release

- `scripts/bundle-linux.sh` and `scripts/bundle-windows.bat`, from anyfileqt's.
- GitHub Actions: build and test on Linux, with debugpy installed in the runner. Package on all three platforms, following the anyfileqt and anyeditqt workflows.
- App icon.
- 0.2.0 when Phases 1 and 2 are in. Notarization if the app is distributed beyond your own machines.

## Known issues

- Windows has never been built. Path comparison between the editor and debugpy's frames, with drive-letter case, is the first suspect.
- With Log Debugger Traffic on, each output line appears twice: once inside the JSON message and once as text. This goes away when the log moves to its own dock (Phase 2).
- `dap_smoke.py` still uses `debugpy --listen` over TCP. That's fine for its purpose, checking the environment, but it isn't the path the app uses any more. It could gain a `--stdio` mode that matches the app.
- anyeditqt's `THIRD_PARTY_NOTICES.md` has no section for the Network Tech grammars (see this repo's notices).
