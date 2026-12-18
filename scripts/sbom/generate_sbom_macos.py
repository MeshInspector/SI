#!/usr/bin/env python3
"""Generate an SPDX 2.3 SBOM for the macOS bundle of SmileInspector.

The document is read off the bundle: every Mach-O file in it is traced to where it was built - our build,
MeshLib's thirdparty build, or a Homebrew keg - by its LC_UUID, which dylibbundler and install_name_tool leave
as it was. What the bundle cannot show - headers and static libraries compiled in - comes from sources.json.
Inputs and output are in scripts/sbom/README.md.
"""
import argparse
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

from sbom_common import (MESHLIB, MESHLIB_ROOT, REPO_ROOT, ROOT, file_entry, git, in_tree_package, load_sources,
                         meshlib_generator, relationship, root_license, root_package, write_document)

BUILD_DIRS = ["build", "thirdparty/MeshLib/lib", "lib"]  # the search paths of dylibbundler in distribution_apple.sh
REQUIREMENTS = [REPO_ROOT / MESHLIB / "requirements" / "macos.txt", REPO_ROOT / "requirements" / "macos.txt"]
LC_UUID = 0x1B


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--app", required=True, type=Path, help="the bundle, SmileInspector.app")
    ap.add_argument("--version", required=True, help="SmileInspector version")
    ap.add_argument("--output", required=True, type=Path)
    return ap.parse_args()


def warn(message):
    # A GitHub annotation: the step runs on the way to a release, which an SBOM that is not exact should not stop.
    print(f"::warning::SBOM: {message}")


