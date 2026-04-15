#!/usr/bin/env python3
from __future__ import annotations

import pathlib
import re
import sys


def inject_prelude(src: str) -> str:
    if "$include <prelude.sail>" in src:
        return src
    if re.search(r"^default\s+Order\s+\w+\s*$", src, re.M):
        return re.sub(
            r"^(default\s+Order\s+\w+\s*\n)",
            r"\1\n$include <prelude.sail>\n",
            src,
            count=1,
            flags=re.M,
        )
    return "default Order dec\n\n$include <prelude.sail>\n" + src


def inject_main_val(src: str) -> str:
    if re.search(r"^val\s+main\b", src, re.M):
        return src
    return re.sub(
        r"^(function\s+main\s*\()",
        "val main : unit -> unit\n\n\\1",
        src,
        count=1,
        flags=re.M,
    )


def add_print_labels(src: str) -> str:
    # Upstream Sail's prelude exposes print_int/print_bits/print_bool as
    # two-argument functions taking a label first; much of this corpus uses
    # sail-llvm's one-argument convenience form.
    for name in ("print_int", "print_bits", "print_bool"):
        src = re.sub(rf"\b{name}\s*\(", f'{name}("", ', src)
    return src


def file_specific(name: str, src: str) -> str:
    rewrites = {
        "may_throw_alias.sail": [
            (r"\bx == \(0x1 : bits\(64\)\)", "x == (0x1 : bits(64))"),
            (r"\bx == 0x1\b", "x == (0x1 : bits(64))"),
        ],
    }
    for pattern, repl in rewrites.get(name, []):
        src = re.sub(pattern, repl, src)
    if name == "may_throw_alias.sail" and not re.search(r"^function\s+main\b", src, re.M):
        src += "\n\nval main : unit -> unit\nfunction main() = ()\n"
    return src


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: prepare_official_sail.py <src> <out>", file=sys.stderr)
        return 2
    src_path = pathlib.Path(sys.argv[1])
    out_path = pathlib.Path(sys.argv[2])
    src = src_path.read_text()
    src = inject_prelude(src)
    src = inject_main_val(src)
    src = add_print_labels(src)
    src = file_specific(src_path.name, src)
    out_path.write_text(src)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
