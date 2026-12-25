#!/usr/bin/env python3
"""Finds 16-byte loads that MSVC made of one integer in a Windows program (doc/cmake_conventions.md "CMake").

  py -3 scripts/check_wide_loads.py <program.exe | directory> ...

A directory stands for the .exe and .dll files below it, such as an unpacked package. Needs dumpbin on PATH (the
environment of MSVC). A finding is a packed integer instruction with an operand of 16 bytes in memory whose other
operand holds one value, moved in by vmovd or vmovq: only 2, 4 or 8 of the 16 bytes are wanted, and the rest may lie
in a page that is not accessible. A constant of the program at a multiple of 16 is no finding: it lies in one page.

Exits with 0 when there is no finding, 1 when there is one and 2 when a program could not be read.
"""
import argparse
import collections
import os
import re
import shutil
import subprocess
import sys

LOOK_BACK = 48  # instructions searched for the write of the other operand

INSTRUCTION = re.compile(r"^\s+([0-9A-F]{8,16}):\s+(\S+)\s*(.*?)\s*$")
WIDE_LOAD = re.compile(r"^(xmm\d+),(xmm\d+),xmmword ptr ")
CONSTANT = re.compile(r"xmmword ptr \[([0-9A-F]+)h\]$")
WRITES_NO_REGISTER = ("vucomis", "vcomis", "vptest", "vtestp", "cmp", "test", "push")


def find_wide_loads(lines):
    """The (address, instruction) of each finding in the lines of a disassembly, and the count of the instructions read."""
    before = collections.deque(maxlen=LOOK_BACK)
    findings = []
    count = 0
    for line in lines:
        match = INSTRUCTION.match(line)
        if match is None:
            continue
        count += 1
        address, name, operands = match.groups()
        if name.startswith("vp") and ("xmmword ptr" in operands):
            wide = WIDE_LOAD.match(operands)
            if (wide is not None) and not is_aligned_constant(operands) and holds_one_value(wide.group(2), before):
                findings.append((address, f"{name} {operands}"))
        before.append((name, operands))
    return findings, count


def is_aligned_constant(operands):
    constant = CONSTANT.search(operands)
    return (constant is not None) and ((int(constant.group(1), 16) % 16) == 0)


def holds_one_value(register, before):
    """Whether the last write of the register moved one general register or one value of memory into it."""
    for name, operands in reversed(before):
        if name.startswith(WRITES_NO_REGISTER) or (operands.split(",", 1)[0] != register):
            continue
        return (name in ("vmovd", "vmovq")) and ("xmm" not in operands.split(",", 1)[1])
    return False


def scan(path):
    process = subprocess.Popen(["dumpbin", "/nologo", "/disasm:nobytes", path], stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace")
    findings, count = find_wide_loads(process.stdout)
    if (process.wait() != 0) or (count == 0):
        raise RuntimeError(f"dumpbin gave no disassembly of {path}")
    return findings, count


def programs_of(path):
    if os.path.isfile(path):
        return [path]
    found = [os.path.join(directory, name) for directory, _, names in os.walk(path) for name in names if name.lower().endswith((".exe", ".dll"))]
    if not found:
        raise RuntimeError(f"no program in {path}")
    return sorted(found)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+", help="a program, or a directory with programs")
    args = parser.parse_args()
    if shutil.which("dumpbin") is None:
        print("dumpbin is not on PATH: run this in the environment of MSVC", file=sys.stderr)
        return 2
    total = 0
    try:
        programs = [program for path in args.paths for program in programs_of(path)]
        results  = [(program, *scan(program)) for program in programs]
    except (OSError, RuntimeError) as error:
        print(error, file=sys.stderr)
        return 2
    for program, findings, count in results:
        total += len(findings)
        print(f"{program}: {len(findings)} wide loads of one integer in {count} instructions")
        for address, instruction in findings:
            print(f"  {address}: {instruction}")
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
