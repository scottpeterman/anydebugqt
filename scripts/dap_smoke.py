#!/usr/bin/env python3
"""Minimal DAP smoke test against debugpy.

Launches <python> -m debugpy --listen ... --wait-for-client <script> <args>,
connects, runs initialize -> attach -> configurationDone, and prints every
DAP message until the debuggee terminates. debugpy logs go to --log-dir.

Usage:
  python3 scripts/dap_smoke.py --python /path/to/venv/bin/python script.py [script args...]
"""

import argparse
import json
import os
import socket
import subprocess
import sys
import time


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class DapClient:
    def __init__(self, sock):
        self.sock = sock
        self.buf = b""
        self.seq = 0

    def send(self, command, arguments=None):
        self.seq += 1
        msg = {"seq": self.seq, "type": "request", "command": command}
        if arguments is not None:
            msg["arguments"] = arguments
        body = json.dumps(msg).encode("utf-8")
        header = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii")
        print(f">>> {json.dumps(msg)}")
        self.sock.sendall(header + body)
        return self.seq

    def recv(self):
        while b"\r\n\r\n" not in self.buf:
            self._fill()
        header, self.buf = self.buf.split(b"\r\n\r\n", 1)
        length = None
        for line in header.split(b"\r\n"):
            name, _, value = line.partition(b":")
            if name.strip().lower() == b"content-length":
                length = int(value.strip())
        if length is None:
            raise ValueError(f"no Content-Length in header: {header!r}")
        while len(self.buf) < length:
            self._fill()
        body, self.buf = self.buf[:length], self.buf[length:]
        msg = json.loads(body.decode("utf-8"))
        print(f"<<< {json.dumps(msg)}")
        return msg

    def _fill(self):
        chunk = self.sock.recv(65536)
        if not chunk:
            raise ConnectionError("adapter closed the connection")
        self.buf += chunk


def connect(port, proc, timeout=15.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"debuggee exited early with code {proc.returncode}")
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=2)
        except OSError:
            time.sleep(0.2)
    raise TimeoutError(f"could not connect to 127.0.0.1:{port}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--python", default=sys.executable)
    parser.add_argument("--log-dir", default="/tmp/debugpy-logs")
    parser.add_argument("script")
    parser.add_argument("script_args", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    os.makedirs(args.log_dir, exist_ok=True)
    port = free_port()
    cmd = [args.python, "-m", "debugpy", "--log-to", args.log_dir, "--listen", f"127.0.0.1:{port}", "--wait-for-client", args.script] + args.script_args
    print("cmd:", " ".join(cmd))
    proc = subprocess.Popen(cmd)

    sock = connect(port, proc)
    sock.settimeout(None)
    client = DapClient(sock)

    try:
        init_seq = client.send("initialize", {"clientID": "dap-smoke", "clientName": "dap-smoke", "adapterID": "debugpy", "linesStartAt1": True, "columnsStartAt1": True, "pathFormat": "path", "supportsVariableType": True})
        client.send("attach", {"justMyCode": True})

        initialized = False
        while True:
            msg = client.recv()
            if msg.get("type") == "response" and msg.get("request_seq") == init_seq and not msg.get("success"):
                print("initialize failed:", msg.get("message"))
                break
            if msg.get("type") == "event" and msg.get("event") == "initialized" and not initialized:
                initialized = True
                client.send("configurationDone")
            if msg.get("type") == "event" and msg.get("event") == "terminated":
                break
    except ConnectionError as e:
        print("!!!", e)
    finally:
        sock.close()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        print(f"debuggee exit code: {proc.returncode}")
        print(f"debugpy logs: {args.log_dir}")


if __name__ == "__main__":
    main()
