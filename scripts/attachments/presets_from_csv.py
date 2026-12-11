#!/usr/bin/env python3

"""
Turns a customer's activator preset table into the `teeth` section of the attachments auto-placement config.

Usage:
    py -3.12 scripts/attachments/presets_from_csv.py TABLE.csv [-o OUT.json] [--profile PROFILE.json] [--indent N]

The table is the spreadsheet the customer edited, exported as CSV and left as it came: one block of rows
per tooth, one row per priority, one column per movement axis. The profile names the columns and the
activators in the language that table is written in, so another language needs another profile rather than
another converter.

No table is kept in this repository. The truth is the config - `technical.Plugins.PlaceAttachmentsPlugin.AutoPlacement`,
ours in AppConfigDiff.json of the closed LibrarySmileInspector (GeneralConfig.json keeps an empty one) and an
account's own in its AppConfigDiff.json - and the spreadsheet a
customer receives is written out of it by the attachments plugin in developer mode. What comes back goes
through this script and lands in the `teeth` section of that account's config, never in the default.

The table cannot express all of it: the shape taken from the attachments library, the orientation, the
position on the crown and the choice of shape by the sign of a movement live in the `activators` section,
written by hand next to the output of this script.

Nothing is written when the table is broken: an activator the profile does not know, a threshold that does
not parse, a rule left without a single condition, a tooth without a first priority. Defects that have one
obvious reading - a threshold with the comparison sign missing, a stray apostrophe - are applied and
reported, and so is a rule that can never fire because a rule above it already covers its range.
"""

import argparse
import csv
import json
import math
import re
import sys
from pathlib import Path

# The axes of a decomposed tooth transform, in the order XfUtils::TransformValues declares them. The
# application names the same six in AttachmentPresets::axes(), which is where a preset written here is
# read back: an axis added or renamed on either side has to be added or renamed on the other.
AXES = ['rotation', 'buccal', 'occlusal', 'mesial', 'angulation', 'inclination']

# Every tooth but the third molars, which the tables leave out.
VALID_FDI = {fdi for quadrant in (10, 20, 30, 40) for fdi in range(quadrant + 1, quadrant + 8)}

THRESHOLD = re.compile(r'^(?P<op>[<>])?(?P<abs>\+/-|±)?(?P<num>[+-]?\d+(?:[.,]\d+)?)$')


def norm(text):
    """Header and name spellings differ by case, by doubled spaces and by footnote marks; these do not."""
    return re.sub(r'\s+', ' ', text.strip().rstrip('*')).lower()


def strip_comments(text):
    """Our JSON configs carry // comments; the profile is one of them and json.loads is not."""
    return re.sub(r'^\s*//.*$', '', text, flags=re.MULTILINE)


class Report:
    """Collects what to say about the table; errors stop the conversion, warnings do not."""

    def __init__(self):
        self.errors = []
        self.warnings = []

    # Rows are counted as the spreadsheet numbers them, headers included: a cell spanning several
    # lines of the file is one row here, which is what the customer sees when asked to look at it.
    def error(self, row, text):
        self.errors.append(f'row {row}: {text}')

    def warn(self, row, text):
        self.warnings.append(f'row {row}: {text}')


def resolve_columns(header_rows, profile, report):
    """Column index per field. The axis titles sit in the second header row, the rest in the first."""
    width = max(len(row) for row in header_rows)
    titles = []
    for i in range(width):
        cells = [row[i] if i < len(row) else '' for row in header_rows]
        titles.append(norm(cells[1]) or norm(cells[0]))

    columns = {}
    for field, title in profile['columns'].items():
        wanted = norm(title)
        if wanted in titles:
            columns[field] = titles.index(wanted)
        else:
            report.error(2, f'column "{title}" of field "{field}" is not in the table')
    return columns


def parse_tooth(cell, line, report):
    """"2 (17)" -> 17. The number in parentheses is the FDI one, the other is the universal one."""
    match = re.search(r'\((\d+)\)', cell)
    if not match:
        report.error(line, f'tooth "{cell}" has no FDI number in parentheses')
        return None
    fdi = int(match.group(1))
    if fdi not in VALID_FDI:
        report.error(line, f'tooth {fdi} is outside the teeth a preset may cover')
        return None
    return fdi


