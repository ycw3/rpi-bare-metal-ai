"""Packs files into a tar archive in the simple "ustar" format.

Usage: make_tar.py <archive> <name in the archive>=<file> ...

A name that ends in / makes an empty directory, and needs no file. This is a script
because the tar command differs between macOS and Linux, and macOS likes to add
files of its own.
"""

import io
import sys
import tarfile


def main():
    archive, *items = sys.argv[1:]
    with tarfile.open(archive, "w", format=tarfile.USTAR_FORMAT) as tar:
        for item in items:
            name, _, path = item.partition("=")
            entry = tarfile.TarInfo(name.rstrip("/"))
            if name.endswith("/"):
                entry.type = tarfile.DIRTYPE
                tar.addfile(entry)
            else:
                with open(path, "rb") as file:
                    data = file.read()
                entry.size = len(data)
                tar.addfile(entry, io.BytesIO(data))


main()
