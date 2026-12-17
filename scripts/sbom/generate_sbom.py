#!/usr/bin/env python3
"""Generate an SPDX 2.3 SBOM for the Windows build of SmileInspector.

MeshLib's own generator (thirdparty/MeshLib/scripts/sbom/generate_sbom.py) describes the vcpkg tree and the
components MeshLib builds in-tree; this script runs it and puts SmileInspector on top. Inputs and output
are in scripts/sbom/README.md.
"""
import argparse
import datetime
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
MESHLIB = "thirdparty/MeshLib"
MESHLIB_GENERATOR = REPO_ROOT / MESHLIB / "scripts" / "sbom" / "generate_sbom.py"
MESHLIB_REQUIREMENTS = REPO_ROOT / MESHLIB / "requirements" / "windows.txt"
SOURCES = Path(__file__).with_name("sources.json")
EULA = "source/Installer/Bundle/License.rtf"

ROOT = "SPDXRef-SmileInspector"
MESHLIB_ROOT = "SPDXRef-MeshLib"
LICENSE_ID = "LicenseRef-SmileInspector"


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


def git(repo, *args):
    return subprocess.run(["git", "-C", str(REPO_ROOT / repo), *args],
                          capture_output=True, text=True, check=True).stdout.strip()


def relationship(a, kind, b):
    return {"spdxElementId": a, "relationshipType": kind, "relatedSpdxElement": b}


def submodules(repo):
    """path -> url of the submodules .gitmodules of `repo` lists."""
    out = git(repo, "config", "-f", ".gitmodules", "--get-regexp", r"^submodule\..*\.(path|url)$")
    fields = {}
    for line in out.splitlines():
        key, value = line.split(maxsplit=1)
        name, _, field = key.removeprefix("submodule.").rpartition(".")
        fields.setdefault(name, {})[field] = value.strip()
    return {f["path"]: f["url"] for f in fields.values()}


def gitlink(path):
    """(repo, path inside it) of a submodule; a submodule of MeshLib is read from MeshLib's tree."""
    if path.startswith(MESHLIB + "/"):
        return MESHLIB, path.removeprefix(MESHLIB + "/")
    return ".", path


def submodule_sha(repo, path):
    # The pinned commit of the tree, not of the checkout: the same with a shallow clone or none at all.
    mode, kind, sha = git(repo, "ls-tree", "HEAD", path).split()[:3]
    if kind != "commit":
        sys.exit(f"{repo}/{path} is not a submodule")
    return sha


def port_names(path):
    return {re.sub(r"\[.*\]", "", line).strip()
            for line in path.read_text(encoding="utf-8").splitlines() if line.strip()}


def in_tree_package(path, comp):
    repo, sub = gitlink(path)
    url = submodules(repo)[sub]
    sha = submodule_sha(repo, sub)
    pkg = {
        "name": comp["id"],
        "SPDXID": f"SPDXRef-si-component-{comp['id']}",
        "versionInfo": sha,
        "downloadLocation": f"git+{url}@{sha}",
        "homepage": comp["upstream"],
        "filesAnalyzed": False,
        "licenseConcluded": comp["license"],
        "licenseDeclared": comp["license"],
        "copyrightText": "NOASSERTION",
    }
    if m := re.fullmatch(r"https://github\.com/([^/]+)/(.+?)(\.git)?/?", url):
        pkg["externalRefs"] = [{"referenceCategory": "PACKAGE-MANAGER", "referenceType": "purl",
                                "referenceLocator": f"pkg:github/{m[1]}/{m[2]}@{sha}"}]
    return pkg


def shipped_libraries(folder):
    """lower-case file name -> path of every library the installer takes from `folder`.

    The same files scripts/build_installer_folder.py copies: the DLLs beside the executable and whatever lies
    under meshlib/, the Python module.
    """
    found = [*folder.glob("*.dll"), *(p for p in (folder / "meshlib").rglob("*") if p.suffix.lower() in (".dll", ".pyd"))]
    if not found:
        sys.exit(f"no libraries in {folder}: is it the folder of a finished build?")
    return {p.name.lower(): p for p in found}


