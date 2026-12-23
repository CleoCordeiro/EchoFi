#!/usr/bin/env python3
"""Flash e RAM por arquivo objeto, a partir do tuya.map do link (só seções
mantidas, sem debug). Uso: map_top.py tuya.map [N]"""
import re, sys, collections
t = open(sys.argv[1], errors="ignore").read()
t = t[t.index("Linker script and memory map"):]
n = int(sys.argv[2]) if len(sys.argv) > 2 else 60
lines = t.splitlines()
fl, ram = collections.Counter(), collections.Counter()
i = 0
while i < len(lines):
    l = lines[i]
    if re.match(r'^ (\.[\w.\-$]+)\s*$', l) and i + 1 < len(lines):
        l = l + " " + lines[i + 1].strip(); i += 1
    m = re.match(r'^ (\.[\w.\-$]+|COMMON)\s+0x[0-9a-f]+\s+(0x[0-9a-f]+)\s+(\S+)', l)
    if m:
        sec, sz, o = m.group(1), int(m.group(2), 16), m.group(3)
        if o.endswith(".o") or ".a(" in o:
            o = o.split("/")[-1]
            if re.match(r'\.(bss|data|noinit|sbss)|COMMON', sec): ram[o] += sz
            elif re.match(r'\.(text|rodata|rdata|ARM|init|fini|ctors|dtors|eh_frame|got)', sec): fl[o] += sz
    i += 1
print("FLASH total", sum(fl.values()))
for k, v in fl.most_common(n): print(f"{v:8d} {k}")
print("RAM total", sum(ram.values()))
for k, v in ram.most_common(n // 2): print(f"{v:8d} {k}")
