#!/usr/bin/env python3

"""
Checks a theme and a styles file against the names they are allowed to use.

Usage:
    python scripts/check_style_names.py                       # the theme and the styles of the app
    python scripts/check_style_names.py FILE...               # these files instead
    python scripts/check_style_names.py --palette THEME FILE... # names resolve against that theme

Exits 1 when anything is off, printing one `path: what` per finding.

A colour is written in one of four ways - the number, a name, `[name, opacity]` and
`{"ref": name, "a": opacity, "over": name}` - and a name that nothing carries is painted
black and logged at runtime, which is easy to miss. The same goes for a key no style knows:
it is read by nobody and changes nothing. Both are caught here instead.

The vocabularies are read out of the code, so this check follows it rather than repeating it:
the palette from ColorPalette.cpp, the keys of a style from UIStyle.h, the colours a theme
names from MRColorTheme.cpp of MeshLib.
"""

import json
import re
import sys
from pathlib import Path

from jsonc import plain

# The vocabularies are the code beside this script, so the root is where the script itself lies. Asking
# git would answer with the repository the checker is run from, which for an account's pair is its own.
ROOT = Path(__file__).resolve().parent.parent
PALETTE_CPP = ROOT / 'source/SmileInspectorBasicUtils/ColorPalette.cpp'
STYLE_H = ROOT / 'source/SmileInspectorCommonPlugins/UIStyle.h'
THEME_CPP = ROOT / 'thirdparty/MeshLib/source/MRViewer/MRColorTheme.cpp'
APP_THEME = ROOT / 'source/SmileInspectorBasicUtils/SmileInspectorTheme.json'
APP_STYLES = ROOT / 'source/SmileInspectorBasicUtils/SmileInspectorStyles.json'


def read(path, required=True):
    # A vocabulary that is not there would pass everything instead of failing, so say so and stop.
    if not path.exists():
        if required:
            sys.exit(f'{path} is missing: the checker cannot tell a name from a typo without it')
        return ''
    return path.read_text(encoding='utf-8-sig')


def between(text, start, end):
    """The text between the first `start` and the `end` that follows it."""
    at = text.find(start)
    if at < 0:
        return ''
    stop = text.find(end, at)
    return text[at:stop if stop > 0 else len(text)]


def palette_defaults():
    """The names compiled into ColorPalette::sDefaults."""
    block = between(read(PALETTE_CPP), 'sDefaults = {', '};')
    return set(re.findall(r'\{\s*"([A-Za-z0-9_]+)"\s*,', block))


