"""helpers.py - the second project file step_demo.py steps into."""

from dataclasses import dataclass


@dataclass
class Interface:
    name: str
    status: str
    vlan: str
    duplex: str
    speed: str
    media: str


def parse_interfaces(text: str) -> list[Interface]:
    rows = []
    for line in text.splitlines():
        parts = line.split(None, 5)
        if len(parts) < 6:
            continue
        rows.append(Interface(*parts))
    return rows
