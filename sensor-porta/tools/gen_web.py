#!/usr/bin/env python3
"""Turns the /echofi page into a C byte array. Usage: gen_web.py index.html echofi_web.h"""
import sys
d = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w") as o:
    o.write("/* gerado por build.sh: web/index.html */\nstatic const char echofi_web[] = {\n")
    for i in range(0, len(d), 24):
        o.write(",".join(str(b) for b in d[i:i+24]) + ",\n")
    o.write("0};\nstatic const unsigned echofi_web_len = %d;\n" % len(d))
