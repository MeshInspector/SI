#!/usr/bin/env python3

"""
Turns an attachment preset table into the `teeth` section of the attachments auto-placement config.

Usage:
    python preset_table_to_json.py TABLE.csv [--config AppConfigDiff.json] [-o OUT.json] [--indent N]

The table is the one SmileInspector writes with Save presets and reads with Load presets: cells separated by
semicolons, a header row first, one row per rule:

    Tooth;Priority;Activator;Conditions;Occlusal;Mesial;Buccal;Rotation;Inclination;Angulation
    8 (11);Priority 1;myRootTipV;at least one condition;ignored;<= -0.6 or >= 0.6;ignored;<= -15 or >= 15;ignored;<= -3 or >= 3

The columns are read by position. A tooth is the FDI number in parentheses, or that number alone; a priority
is "Priority 1" and up, as many as a tooth needs, numbered from one without a gap; conditions combine as
"all conditions" or "at least one condition"; an axis cell is "ignored" or one of "> A and < B",
"<= A or >= B", "> A", "< A", "<= A", ">= A", a decimal comma allowed.
The words are the English ones the application writes.

The Activator column holds an activator id. A table Save wrote holds titles instead; --config then names the
file whose `technical.Attachments.AutoPlacement.activators` defines them - an account's AppConfigDiff.json -
and every activator of the table is checked against it. The output is the `teeth` section only: the
activators are already in that configuration, written by hand.

Nothing is written when the table is broken: every line that cannot be read is listed, with its number.
The script needs nothing beyond Python 3.8.
"""

import argparse
import csv
import json
import re
import sys
from pathlib import Path

# The axis columns in the order the table writes them, which is also the order of the config.
AXES = ['occlusal', 'mesial', 'buccal', 'rotation', 'inclination', 'angulation']

MATCH = {'all conditions': 'all', 'at least one condition': 'any'}

NUMBER = r'(-?\d+(?:[.,]\d+)?)'
# Each form as the application writes it, with the bounds it stands for: a range is strict inside and
# inclusive outside, so a pair of priorities answers every movement exactly once.
FORMS = [
    (re.compile(rf'^>\s*{NUMBER}\s+and\s+<\s*{NUMBER}$'), lambda a, b: {'inside': [a, b]}),
    (re.compile(rf'^<=\s*{NUMBER}\s+or\s+>=\s*{NUMBER}$'), lambda a, b: {'outside': [a, b]}),
    (re.compile(rf'^>=\s*{NUMBER}$'), lambda a: {'outside': [None, a]}),
    (re.compile(rf'^<=\s*{NUMBER}$'), lambda a: {'outside': [a, None]}),
    (re.compile(rf'^>\s*{NUMBER}$'), lambda a: {'inside': [a, None]}),
    (re.compile(rf'^<\s*{NUMBER}$'), lambda a: {'inside': [None, a]}),
]

ID = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')


def strip_comments(text):
    """Our JSON configs carry // comments and trailing commas; json.loads takes neither."""
    out, i, quoted = [], 0, False
    while i < len(text):
        c = text[i]
        if quoted:
            out.append(c)
            if c == '\\':
                out.append(text[i + 1])
                i += 1
            elif c == '"':
                quoted = False
        elif c == '"':
            quoted = True
            out.append(c)
        elif text.startswith('//', i):
            while i < len(text) and text[i] != '\n':
                i += 1
            continue
        elif text.startswith('/*', i):
            i = text.index('*/', i) + 2
            continue
        else:
            out.append(c)
        i += 1
    return re.sub(r',(\s*[}\]])', r'\1', ''.join(out))


def load_activators(path):
    """{name: id} of the activators the config defines: every id, and every title over it."""
    config = json.loads(strip_comments(Path(path).read_text(encoding='utf-8-sig')))
    activators = config.get('technical', {}).get('Attachments', {}).get('AutoPlacement', {}).get('activators')
    if not isinstance(activators, dict):
        raise SystemExit(f'{path}: no technical.Attachments.AutoPlacement.activators in it')
    names = {key: key for key in activators}
    names.update({value['title']: key for key, value in activators.items() if value.get('title')})
    return names


def number(text):
    return float(text.replace(',', '.'))


def parse_axis(cell):
    """The bounds a cell asks for; None for "ignored"; False when the cell says nothing readable."""
    text = ' '.join(cell.split())
    if text == 'ignored':
        return None
    for pattern, bounds in FORMS:
        match = pattern.match(text)
        if match:
            return bounds(*(number(group) for group in match.groups()))
    return False


