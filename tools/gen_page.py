# Generates src/page.h from src/index.html (plain PROGMEM raw string).
import os
Import("env")
root = env["PROJECT_DIR"]
src = os.path.join(root, "src", "index.html")
dst = os.path.join(root, "src", "page.h")
data = open(src, "r", encoding="utf-8").read()
term = ")" + "HTML" + '"'
if term in data:
    raise SystemExit("index.html contains raw-string terminator")
out = "// Auto-generated from index.html. Do not edit.\n#pragma once\n#include <pgmspace.h>\nstatic const char INDEX_HTML[] PROGMEM = R\"HTML(" + data + term + ";\n"
if not os.path.exists(dst) or open(dst).read() != out:
    open(dst, "w").write(out)
