#!/usr/bin/env python3

"""
Sorts the includes of a file the way CLAUDE.md asks for them.

Usage:
    python scripts/sort_includes.py --changed        # the files this branch touches
    python scripts/sort_includes.py FILE...          # these files
    python scripts/sort_includes.py --check ...      # change nothing, exit 1 if something would move
    python scripts/sort_includes.py --diff ...       # print what it would write

Blocks separated by a blank line, alphabetical inside each, in the order of the solution from the
current project outwards; a file's own header first, and for a header "exports.h" before it. Ours and
MeshLib's go in quotes whoever wrote them in brackets, and a header of the current project loses the
project and the slash before it.

A file whose include region holds a preprocessor condition is left alone and named in the output:
sorting only the part above the condition leaves the rest stranded, which is worse than not touching it.
Such a file is read by hand - about one in three needs a change there.
"""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The blocks, in the order they are written in. A block is named by the first segment of the path; the
# ones with no segments of their own are worked out from the file being sorted, or from the brackets.
BLOCKS = [
    ('own', None),
    ('current', None),
    ('apps', {'SmileInspectorPlugins', 'SmileInspectorViewerPlugins', 'SmileInspectorPatientViewerPlugins'}),
    ('SmileInspectorCommonPlugins', {'SmileInspectorCommonPlugins'}),
    ('SmileInspectorBasicUtils', {'SmileInspectorBasicUtils'}),
    ('DataModelUtils', {'DataModelUtils'}),
    ('DentalGeometry', {'DentalGeometry'}),
    ('DataModel', {'DataModel'}),
    ('Geometry', {'Geometry'}),
    ('core', {'JiraAPI', 'Settings', 'Utils'}),
    ('MRCommonPlugins', {'MRCommonPlugins'}),
    ('meshlib', {'MRIOExtras', 'MRMcp', 'MRMesh', 'MRPch', 'MRSymbolMesh', 'MRViewer', 'MRVoxels'}),
    ('thirdparty', None),
    ('boost', None),
    ('std', None),
]
ORDER = {name: i for i, (name, _) in enumerate(BLOCKS)}
SEGMENTS = {segment: name for name, segments in BLOCKS for segment in segments or ()}

STD = set("""algorithm any array atomic barrier bit bitset cassert cctype cerrno cfenv cfloat charconv chrono cinttypes
climits clocale cmath codecvt compare complex concepts condition_variable coroutine csetjmp csignal cstdarg cstddef
cstdint cstdio cstdlib cstring ctime cuchar cwchar cwctype deque exception execution expected filesystem format forward_list fstream functional future
initializer_list iomanip ios iosfwd iostream istream iterator latch limits list locale map memory memory_resource
mutex new numbers numeric optional ostream queue random ranges ratio regex scoped_allocator semaphore set
shared_mutex source_location span sstream stack stdexcept stop_token streambuf string string_view syncstream
system_error thread tuple type_traits typeindex typeinfo unordered_map unordered_set utility valarray variant
vector version""".split())

INCLUDE = re.compile(r'^#\s*include\s+(["<])([^">]+)[">](.*)$')
CONDITION = re.compile(r'^#\s*(if|ifdef|ifndef|else|elif|endif)\b')


def block_of(quote, path, own, project, folder):
    """Which block this include belongs to."""
    head = path.split('/')[0]
    if quote == '"':
        # a header in a folder of its project takes the export macro from above: "../exports.h"
        if path == own or (own == 'exports.h' and path == '../exports.h'):
            return 'own'
        if head in SEGMENTS:
            return SEGMENTS[head]
        if head == project or os.path.exists(os.path.join(folder, path)):
            return 'current'  # the project itself, including a folder of it
        return 'thirdparty'  # quoted but none of ours: imgui_internal.h and the like
    if head == 'boost':
        return 'boost'
    return 'std' if path in STD else 'thirdparty'


