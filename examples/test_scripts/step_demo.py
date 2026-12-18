#!/usr/bin/env python3
"""
step_demo.py - no network, no devices. For trying the debugger's basics:

  - breakpoint in summarize(), Step Into parse_interfaces() (another file
    in the project: opens normally)
  - Step Into json.dumps() on the last line: steps over it by default; with
    Debug > Step Into Library Code on, it opens the stdlib read-only
  - Variables: a dict, a list of dataclasses, nested values for View Value
"""

import json
import sys

from helpers import Interface, parse_interfaces

SAMPLE = """\
Ethernet1    connected    1     full   100G   100GBASE-CR4
Ethernet2    connected    1     full   100G   100GBASE-CR4
Ethernet3    notconnect   1     auto   auto   Not Present
Ethernet4    errdisabled  10    full   10G    10GBASE-SR
Management1  connected    routed a-full a-1G 10/100/1000
"""


def summarize(interfaces: list[Interface]) -> dict:
    by_state: dict[str, list[str]] = {}
    for intf in interfaces:
        by_state.setdefault(intf.status, []).append(intf.name)
    up = len(by_state.get("connected", []))
    return {"total": len(interfaces), "up": up, "by_state": by_state}


def main() -> int:
    interfaces = parse_interfaces(SAMPLE)
    summary = summarize(interfaces)
    print(sys.executable)
    print(json.dumps(summary, indent=2))
    return 0 if summary["up"] else 1


if __name__ == "__main__":
    sys.exit(main())
