"""Renumber teeth in a SmileInspector case archive (`case_*.zip`).

Usage:
    python renumber_teeth.py <case.zip> 25:24 [15:14 ...] [-o out.zip] [--in-place]
    python renumber_teeth.py <case.zip> --list

Rewrites the scene JSON (tooth ids of Crown / Tooth / CTTooth nodes, their names and
keys, tooth chart, stage restrictions, IPR pairs, per-tooth containers) and renames the
matching model files inside the archive, so the result loads as a normal case.

Mappings are applied simultaneously: `24:25 25:24` swaps two teeth, `25:24` moves a
tooth onto a free number. Moving a tooth onto a free number also swaps the tooth-chart
and stage-restriction entries of the two numbers, so the vacated number ends up with the
state the free number had (typically `NotExist`).

Product-wide ranges (`Product.upperRange` / `lowerRange`) list all 32 FDI positions
regardless of the case content and are left untouched.

`--skip-ct` renumbers only the scan teeth and leaves CT teeth (`CTTooth`) as they are,
for cases where the CT segmentation is numbered correctly and the scan is not.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import posixpath
import shutil
import sys
import tempfile
import zipfile
from typing import Any, Iterator, NamedTuple, Optional

SCENE_JSON = "Root.json"

# MeshLib composeKey(): "<childIndex>_" + first 12 chars of the name, prohibited chars replaced
MAX_KEY_NAME_LEN = 12
PROHIBITED_CHARS = frozenset('?*/\\"<>:|')

# node class name (last element of "Type") -> name template of the node
TOOTH_NODE_NAMES = {
    "Crown": "Crown {fdi}",
    "Tooth": "{fdi}",
    "CTTooth": "CTTooth_{fdi}",
}
TOOTH_GROUP_NAMES = {"Crown": "Crowns", "Tooth": "Teeth", "CTTooth": "CTTeeth"}
CT_TOOTH_CLASS = "CTTooth"

# DentalContainer fields: arrays of [toothFdi, value] pairs
ID_KEYED_CONTAINERS = frozenset({
    "TeethArea", "TeethAreaIds",                    # JawScan
    "Statuses", "Data",                             # ToothChart
    "StageRestrictions", "TreatmentRestrictions",   # JawPair
    "ToothMiddleOffsetsLingual", "ToothMiddleOffsetsBuccal",
    "InterproximalOffsetsLingual", "InterproximalOffsetsBuccal",  # ScallopedTrimlineParams
    "TeethFaces", "AttachmentsFaces",               # PrintableModel
})
SCALAR_ID_FIELDS = frozenset({"ToothID", "Tid", "NextTid"})
ID_LIST_FIELDS = frozenset({"Fdis"})
FULL_RANGE_FIELDS = frozenset({"upperRange", "lowerRange"})

UPPER_QUADRANTS = (1, 2)


# --- FDI arithmetic, ports of ToothId.cpp indexToFdi() / fdiToIndex() ---

def fdi_to_index(fdi: int) -> int:
    layer, plain = divmod(fdi, 100)
    quadrant, position = divmod(plain, 10)
    return position + ((quadrant - 1) << 3) + (quadrant & 1) * (9 - (position << 1)) - 1 + (layer << 5)


def index_to_fdi(index: int) -> int:
    tooth_index = index & 31
    layer = index >> 5
    quadrant = tooth_index >> 3
    position = tooth_index & 7
    return 18 + quadrant * 10 - position - (quadrant & 1) * (7 - (position << 1)) + layer * 100


def is_valid_fdi(value: Any) -> bool:
    if not isinstance(value, int) or isinstance(value, bool) or value <= 0:
        return False
    layer, plain = divmod(value, 100)
    quadrant, position = divmod(plain, 10)
    if not (1 <= quadrant <= 4 and 1 <= position <= 8):
        return False
    return index_to_fdi(fdi_to_index(value)) == value


def is_upper(fdi: int) -> bool:
    return (fdi % 100) // 10 in UPPER_QUADRANTS


def jaw_of(fdi: int) -> str:
    return "Upper" if is_upper(fdi) else "Lower"


def layer_of(fdi: int) -> int:
    return fdi // 100


def compose_key(name: str, index: int) -> str:
    safe = "".join("_" if character in PROHIBITED_CHARS or ord(character) < 32 else character
                   for character in name)
    return f"{index}_{safe[:MAX_KEY_NAME_LEN]}"


# --- scene tree ---

class SceneNode(NamedTuple):
    data: dict
    folder: str        # archive folder holding this node's model file
    child_index: Optional[int]
    class_name: str    # last element of "Type", e.g. "Crown" / "Jaw" / "JawScan"


def node_key(data: dict) -> str:
    key = data.get("Key")
    return key if isinstance(key, str) else str(data.get("Name", ""))


def node_class(data: dict) -> str:
    types = data.get("Type")
    return types[-1] if isinstance(types, list) and types and isinstance(types[-1], str) else ""


def iter_scene_nodes(root: dict, folder: str = "", child_index: Optional[int] = None) -> Iterator[SceneNode]:
    yield SceneNode(root, folder, child_index, node_class(root))
    children = root.get("Children")
    if not isinstance(children, dict):
        return
    children_folder = posixpath.join(folder, node_key(root)) if folder else node_key(root)
    for index in sorted(children, key=int):
        child = children[index]
        if isinstance(child, dict):
            yield from iter_scene_nodes(child, children_folder, int(index))


def node_path(node: SceneNode) -> str:
    return posixpath.join(node.folder, node_key(node.data)) if node.folder else node_key(node.data)


def enclosing_jaw(nodes: list[SceneNode], node: SceneNode) -> Optional[SceneNode]:
    path = node_path(node)
    for candidate in nodes:
        if candidate.class_name == "Jaw" and path.startswith(node_path(candidate) + "/"):
            return candidate
    return None


# --- inventory ---

class ToothEntry(NamedTuple):
    fdi: int
    class_name: str
    jaw_type: str
    path: str


def collect_teeth(nodes: list[SceneNode], tooth_classes: frozenset[str]) -> list[ToothEntry]:
    entries = []
    for node in nodes:
        if node.class_name not in tooth_classes:
            continue
        fdi = node.data.get("ToothID")
        if not is_valid_fdi(fdi):
            print(f"warning: {node_path(node)} has no valid ToothID ({fdi!r}), skipped", file=sys.stderr)
            continue
        jaw = enclosing_jaw(nodes, node)
        jaw_type = str(jaw.data.get("JawType", "")) if jaw else ""
        entries.append(ToothEntry(fdi, node.class_name, jaw_type, node_path(node)))
    return entries


def tooth_chart_statuses(nodes: list[SceneNode]) -> dict[int, str]:
    statuses: dict[int, str] = {}
    for node in nodes:
        chart = node.data.get("ToothChart")
        if not isinstance(chart, dict):
            continue
        for pair in chart.get("Statuses") or []:
            if isinstance(pair, list) and len(pair) == 2 and is_valid_fdi(pair[0]):
                statuses[pair[0]] = pair[1]
    return statuses


def print_inventory(nodes: list[SceneNode], entries: list[ToothEntry]) -> None:
    statuses = tooth_chart_statuses(nodes)
    for jaw in [node for node in nodes if node.class_name == "Jaw"]:
        jaw_type = str(jaw.data.get("JawType", ""))
        print(f"{node_path(jaw)}  (JawType={jaw_type})")
        for class_name in TOOTH_NODE_NAMES:
            present = sorted({entry.fdi for entry in entries
                              if entry.class_name == class_name and entry.jaw_type == jaw_type},
                             key=fdi_to_index)
            if present:
                print(f"  {TOOTH_GROUP_NAMES[class_name]:10} {' '.join(str(fdi) for fdi in present)}")
    existing = sorted((fdi for fdi, status in statuses.items() if status == "Exist"), key=fdi_to_index)
    print(f"tooth chart Exist: {' '.join(str(fdi) for fdi in existing)}")
    other = sorted((fdi for fdi, status in statuses.items() if status != "Exist"), key=fdi_to_index)
    print("tooth chart other: " + ", ".join(f"{fdi}={statuses[fdi]}" for fdi in other))


# --- mapping ---

def parse_mapping(specs: list[str]) -> dict[int, int]:
    mapping: dict[int, int] = {}
    for spec in specs:
        for separator in (":", "=", "->"):
            if separator in spec:
                source_text, _, target_text = spec.partition(separator)
                break
        else:
            raise SystemExit(f"bad mapping {spec!r}, expected <from>:<to>")
        try:
            source, target = int(source_text), int(target_text)
        except ValueError:
            raise SystemExit(f"bad mapping {spec!r}, expected integer FDI numbers")
        for fdi in (source, target):
            if not is_valid_fdi(fdi):
                raise SystemExit(f"{fdi} is not a valid FDI number")
        if source == target:
            raise SystemExit(f"mapping {spec!r} does nothing")
        if source in mapping:
            raise SystemExit(f"tooth {source} is mapped twice")
        if jaw_of(source) != jaw_of(target):
            raise SystemExit(f"cannot move tooth {source} to {target}: different jaws")
        if layer_of(source) != layer_of(target):
            raise SystemExit(f"cannot move tooth {source} to {target}: different tooth layers")
        mapping[source] = target
    if not mapping:
        raise SystemExit("no mappings given")
    targets = list(mapping.values())
    if len(set(targets)) != len(targets):
        raise SystemExit("two teeth are mapped onto the same number")
    return mapping


def complete_permutation(mapping: dict[int, int]) -> dict[int, int]:
    """Extend the requested mapping to a bijection, so containers holding an entry per FDI
    position (tooth chart, stage restrictions) stay conflict-free: a number whose data is
    overwritten hands that data over to a number that was vacated."""
    sources, targets = set(mapping), set(mapping.values())
    displaced = sorted(targets - sources, key=fdi_to_index)
    vacated = sorted(sources - targets, key=fdi_to_index)
    permutation = dict(mapping)
    for overwritten, freed in zip(displaced, vacated):
        permutation[overwritten] = freed
    return permutation


def validate_mapping(mapping: dict[int, int], entries: list[ToothEntry], statuses: dict[int, str],
                     allow_missing: bool) -> None:
    present = {entry.fdi for entry in entries}
    for source, target in sorted(mapping.items(), key=lambda item: fdi_to_index(item[0])):
        if source not in present:
            message = f"case has no tooth {source}"
            if not allow_missing:
                raise SystemExit(f"error: {message} (pass --allow-missing to renumber anyway)")
            print(f"warning: {message}", file=sys.stderr)
        if target in present and target not in mapping:
            raise SystemExit(f"error: tooth {target} already exists; map it away in the same run to swap")
        if target not in mapping and statuses.get(target) == "Exist":
            print(f"warning: tooth chart marks {target} as Exist while no tooth node uses it",
                  file=sys.stderr)
        for entry in entries:
            if entry.fdi == source and entry.jaw_type and entry.jaw_type != jaw_of(source):
                print(f"warning: {entry.path} sits in the {entry.jaw_type} jaw but is numbered {source}",
                      file=sys.stderr)


# --- rewriting the scene ---

def remap_scalar_ids(value: Any, permutation: dict[int, int], stats: dict[str, int],
                     skipped_classes: frozenset[str]) -> None:
    if isinstance(value, dict):
        if node_class(value) in skipped_classes:
            return
        for field, item in value.items():
            if field in SCALAR_ID_FIELDS and is_valid_fdi(item) and item in permutation:
                value[field] = permutation[item]
                stats[field] = stats.get(field, 0) + 1
            elif field in ID_LIST_FIELDS and isinstance(item, list):
                for position, fdi in enumerate(item):
                    if is_valid_fdi(fdi) and fdi in permutation:
                        item[position] = permutation[fdi]
                        stats[field] = stats.get(field, 0) + 1
            elif field in ID_KEYED_CONTAINERS and is_id_keyed_container(item):
                for pair in item:
                    if pair[0] in permutation:
                        pair[0] = permutation[pair[0]]
                        stats[field] = stats.get(field, 0) + 1
                item.sort(key=lambda pair: fdi_to_index(pair[0]))  # the app writes these in tooth index order
            elif field not in FULL_RANGE_FIELDS:
                remap_scalar_ids(item, permutation, stats, skipped_classes)
    elif isinstance(value, list):
        for item in value:
            remap_scalar_ids(item, permutation, stats, skipped_classes)


def is_id_keyed_container(value: Any) -> bool:
    if not isinstance(value, list) or not value:
        return False
    if not all(isinstance(pair, list) and len(pair) == 2 and is_valid_fdi(pair[0]) for pair in value):
        return False
    ids = [pair[0] for pair in value]
    return len(set(ids)) == len(ids)


def rename_tooth_node(node: SceneNode, old_fdi: int, new_fdi: int) -> None:
    name = node.data.get("Name")
    template = TOOTH_NODE_NAMES[node.class_name]
    if isinstance(name, str) and str(old_fdi) in name:
        head, separator, tail = name.rpartition(str(old_fdi))
        new_name = head + str(new_fdi) + tail if separator else name
    else:
        new_name = template.format(fdi=new_fdi)
        print(f"warning: {node_path(node)} name {name!r} does not contain {old_fdi}, "
              f"renamed to {new_name!r}", file=sys.stderr)
    node.data["Name"] = new_name
    if node.child_index is not None:
        node.data["Key"] = compose_key(new_name, node.child_index)


def check_arch_order(nodes: list[SceneNode]) -> None:
    """A group keeps its children in tooth-index order; renumbering onto a distant free number
    breaks that until the app saves the case again."""
    groups = {"Crowns", "Teeth", "CTTeeth"}
    for node in nodes:
        if node.class_name not in groups:
            continue
        children = node.data.get("Children")
        if not isinstance(children, dict):
            continue
        ids = [children[index].get("ToothID") for index in sorted(children, key=int)]
        indices = [fdi_to_index(fdi) for fdi in ids if is_valid_fdi(fdi)]
        if indices != sorted(indices):
            print(f"warning: {node_path(node)} children are no longer in arch order "
                  f"({' '.join(str(fdi) for fdi in ids)})", file=sys.stderr)


def collect_renames(nodes: list[SceneNode], old_paths: dict[int, str]) -> dict[str, str]:
    renames = {}
    for node in nodes:
        old_path = old_paths[id(node.data)]
        new_path = node_path(node)
        if old_path != new_path:
            renames[old_path] = new_path
    return renames


def rewrite_scene(scene: dict, nodes: list[SceneNode], permutation: dict[int, int],
                  mapping: dict[int, int], tooth_classes: frozenset[str]
                  ) -> tuple[dict[str, str], dict[str, int], list[str]]:
    old_paths = {id(node.data): node_path(node) for node in nodes}
    linked = [node_path(node) for node in nodes
              if node.class_name in tooth_classes
              and node.data.get("ToothID") in mapping
              and isinstance(node.data.get("Link"), str) and node.data["Link"]]

    for node in nodes:
        if node.class_name in tooth_classes:
            old_fdi = node.data.get("ToothID")
            if is_valid_fdi(old_fdi) and old_fdi in mapping:
                rename_tooth_node(node, old_fdi, mapping[old_fdi])

    stats: dict[str, int] = {}
    remap_scalar_ids(scene, permutation, stats, frozenset(TOOTH_NODE_NAMES) - tooth_classes)
    check_arch_order(nodes)
    return collect_renames(nodes, old_paths), stats, linked


def find_unhandled_id_fields(scene: dict, affected: set[int]) -> list[str]:
    """Report fields that look like they hold tooth ids but are not in the known field lists,
    so an unsupported case format is never renumbered half-way in silence."""
    unhandled = []
    known = SCALAR_ID_FIELDS | ID_LIST_FIELDS | ID_KEYED_CONTAINERS | FULL_RANGE_FIELDS

    def walk(value: Any, path: str) -> None:
        if isinstance(value, dict):
            for field, item in value.items():
                if field in known:
                    continue
                lowered = field.lower()
                tooth_ish = "tooth" in lowered or "tid" in lowered or "fdi" in lowered
                if tooth_ish and is_valid_fdi(item) and item in affected:
                    unhandled.append(f"{path}.{field} = {item}")
                elif is_id_keyed_container(item) and any(pair[0] in affected for pair in item):
                    unhandled.append(f"{path}.{field} (looks like a per-tooth container)")
                else:
                    walk(item, f"{path}.{field}")
        elif isinstance(value, list):
            for index, item in enumerate(value):
                walk(item, f"{path}[{index}]")

    walk(scene, "$")
    return unhandled


# --- archive I/O ---

def find_scene_entry(archive: zipfile.ZipFile) -> str:
    names = archive.namelist()
    if SCENE_JSON in names:
        return SCENE_JSON
    candidates = [name for name in names if "/" not in name.strip("/") and name.lower().endswith(".json")]
    if len(candidates) == 1:
        return candidates[0]
    raise SystemExit(f"cannot find the scene json in the archive (expected {SCENE_JSON})")


def rename_entry(name: str, renames: list[tuple[str, str]]) -> str:
    for old_path, new_path in renames:
        if name == old_path:
            return new_path
        if name.startswith(old_path + "/"):
            return new_path + name[len(old_path):]
        tail = name[len(old_path):]
        if name.startswith(old_path) and tail.startswith(".") and "/" not in tail:
            return new_path + tail
    return name


def check_model_files(archive: zipfile.ZipFile, renames: dict[str, str], linked: list[str]) -> None:
    names = set(archive.namelist())
    for old_path in sorted(renames):
        if old_path in linked:
            continue
        matching = [name for name in names
                    if name == old_path or name.startswith(old_path + "/")
                    or (name.startswith(old_path) and name[len(old_path):].startswith(".")
                        and "/" not in name[len(old_path):])]
        if not matching:
            print(f"warning: no archive entry for {old_path}", file=sys.stderr)


def assert_finite(value: Any, path: str = "$") -> None:
    if isinstance(value, float) and not math.isfinite(value):
        raise SystemExit(f"error: {path} holds a non-finite number ({value}), refusing to rewrite the json")
    if isinstance(value, dict):
        for field, item in value.items():
            assert_finite(item, f"{path}.{field}")
    elif isinstance(value, list):
        for index, item in enumerate(value):
            assert_finite(item, f"{path}[{index}]")


def dump_scene(scene: dict) -> bytes:
    return json.dumps(scene, indent="\t", separators=(",", " : "), ensure_ascii=False).encode("utf-8")


def write_archive(source_path: str, out_path: str, scene_entry: str, scene_bytes: bytes,
                  renames: dict[str, str]) -> None:
    ordered = sorted(renames.items(), key=lambda item: len(item[0]), reverse=True)
    with zipfile.ZipFile(source_path) as archive_in, \
            zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as archive_out:
        for info in archive_in.infolist():
            data = scene_bytes if info.filename == scene_entry else archive_in.read(info)
            target = zipfile.ZipInfo(rename_entry(info.filename, ordered), date_time=info.date_time)
            target.compress_type = info.compress_type
            target.external_attr = info.external_attr
            target.internal_attr = info.internal_attr
            target.create_system = info.create_system
            archive_out.writestr(target, data)


def verify_archive(path: str, mapping: dict[int, int], tooth_classes: frozenset[str]) -> None:
    vanished = set(mapping) - set(mapping.values())
    with zipfile.ZipFile(path) as archive:
        scene_entry = find_scene_entry(archive)
        scene = json.loads(archive.read(scene_entry).decode("utf-8"))
        nodes = list(iter_scene_nodes(scene))
        names = set(archive.namelist())
        for node in nodes:
            if node.class_name not in tooth_classes:
                continue
            if node.data.get("ToothID") in vanished:
                raise SystemExit(f"error: {node_path(node)} still carries a renumbered id")
            if isinstance(node.data.get("Link"), str) and node.data["Link"]:
                continue
            path_in_archive = node_path(node)
            if not any(name.startswith(path_in_archive + ".") for name in names):
                raise SystemExit(f"error: no model file for {path_in_archive} in the result")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("case", help="case archive (zip) to read")
    parser.add_argument("mappings", nargs="*", metavar="FROM:TO", help="tooth renumbering, e.g. 25:24")
    parser.add_argument("-o", "--out", help="output archive (default: <case>_renumbered.zip)")
    parser.add_argument("--in-place", action="store_true", help="overwrite the input archive")
    parser.add_argument("--list", action="store_true", help="print the tooth numbering and exit")
    parser.add_argument("--dry-run", action="store_true", help="print the plan without writing anything")
    parser.add_argument("--allow-missing", action="store_true",
                        help="renumber even if the source tooth is absent from the case")
    parser.add_argument("--skip-ct", action="store_true",
                        help="leave CT teeth (CTTooth nodes) with their current numbers")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    if args.in_place and args.out:
        raise SystemExit("--in-place and --out are mutually exclusive")
    all_tooth_classes = frozenset(TOOTH_NODE_NAMES)
    tooth_classes = all_tooth_classes - {CT_TOOTH_CLASS} if args.skip_ct else all_tooth_classes

    with zipfile.ZipFile(args.case) as archive:
        scene_entry = find_scene_entry(archive)
        scene = json.loads(archive.read(scene_entry).decode("utf-8"))
        nodes = list(iter_scene_nodes(scene))

        if args.list:
            print_inventory(nodes, collect_teeth(nodes, all_tooth_classes))
            return 0

        entries = collect_teeth(nodes, tooth_classes)
        mapping = parse_mapping(args.mappings)
        validate_mapping(mapping, entries, tooth_chart_statuses(nodes), args.allow_missing)
        permutation = complete_permutation(mapping)
        renames, stats, linked = rewrite_scene(scene, nodes, permutation, mapping, tooth_classes)
        check_model_files(archive, renames, linked)

    print("renumbering: " + ", ".join(f"{source}->{target}"
                                      for source, target in sorted(mapping.items(),
                                                                   key=lambda item: fdi_to_index(item[0]))))
    extra = {source: target for source, target in permutation.items() if source not in mapping}
    if extra:
        print("chart/restriction slots swapped: " + ", ".join(f"{source}->{target}"
                                                              for source, target in sorted(extra.items())))
    print("json fields updated: " + ", ".join(f"{field} x{count}" for field, count in sorted(stats.items())))
    for old_path, new_path in sorted(renames.items()):
        print(f"rename: {old_path} -> {new_path}")

    for place in find_unhandled_id_fields(scene, set(permutation)):
        print(f"warning: unhandled field that looks tooth-numbered: {place}", file=sys.stderr)

    if args.dry_run:
        print("dry run, nothing written")
        return 0

    assert_finite(scene)
    scene_bytes = dump_scene(scene)
    if args.in_place:
        handle, temporary = tempfile.mkstemp(suffix=".zip", dir=os.path.dirname(os.path.abspath(args.case)))
        os.close(handle)
        write_archive(args.case, temporary, scene_entry, scene_bytes, renames)
        verify_archive(temporary, mapping, tooth_classes)
        shutil.move(temporary, args.case)
        out_path = args.case
    else:
        out_path = args.out or f"{os.path.splitext(args.case)[0]}_renumbered.zip"
        write_archive(args.case, out_path, scene_entry, scene_bytes, renames)
        verify_archive(out_path, mapping, tooth_classes)
    print(f"written: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
