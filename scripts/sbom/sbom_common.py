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


def root_package(version, name="SmileInspector"):
    return {
        "name": name,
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


def stem(name):
    """libOpenCTM.1.2.dylib -> libOpenCTM, libMRMesh.a -> libMRMesh"""
    return name.split(".")[0]


def warn(message):
    # A GitHub annotation. The generators that read a build on its way to a release do not stop it: what they
    # cannot place, they say here and still write down.
    print(f"::warning::SBOM: {message}")


class Catalogue:
    """What a library our build made is part of, by its name, and the packages of what was found.

    Shared by the generators that see the libraries of a build one by one - macOS in the bundle, wasm on the link
    line: a project of source/ (or the executable) is SmileInspector, libMR* of MeshLib's source/ is MeshLib, a name
    of meshlib_libraries is that component of MeshLib, one of the libraries of a submodule is that submodule of ours.
    """

    def __init__(self, build):
        self.build = build
        self.sources, in_tree = load_sources(build)
        subs = self.sources["submodules"]
        # a submodule that builds libraries is in when one of them is found; a header-only one, by its builds
        self.header_only = {p: c for p, c in in_tree.items() if not c.get("libraries")}
        self.our_libraries = {lib: p for p, c in subs.items() if isinstance(c, dict) for lib in c.get("libraries", [])}
        self.meshlib = meshlib_generator()
        self.components = {c["id"]: c for c in json.loads(self.meshlib.MANIFEST.read_text(encoding="utf-8"))["components"]}
        for cid in self.sources["meshlib_libraries"].values():
            if cid not in self.components:
                sys.exit(f"{SOURCES.name}: {cid} is not a component of MeshLib's thirdparty/licenses/manifest.json")
        self.used_meshlib, self.used_ours = set(), set()

    def meshlib_component(self, name):
        for key, cid in self.sources["meshlib_libraries"].items():
            if name == key or (key.endswith("*") and name.startswith(key[:-1])):
                return cid
        return None

    def classify(self, name, executable=False):
        """SPDXID of the package a library of the build belongs to, or None."""
        s = stem(name)
        if executable or (REPO_ROOT / "source" / s[3:]).is_dir():
            return ROOT
        if s.startswith("libMR") and (REPO_ROOT / MESHLIB / "source" / s[3:]).is_dir():
            return MESHLIB_ROOT
        if cid := self.meshlib_component(s):
            self.used_meshlib.add(cid)
            return f"SPDXRef-component-{cid}"
        if s in self.our_libraries:
            path = self.our_libraries[s]
            self.used_ours.add(path)
            return f"SPDXRef-si-component-{self.sources['submodules'][path]['id']}"
        return None

    def component_package(self, cid):
        comp = self.components[cid]
        if comp["source"]["type"] in ("submodule", "hash"):
            return self.meshlib.in_tree_package(comp, self.meshlib.submodule_urls())
        # the Linux build fetches some with CPM, at the version MeshLib's package lock pins
        lock = (REPO_ROOT / MESHLIB / "thirdparty" / "cpm" / "package-lock.cmake").read_text(encoding="utf-8")
        if pin := re.search(rf"set\(MESHLIB_PACKAGE_{re.escape(cid)}\s+GIT_REPOSITORY\s+(\S+)\s+GIT_TAG\s+(\S+)", lock):
            url, tag = pin[1], pin[2]
            return {
                "name": cid,
                "SPDXID": f"SPDXRef-component-{cid}",
                "versionInfo": tag.lstrip("v"),
                "downloadLocation": f"git+{url}@{tag}",
                "homepage": comp["upstream"],
                "sourceInfo": "fetched with CPM as thirdparty/cpm/package-lock.cmake of MeshLib pins it",
                "filesAnalyzed": False,
                "licenseConcluded": comp["license"],
                "licenseDeclared": comp["license"],
                "copyrightText": "NOASSERTION",
            }
        if cid == "Boost":
            # vcpkg's on Windows; the wasm build of the thirdparty downloads the release MeshLib's script names
            script = (REPO_ROOT / MESHLIB / "scripts" / "thirdparty" / "boost-libs-download.sh").read_text(encoding="utf-8")
            version = re.search(r'^BOOST_VERSION="([^"]+)"', script, re.M)[1]
            return {
                "name": cid,
                "SPDXID": f"SPDXRef-component-{cid}",
                "versionInfo": version,
                "downloadLocation": f"https://github.com/boostorg/boost/releases/download/boost-{version}/boost-{version}.tar.xz",
                "homepage": comp["upstream"],
                "filesAnalyzed": False,
                "licenseConcluded": comp["license"],
                "licenseDeclared": comp["license"],
                "copyrightText": "NOASSERTION",
            }
        sys.exit(f"no source of {cid} is known to the SBOM: MeshLib's manifest gives it as {comp['source']['type']}")

    def packages(self):
        """MeshLib with its components found or compiled in, our submodules found or compiled in, and how they relate.

        `<build>.meshlib_compiled_in` of sources.json names the components of MeshLib with no library of their own.
        """
        head = git(MESHLIB, "rev-parse", "HEAD")
        packages = [{
            "name": "MeshLib",
            "SPDXID": MESHLIB_ROOT,
            "versionInfo": head,
            "downloadLocation": f"git+https://github.com/MeshInspector/MeshLib@{head}",
            "homepage": "https://meshlib.io",
            "filesAnalyzed": False,
            "licenseConcluded": "LicenseRef-MeshLib",
            "licenseDeclared": "LicenseRef-MeshLib",
            "copyrightText": "NOASSERTION",
        }]
        licenses = [{
            "licenseId": "LicenseRef-MeshLib",
            "name": "MeshLib License",
            "extractedText": (REPO_ROOT / MESHLIB / "LICENSE").read_text(encoding="utf-8"),
        }]
        relationships = [relationship(ROOT, "DEPENDS_ON", MESHLIB_ROOT)]
        for cid in sorted(self.used_meshlib | set(self.sources[self.build]["meshlib_compiled_in"])):
            packages.append(self.component_package(cid))
            relationships.append(relationship(MESHLIB_ROOT, "CONTAINS", f"SPDXRef-component-{cid}"))
        subs = self.sources["submodules"]
        for path in sorted(self.used_ours | self.header_only.keys()):
            packages.append(in_tree_package(path, subs[path]))
            relationships.append(relationship(ROOT, "CONTAINS", f"SPDXRef-si-component-{subs[path]['id']}"))
        return packages, relationships, licenses

    def compiled_in(self):
        """Names of the components compiled in, for the log."""
        subs = self.sources["submodules"]
        return sorted(self.used_meshlib | set(self.sources[self.build]["meshlib_compiled_in"])) + \
            sorted(subs[p]["id"] for p in self.used_ours | self.header_only.keys())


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
