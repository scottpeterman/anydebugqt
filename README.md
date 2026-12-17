# anydebugqt

A Qt front end for debugging Python: breakpoints, stepping, variables, watches and a REPL, in a native C++/Qt window.

It is the client half of the [Debug Adapter Protocol](https://microsoft.github.io/debug-adapter-protocol/). [debugpy](https://github.com/microsoft/debugpy), the same debugger VS Code uses, does the actual debugging. The editor is the widget from [anyeditqt](https://github.com/scottpeterman/anyeditqt), so you get its 198-language highlighting, folding and large-file handling.

![anydebugqt in light mode, paused at a breakpoint inside summarise(), with a project open](screenshots/anydebugqt-light.png)

![The same session in dark mode](screenshots/anydebugqt-dark.png)

Paused at a breakpoint on its third pass through the loop: the Project tree on the left, the `report` dict opened in Variables, two watches, and the call stack. View → Appearance switches between the two.

Status: proof of concept. It is usable for debugging single scripts and small projects.

## What it does

- **Projects:** File → Open Folder makes a folder the project, as in VS Code and PyCharm. The Project tree on the left shows its files, folders first, and follows the active tab. Double-click opens a file. Right-click offers Debug 'x.py', New File, New Folder, Rename, Delete (to the trash), Copy Path and Reveal in Finder / Explorer. Runs use the project root as their working directory. Settings live in `.anydebugqt/` in the project (see below).
- **Light and dark:** View → Appearance → System, Light or Dark, saved between runs. System keeps the native style and follows the desktop as it changes; Light and Dark switch to Qt's Fusion style so the whole window honours the choice. The editor follows too: Dayfold when light, Tomorrow Night when dark.
- **Recent:** File → Open Recent lists the last ten projects and files. The last project is reopened at launch unless File → Reopen Last Project at Startup is off, or you closed it with File → Close Project.
- **Breakpoints:** click the lane left of the line numbers, or press F9. They stay on their code while you edit. A breakpoint debugpy could not bind shows as a hollow ring. If debugpy moves a breakpoint (one on a blank line goes to the nearest statement), the dot moves with it.
- **Stepping:** Start/Continue (F5), Pause (F6), Stop (Shift+F5), Step Over (F10), Step Into (F11), Step Out (Shift+F11). The arrow marks where execution is, and a band marks the frame you are looking at.
- **Call Stack:** click a frame to see its source line, variables and watches. The arrow stays on the line that is actually executing.
- **Variables:** Locals and Globals, expanded lazily, so a large dict costs nothing until you open it.
- **Watch:** type an expression and press Enter. Watches are evaluated in the selected frame each time execution pauses, and saved between runs (per project when one is open). Double-click one to edit it; press Delete to remove it.
- **Bottom panel:** tabs along the bottom of the window. **Console** has the script's stdout and stderr (stderr in red), plus a REPL line that evaluates in the selected frame while paused. **Terminal** tabs are local shells on anytermqt: + in the panel's corner, View → New Terminal, or Ctrl+Shift+`. Each opens in the project root with the project's venv activated.
- **Evaluate Expression:** Debug → Evaluate Expression (Option+F8 on a Mac, Alt+F8 elsewhere) while paused, as in PyCharm. The field starts with the editor's selection, or the dotted name under the caret (`self.conn.host`). Enter evaluates in the selected frame; statements run too. The result expands like Variables. Up and Down step through the history, which is kept between sessions. Add to Watches (Cmd+Shift+Enter on a Mac, Ctrl+Shift+Enter elsewhere) puts the expression in Watch. The dialog stays open while you step.
- **Right-click a variable** (in Variables, Watch, or the Evaluate dialog's result): Evaluate Expression opens the dialog already evaluated on it, and from inside the dialog Evaluate Here re-centres it on that item. View Value opens the whole value in its own window, wrapped and scrollable: a str as text with its line breaks (or as its repr), anything else pretty-printed to the window's width (or as its repr). Also Copy Value, Copy Name and Add to Watches.
- **Language server:** jedi-language-server runs under the project's interpreter, so it knows the venv's packages. Install it there with `pip install jedi-language-server`; without it the editor works as before and the status bar says the server is off (the Console says why). Navigate → Go to Definition (F12, Cmd+B, or Cmd+click) opens the target, into the standard library and `site-packages` too; Navigate → Back (Cmd+[ on a Mac, Alt+Left elsewhere) returns. Find References (Shift+F12 or Option+F7) lists every use by file in a References tab. Syntax errors are listed in the Problems tab and their rows are tinted, with the message on hover. Completion opens after `.` or two letters of a name, or on Ctrl+Space (the Control key on a Mac too); Up/Down choose, Enter or Tab insert, Esc closes, and Cmd+Z takes an insertion back in one step. After `(` or `,` the call's signature shows above the line with the current parameter in bold. Hovering a name shows its live value while paused, and its documentation otherwise.
- **Fonts:** `~/.anydebug/settings.json` sets the font family and size for the app, the editor, and the terminals (the Console, Debugger Log and REPL line follow the terminal font). It is written with the defaults on first launch; View → Open Settings File opens it in a tab, and saving it applies the change at once. An empty family or a size of 0 means the system's choice:

  ```json
  {
    "fonts": {
      "ui":       { "family": "", "size": 13 },
      "editor":   { "family": "Menlo", "size": 14 },
      "terminal": { "family": "", "size": 12 }
    }
  }
  ```

  A file that doesn't parse is reported in the Console and left as it is; the fonts already in use stay.
- **Run in Terminal:** Debug → Run in Terminal (also on the toolbar) runs the script in its own terminal tab, so `input()`, `getpass` and curses work. The tab is named after the script and reused by the next run.
- **When a run will not start:** Debug → Log Debugger Traffic shows every DAP message in a Debugger Log tab. It also has debugpy write its own logs, to `~/Library/Application Support/anydebugqt/debugpy-logs` on a Mac and `~/.local/share/anydebugqt/debugpy-logs` on Linux. `scripts/dap_smoke.py` runs the same handshake outside the app, which tells you whether a problem is in the environment or in the app.
- **Exceptions:** the debugger pauses on uncaught exceptions and shows the type and message, for example `ZeroDivisionError: division by zero`. Debug → Break on Raised Exceptions pauses on every raise.

## Requirements

- Qt 6.2 or later (Core, Gui, Widgets, Network) and CMake 3.21 or later
- A Python interpreter with debugpy installed: `python3 -m pip install debugpy`

Set the interpreter in the **Python** box on the toolbar. It defaults to `python3` (`python` on Windows). A virtualenv's interpreter works, and debugpy has to be installed in that venv. In a project with a `.venv/` or `venv/` in its root, that venv's interpreter is the default instead, shown greyed in the box. A relative path in the box (`.venv/bin/python`) is taken from the project root.

## Project settings

The first time a folder is opened, `.anydebugqt/` is created in it:

| File | Holds | Share it? |
|---|---|---|
| `project.json` | `interpreter` and `args` (the toolbar's Python and Args boxes), and `exclude`, the names and wildcards the tree hides | Yes |
| `workspace.json` | open tabs and their caret positions, the current tab, watches, expanded tree folders | No: `.anydebugqt/.gitignore` lists it |

Paths inside the project are stored relative to its root. Breakpoints are not saved: they last as long as their tab. Edit `exclude` by hand and reopen the project to apply it; the default hides `.git`, `__pycache__`, `.venv`, `venv`, `node_modules`, `.anydebugqt`, `*.pyc`, `.DS_Store`, `.idea`, `.vscode`, `.mypy_cache` and `.pytest_cache`. A settings file that does not parse is reported in the console and left untouched rather than overwritten.


## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/anydebugqt path/to/script.py
./build/anydebugqt path/to/project/
```

The configure step fetches anyeditqt at a pinned commit, the merge of its line-marker PR, plus PCRE2 and nlohmann/json, which anyeditqt's core uses. To build against a local anyeditqt checkout instead:

```bash
cmake -S . -B build -DFETCHCONTENT_SOURCE_DIR_ANYEDITQT=/path/to/anyeditqt
```

`./build/anydebugqt --check` prints which grammar corpus it found and the Qt version, then exits.

## Packaging (macOS)

```bash
./scripts/bundle-mac.sh
./scripts/bundle-mac.sh --install
./scripts/bundle-mac.sh --qt ~/Qt/6.10.3/macos --zip
```

The script builds `build-mac/anydebugqt.app` and deploys Qt into it with the `macdeployqt` from the same Qt the app linked against. It removes the build's absolute rpath to that Qt and ad-hoc signs the bundle. A smoke test then runs `--check` from inside the bundle, with dyld logging on, and fails unless both Qt and the grammar corpus load from inside the bundle. `--install` copies the bundle to /Applications and registers it, and Finder shows it as AnyDebug. `--zip` and `--dmg` write to `dist/`. Run `./scripts/bundle-mac.sh --help` for the options.

Python and debugpy are not in the bundle. Started from Finder or the Dock, the app does not inherit your shell's PATH. When PATH yields only Apple's `/usr/bin/python3`, it looks for `python3` in `/opt/homebrew/bin`, `/usr/local/bin`, `~/.pyenv/shims` and `~/.local/bin`. Each run prints the interpreter it used to the console (`[anydebugqt] python: ...`). To use a different one, put its full path in the Python box.

Licence texts for everything the binary carries go into `Contents/Resources`; see `THIRD_PARTY_NOTICES.md`.

## Tests

```bash
ctest --test-dir build --output-on-failure
```

There are 50 cases in one binary:

- DAP framing tests.
- Client tests against a scripted fake adapter: out-of-order responses, events, reverse requests and dropped connections.
- Session tests and window tests against a real debugpy.
- Project tests: `.anydebugqt/` round trips, the tree (ported from anyfileqt's folder-tree cases, plus files and exclusions), recent lists, and the window restoring a project and debugging from the tree.

The tests run offscreen. They need `python3` with debugpy on PATH, or `ANYDEBUG_PYTHON` set to an interpreter that has it. `./build/anydebug_tests <substring>` runs only the cases whose names contain that substring.

## How it is put together

```
src/dapclient.*      DAP wire: Content-Length framing, seq -> callback map
src/debugsession.*   one run: the debugpy process, the handshake, stops, stepping
src/mainwindow.*     editor tabs and the docks; turns session signals into UI
src/project.*        a folder as the project: .anydebugqt/project.json and workspace.json
src/projecttree.*    the Project tree, adapted from anyfileqt's navigation pane
src/recents.*        File > Open Recent, in QSettings
src/fsutil.*         natural sort and Reveal in Finder, taken from anyfileqt
src/appearance.*     View > Appearance: System, Light, Dark, taken from anyeditqt
src/terminaltab.*    a terminal tab: anytermqt's widget and pty session, unmodified
src/appsettings.*    ~/.anydebug/settings.json: app, editor and terminal fonts, reloaded on save
```

The session runs `python -m debugpy.adapter` and speaks DAP over its stdin and stdout, the way VS Code runs debugpy. The adapter then starts the script in answer to a `launch` request. The app makes no TCP connection of its own. An earlier version connected to `debugpy --listen` over localhost TCP, and on a managed Mac that connection was accepted and closed by something that wasn't debugpy, while the same handshake from a terminal Python worked. The script's output comes back as DAP `output` events, and its exit code as an `exited` event. With Run in Terminal, debugpy instead sends a `runInTerminal` reverse request and the app starts debugpy's launcher in a terminal tab.

debugpy differs from a plain reading of the DAP spec in one way, written up in `src/debugsession.h`: it answers `launch` (or `attach`) only after `configurationDone`, so the breakpoints have to be sent without waiting for that answer.

The breakpoint, execution-arrow and line-band API it uses is part of anyeditqt's `EditorWidget`: `addLineMarker`, `markerLaneClicked`, `lineMarkersChanged` and `addRowHighlight`.

## Not yet

The plan, phase by phase with PyCharm's debugger as the reference, is in `ROADMAP.md`. The main gaps today:

- **Interactive input in the Console:** with Run in Terminal off, the script's stdin is closed, so `input()` gets EOF. Turn Run in Terminal on for scripts that read input.
- **Breakpoint options:** there is no UI yet for conditional breakpoints, hit counts or logpoints. debugpy supports all three.
- **Remote attach:** you can't yet attach to a debugpy already listening on another host or in a container. `DapClient` keeps its TCP transport for this.
- **Multiple processes:** subprocesses are not debugged, and there is one session at a time.
- **Platforms:** built and tested on Linux. The macOS packaging script has not been run on a Mac yet, and there is no Windows script. On Windows, path comparison between the editor and debugpy's frames is the likeliest thing to need work, because of drive-letter case.

## License

GPLv3. See `LICENSE`.
