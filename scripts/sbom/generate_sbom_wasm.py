#!/usr/bin/env python3
"""Generate an SPDX 2.3 SBOM for a wasm build of SmileInspector, its viewer or its patient viewer.

A wasm build links everything statically into one .wasm, so what ships is what the link of the application takes:
the document is read off that link, as CMake wrote it into build.ninja - every static library on it traced to our
build, MeshLib, a component of MeshLib or one of our submodules by its name, and to the emsdk when it lies in the
emsdk's sysroot - and off the emsdk itself, whose ports carry their versions and sources. Inputs and output are in
scripts/sbom/README.md.
"""
import argparse
import os
import re
from pathlib import Path

from sbom_common import (ROOT, Catalogue, file_entry, relationship, root_license, root_package, warn,
                         write_document)

# The license of an emscripten port, as its tools/ports/<port>.py words it in prose, by port.
PORT_LICENSES = {"zlib": "Zlib", "libpng": "Libpng", "freetype": "FTL", "boost_headers": "BSL-1.0",
                 "harfbuzz": "MIT", "libjpeg": "IJG", "sqlite3": "blessing", "bzip2": "bzip2-1.0.6", "icu": "ICU"}


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build-dir", required=True, type=Path, help="the CMake build folder, build/WebViewer on CI")
    ap.add_argument("--product", required=True, help="the executable: SmileInspector, SmileInspectorViewer, ...")
    ap.add_argument("--dist", required=True, type=Path, help="the folder the release archive is made of")
    ap.add_argument("--version", required=True, help="the version of the product")
    ap.add_argument("--emsdk", type=Path, default=Path(os.environ.get("EMSDK", "/emsdk")))
    ap.add_argument("--output", required=True, type=Path)
    return ap.parse_args()


def ninja_lines(path):
    """The lines of a ninja file with its $-continuations joined, and the files it includes."""
    lines, pending = [], ""
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = pending + raw
        trailing = len(line) - len(line.rstrip("$"))
        if trailing % 2:  # an odd run of $ at the end escapes the newline
            pending = line[:-1] + " "
            continue
        pending = ""
        lines.append(line)
        if m := re.match(r"(?:include|subninja)\s+(.+)$", line):
            lines += ninja_lines(path.parent / unescape(m[1].strip()))
    return lines


def unescape(text):
    return re.sub(r"\$(.)", r"\1", text)


def split(text):
    """Words of a ninja string: split on unescaped spaces, the $-escapes undone."""
    return [unescape(w) for w in re.split(r"(?<!\$) +", text.strip()) if w]


def link_of(build_dir, product):
    """(inputs, variables) of the build statement that links <product>.js."""
    lines = ninja_lines(build_dir / "build.ninja")
    for i, line in enumerate(lines):
        m = re.match(r"build (.+?)(?<!\$): (\S+) (.*)$", line)
        if not m or "LINKER" not in m[2] or Path(unescape(m[1].split()[0])).name != f"{product}.js":
            continue
        inputs = split(m[3].replace("||", "|"))
        variables = {}
        for var in lines[i + 1:]:
            if not var.startswith("  "):
                break
            key, _, value = var.strip().partition(" = ")
            variables[key] = value
        return inputs, variables
    raise SystemExit(f"no link of {product}.js in {build_dir / 'build.ninja'}")


def settings(words):
    """-s KEY=VALUE and -sKEY=VALUE of a command line, as KEY -> VALUE."""
    found = {}
    for i, w in enumerate(words):
        item = words[i + 1] if w == "-s" and i + 1 < len(words) else w[2:] if w.startswith("-s") and "=" in w else None
        if item and "=" in item:
            key, _, value = item.partition("=")
            found[key] = value
    return found


def emscripten_package(emsdk, patches):
    root = emsdk / "upstream" / "emscripten"
    version = (root / "emscripten-version.txt").read_text(encoding="utf-8").strip().strip('"')
    pkg = {
        "name": "emscripten",
        "SPDXID": "SPDXRef-emscripten",
        "versionInfo": version,
        "downloadLocation": f"git+https://github.com/emscripten-core/emscripten@{version}",
        "homepage": "https://emscripten.org",
        "filesAnalyzed": False,
        "licenseConcluded": "MIT OR NCSA",
        "licenseDeclared": "MIT OR NCSA",
        "licenseComments": "The runtime emscripten links into every module includes musl (MIT), libc++, libc++abi and "
                           "compiler-rt (Apache-2.0 WITH LLVM-exception) and the JavaScript libraries of emscripten.",
        "copyrightText": "NOASSERTION",
        "externalRefs": [{"referenceCategory": "PACKAGE-MANAGER", "referenceType": "purl",
                          "referenceLocator": f"pkg:github/emscripten-core/emscripten@{version}"}],
    }
    if patches:
        pkg["sourceInfo"] = "patched by the build with " + ", ".join(patches)
    return pkg


