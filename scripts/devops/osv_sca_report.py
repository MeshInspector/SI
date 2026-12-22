"""Checks the third-party packages of the SBOMs of a release against OSV.dev (security-analysis.yml, job sca).

Reads every *.spdx.json of a folder (scripts/sbom/README.md), asks OSV.dev about each package it can name to it, and
writes the report into --out:
  findings.csv  one row per vulnerability and package, the products that ship the package
  coverage.csv  every package and how it was asked about - or why it could not be
  run-info.txt  the release, the date, the documents read
  osv.json      the records of the vulnerabilities found, as OSV.dev gave them

A package is asked about by what OSV.dev indexes:
  a Ubuntu package (pkg:deb/ubuntu)   by its source package and version, in the ecosystem Ubuntu:<release>[:LTS]
  a PyPI package (pkg:pypi)           by name and version
  a git commit (pkg:github, git+…@)   by the commit, which OSV.dev matches against the git ranges of its records
  a git tag or a GitHub archive URL   by the commit `git ls-remote` gives for the tag
A vcpkg port is asked about through the source it is built from (its GENERATED_FROM package). The rest - a tarball
of a project's own site, a package with no source given - OSV.dev cannot be asked about; coverage.csv lists it.

Only the standard library and git: the job runs on a bare runner.

Usage:
    python3 scripts/devops/osv_sca_report.py --sbom-dir sbom --out report --tag v1.2.3.4-dev
"""

import argparse
import concurrent.futures
import csv
import datetime
import glob
import json
import math
import os
import re
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request

OSV = "https://api.osv.dev/v1"
BATCH = 1000  # the most queries OSV.dev takes in one querybatch
SEVERITY_ORDER = ["CRITICAL", "HIGH", "MEDIUM", "LOW", "UNKNOWN"]


def osv(method, path, body=None):
    data = json.dumps(body).encode() if body is not None else None
    request = urllib.request.Request(OSV + path, data=data, method=method,
                                     headers={"Content-Type": "application/json", "Accept": "application/json"})
    for attempt in range(3):
        try:
            with urllib.request.urlopen(request, timeout=120) as response:
                return json.loads(response.read().decode())
        except urllib.error.HTTPError as error:
            if error.code < 500 or attempt == 2:
                sys.exit(f"OSV.dev {method} {path}: HTTP {error.code}\n{error.read().decode(errors='replace')[:2000]}")
        except urllib.error.URLError as error:
            if attempt == 2:
                sys.exit(f"OSV.dev {method} {path}: {error.reason}")


def purl_of(package):
    return next((r["referenceLocator"] for r in package.get("externalRefs", []) if r.get("referenceType") == "purl"), "")


def ubuntu_ecosystem(distro):
    """ubuntu-24.04 -> Ubuntu:24.04:LTS; a release of April of an even year is an LTS."""
    m = re.fullmatch(r"ubuntu-(\d\d)\.(\d\d)", distro)
    if not m:
        return None
    lts = int(m[1]) % 2 == 0 and m[2] == "04"
    return f"Ubuntu:{m[1]}.{m[2]}" + (":LTS" if lts else "")


def git_ref(package):
    """(repository URL, ref) of a package pinned in git or downloaded from a GitHub tag, or None."""
    purl, location = purl_of(package), package.get("downloadLocation", "")
    if m := re.fullmatch(r"pkg:github/([^/@]+)/([^/@]+)@([^?#]+)", purl):
        return f"https://github.com/{m[1]}/{m[2]}", urllib.parse.unquote(m[3])
    if location.endswith(".patch") or "/commit/" in location:
        return None  # a patch the port applies, not a source of its own
    if m := re.fullmatch(r"git\+(https?://[^@#]+?)(?:\.git)?@([^#]+)", location):
        return m[1], m[2]
    if m := re.fullmatch(r"https://github\.com/([^/]+)/([^/]+)/(?:archive/(?:refs/tags/)?(.+?)\.(?:tar\.gz|tar\.xz|tgz|zip)"
                         r"|releases/download/([^/]+)/.+)", location):
        return f"https://github.com/{m[1]}/{m[2]}", m[3] or m[4]
    return None