def read_table(rows, names, problems):
    """{fdi: {priority: rule}} from the rows after the header."""
    teeth = {}
    for line, cells in enumerate(rows, start=2):
        cells = [cell.strip() for cell in cells]
        if len(cells) < 4 or not cells[0]:
            continue

        def problem(text):
            problems.append(f'line {line}: {text}')

        fdi = re.search(r'\((\d+)\)', cells[0])
        fdi = fdi.group(1) if fdi else cells[0]
        if not re.fullmatch(r'[1-4][1-8]', fdi):
            problem(f'tooth "{cells[0]}" holds no FDI number')
            continue

        priority = re.fullmatch(r'Priority (\d+)', cells[1])
        if not priority or int(priority.group(1)) < 1:
            problem(f'"{cells[1]}" names no priority')
            continue
        priority = int(priority.group(1))

        if names is None:
            activator = cells[2] if ID.match(cells[2]) else None
            if not activator:
                problem(f'"{cells[2]}" is not an activator id; for titles pass --config')
                continue
        else:
            activator = names.get(cells[2])
            if not activator:
                problem(f'no activator is called "{cells[2]}" in the config')
                continue

        match = MATCH.get(cells[3])
        if not match:
            problem(f'"{cells[3]}" says neither of the two ways conditions combine')
            continue

        rule = {'activator': activator, 'match': match}
        readable = True
        for column, axis in enumerate(AXES):
            cell = cells[4 + column] if 4 + column < len(cells) else ''
            bounds = parse_axis(cell)
            if bounds is False:
                problem(f'{axis}: "{cell}" says nothing a condition can be read from')
                readable = False
                break
            if bounds:
                rule[axis] = bounds
        if not readable:
            continue
        if len(rule) == 2:
            problem(f'tooth {fdi}, priority {priority}: every axis is ignored, the rule would never fire')
            continue

        tooth = teeth.setdefault(fdi, {})
        if priority in tooth:
            problem(f'tooth {fdi} has priority {priority} twice')
            continue
        tooth[priority] = rule

    for fdi, tooth in teeth.items():
        if sorted(tooth) != list(range(1, len(tooth) + 1)):
            problems.append(f'tooth {fdi}: priorities {sorted(tooth)} leave a gap, they run from 1')
    if not teeth and not problems:
        problems.append('the table holds no rule at all')
    return teeth


def as_number(value):
    if value is None:
        return 'null'
    return f'{value:.1f}' if value == int(value) else f'{value:g}'


def emit(teeth, indent):
    """The `teeth` section laid out as the application writes it."""
    def pad(level):
        return ' ' * (indent + 2 * level)

    lines = [f'{pad(0)}"teeth": {{']
    for t, fdi in enumerate(sorted(teeth)):
        lines.append(f'{pad(1)}"{fdi}": {{')
        rules = [teeth[fdi][p] for p in sorted(teeth[fdi])]
        lines.append(f'{pad(2)}"priorities": [')
        for r, rule in enumerate(rules):
            fields = [f'{pad(4)}"activator": "{rule["activator"]}"', f'{pad(4)}"match": "{rule["match"]}"']
            for axis in AXES:
                if axis in rule:
                    (key, (low, high)), = rule[axis].items()
                    fields.append(f'{pad(4)}"{axis}": {{ "{key}": [ {as_number(low)}, {as_number(high)} ] }}')
            lines.append(f'{pad(3)}{{')
            lines.append(',\n'.join(fields))
            lines.append(f'{pad(3)}}}' + (',' if r + 1 < len(rules) else ''))
        lines.append(f'{pad(2)}]')
        lines.append(f'{pad(1)}}}' + (',' if t + 1 < len(teeth) else ''))
    lines.append(f'{pad(0)}}}')
    return '\n'.join(lines) + '\n'


def main():
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8')

    parser = argparse.ArgumentParser(description='Convert an attachment preset table into config JSON.')
    parser.add_argument('table', help='the preset table, CSV with semicolons')
    parser.add_argument('--config', help='the config defining the activators, for a table that names them by title')
    parser.add_argument('-o', '--out', help='where to write; stdout when omitted')
    parser.add_argument('--indent', type=int, default=0, help='shift the output by this many spaces')
    args = parser.parse_args()

    names = load_activators(args.config) if args.config else None
    with open(args.table, newline='', encoding='utf-8-sig') as table:
        rows = list(csv.reader(table, delimiter=';'))[1:]

    problems = []
    teeth = read_table(rows, names, problems)
    if problems:
        for text in problems:
            print(f'{args.table}: {text}', file=sys.stderr)
        print(f'\n{len(problems)} problem(s), nothing written', file=sys.stderr)
        return 1

    text = emit(teeth, args.indent)
    if args.out:
        Path(args.out).write_text(text, encoding='utf-8', newline='\n')
        print(f'{len(teeth)} teeth, {sum(len(t) for t in teeth.values())} rules -> {args.out}', file=sys.stderr)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main())