def port_package(emsdk, port):
    """A port of the emsdk, as tools/ports/<port>.py fetches it."""
    text = (emsdk / "upstream" / "emscripten" / "tools" / "ports" / f"{port}.py").read_text(encoding="utf-8")
    tag = re.search(r"^(?:TAG|VERSION)\s*=\s*['\"]([^'\"]+)['\"]", text, re.M)
    sha = re.search(r"^HASH\s*=\s*['\"]([0-9a-f]+)['\"]", text, re.M)
    url = re.search(r"f?['\"](https://[^'\"]+)['\"]", text)
    tag = tag[1] if tag else "NOASSERTION"
    version = ".".join(m.groups()) if (m := re.fullmatch(r"VER-(\d+)-(\d+)-(\d+)", tag)) else tag  # freetype
    pkg = {
        "name": port,
        "SPDXID": f"SPDXRef-port-{port.replace('_', '-')}",
        "versionInfo": version,
        "downloadLocation": url[1].replace("{TAG}", tag).replace("{VERSION}", tag) if url else "NOASSERTION",
        "sourceInfo": f"emscripten port tools/ports/{port}.py",
        "filesAnalyzed": False,
        "licenseConcluded": PORT_LICENSES.get(port, "NOASSERTION"),
        "licenseDeclared": PORT_LICENSES.get(port, "NOASSERTION"),
        "copyrightText": "NOASSERTION",
    }
    if sha:  # the sha512 the port checks its download against
        pkg["checksums"] = [{"algorithm": "SHA512", "checksumValue": sha[1]}]
    return pkg


def main():
    args = parse_args()
    catalogue = Catalogue("wasm")
    ports_dir = args.emsdk / "upstream" / "emscripten" / "tools" / "ports"
    sysroot = (args.emsdk / "upstream" / "emscripten" / "cache" / "sysroot").resolve()

    inputs, variables = link_of(args.build_dir, args.product)
    words = inputs + [w for key in ("FLAGS", "LINK_FLAGS", "LINK_PATH", "LINK_LIBRARIES") for w in split(variables.get(key, ""))]

    # The ports: each -sUSE_<PORT> with a port of that name, and each library of the sysroot named after one.
    ports = {key[4:].lower() for key, value in settings(words).items()
             if key.startswith("USE_") and value != "0" and (ports_dir / f"{key[4:].lower()}.py").is_file()}
    def port_of(name):
        """The port a library of the emsdk is built by: libz.a is zlib, libfreetype-mt.a freetype."""
        base = re.sub(r"^lib|[-.].*$", "", name)
        port = {"z": "zlib"}.get(base, base)
        return port if (ports_dir / f"{port}.py").is_file() else None

    # The libraries of the link: archives named by path, and -l<name> found as lib<name>.a in a folder of -L, as the
    # linker finds it. A -l found in no folder of -L is the emsdk's: a port (-lfreetype) or a library of its own.
    search = [Path(w[2:] or words[i + 1]) for i, w in enumerate(words) if w.startswith("-L") and (w[2:] or i + 1 < len(words))]
    search = [d if d.is_absolute() else args.build_dir / d for d in search]
    owners, unresolved, system = {}, [], set()
    for w in dict.fromkeys(words):
        if w.startswith("-l") and not w.endswith(".js"):
            name = f"lib{w[2:]}.a"
            path = next((d / name for d in search if (d / name).is_file()), None)
        elif w.endswith(".a") and not w.startswith("-"):
            path = Path(w) if Path(w).is_absolute() else args.build_dir / w
            name = path.name
        else:
            continue
        if path is None or sysroot in path.resolve().parents:
            if port := port_of(name):
                ports.add(port)
            elif path is None and (pid := catalogue.classify(name)):
                owners.setdefault(pid, []).append(name)
            else:
                system.add(name)
        elif pid := catalogue.classify(name):
            owners.setdefault(pid, []).append(name)
        else:
            unresolved.append(name)

    packages, relationships, licenses = catalogue.packages()
    packages.insert(0, root_package(args.version, args.product))
    licenses.insert(0, root_license())
    relationships.insert(0, relationship("SPDXRef-DOCUMENT", "DESCRIBES", ROOT))

    packages.append(emscripten_package(args.emsdk, catalogue.sources["wasm"].get("emscripten_patches", [])))
    relationships.append(relationship(ROOT, "STATIC_LINK", "SPDXRef-emscripten"))
    for port in sorted(ports):
        pkg = port_package(args.emsdk, port)
        packages.append(pkg)
        relationships.append(relationship(ROOT, "STATIC_LINK", pkg["SPDXID"]))
    for n, name in enumerate(sorted(set(unresolved))):
        pid = f"SPDXRef-unresolved-{n}"
        warn(f"{name} is on the link of {args.product}, but its name assigns it to nothing: see sources.json")
        packages.append({"name": name, "SPDXID": pid, "versionInfo": "NOASSERTION", "downloadLocation": "NOASSERTION",
                         "filesAnalyzed": False, "licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
                         "copyrightText": "NOASSERTION"})
        relationships.append(relationship(ROOT, "STATIC_LINK", pid))

    # What the archive carries of the build: the module, its JavaScript and its preloaded data.
    files = []
    shipped = sorted(p for p in args.dist.iterdir() if p.suffix in (".wasm", ".js", ".data") and p.is_file())
    if not any(p.suffix == ".wasm" for p in shipped):
        warn(f"no .wasm in {args.dist}")
    for n, path in enumerate(shipped):
        fid = f"SPDXRef-file-{n}"
        files.append(file_entry(fid, "./" + path.relative_to(args.dist.parent).as_posix(), path))
        relationships.append(relationship(ROOT, "GENERATES", fid))

    for pid, names in sorted(owners.items()):
        print(f"SBOM: {pid}: {', '.join(sorted(set(names)))}")
    print(f"SBOM: emscripten ports: {', '.join(sorted(ports)) or 'none'}; its own libraries on the link: {', '.join(sorted(system)) or 'none'}")
    print(f"SBOM: compiled in: {', '.join(catalogue.compiled_in())}; {len(set(unresolved))} unresolved")

    write_document(args.output, args.version, f"wasm-{args.product}", ["Tool: SmileInspector-generate_sbom_wasm.py"],
                   packages, files, relationships, licenses)


if __name__ == "__main__":
    main()
