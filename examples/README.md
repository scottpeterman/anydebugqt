# examples

Scripts for trying the debugger by hand, on any machine, from the repo.

```bash
./examples/test_scripts/setup.sh
pybenchide examples/test_scripts
```

`setup.sh` makes `examples/test_scripts/venv` from `requirements.txt` (netmiko, paramiko 4.0.0, PySide6). The app finds `venv/` in the project root by itself and runs the scripts with it. debugpy and jedi-language-server are not in that venv: they come from the tools interpreter (see below). The venv and the project's `.pybenchide/` are not committed.

| Script | What it exercises |
|---|---|
| `step_demo.py` | No network. Step Into `parse_interfaces()` opens `helpers.py` (project code). Step Into `json.dumps` steps over it, or opens the stdlib read-only with Debug → Step Into Library Code on. Variables with a dict and a list of dataclasses. |
| `test_netmiko.py` | One device, one command: `test_netmiko.py <host> -u <user> -k ~/.ssh/id_rsa`. Key auth by default, `--password` to prompt, `-t juniper_junos` for another platform. Never uses the SSH agent. |
| `qt_netmiko_probe.py` | PySide6 collector on three Qt threading models (moveToThread, QThread.run, QThreadPool). Dry run needs no devices. A breakpoint in `run_job()` is hit from every model; the status-bar heartbeat shows whether pausing a worker suspended the main loop; Stop must end it cleanly. |

## settings.json

`settings.json` here is the one used on the development machines. To use it:

```bash
mkdir -p ~/.pybenchide && cp examples/settings.json ~/.pybenchide/settings.json
```

It sets the three fonts to 14 pt and `tools.python` to `~/.pybenchide/tools/bin/python`, the venv that `scripts/bundle-linux.sh --install --tools` makes. On a Mac, make the same venv by hand:

```bash
python3 -m venv ~/.pybenchide/tools
~/.pybenchide/tools/bin/pip install debugpy jedi-language-server
```
