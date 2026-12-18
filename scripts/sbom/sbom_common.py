"""What the SBOM generators of Windows and macOS share: the git tree, sources.json and the parts of a document."""
import datetime
import hashlib
import importlib.util
import json
import re
import subprocess
import sys
import uuid
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
MESHLIB = "thirdparty/MeshLib"
SOURCES = Path(__file__).with_name("sources.json")
EULA = "source/Installer/Bundle/License.rtf"

ROOT = "SPDXRef-SmileInspector"
MESHLIB_ROOT = "SPDXRef-MeshLib"
LICENSE_ID = "LicenseRef-SmileInspector"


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
        name, _, field = key[len("submodule."):].rpartition(".")
        fields.setdefault(name, {})[field] = value.strip()
    return {f["path"]: f["url"] for f in fields.values()}


def gitlink(path):
    """(repo, path inside it) of a submodule; a submodule of MeshLib is read from MeshLib's tree."""
    if path.startswith(MESHLIB + "/"):
        return MESHLIB, path[len(MESHLIB) + 1:]
    return ".", path


def submodule_sha(repo, path):
    # The pinned commit of the tree, not of the checkout: the same with a shallow clone or none at all.
    mode, kind, sha = git(repo, "ls-tree", "HEAD", path).split()[:3]
    if kind != "commit":
        sys.exit(f"{repo}/{path} is not a submodule")
    return sha


def load_sources(build):
    """The submodules of sources.json, checked against .gitmodules, and the entries of `build`."""
    sources = json.loads(SOURCES.read_text(encoding="utf-8"))
    subs = sources["submodules"]
    ours = {p for p in subs if not p.startswith(MESHLIB + "/")}
    if mismatch := ours ^ submodules(".").keys():
        sys.exit(f"{SOURCES.name} and .gitmodules disagree on: {sorted(mismatch)}")
    for path, comp in subs.items():
        if comp != "meshlib" and not (isinstance(comp, dict) and {"id", "license", "upstream", "builds"} <= comp.keys()):
            sys.exit(f"{SOURCES.name}: {path} is neither \"meshlib\" nor an object with id, license, upstream and builds")
    in_tree = {path: comp for path, comp in subs.items() if isinstance(comp, dict) and build in comp["builds"]}
    return sources, in_tree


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


def file_entry(spdx_id, name, path):
    data = path.read_bytes()
    return {
        "fileName": name,
        "SPDXID": spdx_id,
        "fileTypes": ["BINARY"],
        "checksums": [{"algorithm": algorithm.upper(), "checksumValue": hashlib.new(algorithm, data).hexdigest()}
                      for algorithm in ("sha1", "sha256", "sha512")],
    }


def root_package(version):
    return {
        "name": "SmileInspector",
        "SPDXID": ROOT,
        "versionInfo": version,
        "downloadLocation": "NOASSERTION",
        "sourceInfo": f"commit {git('.', 'rev-parse', 'HEAD')}",
        "supplier": "Organization: MeshInspector",
        "filesAnalyzed": False,
        "licenseConcluded": LICENSE_ID,
        "licenseDeclared": LICENSE_ID,
        "copyrightText": "NOASSERTION",
    }


def root_license():
    return {
        "licenseId": LICENSE_ID,
        "name": "SmileInspector Software License and Support Agreement",
        "extractedText": f"Proprietary. The agreement is shown by the installer: {EULA} of the source tree.",
    }


def meshlib_generator():
    """MeshLib's scripts/sbom/generate_sbom.py as a module: its in_tree_package and submodule_urls describe
    MeshLib's components the way its own SBOM does."""
    path = REPO_ROOT / MESHLIB / "scripts" / "sbom" / "generate_sbom.py"
    spec = importlib.util.spec_from_file_location("meshlib_generate_sbom", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def write_document(output, version, target, creators, packages, files, relationships, licenses):
    document = {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": f"SmileInspector-{version}-{target}",
        "documentNamespace": f"https://meshinspector.com/spdx/SmileInspector-{version}-{target}-{uuid.uuid4()}",
        "creationInfo": {
            "created": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": creators,
        },
        "packages": packages,
        "files": files,
        "relationships": relationships,
        "hasExtractedLicensingInfos": licenses,
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes((json.dumps(document, indent=2, ensure_ascii=False) + "\n").encode("utf-8"))
