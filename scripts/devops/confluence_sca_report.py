"""Publishes the report of the check of third-party packages against OSV.dev (security-analysis.yml, job sca).

One page per release, "SCA <tag>", under Security Scan / SCA / Release SCA for production and next, under
Security Scan / SCA / Dev SCA for the rest; a run on the same tag again updates that page. The page holds the
vulnerabilities found by severity and package, the packages OSV.dev could not be asked about and, attached, the
report: SCA_<version>.zip (the report with the SBOMs it read), findings.csv, coverage.csv and run-info.txt.

The parent page keeps an index of them after the anchor "sca-reports", kept as the SAST one is: a row per release -
version, vulnerabilities, date, commit, link to the page - the newest on top.

The pages, the token and its scopes are those of the SAST report: see confluence_sast_report.py.

Usage:
    ATLASSIAN_EMAIL=... ATLASSIAN_TOKEN=... python3 scripts/devops/confluence_sca_report.py \
        --cloud-id <id> --site meshinspector.atlassian.net --space-id 393220 \
        --parent-path "Security Scan/SCA/Dev SCA" --report-dir report --zip SCA_v1.2.3.4.zip \
        --tag v1.2.3.4-dev --environment dev --repository MeshInspector/SI --sha <sha> --run-url <url>
"""

import argparse
import csv
import os
import sys
from collections import Counter

from confluence_sast_report import Confluence, e, link, publish, read_run_info, status_macro

MAX_TABLE_ROWS = 500  # the rest of them stays in findings.csv
SEVERITY_COLOURS = {"CRITICAL": "Red", "HIGH": "Red", "MEDIUM": "Yellow", "LOW": "Grey", "UNKNOWN": "Grey"}
INDEX_ANCHOR = "sca-reports"
INDEX_HEADER = "<tr><th>Version</th><th>Vulnerabilities</th><th>Date (UTC)</th><th>Commit</th><th>Report</th></tr>"


def read_csv(path):
    with open(path, encoding="utf-8", newline="") as file:
        return list(csv.DictReader(file))


def page_body(args, findings, coverage, info):
    release_url = f"https://github.com/{args.repository}/releases/tag/{args.tag}"
    by_severity = Counter(f["Severity"] for f in findings)
    worst = next((s for s in SEVERITY_COLOURS if by_severity[s]), None)
    uncovered = [c for c in coverage if c["Covered"] == "no"]
    packages = {(c["Package"], c["Version"]) for c in coverage}

    rows = [
        ("Vulnerabilities", status_macro(f"{len(findings)} found", SEVERITY_COLOURS[worst] if worst else "Green")),
        ("By severity", " ".join(status_macro(f"{s} {by_severity[s]}", SEVERITY_COLOURS[s])
                                 for s in SEVERITY_COLOURS if by_severity[s]) or "-"),
        ("Packages", e(f"{len(packages)} checked, {len({(c['Package'], c['Version']) for c in uncovered})} not covered by OSV.dev")),
        ("Release", link(release_url, args.tag)),
        ("Environment", e(args.environment)),
        ("Run", link(args.run_url, args.run_url)),
        ("Date (UTC)", e(info.get("Date (UTC)", ""))),
        ("Database", link("https://osv.dev", "OSV.dev")),
        ("SBOMs", e(info.get("Documents", ""))),
    ]
    out = ["<h2>Summary</h2>", "<table><tbody>"]
    out += [f"<tr><th>{e(name)}</th><td>{value}</td></tr>" for name, value in rows]
    out.append("</tbody></table>")
    out.append("<p>A package pinned by a git commit or tag is matched by commit against the git ranges of OSV.dev's "
               "records. Such a record may name the upstream repository for a flaw of a binding or a wrapper of it "
               "(a Perl or Python module bundling the library): each finding needs a look before it is acted on.</p>")

    if findings:
        out += ["<h2>Vulnerabilities</h2>", "<table><tbody><tr><th>Severity</th><th>Vulnerability</th><th>Package</th>"
                "<th>Version</th><th>Products</th><th>Fixed in</th><th>Summary</th></tr>"]
        for f in findings[:MAX_TABLE_ROWS]:
            severity = status_macro(f"{f['Severity']} {f['Score']}".strip(), SEVERITY_COLOURS.get(f["Severity"], "Grey"))
            vulnerability = link(f"https://osv.dev/vulnerability/{f['Vulnerability']}", f["Vulnerability"])
            if f["Aliases"]:
                vulnerability += f"<br/>{e(f['Aliases'])}"
            out.append(f"<tr><td>{severity}</td><td>{vulnerability}</td><td>{e(f['Package'])}</td>"
                       f"<td>{e(f['Version'])}</td><td>{e(f['Products'])}</td><td>{e(f['Fixed'])}</td>"
                       f"<td>{e(f['Summary'])}</td></tr>")
        out.append("</tbody></table>")
        if len(findings) > MAX_TABLE_ROWS:
            out.append(f"<p>{len(findings) - MAX_TABLE_ROWS} more in findings.csv.</p>")

    if uncovered:
        out += ["<h2>Not covered by OSV.dev</h2>",
                "<p>Packages with no source OSV.dev indexes - a tarball of the project's own site, no source given. "
                "They are not checked here.</p>",
                "<table><tbody><tr><th>Package</th><th>Version</th><th>Reason</th><th>Products</th></tr>"]
        for c in uncovered:
            reason = c["Query"].removeprefix("not covered: ")
            out.append(f"<tr><td>{e(c['Package'])}</td><td>{e(c['Version'])}</td><td>{e(reason)}</td>"
                       f"<td>{e(c['Products'])}</td></tr>")
        out.append("</tbody></table>")

    out += [
        "<h2>Report files</h2>",
        "<p>SCA_&lt;version&gt;.zip holds the report and the SBOMs it read; findings.csv lists the vulnerabilities, "
        "coverage.csv every package and how OSV.dev was asked about it; run-info.txt names the release and the "
        "run.</p>",
        '<ac:structured-macro ac:name="attachments"><ac:parameter ac:name="upload">false</ac:parameter></ac:structured-macro>',
    ]
    return "".join(out)


