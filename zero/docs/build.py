"""Builds the code walkthrough in docs/zero/. Run it with "make docs".

There are two pages, first.html and system.html. This script adds the parts they share,
style.css and tour.js, and the kernel's source code, so the code on the pages is always
the real thing.

Each step in a page names the lines it is about by their exact text:

    l:[["first line", "last line"]]   a range
    l:["a line"]                      a single line

This turns them into line numbers.

Each page explains one version of the kernel, so the source comes from that commit rather
than from the files as they are now. To move a page to a newer version, change its commit
in PAGES. The build stops if a line it needs is gone, and tells you which step to update.
Everything else has to be checked by hand: the explanations, the memory map in first.html,
the debugger output, and page-tables.json, which was read from the memory of a running
kernel.
"""

import json
import re
import subprocess
import sys
from pathlib import Path

DOCS = Path(__file__).resolve().parent
ZERO = DOCS.parent
OUTPUT = ZERO.parent / "docs" / "zero"

# The page, where it goes, and the version of the kernel that it explains.
PAGES = [
    (
        "first.html",
        "index.html",
        "838102681dc338d4dca66a178fdaf24a386ed3e56d14cadb8e251c72d0d60d90",
    ),
    (
        "system.html",
        "system/index.html",
        "6f78c1dfc989af1ca5ad8fbfa4508a4f79faac9d40af642f59bf657f3fe4e612",
    ),
]


def read_source(commit, file):
    command = ["git", "-C", ZERO, "show", f"{commit}:./{file}"]
    return subprocess.check_output(command, text=True)


def find_range(file, lines, wanted):
    first, last = (wanted, wanted) if isinstance(wanted, str) else wanted
    count = lines.count(first)
    if count != 1:
        sys.exit(f"{file}: expected this line once, found it {count} times:\n{first}")
    start = lines.index(first)
    try:
        end = start if isinstance(wanted, str) else lines.index(last, start + 1)
    except ValueError:
        sys.exit(f"{file}: this line no longer comes after {first!r}:\n{last}")
    return [start + 1, end + 1]


def read_font(commit):
    glyph_bytes = re.findall(r"0x([0-9a-f]{2}),", read_source(commit, "kernel/font.c"))
    return ["".join(glyph_bytes[i : i + 16]) for i in range(0, len(glyph_bytes), 16)]


def build(name, output, commit):
    page = (DOCS / name).read_text()
    step = re.compile(r"f:'([^']+)',l:(\[.*?\]),d:")

    files = sorted({match[1] for match in step.finditer(page)})
    source = {file: read_source(commit, file) for file in files}
    lines = {file: text.split("\n") for file, text in source.items()}

    def number_step(match):
        file, wanted = match[1], json.loads(match[2])
        ranges = [find_range(file, lines[file], item) for item in wanted]
        return f"f:'{file}',l:{json.dumps(ranges)},d:"

    def number_line(match):
        file, start = match[1], match[2]
        found = [i for i, line in enumerate(lines[file], 1) if line.startswith(start)]
        if len(found) != 1:
            sys.exit(f"{file}: expected one line starting with {start!r}")
        return str(found[0])

    page = step.sub(number_step, page)
    page = re.sub(r"<!--LINE (\S+) (.*?)-->", number_line, page)

    data = json.dumps({"sha": commit, "src": source, "font": read_font(commit)})
    for placeholder, content in {
        "/*STYLE*/": (DOCS / "style.css").read_text().rstrip(),
        "/*TOUR*/": (DOCS / "tour.js").read_text(),
        "/*TABLES*/": (DOCS / "page-tables.json").read_text().strip(),
        "/*DATA*/": data.replace("</", "<\\/"),
    }.items():
        page = page.replace(placeholder, content)

    path = OUTPUT / output
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(page)
    print(f"Wrote {path}")


for page in PAGES:
    build(*page)
