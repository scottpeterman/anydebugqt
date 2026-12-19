#!/usr/bin/env bash
# Makes ./venv with the packages in requirements.txt. pybenchide picks up a
# venv/ in the project root by itself as the interpreter for runs.
set -euo pipefail
cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")"
python3 -c "import ensurepip" 2>/dev/null || { echo "sudo apt install python3-venv" >&2; exit 1; }
[[ -x venv/bin/python ]] && venv/bin/python -m pip --version >/dev/null 2>&1 || python3 -m venv --clear venv
venv/bin/python -m pip install --quiet --upgrade pip
venv/bin/python -m pip install --quiet -r requirements.txt
venv/bin/python -c "import netmiko, paramiko, PySide6; print('netmiko', netmiko.__version__, '| paramiko', paramiko.__version__, '| PySide6', PySide6.__version__)"
# PySide6's wheel carries its own Qt, but under X11/XWayland that Qt needs
# libxcb-cursor0 from the system. Wayland sessions do not.
if ! ldconfig -p 2>/dev/null | grep -q libxcb-cursor.so.0; then
    echo "note: for PySide6 apps under X11: sudo apt install libxcb-cursor0"
fi
echo "venv ready: $(pwd)/venv/bin/python"
