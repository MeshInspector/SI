#!/usr/bin/env python3
"""Generate an SPDX 2.3 SBOM for a Linux build of SmileInspector: an executable and what it loads.

The Ubuntu build ships an executable with the shared libraries of bin/ it loads - the console image takes exactly
those, picked by ldd - on top of the packages of Ubuntu. The document is read off the same ldd: a library of bin/ is
traced by its name, as on macOS, to our build, MeshLib, a component of MeshLib or one of our submodules; a library
of the system to the Ubuntu package dpkg says installed it, at the version installed. It runs where the build ran,
which has the runtime packages the image installs. Inputs and output are in scripts/sbom/README.md.
"""
import argparse
import os
import re
import subprocess
from pathlib import Path

from sbom_common import (ROOT, Catalogue, file_entry, relationship, root_license, root_package, warn,
                         write_document)


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--bin", required=True, type=Path, help="the bin/ folder of the build")
    ap.add_argument("--executable", required=True, help="the executable of bin/ the document describes")
    ap.add_argument("--data", nargs="*", default=[], help="other files and folders of bin/ that ship with it")
    ap.add_argument("--version", required=True, help="the version of the product")
    ap.add_argument("--output", required=True, type=Path)
    return ap.parse_args()


def loaded(executable, folder):
    """{name the executable asks for: the path ldd resolves it to}, with bin/ on the library path as in the image."""
    env = dict(os.environ, LD_LIBRARY_PATH=str(folder))
    out = subprocess.run(["ldd", str(executable)], env=env, check=True, capture_output=True, text=True).stdout
    found = {}
    for line in out.splitlines():
        line = line.strip()
        if m := re.match(r"(\S+) => (.+?) \(0x[0-9a-f]+\)$", line):
            found[m[1]] = Path(m[2])
        elif m := re.match(r"(\S+) => not found", line):
            raise SystemExit(f"{executable.name} loads {m[1]}, which is not found")
        elif m := re.match(r"(/\S+) \(0x[0-9a-f]+\)$", line):  # the dynamic loader
            found[Path(m[1]).name] = Path(m[1])
    return found


def dpkg_owner(path):
    """The package that installed a file, trying the paths a merged /usr gives it."""
    candidates = [path, path.resolve()]
    for p in list(candidates):
        s = p.as_posix()
        candidates.append(Path(s[4:] if s.startswith("/usr/") else "/usr" + s))
    for p in dict.fromkeys(candidates):
        r = subprocess.run(["dpkg", "-S", p.as_posix()], capture_output=True, text=True)
        for line in r.stdout.splitlines():
            pkg, sep, owned = line.partition(": ")
            if sep and owned == p.as_posix() and "diversion" not in pkg:
                return pkg.split(",")[0].strip()
    return None


def dpkg_info(packages):
    fields = ["Package", "Architecture", "Version", "source:Package", "source:Version", "Homepage"]
    fmt = "\t".join("${" + f + "}" for f in fields) + "\n"
    out = subprocess.run(["dpkg-query", "-W", "-f", fmt, *packages], check=True, capture_output=True, text=True).stdout
    info = {}
    for line in out.splitlines():
        values = dict(zip(fields, line.split("\t")))
        info[values["Package"]] = info[f"{values['Package']}:{values['Architecture']}"] = values
    return info


def os_release():
    text = Path("/etc/os-release").read_text(encoding="utf-8")
    return dict(re.findall(r'^(\w+)="?([^"\n]*)"?$', text, re.M))


def deb_package(pkg, info, distro):
    name, arch = info["Package"], info["Architecture"]
    version = info["Version"]
    source, source_version = info["source:Package"] or name, info["source:Version"] or version
    package = {
        "name": name,
        "SPDXID": f"SPDXRef-deb-{re.sub(r'[^A-Za-z0-9.-]', '-', name)}",
        "versionInfo": version,
        "downloadLocation": f"https://launchpad.net/ubuntu/+source/{source}/{source_version}",
        "sourceInfo": f"Ubuntu source package {source} {source_version}",
        "filesAnalyzed": False,
        "licenseConcluded": "NOASSERTION",
        "licenseDeclared": "NOASSERTION",
        "licenseComments": f"see /usr/share/doc/{name}/copyright of the package",
        "copyrightText": "NOASSERTION",
        "supplier": "Organization: Canonical Ltd.",
        "externalRefs": [{"referenceCategory": "PACKAGE-MANAGER", "referenceType": "purl",
                          "referenceLocator": f"pkg:deb/ubuntu/{name}@{version}?arch={arch}&distro={distro}"}],
    }
    if info["Homepage"]:
        package["homepage"] = info["Homepage"]
    return package