def priority_of(text, profile):
    """The priority a cell opens with, by the words of the profile or by its pattern; None when it opens
    with neither. The words only go as far as somebody wrote them down, the pattern as far as a table does."""
    named = profile['priorities'].get(norm(text))
    if named:
        return named
    pattern = profile.get('priorityPattern')
    match = re.fullmatch(pattern, norm(text)) if pattern else None
    return int(match.group(1)) if match else None


def parse_activator(cell, profile, line, report):
    """(priority or None, activator id). A cell opens with "Второй приоритет" when the tooth has several."""
    lines = [part.strip() for part in cell.splitlines() if part.strip()]
    if not lines:
        report.error(line, 'the rule names no activator')
        return None, None

    priority = priority_of(lines[0], profile)
    name = ' '.join(lines[1:]) if priority else ' '.join(lines)
    if not name:
        report.error(line, 'the rule names no activator') # a row left unfilled lands here
        return priority, None

    activator = profile['activators'].get(norm(name))
    if not activator:
        report.error(line, f'activator "{name}" is not in the profile')
    return priority, activator


def parse_threshold(cell, profile, line, axis, report):
    """A cell of one axis -> {key: value} of the condition it sets, or None when it sets none."""
    if norm(cell) == norm(profile['any']):
        return None

    # A leading apostrophe is how the spreadsheet keeps "+0,2" from becoming a date; it is not data.
    text = cell.strip().replace("'", '').replace(' ', '')
    if not text:
        report.error(line, f'{axis}: the cell is empty, write "{profile["any"]}" when the axis is free')
        return None

    match = THRESHOLD.match(text)
    if not match:
        report.error(line, f'{axis}: threshold "{cell.strip()}" does not parse')
        return None

    operator = match.group('op')
    if not operator:
        operator = '>'
        report.warn(line, f'{axis}: "{cell.strip()}" has no comparison sign, read as "> {text}"')

    value = float(match.group('num').replace(profile['decimal'], '.'))
    # An interval with either end open. "+/-" writes it symmetrically for now, but nothing here says
    # the two ends have to match, so a preset asking for -3 to +10 needs no new shape.
    if match.group('abs'):
        span = [-abs(value), abs(value)]
        return {'outside': span} if operator == '>' else {'inside': span}
    # "> X" is X and more, the way "> +/- X" is: the threshold belongs to the larger movement, so that
    # the rule below it, asking for less than X, leaves nothing between them unanswered.
    return {'outside': [None, value]} if operator == '>' else {'inside': [None, value]}


def read_rules(rows, columns, profile, report):
    """{fdi: [rule]} in the order the table lists them, one rule per row that carries an activator."""
    teeth = {}
    current = None
    for number, row in enumerate(rows, start=3):
        cells = [row[i] if i < len(row) else '' for i in range(max(columns.values()) + 1)]
        if not any(cell.strip() for cell in cells):
            continue

        tooth_cell = cells[columns['tooth']].strip()
        if tooth_cell:
            current = parse_tooth(tooth_cell, number, report)
            if current is not None:
                teeth[current] = []
        if current is None:
            report.error(number, 'a rule before the first tooth of the table')
            continue

        priority, activator = parse_activator(cells[columns['activator']], profile, number, report)
        match = profile['match'].get(norm(cells[columns['match']]))
        if not match:
            report.error(number, f'"{cells[columns["match"]].strip()}" is neither of the two combinations')

        conditions = {}
        for axis in AXES:
            condition = parse_threshold(cells[columns[axis]], profile, number, axis, report)
            if condition:
                conditions[axis] = condition

        if not conditions:
            report.error(number, 'the rule has no conditions left and would fire on every tooth')

        teeth[current].append({'line': number, 'priority': priority or len(teeth[current]) + 1,
                               'activator': activator, 'match': match, 'conditions': conditions})
    return teeth


def check_priorities(teeth, report):
    """A tooth is always led by a first priority, and the ones after it follow without a gap."""
    for fdi, rules in teeth.items():
        line = rules[0]['line'] if rules else 2
        if not rules:
            report.error(line, f'tooth {fdi} has no rules')
        elif [rule['priority'] for rule in rules] != list(range(1, len(rules) + 1)):
            report.error(line, f'tooth {fdi} numbers its priorities {[r["priority"] for r in rules]}')


