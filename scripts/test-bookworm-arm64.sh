#!/usr/bin/env bash
# scripts/test-bookworm-arm64.sh
#
# Builds pybenchide and runs the whole test suite in a debian:bookworm arm64
# container: Raspberry Pi OS's base, with Qt 6.4.2 from Debian's archive and
# debugpy and jedi-language-server in a venv, as a Pi needs them (PEP 668).
# On an Apple Silicon Mac the container runs natively; elsewhere Docker needs
# arm64 emulation (binfmt/QEMU) and is much slower.
#
# Builds in /build inside the container, so no build directory here is
# touched. Expect a couple of minutes for apt and pip, then the build, then
# about two minutes of tests ending in "95 cases, 0 failures".
#
# Behind a TLS-inspecting proxy, the configure step's git clones from
# GitHub fail with certificate errors unless the proxy's CA is trusted
# inside the container.
set -euo pipefail
cd "$(dirname "$0")/.."
exec docker run --rm -it --platform linux/arm64 -v "$PWD":/src -w /src debian:bookworm bash -c 'apt-get update && apt-get install -y --no-install-recommends build-essential cmake git ca-certificates qt6-base-dev libgl-dev python3 python3-venv && python3 -m venv /opt/venv && /opt/venv/bin/pip install debugpy jedi-language-server && cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release && cmake --build /build -j4 && cd /build && QT_QPA_PLATFORM=offscreen PYBENCHIDE_PYTHON=/opt/venv/bin/python ./pybenchide_tests'
