#!/usr/bin/env python3
"""Minimal DAP smoke test against debugpy.

Launches <python> -m debugpy --listen ... --wait-for-client <script> <args>,
connects, runs initialize -> attach -> setExceptionBreakpoints ->
configurationDone, and prints every DAP message until the debuggee
terminates. debugpy logs go to --log-dir.

Every stop is reported the way the app would see it -- reason, exception
type and message (exceptionInfo), the stack, and the top frame's locals --
and then continued, so one run shows every failure the debugger catches.

Usage:
  python3 scripts/dap_smoke.py --python /path/to/venv/bin/python script.py [script args...]
  python3 scripts/dap_smoke.py --filters raised,uncaught --python ... script.py

--filters picks the exception breakpoints: uncaught (default), raised,
userUnhandled. "raised" stops on every raise in your code, including ones
your code catches; justMyCode keeps it out of library internals.
--quiet drops the raw >>> / <<< lines and keeps the stop reports.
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
    def __init__(self, sock, quiet=False):
        self.sock = sock
        self.buf = b""
        self.seq = 0
        self.quiet = quiet
        # Events that arrived while call() was waiting for its response. They
        # are handled after, in order -- debugpy interleaves the two freely.
        self.backlog = []

    def send(self, command, arguments=None):
        self.seq += 1
        msg = {"seq": self.seq, "type": "request", "command": command}
        if arguments is not None:
            msg["arguments"] = arguments
        body = json.dumps(msg).encode("utf-8")
        header = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii")
        if not self.quiet:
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
        if not self.quiet:
            print(f"<<< {json.dumps(msg)}")
        return msg

    def next_message(self):
        if self.backlog:
            return self.backlog.pop(0)
        return self.recv()

    def call(self, command, arguments=None):
        """Send a request and wait for ITS response, matched by request_seq.

        Never by order: debugpy answers attach only after configurationDone.
        """
        seq = self.send(command, arguments)
        while True:
            msg = self.recv()
            if msg.get("type") == "response" and msg.get("request_seq") == seq:
                return msg
            self.backlog.append(msg)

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


def report_stop(client, body):
    """Print what the debugger knows at a stop: why, the exception, the stack,
    and the top frame's locals."""
    tid = body.get("threadId")
    reason = body.get("reason", "?")
    print()
    print(f"=== STOPPED: {reason}" + (f" ({body.get('description')})" if body.get("description") else ""))
    if reason == "exception":
        info = client.call("exceptionInfo", {"threadId": tid})
        b = info.get("body", {})
        print(f"    exception: {b.get('exceptionId', '?')}: {b.get('description', '')}")
        print(f"    break mode: {b.get('breakMode', '?')}")
    st = client.call("stackTrace", {"threadId": tid, "startFrame": 0, "levels": 30})
    frames = st.get("body", {}).get("stackFrames", [])
    print("    stack (innermost first):")
    for f in frames:
        src = f.get("source", {}).get("path") or f.get("source", {}).get("name") or "?"
        print(f"      {f.get('name')}  {src}:{f.get('line')}")
    if frames:
        scopes = client.call("scopes", {"frameId": frames[0]["id"]}).get("body", {}).get("scopes", [])
        if scopes:
            vars_ = client.call("variables", {"variablesReference": scopes[0]["variablesReference"]})
            print(f"    {scopes[0].get('name', 'Locals')} of {frames[0].get('name')}:")
            for v in vars_.get("body", {}).get("variables", [])[:40]:
                if v.get("name", "").startswith("special variables"):
                    continue
                val = v.get("value", "")
                if len(val) > 160:
                    val = val[:157] + "..."
                print(f"      {v.get('name')} = {val}")
    print("=== continuing")
    print()
    client.call("continue", {"threadId": tid})


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--python", default=sys.executable)
    parser.add_argument("--log-dir", default="/tmp/debugpy-logs")
    # Comma-separated, NOT nargs="+": a list option swallows the script path
    # that follows it as one more filter.
    parser.add_argument("--filters", default="uncaught",
                        help="comma-separated: uncaught, raised, userUnhandled")
    parser.add_argument("--quiet", action="store_true")
    parser.add_argument("script")
    parser.add_argument("script_args", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    args.filters = [f.strip() for f in args.filters.split(",") if f.strip()]
    bad = [f for f in args.filters if f not in ("uncaught", "raised", "userUnhandled")]
    if bad:
        parser.error(f"unknown exception filter(s): {', '.join(bad)}")

    # Absolute, and checked here. debugpy resolves a relative path against the
    # current directory, and a wrong one surfaces as a FileNotFoundError from
    # inside debugpy's runpy -- which reads like a debugger fault. The app
    # always passes an absolute path; this does the same.
    script = os.path.abspath(os.path.expanduser(args.script))
    if not os.path.isfile(script):
        sys.exit(f"no such script: {script}")

    os.makedirs(args.log_dir, exist_ok=True)
    port = free_port()
    # -Xfrozen_modules=off as the app passes it: silences debugpy's 3.11+
    # warning, and stops frozen stdlib modules hiding breakpoints.
    cmd = [args.python, "-Xfrozen_modules=off", "-m", "debugpy", "--log-to", args.log_dir, "--listen", f"127.0.0.1:{port}", "--wait-for-client", script] + args.script_args
    print("cmd:", " ".join(cmd))
    proc = subprocess.Popen(cmd)

    sock = connect(port, proc)
    sock.settimeout(None)
    client = DapClient(sock, quiet=args.quiet)

    try:
        init = client.call("initialize", {"clientID": "dap-smoke", "clientName": "dap-smoke", "adapterID": "debugpy", "linesStartAt1": True, "columnsStartAt1": True, "pathFormat": "path", "supportsVariableType": True})
        if not init.get("success"):
            print("initialize failed:", init.get("message"))
            return
        # attach is answered only after configurationDone, so it is sent and
        # NOT waited for here.
        client.send("attach", {"justMyCode": True})

        stops = 0
        initialized = False
        while True:
            msg = client.next_message()
            kind, event = msg.get("type"), msg.get("event")
            if kind == "event" and event == "initialized" and not initialized:
                initialized = True
                client.call("setExceptionBreakpoints", {"filters": args.filters})
                client.call("configurationDone", {})
                print(f"--- configured; exception filters: {', '.join(args.filters)}")
            elif kind == "event" and event == "stopped":
                stops += 1
                report_stop(client, msg.get("body", {}))
            elif kind == "event" and event == "output" and msg.get("body", {}).get("category") != "telemetry":
                if args.quiet:
                    sys.stdout.write(msg["body"].get("output", ""))
            elif kind == "response" and msg.get("command") == "attach" and not msg.get("success"):
                print("attach failed:", msg.get("message"))
                break
            elif kind == "event" and event == "terminated":
                print(f"--- terminated after {stops} stop(s)")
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
