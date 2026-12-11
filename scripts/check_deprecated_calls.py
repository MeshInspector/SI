#!/usr/bin/env python3

"""
Checks that the lines a branch adds call nothing we have stopped calling.

Usage:
    python scripts/check_deprecated_calls.py BASE    # the C++ added since BASE...HEAD

Exits 1 when an added line matches, printing one `path:line: what` per match.

Only the added lines are read: the old calls are left to the changes that touch them, and
a line merely moved still counts as added. A match after // is skipped, so a comment may
name the call; a class of our own with a method of the same name is matched all the same.
"""

import re
import sys

import git_added_lines

# (pattern, what to say, the files allowed to call it). A pattern is matched against the code of an added line.
DEPRECATED = [
    (re.compile(r'(?<![A-Za-z0-9_])mesh\(\)'),
     "mesh() of a mesh object is deprecated, read it through meshPtr() - see CLAUDE.md",
     set()),
    (re.compile(r'data\(\)\s*\.\s*mesh\b'),
     "data().mesh lets a mesh shared between objects be changed under all of them; "
     "meshPtr() reads it, sharedMesh() keeps it - see CLAUDE.md",
     {'source/DataModel/DentalMeshObject.h'}),
    (re.compile(r'(?<![A-Za-z0-9_])varMeshPtr\(\)'),
     "varMeshPtr() skips the copy and the lock checks of DentalMeshObject::varMesh(), change a mesh through "
     "varMesh() - see CLAUDE.md",
     set()),
]

def added_lines(base):
    """(path, line number, text) of every line the branch adds to our C++."""
    for line in git_added_lines.added_lines(
            ['diff', '--diff-filter=d', f'{base}...HEAD', '--', '*.h', '*.cpp', ':!thirdparty']):
        if line.number is not None:
            yield line.path, line.number, line.text


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    found = 0
    for path, number, text in added_lines(sys.argv[1]):
        code = text.split('//', 1)[0]
        for pattern, what, allowed in DEPRECATED:
            if path not in allowed and pattern.search(code):
                print(f'{path}:{number}: {what}')
                found += 1
    print(f'{found} deprecated call(s) added' if found else 'no deprecated calls added')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
