#!/usr/bin/env python3
"""Studio's C++ sources name no Zephyr or Parnote service endpoint, and
the one clear-net download Studio makes itself is disclosed first.

Parnote Studio makes no network request to a Zephyr node, the pool
mirror or a maker: parnote-walletd fetches all of them strictly over
arti Tor (telemetry.nodes, maker.market, status), and the panes show
only walletd's answers. A service host in src/ would be a clear-net
poll waiting to happen, so any of the hosts below in a .cpp, .h or .c
file under src/ (the unit tests' own fixtures in src/test/ aside) fails
the check, printed as FILE:LINE: and the line. The matcher first checks
itself on snippets.

The built-in model's download (src/builtin.cpp) is the one request Studio
makes on the clear net. The check also requires its disclosure text to
name Hugging Face and the clear net, the download button to be disabled
until the disclosure is acknowledged, and bldownload to refuse without
that acknowledgement, so nothing is ever fetched silently.

CTest registers this check even without a Python interpreter, as a test
that fails (CMakeLists.txt): it never silently passes or skips.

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


def builtin_disclosure():
    """The built-in model download's clear-net disclosure, by its source."""
    path = os.path.join(SRC, "builtin.cpp")
    with open(path, encoding="utf-8", errors="replace") as f:
        src = f.read()
    bad = []
    m = re.search(r"static char const blclearnet\[\] =((?:\s*\"[^\"]*\")+);", src)
    text = "".join(re.findall(r'"([^"]*)"', m.group(1))) if m else ""
    for want in ("Clear-net download", "Hugging Face", "not over Tor", "IP address",
                 "Nothing is fetched until"):
        if want not in text:
            bad.append(f"builtin.cpp: the clear-net disclosure does not say {want!r}")
    if "ImGui::BeginDisabled(!b->clearnetok)" not in src:
        bad.append("builtin.cpp: the download button is not disabled until the disclosure is acknowledged")
    if not re.search(r"if \(!b \|\| !b->clearnetok \|\|", src):
        bad.append("builtin.cpp: bldownload does not refuse without the acknowledgement")
    calls = [n for n, line in enumerate(src.splitlines(), 1)
             if "bldownload(g, a);" in line]
    if len(calls) != 1:
        bad.append(f"builtin.cpp: bldownload is called from {len(calls)} places, expected only the button")
    return bad


def main():
    selfcheck()
    found = builtin_disclosure()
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