def resolve_tag(url, ref):
    """The commit of a tag, the annotated one peeled, or None when the repository has no such tag."""
    if re.fullmatch(r"[0-9a-f]{40}", ref):
        return ref
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0")
    try:
        out = subprocess.run(["git", "ls-remote", url, f"refs/tags/{ref}", f"refs/tags/{ref}^{{}}"], env=env,
                             capture_output=True, text=True, timeout=60).stdout
    except subprocess.TimeoutExpired:
        return None
    lines = dict(reversed(line.split("\t")) for line in out.splitlines() if "\t" in line)
    return lines.get(f"refs/tags/{ref}^{{}}") or lines.get(f"refs/tags/{ref}")


class Packages:
    """The packages of all documents, each with the query OSV.dev is asked, deduplicated by that query."""

    def __init__(self, folder):
        self.documents = sorted(glob.glob(os.path.join(folder, "*.spdx.json")))
        if not self.documents:
            sys.exit(f"No *.spdx.json in {folder}")
        self.rows = []  # one per (product, package): product, name, version, query key or None, how
        self.queries = {}  # query key -> query
        pending = {}  # (url, ref) -> rows waiting for the commit of a tag
        for path in self.documents:
            product = re.sub(r"_v?\d+(\.\d+)+\.spdx\.json$", "", os.path.basename(path))
            with open(path, encoding="utf-8") as file:
                doc = json.load(file)
            packages = {p["SPDXID"]: p for p in doc["packages"]}
            described = {r["relatedSpdxElement"] for r in doc["relationships"] if r["relationshipType"] == "DESCRIBES"}
            sources = {}
            for r in doc["relationships"]:
                if r["relationshipType"] == "GENERATED_FROM" and r["relatedSpdxElement"] in packages:
                    sources.setdefault(r["spdxElementId"], []).append(packages[r["relatedSpdxElement"]])
            for pid, package in packages.items():
                if pid in described or pid.startswith("SPDXRef-source-"):
                    continue  # the product itself; a source is asked about for its port
                for target in sources.get(pid, [package]):
                    self.add(product, package, target, pending)
        self.resolve(pending)

    def add(self, product, package, target, pending):
        name, version = package["name"], package.get("versionInfo", "")
        row = {"product": product, "name": name, "version": version, "key": None, "how": ""}
        self.rows.append(row)
        purl = purl_of(target)
        if m := re.fullmatch(r"pkg:deb/ubuntu/([^@]+)@([^?]+)\?(.*)", purl):
            qualifiers = urllib.parse.parse_qs(m[3])
            ecosystem = ubuntu_ecosystem(qualifiers.get("distro", [""])[0])
            source = re.fullmatch(r"Ubuntu source package (\S+) (\S+)", target.get("sourceInfo", ""))
            src_name, src_version = (source[1], source[2]) if source else (m[1], urllib.parse.unquote(m[2]))
            if ecosystem:
                self.query(row, {"package": {"name": src_name, "ecosystem": ecosystem}, "version": src_version},
                           f"{ecosystem} {src_name} {src_version}")
                return
        if m := re.fullmatch(r"pkg:pypi/([^@]+)@([^?#]+)", purl):
            self.query(row, {"package": {"name": m[1], "ecosystem": "PyPI"}, "version": m[2]}, f"PyPI {m[1]} {m[2]}")
            return
        if ref := git_ref(target):
            row["ref"] = ref
            pending.setdefault(ref, []).append(row)
            return
        row["how"] = "not covered: no source OSV.dev indexes"

    def query(self, row, query, how):
        key = json.dumps(query, sort_keys=True)
        self.queries[key] = query
        row["key"], row["how"] = key, how

    def resolve(self, pending):
        with concurrent.futures.ThreadPoolExecutor(16) as pool:
            commits = dict(zip(pending, pool.map(lambda ref: resolve_tag(*ref), pending)))
        for (url, ref), rows in pending.items():
            for row in rows:
                if commit := commits[(url, ref)]:
                    self.query(row, {"commit": commit}, f"commit {commit[:12]} ({url} {ref})")
                else:
                    row["how"] = f"not covered: no tag {ref} in {url}"