def sorted_head(path):
    """The include region as it should be written, or a reason it was left alone."""
    lines = Path(path).read_text(encoding='utf-8').split('\n')
    first = next((i for i, line in enumerate(lines) if INCLUDE.match(line)), None)
    if first is None:
        return None, None, None, 'no includes'

    last = first
    for i in range(first, len(lines)):
        if INCLUDE.match(lines[i]):
            last = i
        elif lines[i].strip() == '' or lines[i].strip().startswith('//'):
            continue
        else:
            break

    # A condition anywhere among the includes of the head, even below the region, means hands off.
    head = lines[:120]
    last_in_head = max((i for i, line in enumerate(head) if INCLUDE.match(line)), default=first)
    if any(CONDITION.match(line) for line in lines[first:last_in_head + 1]):
        return None, None, None, 'left to hand: a preprocessor condition among the includes'

    folder = os.path.dirname(path)
    project = folder.replace(os.sep, '/').split('/')[-1]
    base = os.path.basename(path)
    own = base[:-4] + '.h' if base.endswith('.cpp') else 'exports.h'

    entries, comments = [], []
    for line in lines[first:last + 1]:
        if not line.strip():
            continue
        match = INCLUDE.match(line)
        if not match:
            comments.append(line)  # a comment of its own above an include, kept with it
            continue
        quote, include, tail = match.groups()
        if quote == '<' and include.split('/')[0] in SEGMENTS:
            quote = '"'  # ours and MeshLib's are written in quotes
        if quote == '"' and include.startswith(project + '/'):
            include = include[len(project) + 1:]  # after the quotes, or <Geometry/X.h> keeps its prefix
        closing = '>' if quote == '<' else '"'
        entries.append(
            (ORDER[block_of(quote, include, own, project, folder)], include.lower(), comments,
             '#include %s%s%s%s' % (quote, include, closing, tail)))
        comments = []

    entries.sort(key=lambda entry: (entry[0], entry[1]))
    written, previous = [], None
    for order, _, above, line in entries:
        if previous is not None and order != previous:
            written.append('')
        written.extend(above)
        written.append(line)
        previous = order
    written.extend(comments)  # a trailing comment belongs to whatever follows the region

    return lines, (first, last + 1), written, None


def main(argv):
    check = '--check' in argv
    show = '--diff' in argv
    names = [a for a in argv if not a.startswith('--')]
    if '--changed' in argv:
        diff = subprocess.run(
            ['git', '-C', str(ROOT), 'diff', '--name-only', '--diff-filter=d', 'origin/main...HEAD',
             '--', '*.h', '*.cpp'], capture_output=True, text=True)
        status = subprocess.run(
            ['git', '-C', str(ROOT), 'status', '--porcelain', '--', '*.h', '*.cpp'],
            capture_output=True, text=True)
        names += diff.stdout.split()
        # a renamed file is reported as "old -> new", and it is the new one that has to be sorted
        for line in status.stdout.splitlines():
            if line.startswith(' D') or line.startswith('D '):
                continue
            name = line[3:]
            names.append(name.split(' -> ')[-1])
    # a path the commit range still has but the working tree has moved or removed is not ours to sort
    files = sorted({str(ROOT / name) for name in names if (ROOT / name).is_file()})

    moved, skipped = [], []
    for path in files:
        lines, span, written, why = sorted_head(path)
        if why:
            if 'condition' in why:
                skipped.append(path)
            continue
        if written == lines[span[0]:span[1]]:
            continue
        moved.append(path)
        if show:
            print('\n'.join(written))
        if not check:
            lines[span[0]:span[1]] = written
            Path(path).write_text('\n'.join(lines), encoding='utf-8', newline='')

    for path in moved:
        print('%s -- %s' % (os.path.relpath(path, ROOT), 'would be sorted' if check else 'sorted'))
    for path in skipped:
        print('%s -- read it by hand: a preprocessor condition among the includes' % os.path.relpath(path, ROOT))
    print('%d file(s) checked, %d sorted, %d left to hand' % (len(files), len(moved), len(skipped)))
    return 1 if check and moved else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
