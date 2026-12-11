"""Combine per-view case screenshots into a single grid image per (case, setup).

Input files are expected to be named ``<View>_<CaseID>_<Setup N>_<Stage>.png``
(e.g. ``Facial_0250881678_Setup 1_Initial.png``); CaseID may itself contain
underscores (``DentalCase_1507``).

The output is one PNG per (case, setup): a grid with one row per stage
(Initial on top, Final below) and one column per view (Facial, Right,
Bottom, Top by default), with a title, column headers and row labels.

All defaults are collected in the DEFAULTS block below — edit them in place
to run the script without any flags, or override any of them via CLI:

    python make_combined_screenshots.py
    python make_combined_screenshots.py --setup "Setup 3" --views Facial,Left,Top
    python make_combined_screenshots.py --setup all --cases 0250881678,DentalCase_1507
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

# ================================ DEFAULTS ===================================
# Edit these to change behavior without CLI flags.
#
# SCREENSHOTS_DIR may point anywhere, e.g.:
#   SCREENSHOTS_DIR = Path(r"C:\Users\Name\Desktop\test_case\screenshots")
# OUTPUT_DIR = None means "create OUTPUT_DIR_NAME next to the screenshots
# folder" (C:\...\test_case\combined_3_views in the example above); set an
# explicit Path to save anywhere else. CLI flags override both.

SCRIPT_DIR = Path(__file__).resolve().parent
SCREENSHOTS_DIR = Path(r"c:\Cases\AI_FinalPos\0\screenshots")
OUTPUT_DIR: Path | None = None
OUTPUT_DIR_NAME = "combined_3_views_all"  # used when OUTPUT_DIR is None

SETUP = "all"        # which setup to render; "all" = every setup found per case
VIEWS = ["Facial", "Bottom", "Top"]  # grid columns, left -> right "Right", 
ROWS = ["Initial", "Final"]                   # grid rows, top -> bottom
CASES: list[str] = []    # explicit case ids to render; empty = all cases found

SCALE = 0.5              # resize factor applied to source screenshots
TRIM = True              # auto-crop empty background around the model
TRIM_MARGIN = 30         # background margin kept after trim (px, source resolution)
HIDE_NAV_WIDGET = True   # paint over the FRONT/TOP navigation cube overlay
PAD = 14                 # spacing between tiles (px, output resolution)
BG_COLOR = "#eef0f5"     # canvas background (matches screenshot background)
TEXT_COLOR = "#3a3f4a"

# =============================================================================

KNOWN_VIEWS = ("Facial", "Left", "Right", "Top", "Bottom")
KNOWN_STAGES = ("Initial", "Final")

# Setup token inside a file name. The app builds it from the revision name with spaces
# replaced by '_' ("Setup_2"); older builds kept the space ("Setup 2"), both are accepted.
# Edit this if your revisions are named some other way; it must contain no capture groups.
SETUP_PATTERN = r"Setup[ _]?\d+"

FILENAME_RE = re.compile(
    rf"^({'|'.join(KNOWN_VIEWS)})_(.+)_({SETUP_PATTERN})_({'|'.join(KNOWN_STAGES)})\.png$"
)

# Bottom-right corner region (fractions of width/height) occupied by the
# navigation cube overlay; wiped with the background color when hiding it.
NAV_WIDGET_BOX_FRAC = (0.88, 0.82, 1.0, 1.0)
TRIM_THRESHOLD = 16  # min per-pixel diff from background to count as content


CaseIndex = dict[str, dict[str, dict[tuple[str, str], Path]]]


def normalize_setup(setup: str) -> str:
    """Setup token in its file-name form, so 'Setup 2' and 'Setup_2' compare equal."""
    return setup.replace(" ", "_")


def setup_sort_key(setup: str) -> tuple[int, str]:
    """Order setups by their trailing number when there is one, by name otherwise."""
    m = re.search(r"(\d+)\s*$", setup)
    return (int(m.group(1)) if m else 1 << 30, setup)


def scan_screenshots(screenshots_dir: Path) -> CaseIndex:
    """Return index[case_id][setup][(stage, view)] = path."""
    index: CaseIndex = {}
    skipped: list[str] = []
    for path in sorted(screenshots_dir.glob("*.png")):
        m = FILENAME_RE.match(path.name)
        if not m:
            skipped.append(path.name)
            continue
        view, case_id, setup, stage = m.groups()
        index.setdefault(case_id, {}).setdefault(normalize_setup(setup), {})[(stage, view)] = path
    if skipped:
        print(f"WARNING: {len(skipped)} png files did not match the name pattern "
              f"'<View>_<CaseID>_<Setup>_<Stage>.png', e.g. '{skipped[0]}'; "
              "check KNOWN_VIEWS / SETUP_PATTERN", file=sys.stderr)
    return index


def wipe_nav_widget(img: Image.Image) -> None:
    """Paint the navigation cube with the background color, in place.

    Skipped when model content flows into the widget region (checked via a
    thin band around the region): wiping there would cut a hole in the model,
    so the overlay is left as-is in that case.
    """
    w, h = img.size
    fx0, fy0, fx1, fy1 = NAV_WIDGET_BOX_FRAC
    box = (int(w * fx0), int(h * fy0), int(w * fx1), int(h * fy1))
    bg = img.getpixel((2, 2))

    pad = 8
    outer = (max(0, box[0] - pad), max(0, box[1] - pad),
             min(w, box[2] + pad), min(h, box[3] + pad))
    region = img.crop(outer)
    diff = ImageChops.difference(
        region, Image.new("RGB", region.size, bg)).convert("L")
    mask = diff.point(lambda v: 255 if v > TRIM_THRESHOLD else 0)
    # Zero the widget box interior; any content left in the surrounding band
    # means the model reaches into this corner.
    ImageDraw.Draw(mask).rectangle(
        (box[0] - outer[0], box[1] - outer[1],
         box[2] - outer[0], box[3] - outer[1]), fill=0)
    if mask.getbbox() is None:
        ImageDraw.Draw(img).rectangle(box, fill=bg)


def content_bbox(img: Image.Image) -> tuple[int, int, int, int] | None:
    """Bounding box of non-background pixels."""
    bg = img.getpixel((2, 2))
    diff = ImageChops.difference(img, Image.new("RGB", img.size, bg)).convert("L")
    mask = diff.point(lambda v: 255 if v > TRIM_THRESHOLD else 0)
    return mask.getbbox()


def load_font(size: int) -> ImageFont.ImageFont:
    for name in ("arial.ttf", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def make_placeholder(size: tuple[int, int], font: ImageFont.ImageFont) -> Image.Image:
    tile = Image.new("RGB", size, "#d8dade")
    draw = ImageDraw.Draw(tile)
    draw.text((size[0] // 2, size[1] // 2), "missing", font=font,
              fill="#8a8f99", anchor="mm")
    return tile


def rotated_label(text: str, font: ImageFont.ImageFont, color: str) -> Image.Image:
    """Render text and rotate it 90 degrees CCW (for row labels)."""
    tmp = Image.new("RGBA", (2, 2))
    l, t, r, b = ImageDraw.Draw(tmp).textbbox((0, 0), text, font=font)
    label = Image.new("RGBA", (r - l + 8, b - t + 8), (0, 0, 0, 0))
    ImageDraw.Draw(label).text((4 - l, 4 - t), text, font=font, fill=color)
    return label.rotate(90, expand=True)


def build_case_image(
    files: dict[tuple[str, str], Path],
    title: str,
    views: list[str],
    rows: list[str],
    scale: float,
    trim: bool,
    trim_margin: int,
    hide_nav_widget: bool,
    pad: int,
    bg_color: str,
    text_color: str,
) -> Image.Image:
    # Load source images once.
    images: dict[tuple[str, str], Image.Image] = {}
    for key, path in files.items():
        if key[1] in views and key[0] in rows:
            img = Image.open(path).convert("RGB")
            if hide_nav_widget:
                wipe_nav_widget(img)
            images[key] = img

    # Per-view crop box: union over all rows of that view, so Initial/Final
    # of the same view get an identical crop and stay visually comparable.
    crop_boxes: dict[str, tuple[int, int, int, int] | None] = {}
    for view in views:
        boxes = []
        for row in rows:
            img = images.get((row, view))
            if img is None:
                continue
            if trim:
                bb = content_bbox(img)
                if bb:
                    boxes.append(bb)
            else:
                boxes.append((0, 0, *img.size))
        if boxes:
            x0 = min(b[0] for b in boxes) - trim_margin
            y0 = min(b[1] for b in boxes) - trim_margin
            x1 = max(b[2] for b in boxes) + trim_margin
            y1 = max(b[3] for b in boxes) + trim_margin
            w, h = next(img.size for (r, v), img in images.items() if v == view)
            crop_boxes[view] = (max(0, x0), max(0, y0), min(w, x1), min(h, y1))
        else:
            crop_boxes[view] = None  # view entirely missing

    # Tile sizes after crop + scale.
    fallback_size = (int(1856 * scale), int(1309 * scale))
    col_w: dict[str, int] = {}
    col_h: dict[str, int] = {}
    for view in views:
        box = crop_boxes[view]
        if box:
            col_w[view] = max(1, int((box[2] - box[0]) * scale))
            col_h[view] = max(1, int((box[3] - box[1]) * scale))
        else:
            col_w[view], col_h[view] = fallback_size
    row_h = max(col_h.values())

    grid_w = sum(col_w.values()) + pad * (len(views) + 1)
    title_font = load_font(max(20, grid_w // 55))
    header_font = load_font(max(16, grid_w // 70))
    title_h = int(title_font.size * 2.0)
    header_h = int(header_font.size * 1.8)
    left_w = int(header_font.size * 1.8)

    canvas_w = left_w + grid_w
    canvas_h = title_h + header_h + len(rows) * (row_h + pad) + pad
    canvas = Image.new("RGB", (canvas_w, canvas_h), bg_color)
    draw = ImageDraw.Draw(canvas)

    draw.text((canvas_w // 2, title_h // 2), title, font=title_font,
              fill=text_color, anchor="mm")

    # Column headers.
    x = left_w + pad
    col_x: dict[str, int] = {}
    for view in views:
        col_x[view] = x
        draw.text((x + col_w[view] // 2, title_h + header_h // 2), view,
                  font=header_font, fill=text_color, anchor="mm")
        x += col_w[view] + pad

    # Rows: label + tiles.
    y = title_h + header_h + pad
    for row in rows:
        label = rotated_label(row, header_font, text_color)
        label_pos = ((left_w - label.width) // 2, y + (row_h - label.height) // 2)
        canvas.paste(label, label_pos, label)
        for view in views:
            img = images.get((row, view))
            if img is None:
                tile = make_placeholder((col_w[view], col_h[view]), header_font)
            else:
                box = crop_boxes[view]
                if box:
                    img = img.crop(box)
                tile = img.resize((col_w[view], col_h[view]), Image.LANCZOS)
            canvas.paste(tile, (col_x[view], y + (row_h - tile.height) // 2))
        y += row_h + pad

    return canvas


def parse_args() -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--screenshots-dir", type=Path, default=SCREENSHOTS_DIR,
                   help="input folder; absolute or relative to the current "
                        "working directory (default: %(default)s)")
    p.add_argument("--output-dir", type=Path, default=OUTPUT_DIR,
                   help="output folder, created if missing (default: "
                        f"'{OUTPUT_DIR_NAME}' next to the screenshots folder)")
    p.add_argument("--setup", default=SETUP,
                   help='setup to render, e.g. "Setup 1"; "all" renders every setup '
                        "(default: %(default)s)")
    p.add_argument("--views", default=",".join(VIEWS),
                   help="comma-separated column views, order matters; known: "
                        f"{', '.join(KNOWN_VIEWS)} (default: %(default)s)")
    p.add_argument("--rows", default=",".join(ROWS),
                   help="comma-separated row stages, order matters; known: "
                        f"{', '.join(KNOWN_STAGES)} (default: %(default)s)")
    p.add_argument("--cases", default=",".join(CASES),
                   help="comma-separated case ids to render (default: all)")
    p.add_argument("--scale", type=float, default=SCALE)
    p.add_argument("--trim", action=argparse.BooleanOptionalAction, default=TRIM,
                   help="auto-crop background around the model")
    p.add_argument("--trim-margin", type=int, default=TRIM_MARGIN)
    p.add_argument("--hide-nav-widget", action=argparse.BooleanOptionalAction,
                   default=HIDE_NAV_WIDGET,
                   help="hide the FRONT/TOP navigation cube overlay")
    p.add_argument("--pad", type=int, default=PAD)
    p.add_argument("--bg", default=BG_COLOR)
    return p.parse_args()


def main() -> int:
    args = parse_args()
    args.screenshots_dir = args.screenshots_dir.expanduser().resolve()
    if args.output_dir is None:
        args.output_dir = args.screenshots_dir.parent / OUTPUT_DIR_NAME
    args.output_dir = args.output_dir.expanduser().resolve()
    print(f"screenshots: {args.screenshots_dir}")
    print(f"output:      {args.output_dir}")

    views = [v.strip() for v in args.views.split(",") if v.strip()]
    rows = [r.strip() for r in args.rows.split(",") if r.strip()]
    wanted_cases = [c.strip() for c in args.cases.split(",") if c.strip()]

    bad = ([v for v in views if v not in KNOWN_VIEWS]
           + [r for r in rows if r not in KNOWN_STAGES])
    if bad:
        print(f"ERROR: unknown views/rows: {bad}", file=sys.stderr)
        return 1
    if not args.screenshots_dir.is_dir():
        print(f"ERROR: screenshots dir not found: {args.screenshots_dir}",
              file=sys.stderr)
        return 1

    index = scan_screenshots(args.screenshots_dir)
    if not index:
        print("ERROR: no matching screenshots found", file=sys.stderr)
        return 1

    case_ids = sorted(index)
    if wanted_cases:
        missing = [c for c in wanted_cases if c not in index]
        if missing:
            print(f"WARNING: cases not found: {missing}", file=sys.stderr)
        case_ids = [c for c in wanted_cases if c in index]

    args.output_dir.mkdir(parents=True, exist_ok=True)

    n_done = 0
    n_missing_tiles = 0
    for case_id in case_ids:
        setups = sorted(index[case_id], key=setup_sort_key) \
            if args.setup == "all" else [normalize_setup(args.setup)]
        for setup in setups:
            files = index[case_id].get(setup)
            if not files:
                print(f"WARNING: {case_id}: no files for '{setup}', skipping "
                      f"(available: {', '.join(sorted(index[case_id])) or 'none'})",
                      file=sys.stderr)
                continue
            expected = {(r, v) for r in rows for v in views}
            missing = sorted(expected - set(files))
            if missing:
                n_missing_tiles += len(missing)
                print(f"WARNING: {case_id} / {setup}: missing tiles {missing}",
                      file=sys.stderr)
            combined = build_case_image(
                files, title=f"{case_id} — {setup.replace('_', ' ')}", views=views, rows=rows,
                scale=args.scale, trim=args.trim, trim_margin=args.trim_margin,
                hide_nav_widget=args.hide_nav_widget, pad=args.pad,
                bg_color=args.bg, text_color=TEXT_COLOR,
            )
            out_path = args.output_dir / f"{case_id}__{setup.replace(' ', '_')}.png"
            combined.save(out_path)
            n_done += 1
            size = f"{combined.width}x{combined.height}"
            print(f"[{n_done}] {out_path.name}  ({size})")

    note = (f" ({n_missing_tiles} missing tiles rendered as placeholders)"
            if n_missing_tiles else "")
    print(f"\nDone: {n_done} combined images -> {args.output_dir}{note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
