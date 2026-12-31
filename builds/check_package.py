#!/usr/bin/env python3
"""Searches a finished package folder for original data and the home folder of the build machine: check_package.py FOLDER

Takes several samples from every file under gamefiles/ and searches for them in all files of the package, inside the program too.
Without gamefiles/ (somebody else's machine) the comparison is skipped. Returns 1 on a finding."""
import os
import sys

STEP, SIZE = 16, 48   # compare only every 16th position of the sample, but every position of the package
DATA = ("gamefiles/cd1-data", "gamefiles/cd1-music", "gamefiles/cd-movies", "gamefiles/bc-models")


def files(root):
    for folder, _, names in os.walk(root):
        for name in names:
            path = os.path.join(folder, name)
            if os.path.isfile(path):   # not the link to /Applications in the DMG
                yield path


def main():
    package = sys.argv[1]
    if not os.path.isdir(package):
        sys.exit("not a folder: " + package)
    home = os.path.expanduser("~").encode()
    for path in files(package):
        with open(path, "rb") as f:
            if len(home) > 1 and home in f.read():
                sys.exit(f"HOME FOLDER of the build machine is in {path}")
    roots = [d for d in DATA if os.path.isdir(d)]
    if not roots:
        print("Check for original data skipped: gamefiles/ is missing")
        return
    probes = {}
    count = 0
    for root in roots:
        for path in files(root):
            size = os.path.getsize(path)
            count += 1
            with open(path, "rb") as f:
                for part in (0.25, 0.5, 0.75):
                    f.seek(int(size * part))
                    b = f.read(SIZE)
                    if len(b) == SIZE and len(set(b)) >= 20:   # uniform places say nothing
                        probes.setdefault(b[:STEP], []).append((b, path))
    found = set()
    checked = 0
    for path in files(package):
        if os.path.islink(path):
            continue
        checked += 1
        with open(path, "rb") as f:
            d = f.read()
        for i in range(len(d) - SIZE + 1):
            hit = probes.get(d[i:i + STEP])
            if hit:
                found.update((path, source) for b, source in hit if d[i:i + SIZE] == b)
    for path, source in sorted(found):
        print(f"ORIGINAL DATA: {path} contains parts of {source}", file=sys.stderr)
    if found:
        sys.exit(1)
    print(f"No original data: {checked} files checked against {count} originals")


main()