def index_row(args, title, findings, info):
    by_severity = Counter(f["Severity"] for f in findings)
    worst = next((s for s in SEVERITY_COLOURS if by_severity[s]), None)
    breakdown = ", ".join(f"{s.lower()} {by_severity[s]}" for s in SEVERITY_COLOURS if by_severity[s])
    commit = f"https://github.com/{args.repository}/commit/{args.sha}"
    return (
        f"<tr><td>{e(args.tag)}</td>"
        f"<td>{status_macro(str(len(findings)), SEVERITY_COLOURS[worst] if worst else 'Green')} {e(breakdown)}</td>"
        f"<td>{e(info.get('Date (UTC)', ''))}</td>"
        f"<td>{link(commit, args.sha[:10])}</td>"
        f'<td><ac:link><ri:page ri:content-title="{e(title)}" /></ac:link></td></tr>'
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--cloud-id", required=True)
    parser.add_argument("--site", required=True, help="e.g. meshinspector.atlassian.net, for the link to the page")
    parser.add_argument("--space-id", required=True)
    parser.add_argument("--parent-path", required=True, help="Security Scan/SCA/Dev SCA")
    parser.add_argument("--parent-id", default="", help="skips the lookup of --parent-path")
    parser.add_argument("--report-dir", required=True, help="holds findings.csv, coverage.csv and run-info.txt")
    parser.add_argument("--zip", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--environment", required=True)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--sha", required=True, help="the commit of the release")
    parser.add_argument("--run-url", default="")
    args = parser.parse_args()

    email = os.environ.get("ATLASSIAN_EMAIL")
    token = os.environ.get("ATLASSIAN_TOKEN")
    if not email or not token:
        sys.exit("ATLASSIAN_EMAIL and ATLASSIAN_TOKEN are required")
    confluence = Confluence(args.cloud_id, email, token)

    findings = read_csv(os.path.join(args.report_dir, "findings.csv"))
    coverage = read_csv(os.path.join(args.report_dir, "coverage.csv"))
    info = read_run_info(os.path.join(args.report_dir, "run-info.txt"))
    body = {"representation": "storage", "value": page_body(args, findings, coverage, info)}
    files = [args.zip] + [os.path.join(args.report_dir, n) for n in ("findings.csv", "coverage.csv", "run-info.txt")]
    title = f"SCA {args.tag}"
    publish(confluence, args, title, body, files, index_row(args, title, findings, info), INDEX_ANCHOR, INDEX_HEADER)
    print(f"vulnerabilities: {len(findings)}")


if __name__ == "__main__":
    main()
