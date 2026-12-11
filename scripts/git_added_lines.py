#!/usr/bin/env python3

"""
The lines a diff of git adds, with the file and the line number of each: what the checks of CI read.

    for line in added_lines(['diff', f'{base}...HEAD', '--', '*.cpp']):
    for line in added_lines(['log', '-p', '--diff-merges=remerge', f'{base}..{head}'], per_commit=True):

Paths come unquoted even when they are not ASCII, and a "+++ " inside a hunk is a line, not a header.
"""

from collections import namedtuple
import re
import subprocess

# number and text are None for a file the diff adds: a binary one has no lines, only its name
AddedLine = namedtuple('AddedLine', 'commit path number text')

COMMIT_MARK = 'commit:'
COMMIT = re.compile(r'^commit:([0-9a-f]+)$')
HUNK = re.compile(r'^@@ -\d+(?:,\d+)? \+(\d+)(?:,\d+)? @@')
BINARY = re.compile(r'^Binary files .* and b/(.*) differ$')


def added_lines(git_args, per_commit=False):
    """Every AddedLine of `git <git_args>` run with -U0. With per_commit, git_args is a `log -p`, whose
    commits are told apart by the abbreviated hash in AddedLine.commit."""
    command = ['git', '-c', 'core.quotePath=false', *git_args[:1], '-U0', '--no-color', '--no-ext-diff']
    if per_commit:
        command.append(f'--format={COMMIT_MARK}%h')
    out = subprocess.run(command + git_args[1:], capture_output=True, check=True)
    return parse(out.stdout.decode('utf-8', errors='replace'))


def parse(diff):
    """AddedLine of a diff text, the commit of each taken from the `commit:<hash>` line before it."""
    commit, path, number = None, None, 0
    # between "diff --git" and the first hunk "--- " and "+++ " name the files; after it they are lines
    in_header, new_file = False, False
    for raw in diff.split('\n'):
        if match := COMMIT.match(raw):
            commit, path, in_header = match.group(1), None, False
        elif raw.startswith('diff --git '):
            path, in_header, new_file = None, True, False
        elif in_header:
            if raw.startswith('new file mode'):
                new_file = True
            elif raw.startswith('+++ '):
                path = raw[6:] if raw.startswith('+++ b/') else None
                if new_file and path:
                    yield AddedLine(commit, path, None, None)
            elif binary := BINARY.match(raw):
                if new_file:
                    yield AddedLine(commit, binary.group(1), None, None)
            elif hunk := HUNK.match(raw):
                in_header, number = False, int(hunk.group(1))
        elif hunk := HUNK.match(raw):
            number = int(hunk.group(1))
        elif raw.startswith('+') and path:
            yield AddedLine(commit, path, number, raw[1:])
            number += 1