def ask(queries):
    """query key -> ids of the vulnerabilities OSV.dev has for it."""
    keys = list(queries)
    found = {}
    for start in range(0, len(keys), BATCH):
        batch = keys[start:start + BATCH]
        pending = {i: queries[k] for i, k in enumerate(batch)}
        while pending:
            answer = osv("POST", "/querybatch", {"queries": list(pending.values())})
            follow = {}
            for (i, query), result in zip(pending.items(), answer.get("results", [])):
                found.setdefault(batch[i], []).extend(v["id"] for v in result.get("vulns", []))
                if token := result.get("next_page_token"):
                    follow[i] = dict(query, page_token=token)
            pending = follow
    return found


def cvss3_score(vector):
    """The base score of a CVSS v3.x vector, by the formula of the specification."""
    metrics = dict(part.split(":", 1) for part in vector.split("/")[1:] if ":" in part)
    try:
        av = {"N": 0.85, "A": 0.62, "L": 0.55, "P": 0.2}[metrics["AV"]]
        ac = {"L": 0.77, "H": 0.44}[metrics["AC"]]
        changed = metrics["S"] == "C"
        pr = {"N": 0.85, "L": 0.68 if changed else 0.62, "H": 0.5 if changed else 0.27}[metrics["PR"]]
        ui = {"N": 0.85, "R": 0.62}[metrics["UI"]]
        c, i, a = ({"H": 0.56, "L": 0.22, "N": 0.0}[metrics[k]] for k in ("C", "I", "A"))
    except KeyError:
        return None
    iss = 1 - (1 - c) * (1 - i) * (1 - a)
    impact = 7.52 * (iss - 0.029) - 3.25 * (iss - 0.02) ** 15 if changed else 6.42 * iss
    if impact <= 0:
        return 0.0
    exploitability = 8.22 * av * ac * pr * ui
    score = min(1.08 * (impact + exploitability), 10) if changed else min(impact + exploitability, 10)
    return math.ceil(score * 10 - 1e-9) / 10


def severity(vuln):
    """(label, score or vector) of a record: CVSS v3 when it has one, else what its database calls it."""
    for item in vuln.get("severity", []):
        if item.get("type") == "CVSS_V3" and (score := cvss3_score(item.get("score", ""))) is not None:
            label = "CRITICAL" if score >= 9 else "HIGH" if score >= 7 else "MEDIUM" if score >= 4 else "LOW"
            return label, f"{score:.1f}"
    words = [item.get("score", "") for item in vuln.get("severity", []) if item.get("type") == "Ubuntu"]
    words.append(str(vuln.get("database_specific", {}).get("severity", "")))
    for word in words:
        word = word.upper().replace("MODERATE", "MEDIUM").replace("NEGLIGIBLE", "LOW")
        if word in SEVERITY_ORDER:
            return word, ""
    vector = next((item.get("score", "") for item in vuln.get("severity", [])), "")
    return "UNKNOWN", vector