def macho_uuids(path):
    """The LC_UUIDs of a Mach-O file, one per architecture; None when the file is not Mach-O."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 32:
        return None
    magic = struct.unpack(">I", data[:4])[0]
    if magic in (0xCAFEBABE, 0xCAFEBABF):  # fat: big-endian headers of the slices
        count = struct.unpack(">I", data[4:8])[0]
        if count > 32:
            return None  # a Java class file shares the magic
        uuids, entry = set(), 32 if magic == 0xCAFEBABF else 20
        for i in range(count):
            at = 8 + i * entry
            offset = struct.unpack(">Q", data[at + 8:at + 16])[0] if magic == 0xCAFEBABF \
                else struct.unpack(">I", data[at + 8:at + 12])[0]
            uuids |= thin_uuids(data, offset) or set()
        return uuids
    return thin_uuids(data, 0)


def thin_uuids(data, at):
    magic = data[at:at + 4]
    if magic in (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe"):
        endian = "<"
    elif magic in (b"\xfe\xed\xfa\xcf", b"\xfe\xed\xfa\xce"):
        endian = ">"
    else:
        return None
    ncmds = struct.unpack(endian + "I", data[at + 16:at + 20])[0]
    pos = at + (32 if magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf") else 28)
    for _ in range(ncmds):
        cmd, size = struct.unpack(endian + "II", data[pos:pos + 8])
        if cmd == LC_UUID:
            return {data[pos + 8:pos + 24].hex()}
        if size == 0:
            break
        pos += size
    return set()


def bundle_binaries(app):
    """path -> UUIDs of every Mach-O file in the bundle, symlinks aside."""
    found = {}
    for dirpath, _, names in os.walk(app):
        for name in names:
            path = Path(dirpath) / name
            if not path.is_symlink() and (uuids := macho_uuids(path)) is not None:
                found[path] = uuids
    return found


def linked_kegs(prefix):
    """formula -> keg of every formula Homebrew has linked, as scripts/write_bom.sh reads them.

    opt/<formula> points at the keg the build saw; opt/ also holds aliases (boost@1.88 -> Cellar/boost/...), which
    point at a keg of another name: those are kept apart, as alias -> formula.
    """
    kegs, aliases = {}, {}
    for link in sorted((prefix / "opt").iterdir()):
        if not link.is_symlink():
            continue
        keg = link.resolve()
        if keg.parent.name == link.name:
            kegs[link.name] = keg
        else:
            aliases[link.name] = keg.parent.name
    return kegs, aliases


def index_by_name(roots, names):
    """file name -> paths under `roots` of the files with a name among `names`, symlinks aside."""
    found = {}
    for root in roots:
        for dirpath, _, files in os.walk(root):
            for name in files:
                if name in names and not (path := Path(dirpath) / name).is_symlink():
                    found.setdefault(name, []).append(path)
    return found


def origin(path, uuids, built, brewed, kegs):
    """('brew', formula) or ('build', path) of a bundle file, or None when nothing has its UUID."""
    def matches(candidate):
        theirs = macho_uuids(candidate)
        return bool(theirs and uuids & theirs) if uuids else theirs is not None
    for candidate in brewed.get(path.name, []):  # a copy of a keg's file in the build is still the keg's
        if matches(candidate):
            return "brew", next(f for f, keg in kegs.items() if keg in candidate.parents)
    for candidate in built.get(path.name, []):
        if matches(candidate):
            return "build", candidate
    return None


def stem(name):
    """libOpenCTM.1.2.dylib -> libOpenCTM"""
    return name.split(".")[0]


def brew_info(formulas):
    out = subprocess.run(["brew", "info", "--json=v2", "--formula", *sorted(formulas)],
                         capture_output=True, text=True, check=True).stdout
    return {f["name"]: f for f in json.loads(out)["formulae"]}


def brew_package(formula, keg, info):
    version = keg.name.split("_")[0]  # 1.92.0_1: the _1 is Homebrew's revision of the formula
    stable = info.get("versions", {}).get("stable")
    url = (info.get("urls", {}).get("stable") or {}).get("url")
    license_ = info.get("license") or "NOASSERTION"
    pkg = {
        "name": formula,
        "SPDXID": "SPDXRef-brew-" + re.sub(r"[^A-Za-z0-9.-]", "-", formula),
        "versionInfo": version,
        "downloadLocation": url if url and stable == version else "NOASSERTION",
        "sourceInfo": f"Homebrew formula {formula}, keg {keg.parent.name}/{keg.name}",
        "filesAnalyzed": False,
        "licenseConcluded": license_,
        "licenseDeclared": license_,
        "copyrightText": "NOASSERTION",
    }
    if info.get("homepage"):
        pkg["homepage"] = info["homepage"]
    if "public" in license_.lower() or "_" in license_:  # Homebrew's :public_domain and the like are no SPDX ids
        pkg |= {"licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
                "licenseComments": f"Homebrew gives the license as: {license_}"}
    return pkg


def main():
    args = parse_args()
    sources, in_tree = load_sources("macos")
    mac = sources["macos"]
    app = args.app.resolve()
    prefix = Path(subprocess.run(["brew", "--prefix"], capture_output=True, text=True, check=True).stdout.strip())
    kegs, aliases = linked_kegs(prefix)

    binaries = bundle_binaries(app)
    if not binaries:
        sys.exit(f"no Mach-O files in {app}")
    names = {p.name for p in binaries}
    brewed = index_by_name(kegs.values(), names)
    built = index_by_name([REPO_ROOT / d for d in BUILD_DIRS if (REPO_ROOT / d).is_dir()], names)

    meshlib = meshlib_generator()
    meshlib_components = {c["id"]: c for c in json.loads(meshlib.MANIFEST.read_text(encoding="utf-8"))["components"]}
    our_libraries = {lib: path for path, comp in in_tree.items() for lib in comp.get("libraries", [])}

    owner = {}  # bundle file -> SPDXID of the package that generates it
    formulas, ml_used, unresolved = {}, set(), []
    for path, uuids in sorted(binaries.items()):
        rel = path.relative_to(app)
        found = origin(path, uuids, built, brewed, kegs)
        if found and found[0] == "brew":
            formulas.setdefault(found[1], []).append(path)
            continue
        s = stem(path.name)
        if rel.parts[:2] == ("Contents", "MacOS") or (REPO_ROOT / "source" / s[3:]).is_dir():
            owner[path] = ROOT
        elif s.startswith("libMR") and (REPO_ROOT / MESHLIB / "source" / s[3:]).is_dir():
            owner[path] = MESHLIB_ROOT
        elif s in mac["meshlib_libraries"]:
            ml_used.add(mac["meshlib_libraries"][s])
            owner[path] = f"SPDXRef-component-{mac['meshlib_libraries'][s]}"
        elif s in our_libraries:
            owner[path] = f"SPDXRef-si-component-{in_tree[our_libraries[s]]['id']}"
        else:
            unresolved.append(path)
            continue
        if not found:
            warn(f"{rel}: no file of the build has its UUID; taken as {owner[path]} by its name")

    # Data a formula installs under share/, copied into the bundle: glib-2.0 of glib.
    for data in sorted((app / "Contents" / "share").glob("*")):
        holders = [f for f, keg in kegs.items() if (keg / "share" / data.name).is_dir()]
        if len(holders) == 1:
            formulas.setdefault(holders[0], [])
        else:
            warn(f"Contents/share/{data.name}: {'no' if not holders else 'more than one'} linked formula installs it")

    missing = [f for f in mac["brew_compiled_in"] if f not in kegs]
    for f in missing:
        warn(f"{f} is listed as compiled in, but Homebrew has not linked it")
    compiled_in = [f for f in mac["brew_compiled_in"] if f in kegs]
    requirements = {aliases.get(line.strip(), line.strip()) for req in REQUIREMENTS if req.is_file()
                    for line in req.read_text(encoding="utf-8").splitlines() if line.strip() and not line.startswith("#")}
    classified = formulas.keys() | set(mac["brew_compiled_in"]) | {aliases.get(f, f) for f in mac["brew_not_shipped"]}
    for f in sorted(requirements - classified):
        warn(f"{f} is required but nothing of it ships: add it to brew_compiled_in or brew_not_shipped of sources.json")

    info = brew_info(formulas.keys() | set(compiled_in))
    packages = [root_package(args.version), {
        "name": "MeshLib",
        "SPDXID": MESHLIB_ROOT,
        "versionInfo": git(MESHLIB, "rev-parse", "HEAD"),
        "downloadLocation": f"git+https://github.com/MeshInspector/MeshLib@{git(MESHLIB, 'rev-parse', 'HEAD')}",
        "homepage": "https://meshlib.io",
        "filesAnalyzed": False,
        "licenseConcluded": "LicenseRef-MeshLib",
        "licenseDeclared": "LicenseRef-MeshLib",
        "copyrightText": "NOASSERTION",
    }]
    licenses = [root_license(), {
        "licenseId": "LicenseRef-MeshLib",
        "name": "MeshLib License",
        "extractedText": (REPO_ROOT / MESHLIB / "LICENSE").read_text(encoding="utf-8"),
    }]
    relationships = [relationship("SPDXRef-DOCUMENT", "DESCRIBES", ROOT),
                     relationship(ROOT, "DEPENDS_ON", MESHLIB_ROOT)]

    urls = meshlib.submodule_urls()
    for cid in sorted(ml_used | set(mac["meshlib_compiled_in"])):
        if cid not in meshlib_components:
            sys.exit(f"{cid} of sources.json is not a component of MeshLib's thirdparty/licenses/manifest.json")
        packages.append(meshlib.in_tree_package(meshlib_components[cid], urls))
        relationships.append(relationship(MESHLIB_ROOT, "CONTAINS", f"SPDXRef-component-{cid}"))
    for path, comp in in_tree.items():
        packages.append(in_tree_package(path, comp))
        relationships.append(relationship(ROOT, "CONTAINS", f"SPDXRef-si-component-{comp['id']}"))

    pythons = [f for f in formulas if f.startswith("python@")]
    for f in sorted(formulas.keys() | set(compiled_in)):
        pkg = brew_package(f, kegs[f], info.get(f, {}))
        packages.append(pkg)
        for path in formulas.get(f, []):
            owner[path] = pkg["SPDXID"]
        # what only the embedded Python loads is Python's: its libssl, libintl, libmpdec
        files = formulas.get(f, [])
        under_python = files and all(p.relative_to(app).parts[:2] == ("Contents", "python") for p in files)
        if under_python and f not in pythons:
            relationships += [relationship(f"SPDXRef-brew-{re.sub(r'[^A-Za-z0-9.-]', '-', p)}", "DEPENDS_ON", pkg["SPDXID"])
                              for p in pythons]
        else:
            relationships.append(relationship(ROOT, "DEPENDS_ON", pkg["SPDXID"]))

    for n, path in enumerate(unresolved):
        pid = f"SPDXRef-unresolved-{n}"
        warn(f"{path.relative_to(app)}: neither a keg nor the build has it, and its name says nothing")
        packages.append({"name": path.name, "SPDXID": pid, "versionInfo": "NOASSERTION", "downloadLocation": "NOASSERTION",
                         "filesAnalyzed": False, "licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
                         "copyrightText": "NOASSERTION"})
        relationships.append(relationship(ROOT, "DEPENDS_ON", pid))
        owner[path] = pid

    files = []
    for n, path in enumerate(sorted(owner)):
        fid = f"SPDXRef-file-{n}"
        files.append(file_entry(fid, "./" + path.relative_to(app.parent).as_posix(), path))
        relationships.append(relationship(owner[path], "GENERATES", fid))

    counts = {}
    for pid in owner.values():
        kind = "brew" if pid.startswith("SPDXRef-brew-") else pid
        counts[kind] = counts.get(kind, 0) + 1
    print(f"SBOM: {len(binaries)} Mach-O files: {counts.get(ROOT, 0)} ours, {counts.get(MESHLIB_ROOT, 0)} MeshLib's, "
          f"{counts.get('brew', 0)} from {len(formulas)} formulas, {len(unresolved)} unresolved")
    print(f"SBOM: formulas shipped: {', '.join(f'{f} {kegs[f].name}' for f in sorted(formulas))}")
    print(f"SBOM: compiled in: {', '.join(sorted(compiled_in + sorted(ml_used | set(mac['meshlib_compiled_in'])) + [c['id'] for c in in_tree.values()]))}")

    write_document(args.output, args.version, "macos-" + os.uname().machine,
                   ["Tool: SmileInspector-generate_sbom_macos.py"], packages, files, relationships, licenses)


if __name__ == "__main__":
    main()
