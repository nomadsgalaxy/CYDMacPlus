#!/usr/bin/env python3
"""Shrinks Musashi's static opcode table in lib/umac/src/musashi/m68kops.c.

The generated table is 65,536 function pointers (256 KB of flash) but only
holds about 2,000 different handlers. This rewrites it as a list of the
handlers plus a 16-bit index per opcode (136 KB), which m68kcpu.c calls
through. Run it again whenever m68kops.c is regenerated; it does nothing to
an already compacted file.
"""
import re
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "lib/umac/src/musashi/m68kops.c"
src = open(path).read()
head = "void (*const m68ki_static_instruction_jump_table[0x10000])(void) = {"
if head not in src:
    sys.exit("already compacted (or not a Musashi m68kops.c)")
start = src.index(head)
end = src.index("};", start) + 2
names = re.findall(r"m68k_op_\w+", src[start + len(head):end])
assert len(names) == 0x10000, len(names)
order = list(dict.fromkeys(names))
index = {n: i for i, n in enumerate(order)}
out = ["/* Compacted by tools/compact_jump_table.py: the handlers once each, and a",
       " * 16-bit index per opcode (136 KB of flash instead of 256 KB). */",
       f"void (*const m68ki_static_instruction_handlers[{len(order)}])(void) = {{"]
out += [f"\t{n}," for n in order]
out.append("};")
out.append("const unsigned short m68ki_static_instruction_index[0x10000] = {")
idx = [index[n] for n in names]
for i in range(0, 0x10000, 24):
    out.append("\t" + ",".join(str(v) for v in idx[i:i + 24]) + ",")
out.append("};")
open(path, "w").write(src[:start] + "\n".join(out) + src[end:])
print(f"{len(order)} handlers; table {0x10000 * 4 // 1024} KB -> {(0x10000 * 2 + len(order) * 4) // 1024} KB")