def file_entry(spdx_id, folder, path):
    data = path.read_bytes()
    return {
        "fileName": "./" + path.relative_to(folder).as_posix(),
        "SPDXID": spdx_id,
        "fileTypes": ["BINARY"],
        "checksums": [{"algorithm": algorithm.upper(), "checksumValue": hashlib.new(algorithm, data).hexdigest()}
                      for algorithm in ("sha1", "sha256", "sha512")],
    }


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

    files = [file_entry(f["SPDXID"], folder, shipped[file_names[f["SPDXID"]]])
             for f in doc["files"] if f["SPDXID"] not in gone]
    print(f"SBOM: {len(keep)} ports ship, {len(dropped)} do not: {', '.join(sorted(p.removeprefix('SPDXRef-port-') for p in dropped))}")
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

    sources = {k: v for k, v in json.loads(SOURCES.read_text(encoding="utf-8")).items() if not k.startswith("_")}
    ours = {p for p in sources if not p.startswith(MESHLIB + "/")}
    if mismatch := ours ^ submodules(".").keys():
        sys.exit(f"{SOURCES.name} and .gitmodules disagree on: {sorted(mismatch)}")
    if unknown := {v for v in sources.values() if isinstance(v, str)} - {"meshlib", "none"}:
        sys.exit(f"{SOURCES.name}: unknown kinds {sorted(unknown)}")

    doc = meshlib_document(args)
    port_ids = {p["SPDXID"] for p in doc["packages"] if p["SPDXID"].startswith("SPDXRef-port-")}
    top = port_names(args.requirements)
    if missing := {p for p in top if f"SPDXRef-port-{p}" not in port_ids}:
        sys.exit(f"requirements not in the installed tree: {sorted(missing)}")

    packages = [{
        "name": "SmileInspector",
        "SPDXID": ROOT,
        "versionInfo": args.version,
        "downloadLocation": "NOASSERTION",
        "sourceInfo": f"commit {git('.', 'rev-parse', 'HEAD')}",
        "supplier": "Organization: MeshInspector",
        "filesAnalyzed": False,
        "licenseConcluded": LICENSE_ID,
        "licenseDeclared": LICENSE_ID,
        "copyrightText": "NOASSERTION",
    }]
    relationships = [relationship("SPDXRef-DOCUMENT", "DESCRIBES", ROOT),
                     relationship(ROOT, "DEPENDS_ON", MESHLIB_ROOT)]
    relationships += [relationship(ROOT, "DEPENDS_ON", f"SPDXRef-port-{p}") for p in sorted(top)]
    for path, comp in sources.items():
        if isinstance(comp, dict):
            pkg = in_tree_package(path, comp)
            packages.append(pkg)
            relationships.append(relationship(ROOT, "CONTAINS", pkg["SPDXID"]))

    # MeshLib's document describes MeshLib; here MeshLib is one of the packages SmileInspector is made of.
    meshlib_relationships = [r for r in doc["relationships"] if r["spdxElementId"] != "SPDXRef-DOCUMENT"]

    document = {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": f"SmileInspector-{args.version}-{args.triplet}",
        "documentNamespace": f"https://meshinspector.com/spdx/SmileInspector-{args.version}-{args.triplet}-{uuid.uuid4()}",
        "creationInfo": {
            "created": datetime.datetime.now(datetime.UTC).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": ["Tool: SmileInspector-generate_sbom.py", *doc["creationInfo"]["creators"]],
        },
        "packages": packages + doc["packages"],
        "files": doc["files"],
        "relationships": relationships + meshlib_relationships,
        "hasExtractedLicensingInfos": [{
            "licenseId": LICENSE_ID,
            "name": "SmileInspector Software License and Support Agreement",
            "extractedText": f"Proprietary. The agreement is shown by the installer: {EULA} of the source tree.",
        }] + doc["hasExtractedLicensingInfos"],
    }
    roots = [r["relatedSpdxElement"] for r in document["relationships"]
             if r["spdxElementId"] in (ROOT, MESHLIB_ROOT) and r["relationshipType"] == "DEPENDS_ON"]
    document = keep_shipped(document, roots, args.shipped)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes((json.dumps(document, indent=2, ensure_ascii=False) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