def fixed_in(vuln, query):
    """The versions or commits the record says fix the package asked about."""
    fixes = []
    for affected in vuln.get("affected", []):
        package = affected.get("package", {})
        if "package" in query and (package.get("name"), package.get("ecosystem")) != \
                (query["package"]["name"], query["package"]["ecosystem"]):
            continue
        for r in affected.get("ranges", []):
            if "commit" in query and r.get("type") != "GIT":
                continue
            fixes += [e["fixed"][:12] if r.get("type") == "GIT" else e["fixed"] for e in r.get("events", []) if "fixed" in e]
    return ", ".join(dict.fromkeys(fixes))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--sbom-dir", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--run-url", default="")
    args = parser.parse_args()

    packages = Packages(args.sbom_dir)
    print(f"{len(packages.rows)} packages in {len(packages.documents)} documents, {len(packages.queries)} queries")
    found = ask(packages.queries)
    ids = sorted({i for v in found.values() for i in v})
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        vulns = dict(zip(ids, pool.map(lambda i: osv("GET", f"/vulns/{urllib.parse.quote(i)}"), ids)))

    # one finding per vulnerability and package version, with every product that ships it
    findings = {}
    for row in packages.rows:
        for vid in found.get(row["key"], []) if row["key"] else []:
            vuln = vulns[vid]
            finding = findings.setdefault((vid, row["name"], row["version"]), {
                "Severity": None, "Score": None, "Vulnerability": vid,
                "Aliases": " ".join(vuln.get("aliases", [])), "Package": row["name"], "Version": row["version"],
                "Products": [], "Fixed": fixed_in(vuln, packages.queries[row["key"]]),
                "Summary": vuln.get("summary") or (vuln.get("details") or "").split("\n")[0][:300],
            })
            finding["Severity"], finding["Score"] = severity(vuln)
            if row["product"] not in finding["Products"]:
                finding["Products"].append(row["product"])
    rows = sorted(findings.values(), key=lambda f: (SEVERITY_ORDER.index(f["Severity"]), f["Package"], f["Vulnerability"]))

    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "findings.csv"), "w", encoding="utf-8", newline="") as file:
        writer = csv.DictWriter(file, ["Severity", "Score", "Vulnerability", "Aliases", "Package", "Version",
                                       "Products", "Fixed", "Summary"])
        writer.writeheader()
        writer.writerows(dict(f, Products=" ".join(f["Products"])) for f in rows)

    coverage = {}
    for row in packages.rows:
        entry = coverage.setdefault((row["name"], row["version"], row["how"]), [])
        if row["product"] not in entry:
            entry.append(row["product"])
    with open(os.path.join(args.out, "coverage.csv"), "w", encoding="utf-8", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["Package", "Version", "Covered", "Query", "Products"])
        for (name, version, how), products in sorted(coverage.items()):
            writer.writerow([name, version, "no" if how.startswith("not covered") else "yes", how, " ".join(products)])

    with open(os.path.join(args.out, "osv.json"), "w", encoding="utf-8") as file:
        json.dump(vulns, file, indent=1)

    counts = {s: sum(1 for f in rows if f["Severity"] == s) for s in SEVERITY_ORDER}
    uncovered = sorted({(n, v) for n, v, how in coverage if how.startswith("not covered")})
    with open(os.path.join(args.out, "run-info.txt"), "w", encoding="utf-8") as file:
        file.write("\n".join([
            f"Release    : {args.tag}",
            f"Run        : {args.run_url}",
            f"Date (UTC) : {datetime.datetime.now(datetime.timezone.utc):%Y-%m-%d %H:%M}",
            "Database   : OSV.dev (api.osv.dev/v1)",
            f"Documents  : {' '.join(os.path.basename(d) for d in packages.documents)}",
            f"Packages   : {len(coverage)}, {len(uncovered)} not covered",
            f"Findings   : {len(rows)} ({', '.join(f'{s} {n}' for s, n in counts.items() if n)})",
        ]) + "\n")

    print(f"{len(rows)} vulnerabilities: {counts}; {len(uncovered)} packages not covered")
    if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(summary, "a", encoding="utf-8") as file:
            file.write(f"## SCA (OSV.dev): {len(rows)} vulnerabilities\n\nRelease `{args.tag}`, "
                       f"{len(coverage)} packages, {len(uncovered)} not covered\n\n")
            if rows:
                file.write("| Severity | Vulnerability | Package | Version | Products | Fixed |\n|---|---|---|---|---|---|\n")
                for f in rows:
                    file.write(f"| {f['Severity']} {f['Score']} | [{f['Vulnerability']}](https://osv.dev/vulnerability/"
                               f"{f['Vulnerability']}) | {f['Package']} | {f['Version']} | {' '.join(f['Products'])} "
                               f"| {f['Fixed']} |\n")
    if output := os.environ.get("GITHUB_OUTPUT"):
        with open(output, "a", encoding="utf-8") as file:
            file.write(f"vulnerabilities={len(rows)}\n")


if __name__ == "__main__":
    main()
