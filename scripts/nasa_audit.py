#!/usr/bin/env python3
"""Static NASA JPL Power of 10 compliance audit for CONTROL CIRCUIT SL-II."""

import pathlib
import re
import sys

FORBIDDEN_PATTERNS = [
    (r"\bmalloc\b", "Rule 3: dynamic allocation (malloc)"),
    (r"\bcalloc\b", "Rule 3: dynamic allocation (calloc)"),
    (r"\brealloc\b", "Rule 3: dynamic allocation (realloc)"),
    (r"\bfree\b", "Rule 3: dynamic allocation (free)"),
    (r"\bgoto\b", "Rule 1: goto forbidden"),
    (r"\bsetjmp\b", "Rule 1: setjmp forbidden"),
    (r"\blongjmp\b", "Rule 1: longjmp forbidden"),
    (r"\bfloat\b", "PIC16F676 safety: floating-point forbidden"),
    (r"\bdouble\b", "PIC16F676 safety: floating-point forbidden"),
    (r"\*\s*\*", "Rule 9: multi-level pointer dereference forbidden"),
]

MAX_FUNCTION_LINES = 60


def strip_comments(source: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", source, flags=re.S)


def check_function_lengths(path: pathlib.Path, source: str) -> int:
    violations = 0
    lines = source.splitlines()
    depth = 0
    func_start = None
    func_sig = ""

    for idx, line in enumerate(lines, start=1):
        stripped = line.strip()
        if depth == 0 and "(" in stripped and stripped.endswith("{") and not stripped.startswith(("if", "for", "while", "switch", "else", "typedef", "struct", "enum")):
            func_start = idx
            func_sig = stripped
        opens = line.count("{")
        closes = line.count("}")
        depth += opens - closes
        if func_start is not None and depth == 0:
            length = idx - func_start + 1
            if length > MAX_FUNCTION_LINES:
                print(f"NASA VIOLATION [{path}:{func_start}] Rule 4: function exceeds {MAX_FUNCTION_LINES} lines ({length} lines): {func_sig}")
                violations += 1
            func_start = None
            func_sig = ""
    return violations


def main() -> int:
    files = sorted(list(pathlib.Path("src").glob("*.c")) + list(pathlib.Path("include").glob("*.h")))
    violations = 0

    for path in files:
        raw = path.read_text(encoding="utf-8")
        clean = strip_comments(raw)
        for pattern, reason in FORBIDDEN_PATTERNS:
            if re.search(pattern, clean):
                print(f"NASA VIOLATION [{path}]: {reason}")
                violations += 1
        if path.suffix == ".c":
            violations += check_function_lengths(path, raw)

    if violations == 0:
        print(f"NASA Power of 10 static audit passed across {len(files)} files (0 violations).")
        return 0
    print(f"NASA Power of 10 static audit FAILED with {violations} violation(s).")
    return 1


if __name__ == "__main__":
    sys.exit(main())
