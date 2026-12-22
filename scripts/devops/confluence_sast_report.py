"""Publishes the report of the MSVC static analysis (security-analysis.yml) to Confluence.

One page per analyzed release, "SAST <tag>", under the page of its kind: Security Reports / SAST / Release SAST for
production and next, Security Reports / SAST / Dev SAST for the rest. A second run on the same tag updates that page
and its attachments instead of making another. The page holds the number of findings, the run it came from, the
findings themselves and, attached, the report: StaticAnalysis_<version>.zip (the SARIF logs), findings.csv and
run-info.txt.

The parent page keeps an index of them: a table after the anchor macro "sast-reports", a row per release - version,
number of findings, date, commit, link to the page - the newest on top; a release run again gets its row replaced.
The anchor and the table are added at the end of the page the first time; the rest of the page is left as people
wrote it, and the table can be moved anywhere on the page together with its anchor.

The parent page is found by its title, which Confluence keeps unique within a space, and checked to sit under the
folders of the path; a page id given with --parent-id skips the lookup.

The bot authenticates with a scoped API token of an Atlassian service account, which only the API gateway
(api.atlassian.com/ex/confluence/<cloud id>) accepts. The token needs read:page:confluence, write:page:confluence,
read:folder:confluence (for the check of the path, which is skipped without it), read:attachment:confluence and write:attachment:confluence.

Only the standard library: the job runs on a bare runner.

Usage:
    ATLASSIAN_EMAIL=... ATLASSIAN_TOKEN=... python3 scripts/devops/confluence_sast_report.py \
        --cloud-id <id> --site meshinspector.atlassian.net --space-id 393220 \
        --parent-path "Security Reports/SAST/Dev SAST" --report-dir report --zip StaticAnalysis_v1.2.3.4.zip \
        --tag v1.2.3.4-dev --environment dev --repository MeshInspector/SI --sha <sha> --run-url <url>
"""

import argparse
import base64
import csv
import html
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
import uuid
from collections import Counter

MAX_TABLE_ROWS = 500  # the rest of them stays in findings.csv

INDEX_ANCHOR = "sast-reports"
INDEX_HEADER = "<tr><th>Version</th><th>Findings</th><th>Date (UTC)</th><th>Commit</th><th>Report</th></tr>"
ANCHOR_RE = re.compile(r'<ac:structured-macro\b[^>]*\bac:name="anchor"[^>]*>(?:(?!</ac:structured-macro>).)*</ac:structured-macro>', re.S)
TABLE_RE = re.compile(r"<table\b.*?</table>", re.S)
ROW_RE = re.compile(r"<tr\b.*?</tr>", re.S)
TBODY_RE = re.compile(r"<tbody\b[^>]*>.*</tbody>", re.S)


class Confluence:
    def __init__(self, cloud_id, email, token):
        self.base = f"https://api.atlassian.com/ex/confluence/{cloud_id}/wiki"
        credentials = base64.b64encode(f"{email}:{token}".encode()).decode()
        self.headers = {"Authorization": f"Basic {credentials}", "Accept": "application/json"}

    def request(self, method, path, query=None, body=None, files=None, tolerate=()):
        """The json of the answer; None for an HTTP error listed in tolerate, any other one ends the script."""
        url = self.base + path
        if query:
            url += "?" + urllib.parse.urlencode(query)
        headers = dict(self.headers)
        data = None
        if files is not None:
            boundary = uuid.uuid4().hex
            data = multipart(boundary, files)
            headers["Content-Type"] = f"multipart/form-data; boundary={boundary}"
            headers["X-Atlassian-Token"] = "no-check"
        elif body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(url, data=data, headers=headers, method=method)
        try:
            with urllib.request.urlopen(request, timeout=120) as response:
                text = response.read().decode()
        except urllib.error.HTTPError as error:
            if error.code in tolerate:
                return None
            sys.exit(f"{method} {path}: HTTP {error.code}\n{error.read().decode(errors='replace')[:2000]}")
        return json.loads(text) if text else {}

    def page(self, page_id):
        return self.request("GET", f"/api/v2/pages/{page_id}")

    def find_page(self, space_id, title):
        found = self.request("GET", "/api/v2/pages", {"space-id": space_id, "title": title, "status": "current"})
        results = found.get("results", [])
        return results[0] if results else None


