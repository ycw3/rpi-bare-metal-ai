"""Builds the code walkthrough at docs/zero/index.html. Run it with "make docs".

code-flow.html holds the page and its explanations. This script adds the kernel's
source code and font, so the code on the page is always the real thing.

Each step in the page names the lines it is about by their exact text:

    l:[["first line", "last line"]]   a range
    l:["a line"]                      a single line

This turns them into line numbers.

The page explains the first version of the kernel, before it had processes, so the
source comes from that commit rather than from the files as they are now. To move
the page to a newer version, change COMMIT. The build stops if a line it needs is
gone, and tells you which step to update. Three things are typed in by hand and
need checking too: the explanations, the memory map, and the debugger output.
"""

import json
import re
import subprocess
import sys
from pathlib import Path

DOCS = Path(__file__).resolve().parent
ZERO = DOCS.parent
COMMIT = "838102681dc338d4dca66a178fdaf24a386ed3e56d14cadb8e251c72d0d60d90"
OUTPUT = ZERO.parent / "docs" / "zero" / "index.html"


def git(*arguments):
    return subprocess.check_output(["git", "-C", ZERO, *arguments], text=True)


def read_source(file):
    return git("show", f"{COMMIT}:./{file}")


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


def main():
    page = (DOCS / "code-flow.html").read_text()
    step = re.compile(r"f:'([^']+)',l:(\[.*?\]),d:")

    files = sorted({match[1] for match in step.finditer(page)})
    source = {file: read_source(file) for file in files}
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

    font_bytes = re.findall(r"0x([0-9a-f]{2}),", read_source("kernel/font.c"))
    font = ["".join(font_bytes[i : i + 16]) for i in range(0, len(font_bytes), 16)]
    data = json.dumps({"sha": COMMIT, "src": source, "font": font})

    page = step.sub(number_step, page)
    page = re.sub(r"<!--LINE (\S+) (.*?)-->", number_line, page)
    page = page.replace("/*DATA*/", data.replace("</", "<\\/"))

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_text(page)
    print(f"Wrote {OUTPUT}")


main()
