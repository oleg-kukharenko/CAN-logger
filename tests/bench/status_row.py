#!/usr/bin/env python3
"""One Markdown table row of a GET /status answer (stdin), for the bench reports.

    status_row.py REQUEST_RESULT
"""
import json
import sys


def main() -> int:
    s = json.load(sys.stdin)
    buses = ", ".join(
        f"{b['interface']} {b['bitrate']} {b['frames_per_s']}/s {b['state']}" for b in s["buses"])
    generators = ", ".join(
        f"{g['bus']}: " + " ".join(
            f"{p['program']}@{p['interface']} {'running' if p['running'] else 'down'}"
            f" (restarts {p['restarts']})" for p in g["programs"])
        for g in s["generators"])
    request_port = (s["request_port"] or {}).get("interface", "-")
    cells = [s["mode"], s["state"], buses or "-", generators or "-", request_port, sys.argv[1]]
    print("| " + " | ".join(cells) + " |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