def multipart(boundary, files):
    parts = []
    for name, content in files:
        parts.append(
            f"--{boundary}\r\n"
            f'Content-Disposition: form-data; name="file"; filename="{name}"\r\n'
            "Content-Type: application/octet-stream\r\n\r\n".encode()
            + content
            + b"\r\n"
        )
    # one flag per file: Confluence refuses any other number of them
    for _ in files:
        parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="minorEdit"\r\n\r\ntrue\r\n'.encode())
    parts.append(f"--{boundary}--\r\n".encode())
    return b"".join(parts)


def resolve_parent(confluence, space_id, path):
    """The id of the last page of path, checked to sit under the rest of it.

    The check walks up the parentId of each item: the ancestors endpoint needs a scope of its own
    (read:hierarchical-content:confluence). A parent the token may not read ends the check with a warning only:
    the title alone already names one page of the space."""
    *folders, title = [part.strip() for part in path.split("/") if part.strip()]
    page = confluence.find_page(space_id, title)
    if not page:
        sys.exit(f"No page '{title}' in space {space_id}")

    titles = []
    item = confluence.page(page["id"])
    while item and item.get("parentId") and len(titles) < 20:
        kind = {"page": "pages", "folder": "folders"}.get(item.get("parentType"))
        if not kind:
            break
        parent = confluence.request("GET", f"/api/v2/{kind}/{item['parentId']}", tolerate=(401, 403))
        if parent is None:
            print(f"::warning::Cannot read the {item.get('parentType')} {item['parentId']} above '{title}' with this "
                  f"token: its place under {' / '.join(folders)} is not checked")
            return page["id"]
        titles.append(parent.get("title"))
        item = parent

    missing = [folder for folder in folders if folder not in titles]
    if missing:
        sys.exit(f"Page '{title}' ({page['id']}) is not under {' / '.join(folders)}: above it are {titles}")
    return page["id"]


def read_run_info(path):
    info = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8-sig") as file:
            for line in file:
                key, _, value = line.partition(":")
                if value:
                    info[key.strip()] = value.strip()
    return info


def read_findings(path):
    with open(path, encoding="utf-8-sig", newline="") as file:
        return list(csv.DictReader(file))


def e(text):
    return html.escape(str(text), quote=True)


def status_macro(text, colour):
    return (
        '<ac:structured-macro ac:name="status">'
        f'<ac:parameter ac:name="colour">{colour}</ac:parameter>'
        f'<ac:parameter ac:name="title">{e(text)}</ac:parameter>'
        "</ac:structured-macro>"
    )


def link(url, text):
    return f'<a href="{e(url)}">{e(text)}</a>' if url else e(text)


