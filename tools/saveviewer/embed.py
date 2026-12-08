#!/usr/bin/env python3
"""Builds the save viewer into the game: writes network/live_viewer_files.cc from index.html, viewer.css and
js/*.js, for the live viewer (network/live_server.h). Run it after changing the viewer, before building:

    python3 tools/saveviewer/embed.py           # writes the file
    python3 tools/saveviewer/embed.py --check   # exit 1 if the file is not up to date

The text goes in as plain string literals (octal escapes for bytes outside ASCII, so no compiler has to guess the
source encoding), in pieces under 60,000 bytes (MSVC refuses a longer literal)."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "network", "live_viewer_files.cc")
TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8"}
PIECE = 60000


def files():
    out = ["index.html", "viewer.css"]
    out += sorted("js/" + f for f in os.listdir(os.path.join(HERE, "js")) if f.endswith(".js"))
    return out


def literal_lines(data):
    """C string literal lines for data, one per source line, each with its byte count"""
    lines, cur, n = [], [], 0
    for b in data:
        if b == 0x0A:
            cur.append("\\n")
        elif b == 0x5C:
            cur.append("\\\\")
        elif b == 0x22:
            cur.append('\\"')
        elif b == 0x3F:
            cur.append("\\?")  # no trigraphs
        elif 0x20 <= b < 0x7F:
            cur.append(chr(b))
        else:
            cur.append("\\%03o" % b)
        n += 1
        if b == 0x0A:
            lines.append(('"' + "".join(cur) + '"', n))
            cur, n = [], 0
    if cur:
        lines.append(('"' + "".join(cur) + '"', n))
    return lines


def generate():
    names = files()
    o = []
    o.append("/*\n * This file is part of the Simutrans project under the Artistic License.\n * (see LICENSE.txt)\n */\n")
    o.append("// Written by tools/saveviewer/embed.py from tools/saveviewer: do not edit, run the script.\n")
    o.append('#include <string.h>\n\n#include "live_viewer_files.h"\n\n')
    table = []
    for fi, name in enumerate(names):
        data = open(os.path.join(HERE, name), "rb").read()
        pieces, cur, size = [], [], 0
        for text, n in literal_lines(data):
            if cur and size + n > PIECE:
                pieces.append(cur)
                cur, size = [], 0
            cur.append(text)
            size += n
        if cur or not pieces:
            pieces.append(cur or ['""'])
        o.append("// %s\n" % name)
        for pi, lines in enumerate(pieces):
            o.append("static const char f%d_%d[] =\n" % (fi, pi))
            o.append("\n".join("\t" + l for l in lines) + ";\n")
        o.append("static const char *const f%d[] = { %s };\n\n" % (fi, ", ".join("f%d_%d" % (fi, pi) for pi in range(len(pieces)))))
        table.append('\t{ "%s", "%s", f%d, %d }' % (name, TYPES[os.path.splitext(name)[1]], fi, len(pieces)))
    o.append("static const live_viewer_file_t files[] = {\n" + ",\n".join(table) + "\n};\n\n")
    o.append("const live_viewer_file_t *live_viewer_find( const char *path )\n{\n")
    o.append("\tfor(  size_t i = 0;  i < sizeof(files) / sizeof(files[0]);  i++  ) {\n")
    o.append("\t\tif(  strcmp( files[i].path, path ) == 0  ) {\n\t\t\treturn &files[i];\n\t\t}\n\t}\n\treturn NULL;\n}\n")
    return "".join(o)


def main():
    text = generate()
    old = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else None
    if "--check" in sys.argv:
        if old != text:
            print("network/live_viewer_files.cc is not up to date: run python3 tools/saveviewer/embed.py")
            return 1
        return 0
    if old != text:
        with open(OUT, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print("wrote network/live_viewer_files.cc")
    return 0


if __name__ == "__main__":
    sys.exit(main())
