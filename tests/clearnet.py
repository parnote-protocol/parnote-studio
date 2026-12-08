#!/usr/bin/env python3
"""Studio's C++ sources name no Zephyr or Parnote service endpoint.

Parnote Studio makes no network request to a Zephyr node, the pool
mirror or a maker: parnote-walletd fetches all of them strictly over
arti Tor (telemetry.nodes, maker.market, status), and the panes show
only walletd's answers. A service host in src/ would be a clear-net
poll waiting to happen, so any of the hosts below in a .cpp, .h or .c
file under src/ (the unit tests' own fixtures in src/test/ aside) fails
the check, printed as FILE:LINE: and the line. The matcher first checks
itself on snippets.

  python3 tests/clearnet.py
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, "..", "src"))

HOSTS = re.compile(
    r"\b(zph-dev(?:-b)?\.parnote\.org|mirror-dev\.parnote\.org|maker-dev\.parnote\.org|"
    r"maker-api-dev\.parnote\.org|sol-dev\.parnote\.org|oracle-api-dev\.parnote\.org|"
    r"directory-dev\.parnote\.org)\b",
    re.IGNORECASE,
)


def selfcheck():
    bad = ['Str a = "https://zph-dev.parnote.org";', "// ZPH-DEV-B.PARNOTE.ORG",
           'url("https://maker-api-dev.parnote.org/quote")', "mirror-dev.parnote.org/health"]
    good = ['"https://parnote.org"', '"security@parnote.org"', "zph-dev parnote", "a.example.org"]
    for s in bad:
        assert HOSTS.search(s), s
    for s in good:
        assert not HOSTS.search(s), s


def main():
    selfcheck()
    found = []
    for root, dirs, files in os.walk(SRC):
        dirs[:] = sorted(d for d in dirs if os.path.join(root, d) != os.path.join(SRC, "test"))
        for name in sorted(files):
            if not name.endswith((".cpp", ".h", ".c")):
                continue
            path = os.path.join(root, name)
            with open(path, encoding="utf-8", errors="replace") as f:
                for n, line in enumerate(f, 1):
                    if HOSTS.search(line):
                        found.append(f"{os.path.relpath(path, SRC)}:{n}: {line.strip()}")
    for x in found:
        print(x)
    if found:
        print(f"{len(found)} Zephyr or Parnote service endpoint(s) in Studio sources", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