def page_body(args, findings, info):
    repository_url = f"https://github.com/{args.repository}"
    release_url = f"{repository_url}/releases/tag/{args.tag}"
    count = len(findings)

    rows = [
        ("Findings (potential vulnerabilities)", status_macro(f"{count} found", "Red" if count else "Green")),
        ("Release", link(release_url, args.tag)),
        ("Environment", e(args.environment)),
        ("Commit", link(f"{repository_url}/commit/{args.sha}", args.sha)),
        ("Run", link(args.run_url, args.run_url)),
        ("Date (UTC)", e(info.get("Date (UTC)", ""))),
        ("Tool", e(f"MSVC Code Analysis (/analyze), MSVC {info.get('MSVC', '?')}, Visual Studio {info.get('VS', '?')}")),
        ("Ruleset", e(info.get("Ruleset", ""))),
    ]
    out = ["<h2>Summary</h2>", "<table><tbody>"]
    out += [f"<tr><th>{e(name)}</th><td>{value}</td></tr>" for name, value in rows]
    out.append("</tbody></table>")

    if findings:
        out += ["<h2>Findings by warning</h2>", "<table><tbody><tr><th>Warning</th><th>Count</th><th>Example</th></tr>"]
        by_code = Counter(finding["Code"] for finding in findings)
        for code, number in by_code.most_common():
            example = next(finding for finding in findings if finding["Code"] == code)
            docs = f"https://learn.microsoft.com/cpp/code-quality/{code.lower()}"
            out.append(f"<tr><td>{link(docs, code)}</td><td>{number}</td><td>{e(example['Message'])}</td></tr>")
        out.append("</tbody></table>")

        out += ["<h2>Findings</h2>", "<table><tbody><tr><th>Warning</th><th>Location</th><th>Message</th></tr>"]
        for finding in findings[:MAX_TABLE_ROWS]:
            file = finding["File"].replace("\\", "/")
            location = f"{file}:{finding['Line']}"
            url = f"{repository_url}/blob/{args.sha}/{urllib.parse.quote(file)}#L{finding['Line']}"
            out.append(f"<tr><td>{e(finding['Code'])}</td><td>{link(url, location)}</td><td>{e(finding['Message'])}</td></tr>")
        out.append("</tbody></table>")
        if count > MAX_TABLE_ROWS:
            out.append(f"<p>{count - MAX_TABLE_ROWS} more in findings.csv.</p>")

    out += [
        "<h2>Report files</h2>",
        "<p>StaticAnalysis_&lt;version&gt;.zip holds the SARIF log of every source file; findings.csv lists the "
        "findings of our code, deduplicated; run-info.txt names the commit, the run and the tools.</p>",
        '<ac:structured-macro ac:name="attachments"><ac:parameter ac:name="upload">false</ac:parameter></ac:structured-macro>',
    ]
    return "".join(out)


def index_row(args, title, count, info):
    commit = f"https://github.com/{args.repository}/commit/{args.sha}"
    return (
        f"<tr><td>{e(args.tag)}</td>"
        f"<td>{status_macro(str(count), 'Red' if count else 'Green')}</td>"
        f"<td>{e(info.get('Date (UTC)', ''))}</td>"
        f"<td>{link(commit, args.sha[:10])}</td>"
        f'<td><ac:link><ri:page ri:content-title="{e(title)}" /></ac:link></td></tr>'
    )


def updated_index(body, title, row, index_anchor=INDEX_ANCHOR, index_header=INDEX_HEADER):
    """body with row on top of the index table, in place of the row of the same report if there is one."""
    anchor = next((match for match in ANCHOR_RE.finditer(body) if f">{index_anchor}<" in match.group(0)), None)
    new_table = f"<table><tbody>{index_header}{row}</tbody></table>"
    if anchor is None:
        macro = f'<ac:structured-macro ac:name="anchor"><ac:parameter ac:name="">{index_anchor}</ac:parameter></ac:structured-macro>'
        return body + "<h2>Reports</h2>" + macro + new_table
    table = TABLE_RE.search(body, anchor.end())
    if table is None:
        return body[:anchor.end()] + new_table + body[anchor.end():]

    old = table.group(0)
    marker = f'ri:content-title="{e(title)}"'
    rows = [r for r in ROW_RE.findall(old) if marker not in r]
    header = [r for r in rows if "<th" in r] or [index_header]
    data = [r for r in rows if "<th" not in r]
    tbody = "<tbody>" + "".join(header) + row + "".join(data) + "</tbody>"
    new = TBODY_RE.sub(lambda _: tbody, old, count=1) if TBODY_RE.search(old) else new_table
    return body[:table.start()] + new + body[table.end():]


