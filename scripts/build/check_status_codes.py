#!/usr/bin/env python3
"""Every HTTP status the web code sends has a status line (since 0.32.0).

Finds every three-digit literal 100-599 passed as a whole argument to send_json, send_error, send_json_text,
send_trial, status_line, finish or fail in the C++ sources under the given directories, and fails when the table of
lib/web/web_http_status (its `{<code>, "<line>"}` rows) lacks it: such a code was sent as "500 Internal Server Error".

Usage: check_status_codes.py <src dir> [<src dir>...]
       check_status_codes.py --table <web_http_status.cpp> <src dir> [<src dir>...]   (self-test)
Log: none (one line per missing code, then a summary).
Exit codes: 0 every sent code has a line; 1 a code lacks one; 2 usage error, missing directory or table.
"""

import os
import re
import sys

kTable = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lib", "web", "web_http_status",
                      "src", "web_http_status.cpp")
kCall = re.compile(r"\b(send_json|send_error|send_json_text|send_trial|status_line|finish|fail)\s*\(")
kCode = re.compile(r"^[1-5]\d\d$")
kRow = re.compile(r"\{\s*(\d{3})\s*,\s*\"")
kSources = (".cpp", ".h", ".hpp", ".cc")


def usage():
    """Prints the usage and exits 2."""
    print(__doc__.split("\n\n")[2], file=sys.stderr)
    sys.exit(2)


def strip_strings(text):
    """Returns `text` with string and character literals and comments blanked (positions kept)."""
    pattern = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


def call_args(text, start):
    """Returns the top-level arguments of the call whose '(' is at text[start - 1]."""
    depth = 0
    args = []
    current = []
    for ch in text[start:]:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            if depth == 0:
                args.append("".join(current).strip())
                return args
            depth -= 1
        elif ch == "," and depth == 0:
            args.append("".join(current).strip())
            current = []
            continue
        current.append(ch)
    return args


def sent_codes(path):
    """Returns {code: first 'file:line'} of the status literals sent in the source file `path`."""
    with open(path, encoding="utf-8", errors="replace") as f:
        text = strip_strings(f.read())
    found = {}
    for m in kCall.finditer(text):
        for arg in call_args(text, m.end()):
            if kCode.match(arg):
                line = text.count("\n", 0, m.start()) + 1
                found.setdefault(int(arg), "%s:%d" % (path, line))
    return found


def table_codes(path):
    """Returns the set of codes of the status line table in `path`."""
    with open(path, encoding="utf-8") as f:
        return {int(c) for c in kRow.findall(f.read())}


def main(argv):
    """Checks the directories in `argv`; returns the exit code."""
    table = kTable
    if argv[:1] == ["--table"]:
        if len(argv) < 2:
            usage()
        table, argv = argv[1], argv[2:]
    if not argv or any(a.startswith("-") for a in argv):
        usage()
    if not os.path.isfile(table):
        print("check_status_codes: table not found: %s" % table, file=sys.stderr)
        return 2
    known = table_codes(table)
    sent = {}
    for root in argv:
        if not os.path.isdir(root):
            print("check_status_codes: not a directory: %s" % root, file=sys.stderr)
            return 2
        for base, _, files in sorted(os.walk(root)):
            for name in sorted(files):
                if name.endswith(kSources):
                    for code, where in sent_codes(os.path.join(base, name)).items():
                        sent.setdefault(code, where)
    missing = sorted(c for c in sent if c not in known)
    for code in missing:
        print("FAIL %d: sent at %s without a status line in web_http_status" % (code, sent[code]))
    print("%d status codes sent, %d without a status line" % (len(sent), len(missing)))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