def implies(condition, earlier):
    """Whether holding `condition` already holds `earlier` on the same axis; a mixed pair is left alone.
    Inside implies inside when its interval is the narrower one, outside when it is the wider."""
    (key, span), (earlier_key, earlier_span) = tuple(condition.items())[0], tuple(earlier.items())[0]
    if key != earlier_key:
        return False

    low, high = (span[0] if span[0] is not None else -math.inf, span[1] if span[1] is not None else math.inf)
    earlier_low, earlier_high = (earlier_span[0] if earlier_span[0] is not None else -math.inf,
                                 earlier_span[1] if earlier_span[1] is not None else math.inf)
    if key == 'inside':
        return low >= earlier_low and high <= earlier_high
    return low <= earlier_low and high >= earlier_high


def check_reachable(teeth, report):
    """A rule never fires when one of its conditions alone satisfies an earlier rule that combines with "any"."""
    for fdi, rules in teeth.items():
        for index, rule in enumerate(rules):
            for earlier in rules[:index]:
                if earlier['match'] != 'any':
                    continue # negating an "all" rule leaves a disjunction, which this check does not split
                for axis, condition in rule['conditions'].items():
                    if axis in earlier['conditions'] and implies(condition, earlier['conditions'][axis]):
                        report.warn(rule['line'],
                                    f'tooth {fdi}: priority {rule["priority"]} ({rule["activator"]}) never fires, '
                                    f'its {axis} already satisfies priority {earlier["priority"]}')
                        break


def emit(teeth, indent):
    """The `teeth` section, shifted by `indent` spaces, laid out the way Visual Studio lays a config out:
    a property per line, except that an object of a single property stays on its line."""
    section = {str(fdi): {'priorities': [dict(activator=rule['activator'], match=rule['match'],
                                              **rule['conditions'])
                                         for rule in rules]}
               for fdi, rules in teeth.items()}

    text = json.dumps({'teeth': section}, ensure_ascii=False, indent=2)
    # An interval fits its line, and so does the condition around it; the config writes both spaced out.
    text = re.sub(r'\[\s*([^][{}]*?)\s*\]', lambda m: '[ ' + ' '.join(m.group(1).split()) + ' ]', text)
    text = re.sub(r'\{\s*("(?:inside|outside)": \[[^][]*\])\s*\}', r'{ \1 }', text)

    pad = ' ' * indent
    body = '\n'.join(pad + line[2:] for line in text.split('\n')[1:-1])
    activators = sorted({rule['activator'] for rules in teeth.values() for rule in rules})
    # The table is a throwaway export, so its file name says nothing worth keeping in a configuration.
    return (f'{pad}// Generated by scripts/attachments/presets_from_csv.py out of a preset table.\n'
            f'{pad}// The activators it names: {", ".join(activators)}.\n'
            f'{body}\n')


def main():
    # The messages quote the table, which is not written in the code page a Windows console starts with.
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8')

    parser = argparse.ArgumentParser(description='Convert an activator preset table into config JSON.')
    parser.add_argument('table', help='the customer table, exported as CSV')
    parser.add_argument('-o', '--out', help='where to write; stdout when omitted')
    parser.add_argument('--indent', type=int, default=0, help='shift the output by this many spaces')
    parser.add_argument('--profile', default=Path(__file__).parent / 'profiles' / 'en.json',
                        help='the language profile of the table')
    args = parser.parse_args()

    profile = json.loads(strip_comments(Path(args.profile).read_text(encoding='utf-8')))
    with open(args.table, newline='', encoding='utf-8-sig') as table:
        rows = list(csv.reader(table))
    if len(rows) < 3:
        print(f'{args.table}: two header rows and a rule are the least a table can hold', file=sys.stderr)
        return 1

    report = Report()
    columns = resolve_columns(rows[:2], profile, report)
    teeth = {}
    if not report.errors:
        teeth = read_rules(rows[2:], columns, profile, report)
        check_priorities(teeth, report)
        check_reachable(teeth, report)

    for warning in report.warnings:
        print(f'{args.table}: {warning}', file=sys.stderr)
    for error in report.errors:
        print(f'{args.table}: {error}', file=sys.stderr)
    if report.errors:
        print(f'\n{len(report.errors)} error(s), nothing written', file=sys.stderr)
        return 1

    text = emit(teeth, args.indent)
    if args.out:
        Path(args.out).write_text(text, encoding='utf-8', newline='\n')
        print(f'{len(teeth)} teeth, {sum(len(r) for r in teeth.values())} rules -> {args.out}', file=sys.stderr)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main())
