#!/usr/bin/env python3
"""Accepts an INTENDED change of the UI runtime into what ui_anim and ui_paint were recorded to do.

    MASON_UI_REFREEZE=1 build/release/tests/ui_anim  | tests/fixtures/ui/refreeze.py tests/fixtures/ui/anim/trace.bin
    MASON_UI_REFREEZE=1 build/release/tests/ui_paint | tests/fixtures/ui/refreeze.py tests/fixtures/ui/paint/golden.bin

Prints every step or frame it changes: read the list, only what the change is about may be on it. The recordings come from
the Java runtime this one was ported from (removed after commit 79c8ae74), so everything else keeps proving parity.
"""
import struct
import sys

path = sys.argv[1]
data = bytearray(open(path, "rb").read())


def read(at):
    """The value at `at` as (python value, where its bytes start, end); containers hold such triples."""
    tag, at = data[at], at + 1
    if tag < 3:
        return [None, False, True][tag], at, at
    if tag in (3, 4):
        return struct.unpack_from("<d" if tag == 3 else "<q", data, at)[0], at, at + 8
    n, at = struct.unpack_from("<I", data, at)[0], at + 4
    if tag == 5:
        return data[at:at + n].decode("utf8", "replace"), at, at + n
    start, items = at, []
    for _ in range(n * (2 if tag == 7 else 1)):
        items.append(read(at))
        at = items[-1][2]
    if tag == 6:
        return items, start, at
    return {k[0]: v for k, v in zip(items[::2], items[1::2])}, start, at


root = read(0)[0]
cases = {c[0]["name"][0]: c[0] for c in root["runs" if "runs" in root else "scenes"][0]}
changed = 0
for line in sys.stdin:
    if not line.startswith("REFREEZE\t"):
        continue
    _, name, index, field, value, *what = line.rstrip("\n").split("\t")
    if field == "hash":
        old = cases[name]["steps"][0][int(index)][0][1]
        new = struct.pack("<d" if data[old[1] - 1] == 3 else "<q", (float if data[old[1] - 1] == 3 else int)(value))
    else:
        old = cases[name]["frames"][0][int(index)][0][field]
        new = value.encode()
    if data[old[1]:old[2]] == new:
        continue
    assert len(new) == old[2] - old[1], line
    data[old[1]:old[2]] = new
    changed += 1
    print(name, index, field, *what)
open(path, "wb").write(data)
print(changed, "changed")
