#!/usr/bin/env python3
"""Generate an SPDX 2.3 SBOM for the Windows build of SmileInspector.

MeshLib's own generator (thirdparty/MeshLib/scripts/sbom/generate_sbom.py) describes the vcpkg tree and the
components MeshLib builds in-tree; this script runs it and puts SmileInspector on top. Inputs and output
are in scripts/sbom/README.md.
"""
import argparse
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from sbom_common import (MESHLIB, MESHLIB_ROOT, REPO_ROOT, ROOT, file_entry, git, in_tree_package, load_sources,
                         relationship, root_license, root_package, write_document)

sys.path.insert(0, str(REPO_ROOT / "scripts"))
from not_shipped import is_shipped  # noqa: E402

MESHLIB_GENERATOR = REPO_ROOT / MESHLIB / "scripts" / "sbom" / "generate_sbom.py"
MESHLIB_REQUIREMENTS = REPO_ROOT / MESHLIB / "requirements" / "windows.txt"


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--installed", required=True, type=Path,
                    help="vcpkg installed root, the parent of <triplet>/ and vcpkg/")
    ap.add_argument("--triplet", required=True)
    ap.add_argument("--version", required=True, help="SmileInspector version")
    ap.add_argument("--requirements", type=Path, default=REPO_ROOT / "requirements" / "windows.txt",
                    help="our port list, added to MeshLib's by thirdparty/install.bat")
    ap.add_argument("--shipped", required=True, type=Path,
                    help="the build folder the installer takes its files from, build/Release_x64")
    ap.add_argument("--output", required=True, type=Path)
    return ap.parse_args()


def port_names(path):
    return {re.sub(r"\[.*\]", "", line).strip()
            for line in path.read_text(encoding="utf-8").splitlines() if line.strip()}


def shipped_libraries(folder):
    """lower-case file name -> path of every library the installer takes from `folder`.

    The same files scripts/build_installer_folder.py copies: the DLLs beside the executable, without the ones
    not_shipped.py names, and whatever lies under meshlib/, the Python module.
    """
    found = [*(p for p in folder.glob("*.dll") if is_shipped(p.name)),
             *(p for p in (folder / "meshlib").rglob("*") if p.suffix.lower() in (".dll", ".pyd"))]
    if not found:
        sys.exit(f"no libraries in {folder}: is it the folder of a finished build?")
    return {p.name.lower(): p for p in found}


def keep_shipped(doc, roots, folder):
    """Drop from `doc` the ports nothing shipped comes from; describe the files from the shipped copies.

    MeshLib's generator describes every port of the installed tree, the ones that serve only the build among them.
    A port that installs DLLs stays when one of them ships. One that installs none - headers, a static library -
    is compiled into whatever uses it, so it stays when a port that stays, or SmileInspector or MeshLib, depends
    on it; under a port that does not ship it is not used either.
    """
    shipped = shipped_libraries(folder)
    by_kind = {}
    for r in doc["relationships"]:
        by_kind.setdefault(r["relationshipType"], {}).setdefault(r["spdxElementId"], []).append(r["relatedSpdxElement"])
    file_names = {f["SPDXID"]: Path(f["fileName"]).name.lower() for f in doc["files"]}
    ports = {p["SPDXID"] for p in doc["packages"] if p["SPDXID"].startswith("SPDXRef-port-")}
    libraries = {pid: [file_names[f] for f in by_kind.get("GENERATES", {}).get(pid, [])] for pid in ports}

    ships = {pid for pid, names in libraries.items() if any(n in shipped for n in names)}
    keep, seen = set(), set()
    todo = [p for p in roots if p in ports] + sorted(ships)
    while todo:
        pid = todo.pop()
        if pid in seen:
            continue
        seen.add(pid)
        if libraries[pid] and pid not in ships:
            continue  # its DLLs stay behind, so nothing of it or under it is used
        keep.add(pid)
        todo += by_kind.get("DEPENDS_ON", {}).get(pid, [])

    dropped = ports - keep
    gone = set(dropped)
    for pid in dropped:
        gone.update(by_kind.get("GENERATED_FROM", {}).get(pid, []))
    gone.update(f for f, name in file_names.items() if name not in shipped)

    files = []
    for f in doc["files"]:
        if f["SPDXID"] not in gone:
            path = shipped[file_names[f["SPDXID"]]]
            files.append(file_entry(f["SPDXID"], "./" + path.relative_to(folder).as_posix(), path))
    print(f"SBOM: {len(keep)} ports ship, {len(dropped)} do not: {', '.join(sorted(p[len('SPDXRef-port-'):] for p in dropped))}")
    from_ports = {file_names[f["SPDXID"]] for f in doc["files"]}
    if foreign := sorted(n for n in shipped if n not in from_ports):
        print(f"SBOM: shipped libraries no port installs (ours, MeshLib's, in-tree, system): {', '.join(foreign)}")
    return doc | {
        "packages": [p for p in doc["packages"] if p["SPDXID"] not in gone],
        "files": files,
        "relationships": [r for r in doc["relationships"]
                          if r["spdxElementId"] not in gone and r["relatedSpdxElement"] not in gone],
    }


def meshlib_document(args):
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "MeshLib.spdx.json"
        subprocess.run([sys.executable, str(MESHLIB_GENERATOR),
                        "--installed", str(args.installed),
                        "--triplet", args.triplet,
                        "--requirements", str(MESHLIB_REQUIREMENTS),
                        # MeshLib is built from the submodule, so its commit is its version
                        "--version", git(MESHLIB, "rev-parse", "HEAD"),
                        "--output", str(out)], check=True)
        return json.loads(out.read_text(encoding="utf-8"))


def main():
    args = parse_args()
    _, in_tree = load_sources("windows")

    doc = meshlib_document(args)
    port_ids = {p["SPDXID"] for p in doc["packages"] if p["SPDXID"].startswith("SPDXRef-port-")}
    top = port_names(args.requirements)
    if missing := {p for p in top if f"SPDXRef-port-{p}" not in port_ids}:
        sys.exit(f"requirements not in the installed tree: {sorted(missing)}")

    packages = [root_package(args.version)]
    relationships = [relationship("SPDXRef-DOCUMENT", "DESCRIBES", ROOT),
                     relationship(ROOT, "DEPENDS_ON", MESHLIB_ROOT)]
    relationships += [relationship(ROOT, "DEPENDS_ON", f"SPDXRef-port-{p}") for p in sorted(top)]
    for path, comp in in_tree.items():
        pkg = in_tree_package(path, comp)
        packages.append(pkg)
        relationships.append(relationship(ROOT, "CONTAINS", pkg["SPDXID"]))

    doc = doc | {
        "packages": packages + doc["packages"],
        "relationships": relationships + [r for r in doc["relationships"] if r["spdxElementId"] != "SPDXRef-DOCUMENT"],
    }
    roots = [r["relatedSpdxElement"] for r in doc["relationships"]
             if r["spdxElementId"] in (ROOT, MESHLIB_ROOT) and r["relationshipType"] == "DEPENDS_ON"]
    doc = keep_shipped(doc, roots, args.shipped)

    write_document(args.output, args.version, args.triplet,
                   ["Tool: SmileInspector-generate_sbom.py", *doc["creationInfo"]["creators"]],
                   doc["packages"], doc["files"], doc["relationships"],
                   [root_license()] + doc["hasExtractedLicensingInfos"])


if __name__ == "__main__":
    main()