def main():
    args = parse_args()
    folder = args.bin.resolve()
    catalogue = Catalogue("linux")
    linux = catalogue.sources["linux"]
    release = os_release()
    distro = f"{release.get('ID', 'ubuntu')}-{release.get('VERSION_ID', '')}"
    executable = folder / args.executable

    # What ships of bin/: the executable, the libraries it loads from there, the data named; the rest is the system's.
    shipped, debs, unresolved = {executable.name: (executable, ROOT)}, {}, []
    for name, path in sorted(loaded(executable, folder).items()):
        if folder in path.resolve().parents or path.parent.resolve() == folder:
            pid = catalogue.classify(name)
            if not pid:
                unresolved.append(name)
            shipped[name] = (path, pid)
        elif pkg := dpkg_owner(path):
            debs.setdefault(pkg, []).append(name)
        else:
            warn(f"{name} ({path}) is loaded by {executable.name}, but no package installed it")
            unresolved.append(name)
    compiled_debs = linux.get("deb_compiled_in", [])
    info = dpkg_info(sorted(debs.keys() | set(compiled_debs)))

    packages, relationships, licenses = catalogue.packages()
    packages.insert(0, root_package(args.version, args.executable))
    licenses.insert(0, root_license())
    relationships.insert(0, relationship("SPDXRef-DOCUMENT", "DESCRIBES", ROOT))

    seen = set()
    for pkg in sorted(debs.keys() | set(compiled_debs)):
        if pkg not in info:
            raise SystemExit(f"{pkg} is not installed: see deb_compiled_in of sources.json")
        package = deb_package(pkg, info[pkg], distro)
        if package["SPDXID"] in seen:
            continue
        seen.add(package["SPDXID"])
        packages.append(package)
        # A package whose headers are compiled in is part of the executable; one it loads is linked to it.
        kind = "DYNAMIC_LINK" if pkg in debs else "CONTAINS"
        relationships.append(relationship(ROOT, kind, package["SPDXID"]))
    for n, name in enumerate(sorted(set(unresolved))):
        pid = f"SPDXRef-unresolved-{n}"
        if name in shipped:
            warn(f"{name} of bin/ is loaded by {executable.name}, but its name assigns it to nothing: see sources.json")
            shipped[name] = (shipped[name][0], pid)
        packages.append({"name": name, "SPDXID": pid, "versionInfo": "NOASSERTION", "downloadLocation": "NOASSERTION",
                         "filesAnalyzed": False, "licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
                         "copyrightText": "NOASSERTION"})
        relationships.append(relationship(ROOT, "DEPENDS_ON", pid))

    # The files, under the names the image gives them: a library by the name the executable asks for.
    files, n = [], 0
    for name, (path, pid) in sorted(shipped.items()):
        fid = f"SPDXRef-file-{n}"
        n += 1
        files.append(file_entry(fid, f"./{name}", path.resolve()))
        relationships.append(relationship(pid, "GENERATES", fid))
    for item in args.data:
        if not (folder / item).exists():
            warn(f"{item} is not in {folder}")
            continue
        paths = sorted(p for p in (folder / item).rglob("*") if p.is_file()) if (folder / item).is_dir() else [folder / item]
        for path in paths:
            fid = f"SPDXRef-file-{n}"
            n += 1
            files.append(file_entry(fid, "./" + path.relative_to(folder).as_posix(), path))
            relationships.append(relationship(ROOT, "GENERATES", fid))

    by_owner = {}
    for name, (_, pid) in shipped.items():
        by_owner.setdefault(pid, []).append(name)
    for pid, names in sorted(by_owner.items()):
        print(f"SBOM: {pid}: {', '.join(sorted(names))}")
    print(f"SBOM: {len(debs)} packages of {distro} loaded: {', '.join(sorted(debs))}")
    print(f"SBOM: compiled in: {', '.join(compiled_debs + catalogue.compiled_in())}; {len(set(unresolved))} unresolved")

    write_document(args.output, args.version, f"linux-{distro}-{args.executable}",
                   ["Tool: SmileInspector-generate_sbom_linux.py"], packages, files, relationships, licenses)


if __name__ == "__main__":
    main()
