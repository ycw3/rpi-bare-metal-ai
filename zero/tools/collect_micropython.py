"""Collects the source code that TinyCC needs to compile MicroPython on the Pi.

Usage: collect_micropython.py <source> <build> <variant> <target> <size>

source is MicroPython's directory, build is where its Makefile has compiled it with GCC for the
Pi, variant is the directory with our configuration, and target is where the files should go.
size is the program from GCC's toolchain that says how large object files are.

MicroPython's Makefile runs scripts that generate some of the headers, which can't be done on the
Pi. GCC has written down which files it has used for each object file, so this only has to copy
those. Many of the object files are empty, because they are for something that our configuration
doesn't have. Those are left out.
"""

import pathlib
import re
import shutil
import subprocess
import sys

# The same options as in ports/unix/Makefile. The slashes are for tcc, which removes them.
OPTIONS = r"""-DUNIX -DNDEBUG -DMICROPY_USE_READLINE=1 -DFFCONF_H=\"lib/oofatfs/ffconf.h\"
-Ivariant -Iports/unix -Ishared/readline -I. -Ibuild
-w -o micropython -lm"""


def main():
    source, build, variant, target = (pathlib.Path(p).resolve() for p in sys.argv[1:5])
    size = sys.argv[5]
    port = source / "ports/unix"  # where the compiler ran

    def new_name(path):
        """Where a file goes in the target directory. None if it isn't MicroPython's."""
        for directory, name in (build, "build"), (variant, "variant"), (source, ""):
            if path.is_relative_to(directory):
                return pathlib.Path(name) / path.relative_to(directory)
        return None

    objects = sorted(build.rglob("*.o"))
    output = subprocess.check_output([size, *objects], text=True)
    sizes = [int(line.split()[3]) for line in output.splitlines()[1:]]

    sources, files = [], set()
    for path, bytes_used in zip(objects, sizes):
        if bytes_used == 0:
            continue
        # The first file in each list is the one that was compiled.
        text = path.with_suffix(".P").read_text().replace("\\\n", " ")
        names = [name for name in re.split(r"[\s:]+", text) if name.endswith((".c", ".h"))]
        paths = [(port / name).resolve() for name in names]
        sources.append(new_name(paths[0]).as_posix())
        files.update(path for path in paths if new_name(path))

    for path in files:
        copy = target / new_name(path)
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, copy)
    (target / "compile.txt").write_text("\n".join([OPTIONS, *sorted(sources)]) + "\n")


main()
