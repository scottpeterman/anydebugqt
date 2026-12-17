"""Summarise interface state from a device's parsed output."""

INTERFACES = [
    {"name": "Ethernet1", "ip": "192.0.2.1/31", "status": "up", "mtu": 9214},
    {"name": "Ethernet2", "ip": "192.0.2.3/31", "status": "down", "mtu": 9214},
    {"name": "Ethernet3", "ip": "198.51.100.1/31", "status": "up", "mtu": 1500},
    {"name": "Loopback0", "ip": "203.0.113.10/32", "status": "up", "mtu": 65535},
]


def classify(intf):
    jumbo = intf["mtu"] >= 9000
    state = "ok" if intf["status"] == "up" else "down"
    return state, jumbo


def summarise(interfaces):
    report = {"ok": [], "down": [], "jumbo": 0}
    for intf in interfaces:
        state, jumbo = classify(intf)
        report[state].append(intf["name"])
        report["jumbo"] += jumbo
    return report


def main():
    report = summarise(INTERFACES)
    print(f"up: {len(report['ok'])}  down: {len(report['down'])}  jumbo: {report['jumbo']}")


if __name__ == "__main__":
    main()
