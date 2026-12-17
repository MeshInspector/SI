#!/usr/bin/env python3

"""
Packs the ribbon icons of an application into resource/icons-<application>.zip, which MR::RibbonIcons reads on
start. Every build of ours packs through it: si_pack_icons in CMakeLists.txt (wasm, Linux, mac) and
source/PackIconsWithApp.targets (Windows), so what goes into the zip is decided here once.

Usage:
    python scripts/pack_si_icons.py <output zip> <resource dir>...

An icon is a .png or an .svg in a size folder of an icon folder, e.g. "icons/X1/Open Case.svg", and comes in one
format in all its sizes: one directory holding an icon as both is an error, since RibbonIcons would draw the one or
the other depending on the UI scale. The resource directories are taken in order, and an icon of a later one replaces
the icon of the same name of an earlier one in all its sizes, whatever the format of either: the viewer draws its own
icons over the application's.
"""

import pathlib
import sys
import zipfile

ICON_FOLDERS = ('icons', 'object_icons', 'independent_icons', 'logos')
FORMATS = ('.png', '.svg')


def collect(resource_dir):
    """The icons of one resource directory by icon folder and name, each a list of (zip entry, file) in all its sizes,
    and the icons it has in both formats."""
    icons = {}
    for folder in ICON_FOLDERS:
        for file in sorted((resource_dir / folder).rglob('*')):
            if file.is_file() and file.suffix.lower() in FORMATS:
                icons.setdefault((folder, file.stem), []).append((file.relative_to(resource_dir).as_posix(), file))
    mixed = [
        f'{resource_dir}: ' + ', '.join(entry for entry, _ in sizes)
        for sizes in icons.values()
        if len({file.suffix.lower() for _, file in sizes}) > 1]
    return icons, mixed


def main():
    if len(sys.argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2

    zip_path = pathlib.Path(sys.argv[1])
    icons = {}
    mixed = []
    seen = set()
    for resource_dir in map(pathlib.Path, sys.argv[2:]):
        # an application whose own resources are SmileInspectorApp's is given them twice
        if resource_dir.resolve() in seen:
            continue
        seen.add(resource_dir.resolve())
        own, own_mixed = collect(resource_dir)
        icons.update(own)
        mixed += own_mixed

    if mixed:
        print('error: an icon both as .png and as .svg, keep one format in all sizes:', *mixed, sep='\n    ',
              file=sys.stderr)
        return 1

    files = sorted(entry for sizes in icons.values() for entry in sizes)
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    # PNG is already compressed: storing it makes both packing and loading cheaper; SVG text is deflated
    with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_STORED) as z:
        for entry, file in files:
            z.write(file, entry, zipfile.ZIP_DEFLATED if file.suffix.lower() == '.svg' else None)
    print(f'{zip_path}: {len(files)} icons')
    return 0


if __name__ == '__main__':
    sys.exit(main())