def update_index(confluence, parent_id, title, row, run_url, index_anchor=INDEX_ANCHOR, index_header=INDEX_HEADER):
    # another run may write the page in between: its version then no longer follows ours, and we read it again
    for _ in range(5):
        parent = confluence.request("GET", f"/api/v2/pages/{parent_id}", {"body-format": "storage"})
        body = updated_index(parent["body"]["storage"]["value"], title, row, index_anchor, index_header)
        written = confluence.request("PUT", f"/api/v2/pages/{parent_id}", tolerate=(409,), body={
            "id": parent_id,
            "status": "current",
            "title": parent["title"],
            "body": {"representation": "storage", "value": body},
            "version": {"number": parent["version"]["number"] + 1, "message": f"{title}: {run_url}"},
        })
        if written is not None:
            print(f"Index of '{parent['title']}' ({parent_id}) updated")
            return
    sys.exit(f"Could not update the index of page {parent_id}: it kept changing")


def publish(confluence, args, title, body, attachments, row, index_anchor=INDEX_ANCHOR, index_header=INDEX_HEADER):
    """Creates the page of a report under the parent of args, or updates the one of that title, attaches the files
    that exist, puts row into the index of the parent and writes the url of the page to GITHUB_OUTPUT."""
    parent_id = args.parent_id or resolve_parent(confluence, args.space_id, args.parent_path)
    existing = confluence.find_page(args.space_id, title)
    if existing:
        current = confluence.page(existing["id"])
        page = confluence.request("PUT", f"/api/v2/pages/{existing['id']}", body={
            "id": existing["id"],
            "status": "current",
            "title": title,
            "body": body,
            "version": {"number": current["version"]["number"] + 1, "message": f"Run {args.run_url}"},
        })
        print(f"Updated page '{title}' ({page['id']})")
    else:
        page = confluence.request("POST", "/api/v2/pages", body={
            "spaceId": args.space_id,
            "status": "current",
            "title": title,
            "parentId": parent_id,
            "body": body,
        })
        print(f"Created page '{title}' ({page['id']}) under {args.parent_path}")

    files = []
    for path in attachments:
        if os.path.exists(path):
            with open(path, "rb") as file:
                files.append((os.path.basename(path), file.read()))
    # PUT creates an attachment or adds a version to the one of the same name
    confluence.request("PUT", f"/rest/api/content/{page['id']}/child/attachment", files=files)
    print(f"Attached {', '.join(name for name, _ in files)}")

    update_index(confluence, parent_id, title, row, args.run_url, index_anchor, index_header)

    url = f"https://{args.site}/wiki/pages/viewpage.action?pageId={page['id']}"
    webui = page.get("_links", {}).get("webui")
    if webui:
        url = f"https://{args.site}/wiki{webui}"
    print(f"Page: {url}")
    output = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as file:
            file.write(f"url={url}\n")
    return page


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--cloud-id", required=True)
    parser.add_argument("--site", required=True, help="e.g. meshinspector.atlassian.net, for the link to the page")
    parser.add_argument("--space-id", required=True)
    parser.add_argument("--parent-path", required=True, help="Security Reports/SAST/Dev SAST")
    parser.add_argument("--parent-id", default="", help="skips the lookup of --parent-path")
    parser.add_argument("--report-dir", required=True, help="holds findings.csv and run-info.txt")
    parser.add_argument("--zip", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--environment", required=True)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--run-url", default="")
    args = parser.parse_args()

    email = os.environ.get("ATLASSIAN_EMAIL")
    token = os.environ.get("ATLASSIAN_TOKEN")
    if not email or not token:
        sys.exit("ATLASSIAN_EMAIL and ATLASSIAN_TOKEN are required")
    confluence = Confluence(args.cloud_id, email, token)

    findings = read_findings(os.path.join(args.report_dir, "findings.csv"))
    info = read_run_info(os.path.join(args.report_dir, "run-info.txt"))
    title = f"SAST {args.tag}"
    body = {"representation": "storage", "value": page_body(args, findings, info)}

    files = [args.zip, os.path.join(args.report_dir, "findings.csv"), os.path.join(args.report_dir, "run-info.txt")]
    publish(confluence, args, title, body, files, index_row(args, title, len(findings), info))
    print(f"findings: {len(findings)}")


if __name__ == "__main__":
    main()
