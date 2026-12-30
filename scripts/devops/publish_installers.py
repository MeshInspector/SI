"""Publish the signed installers of one release to the S3 bucket of its environment.

    releases/<tag>/<sha256>/<installer>   the files
    releases/<tag>/manifest.json          what the version consists of, uploaded last

A version exists once its manifest does: whoever reads the bucket looks for manifests and never sees a version whose
files are still on the way. The hash in the path of a file lets a build that was run again after a failed upload publish
its own, different files; a manifest is never replaced, so a published version does not change.

An installer is taken only with the marker its signing workflow left beside it (codesign-windows.yml,
macos-notarize.yml), and only if the hash in the marker is the hash of the file.

Every upload is made with If-None-Match: the role CI has may do nothing else in the bucket, reading included.
"""

import argparse
import base64
import hashlib
import json
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

# platform, name of the file, what the marker of its signature is called
INSTALLERS = [
    ("windows-x64", "SmileInspectorInstaller_{version}.exe", "signed"),
    ("macos-arm64", "SmileInspector_mac_{version}.pkg", "notarized"),
]

# as versioning-release.yml ends the tag
TAG_SUFFIXES = {"dev": "-dev", "qa": "-qa", "production": ""}


def sha256_of(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def check_version(tag, app_version, environment):
    if not re.fullmatch(r"v\d+(\.\d+){3}", app_version):
        sys.exit(f"unexpected app version '{app_version}', v1.2.3.4 is expected")
    # an installer has its environment built in, and its name does not say which: the tag is all there is to tell by.
    # A build of a pull request is refused here too, its tag has a namespace in it
    expected = app_version + TAG_SUFFIXES[environment]
    if tag != expected:
        sys.exit(f"the release '{tag}' is not a build of {app_version} for {environment}, '{expected}' is expected")


def collect_files(folder, tag, app_version):
    files = []
    for platform, name_format, marker_kind in INSTALLERS:
        name = name_format.format(version=app_version)
        path = folder / name
        marker_path = folder / f"{name}.{marker_kind}.json"
        for required in (path, marker_path):
            if not required.is_file():
                sys.exit(f"the release has no {required.name}")

        sha256 = sha256_of(path)
        marker = json.loads(marker_path.read_text(encoding="utf-8"))
        if marker.get("file") != name or marker.get("sha256") != sha256:
            sys.exit(f"{name} is not the file that was {marker_kind}: its sha256 is {sha256}, the marker says {marker}")

        files.append({
            "platform": platform,
            "name": name,
            "key": f"releases/{tag}/{sha256}/{name}",
            "size": path.stat().st_size,
            "sha256": sha256,
        })
    return files


def put_new(bucket, key, path, sha256, content_type):
    """Upload a file unless the key is taken; False if it is."""
    result = subprocess.run(
        [
            "aws", "s3api", "put-object",
            "--bucket", bucket,
            "--key", key,
            "--body", str(path),
            "--content-type", content_type,
            "--checksum-sha256", base64.b64encode(bytes.fromhex(sha256)).decode(),
            "--if-none-match", "*",
        ],
        capture_output=True, text=True,
    )
    if result.returncode == 0:
        print(f"uploaded s3://{bucket}/{key}")
        return True
    if "PreconditionFailed" in result.stderr:
        return False
    sys.exit(f"cannot upload {key}: {result.stderr.strip()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dir", type=Path, required=True, help="folder with the installers and their markers")
    parser.add_argument("--bucket", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--app-version", required=True)
    parser.add_argument("--environment", required=True, choices=TAG_SUFFIXES)
    parser.add_argument("--commit", required=True)
    args = parser.parse_args()

    check_version(args.tag, args.app_version, args.environment)
    files = collect_files(args.dir, args.tag, args.app_version)

    for file in files:
        if not put_new(args.bucket, file["key"], args.dir / file["name"], file["sha256"], "application/octet-stream"):
            # the hash is in the key, so it is the same file
            print(f"already there: {file['key']}")

    manifest = {
        "schemaVersion": 1,
        "appName": "SmileInspector",
        "version": args.app_version.removeprefix("v"),
        "tag": args.tag,
        "environment": args.environment,
        "commit": args.commit,
        "publishedAt": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "files": files,
    }
    manifest_path = args.dir / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    key = f"releases/{args.tag}/manifest.json"
    if not put_new(args.bucket, key, manifest_path, sha256_of(manifest_path), "application/json"):
        print(f"::warning::{args.tag} is already published and stays as it was")


if __name__ == "__main__":
    main()
