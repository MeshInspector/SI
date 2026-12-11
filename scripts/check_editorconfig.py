#!/usr/bin/env python3

"""
Checks the files .editorconfig covers against the properties it declares.

Usage:
    python scripts/check_editorconfig.py            # every covered file
    python scripts/check_editorconfig.py FILE...    # only these, coverage still decides

Exits 1 when anything is off, printing one `path:line: what` per violation.

The file list and the properties both come out of .editorconfig itself, so adding a
section there widens the check with no edit here. Sections are read for their glob and
their properties; a section whose glob is not anchored to the repository root is skipped,
since an unanchored one would reach into thirdparty/.
"""

import re
import subprocess
import sys
from pathlib import Path


def repo_root():
    out = subprocess.run(['git', 'rev-parse', '--show-toplevel'],
                         capture_output=True, text=True, check=True)
    return Path(out.stdout.strip())


def read_sections(editorconfig):
    """[(glob, {property: value})] for every anchored section, in file order."""
    sections = []
    for line in editorconfig.read_text(encoding='utf-8').split('\n'):
        line = line.split('#')[0].strip()
        if line.startswith('[') and line.endswith(']'):
            glob = line[1:-1]
            sections.append((glob[1:], {}) if glob.startswith('/') else (None, {}))
        elif '=' in line and sections:
            key, value = line.split('=', 1)
            sections[-1][1][key.strip()] = value.strip()
    return [(glob, props) for glob, props in sections if glob]


def covered_files(root, sections):
    """Paths git tracks that match a section, mapped to that section's properties."""
    found = {}
    for glob, props in sections:
        out = subprocess.run(['git', 'ls-files', '-z', glob],
                             capture_output=True, cwd=root, check=True)
        for rel in out.stdout.decode('utf-8').split('\0'):
            if rel:
                found[rel] = props
    return found


def json_indent_violations(text, width):
    """Lines whose indent does not match the nesting depth, skipping // and /* */."""
    bad = []
    depth, block = 0, False
    for n, raw in enumerate(text.split('\n'), 1):
        line, body = raw.rstrip('\r'), raw.strip()
        if body and not block and not body.startswith('/'):
            want = (depth - (len(body) - len(body.lstrip('}]')))) * width
            got = len(line) - len(line.lstrip(' '))
            if got != want:
                bad.append((n, f'indent {got}, expected {want}'))
        i, in_str, esc = 0, False, False
        while i < len(line):
            char, nxt = line[i], line[i + 1:i + 2]
            if block:
                block, i = not (char == '*' and nxt == '/'), i + (1 if block else 2)
            elif in_str:
                esc = char == '\\' and not esc
                in_str = not (char == '"' and not esc)
                i += 1
            elif char == '"':
                in_str, i = True, i + 1
            elif char == '/' and nxt == '/':
                break
            elif char == '/' and nxt == '*':
                block, i = True, i + 2
            else:
                depth += (char in '{[') - (char in '}]')
                i += 1
    return bad


def check(path, rel, props):
    data = path.read_bytes()
    bad = []

    if props.get('charset') == 'utf-8':
        if data.startswith(b'\xef\xbb\xbf'):
            bad.append((1, 'charset', 'byte order mark'))
        try:
            data.decode('utf-8')
        except UnicodeDecodeError as exc:
            bad.append((1, 'charset', f'not valid utf-8: {exc}'))

    text = data.decode('utf-8', 'replace')
    lines = text.split('\n')

    if props.get('end_of_line') == 'lf':
        for n, line in enumerate(lines, 1):
            if line.endswith('\r'):
                bad.append((n, 'end_of_line', 'CRLF'))

    if props.get('insert_final_newline') == 'true' and data and not data.endswith(b'\n'):
        bad.append((len(lines), 'insert_final_newline', None))

    if props.get('trim_trailing_whitespace') == 'true':
        for n, line in enumerate(lines, 1):
            stripped = line.rstrip('\r')
            if stripped != stripped.rstrip():
                bad.append((n, 'trim_trailing_whitespace', None))

    if props.get('indent_style') == 'space':
        for n, line in enumerate(lines, 1):
            if line[:len(line) - len(line.lstrip())].count('\t'):
                bad.append((n, 'indent_style', 'tab in the indent'))

    # Only for JSON: in YAML the property governs the structure, and the lines inside a
    # `run: |` block are opaque string content that legitimately sits at odd columns.
    if props.get('indent_size', '').isdigit() and rel.endswith('.json'):
        width = int(props['indent_size'])
        bad += [(n, 'indent_size', what) for n, what in json_indent_violations(text, width)]

    return sorted(bad)


if __name__ == '__main__':
    root = repo_root()
    sections = read_sections(root / '.editorconfig')
    if not sections:
        print('no anchored sections in .editorconfig, nothing to check', file=sys.stderr)
        sys.exit(1)

    files = covered_files(root, sections)
    # A name is taken relative to the repository rather than to wherever the script was started from,
    # and one that lands outside it is skipped rather than fatal: the list comes from a caller - a
    # workflow passing on what git reported - and one odd entry should not take the whole check down.
    wanted = sys.argv[1:]
    if wanted:
        asked = set()
        for name in wanted:
            here = Path(name)
            tries = [here] if here.is_absolute() else [here, root / here]
            inside = [p for p in ( t.resolve() for t in tries ) if p.is_relative_to( root )]
            # the one that is really there, since a name can read both ways from a subdirectory
            found = next(( p for p in inside if p.exists() ), None) or ( inside[0] if inside else None )
            if found:
                asked.add(str(found.relative_to(root)).replace('\\', '/'))
            else:
                print(f'{name}: outside {root}, skipped', file=sys.stderr)
        files = {rel: props for rel, props in files.items() if rel in asked}

    violations, offenders = 0, {}
    for rel in sorted(files):
        for line, prop, detail in check(root / rel, rel, files[rel]):
            print(f'{rel}:{line}: {prop}' + (f' -- {detail}' if detail else ''))
            offenders.setdefault(rel, []).append(prop)
            violations += 1

    # The per-file summary apply_clang_format.ps1 prints, in the same shape: every file
    # with the set of properties it breaks, so the scale is readable without the detail.
    if offenders:
        width = max(len(rel) for rel in offenders)
        print(f'\nwould be reformatted: {len(offenders)}')
        for rel, props in offenders.items():
            print('{0:<{1}} -- {2}'.format(rel, width, ', '.join(dict.fromkeys(props))))

    print(f'{len(files)} files checked, {violations} violations', file=sys.stderr)
    sys.exit(1 if violations else 0)
