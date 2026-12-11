#!/usr/bin/env python3

"""
Checks that no config file of an application adds a field the files before it lack.

Usage:
    python scripts/check_config_chains.py

Exits 1 when anything is off, printing one `chain: file: field` per finding.

An application loads its config as a chain - GeneralConfig.json, then its own file, then
the one of its wasm build - and every later file may only override what the earlier ones
already have. GlobalConfig::loadFromJson enforces that at start, and only for the fields the
running binary reads, so a field that only one application reads fails in that application
alone: the test binary never sees it, and in wasm the error is a bare `Uncaught <number>`
out of callMain. This check holds every field to the rule, read or not, since a field the earlier
files lack is either that bug waiting for its reader or one nobody reads.

The chains are read out of the code - every brace list that starts with "GeneralConfig.json" -
so a new application or a new file in a chain is checked without being listed here.
"""

import json
import re
import sys
from pathlib import Path

from jsonc import plain

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'source'

CHAIN_RE = re.compile(r'\{\s*("GeneralConfig\.json"(?:\s*,\s*"[^"]+\.json")*)\s*\}')


def load(path):
    try:
        return json.loads(plain(path.read_text(encoding='utf-8-sig')))
    except ValueError as error:
        sys.exit(f'{path.relative_to(ROOT).as_posix()}: is no json: {error}')


def find_chains():
    """Every chain an application passes to AppConfig, with the file that names it."""
    chains = {}
    for cpp in sorted(SOURCE.rglob('*.cpp')):
        for match in CHAIN_RE.finditer(cpp.read_text(encoding='utf-8-sig', errors='replace')):
            names = tuple(re.findall(r'"([^"]+)"', match.group(1)))
            if len(names) > 1:
                chains.setdefault(names, cpp.relative_to(ROOT).as_posix())
    return chains


def find_file(name, index):
    found = index.get(name, [])
    if len(found) != 1:
        sys.exit(f'{name}: expected one file of this name under source/, found {len(found)}')
    return found[0]


def missing_fields(base, override, path=''):
    """The fields of `override` that `base` lacks, the way GlobalConfig::loadFromJson walks them."""
    for key, value in override.items():
        if key not in base:
            yield path + key
        elif isinstance(value, dict) and isinstance(base[key], dict):
            yield from missing_fields(base[key], value, path + key + '.')


def merge(base, override):
    for key, value in override.items():
        if isinstance(value, dict) and isinstance(base.get(key), dict):
            merge(base[key], value)
        else:
            base[key] = value


def main():
    chains = find_chains()
    if not chains:
        sys.exit('no config chain found in source/: the pattern this checker looks for has changed')

    index = {}
    for path in SOURCE.rglob('*.json'):
        index.setdefault(path.name, []).append(path)

    findings = []
    for names, origin in chains.items():
        combined = load(find_file(names[0], index))
        for name in names[1:]:
            override = load(find_file(name, index))
            for field in missing_fields(combined, override):
                findings.append(f'{origin}: {name}: `{field}` is missing from {", ".join(names[:names.index(name)])}')
            merge(combined, override)

    # the desktop and the wasm chain of an application share their first files, and so their findings
    for finding in dict.fromkeys(findings):
        print(finding)
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