def style_keys():
    """What a style may hold: the ImGui colours, the ribbon ones, the parameters, the font."""
    text = read(STYLE_H)
    colors = set(re.findall(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*ImGuiCol_', text))
    ribbon = set(re.findall(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*MR::ColorTheme::RibbonColorsType::', text))
    params = set()
    # the name with its `= {`, or the shorter of the two lists would be found inside the longer name
    for name in ('imguiStyleParamKeyMapSupportScaling', 'imguiStyleParamKeyMap'):
        params |= set(re.findall(r'"([A-Za-z0-9_]+)"', between(text, name + ' = {', '};')))
    ours = set(re.findall(r'"([A-Za-z0-9_]+)"', between(text, 'ourColorKeyMap = {', '};')))
    fonts = set(re.findall(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*MR::RibbonFontManager::FontType::', text))
    return colors, ribbon, params | {'FontSize'}, ours, fonts


def ribbon_color_names():
    """Every colour MR::ColorTheme names; a theme keys its "Ribbon Colors" by these. This one vocabulary
    is a submodule's, and the format check does not check the submodules out - then it goes unchecked."""
    block = between(read(THEME_CPP, required=False), 'const char* ColorTheme::getRibbonColorTypeName',
                    'return colorNames')
    return set(re.findall(r'"([A-Za-z0-9_]+)"', block))


COLOR_KEYS, RIBBON_KEYS, PARAM_KEYS, OUR_KEYS, FONTS = style_keys()
DEFAULTS = palette_defaults()
RIBBON_NAMES = ribbon_color_names()


class Json:
    """A json with comments and trailing commas, read with the duplicate keys kept."""

    def __init__(self, path):
        self.path = path
        self.problems = []
        try:
            self.value = json.loads(plain(read(path)), object_pairs_hook=self._object)
        except ValueError as error:
            self.problems.append('is no json: %s' % error)
            self.value = {}

    def _object(self, pairs):
        seen = set()
        for key, _ in pairs:
            if key in seen:
                self.problems.append('the key "%s" is written twice; the reader keeps one of them' % key)
            seen.add(key)
        return dict(pairs)


def is_color_value(value):
    return isinstance(value, list) and len(value) in (3, 4) and all(isinstance(v, (int, float)) for v in value)


def names_of(value):
    """The names a value refers to, in any of the four spellings."""
    if isinstance(value, str):
        return [value]
    if isinstance(value, list) and len(value) == 2 and isinstance(value[0], str):
        return [value[0]]
    if isinstance(value, dict):
        return [value[key] for key in ('ref', 'over') if isinstance(value.get(key), str)]
    return []


def check_theme(path, problems):
    doc = Json(path)
    problems += ['%s: %s' % (path, p) for p in doc.problems]
    palette = set(doc.value.get('Palette', {}))
    known = palette | DEFAULTS | RIBBON_NAMES

    # An entry of the palette is a colour, or the name of another entry - the design names a swatch and
    # a role apart, and the role points at the swatch. Resolved until nothing moves, a circle then left.
    pending = {}
    resolved = DEFAULTS | RIBBON_NAMES
    for name, value in doc.value.get('Palette', {}).items():
        if is_color_value(value):
            resolved.add(name)
        elif names_of(value):
            pending[name] = names_of(value)
        else:
            problems.append('%s: Palette / %s is no colour, three or four components were expected' % (path, name))
    moved = True
    while pending and moved:
        moved = False
        for name, refs in list(pending.items()):
            if all(ref in resolved for ref in refs):
                resolved.add(name)
                del pending[name]
                moved = True
    for name, refs in pending.items():
        problems.append('%s: Palette / %s stands for %s, which the palette does not carry'
                        % (path, name, ' and '.join('"%s"' % r for r in refs if r not in resolved)))

    for key, value in doc.value.get('Ribbon Colors', {}).items():
        if RIBBON_NAMES and key not in RIBBON_NAMES:
            problems.append('%s: Ribbon Colors / %s is a colour MR::ColorTheme does not name; nothing reads it'
                            % (path, key))
        for ref in names_of(value):
            if ref not in known:
                problems.append('%s: Ribbon Colors / %s refers to "%s", which no palette carries' % (path, key, ref))

    # The entries outside "Ribbon Colors" are the scene and the viewport colours, written as components;
    # only the explicit { "ref": ... } spelling names anything there.
    def walk(node, where):
        if isinstance(node, dict):
            if isinstance(node.get('ref'), str):
                for ref in names_of(node):
                    if ref not in known:
                        problems.append('%s: %s refers to "%s", which no palette carries' % (path, where, ref))
                return
            for key, value in node.items():
                walk(value, '%s / %s' % (where, key) if where else key)

    for key, value in doc.value.items():
        if key not in ('Palette', 'Ribbon Colors'):
            walk(value, key)
    return palette


def check_styles(path, palette, problems):
    doc = Json(path)
    problems += ['%s: %s' % (path, p) for p in doc.problems]
    if doc.problems and not doc.value:
        return
    known = palette | DEFAULTS | RIBBON_NAMES
    styles = doc.value.get('Styles')
    if styles is None:
        problems.append('%s: no "Styles" section' % path)
        return

    # a style may extend one of this file or, for an account, one of the application's
    inherited = set(Json(APP_STYLES).value.get('Styles', {})) if path != APP_STYLES else set()

    circular = set() # a circle is reported once, not once per style that walks into it

    def parent_of(style, seen):
        parent = styles.get(style, {}).get('extends')
        if not isinstance(parent, str):
            return
        if parent in seen:
            if parent not in circular:
                circular.add(parent)
                problems.append('%s: the style %s extends itself, in a circle' % (path, parent))
        elif parent in styles:
            parent_of(parent, seen | {parent})
        elif parent not in inherited:
            problems.append('%s: the style %s extends "%s", which nothing declares' % (path, style, parent))

    for style, body in styles.items():
        if not isinstance(body, dict):
            problems.append('%s: the style %s is no object' % (path, style))
            continue
        parent_of(style, {style})
        for key, value in body.items():
            if key == 'extends':
                continue
            where = '%s / %s' % (style, key)
            if key in COLOR_KEYS or key in RIBBON_KEYS or key in OUR_KEYS:
                if is_color_value(value):
                    continue
                refs = names_of(value)
                if not refs:
                    problems.append('%s: %s is no colour and no name of one' % (path, where))
                for ref in refs:
                    if ref not in known:
                        problems.append('%s: %s refers to "%s", which no palette carries' % (path, where, ref))
            elif key == 'Font':
                if value not in FONTS:
                    problems.append('%s: %s asks for the font "%s", which is not one of ours' % (path, where, value))
            elif key not in PARAM_KEYS:
                problems.append('%s: %s is a key no style knows; it is read by nobody' % (path, where))


def main(argv):
    palette_file = None
    if len(argv) > 1 and argv[0] == '--palette':
        palette_file, argv = Path(argv[1]), argv[2:]
    files = [Path(a) for a in argv] or [APP_THEME, APP_STYLES]

    problems = []
    palette = check_theme(palette_file, problems) if palette_file else set()
    for path in files:
        if not path.exists():
            problems.append('%s: no such file' % path)
        elif '"Styles"' in read(path):
            check_styles(path, palette, problems)
        else:
            palette |= check_theme(path, problems)

    for problem in problems:
        print(problem)
    if not RIBBON_NAMES:
        print('%s is not checked out, so the names of "Ribbon Colors" went unchecked' % THEME_CPP)
    print('%d file(s) checked, %d problem(s)' % (len(files), len(problems)))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
