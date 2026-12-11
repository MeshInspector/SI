#!/usr/bin/env python3
"""Deploy DEFAULT configurations for an application to the Configuration Service.

The Configuration Service (https://api.<env>.meshlib.io) stores per-application
configuration files that SmileInspector downloads on start-up (see
source/SmileInspectorCommonPlugins/PreloadPlugin.cpp and ConfigServiceManager.cpp).

This script seeds a configuration set for one app. The scope is chosen with
--type (effective merge priority USER > ACCOUNT > DEFAULT):
    DEFAULT  - global default set (no uid needed)
    ACCOUNT  - account-scoped; requires --account-uid <UUID>
    USER     - user-scoped;    requires --user-uid <UUID> (and optionally
               --account-uid to also bind it to an account)
The files seeded are:

    0) manifest.json        - the closed library repository's / --manifest (real content)
    1) AppConfigDiff.json    - the closed library repository's (our attachment auto-placement preset),
                               an empty JSON document "{}" when it has none
       UserTheme.json        \ - uploaded as an empty JSON document  "{}"
       UserStyles.json       /
    2) IconsDiff.zip         - uploaded as an empty (but valid) zip archive
    3) every teeth library    *.zip found under the teeth libraries folder
    4) every attachments      *.zip found under the attachments libraries folder

The libraries, the manifest and AppConfigDiff.json are not in this (open) repository: they are in the
closed LibrarySmileInspector - libraries/, attachments/, manifest.json and AppConfigDiff.json at its root -
checked out next to this one, or wherever --library-repo says.

Each file is published with `configName` == its file name, which is exactly how
the application requests it back from the service.

Upload is the documented 3-step presigned flow:
    POST /v1/configurations/uploads/presigned-urls   -> uploadToken + presignedUrl
    PUT  <presignedUrl>                              (raw file bytes -> S3)
    POST /v1/configurations/uploads/complete         {uploadToken}

API docs: https://api.dev.meshlib.io/configurations-docs/private/index.html

Usage:
    python scripts/deploy_default_configuration.py \\
        --environment dev \\
        --application SmileInspector \\
        --version 1.0.0.0 \\
        --type DEFAULT \\
        --token "<JWT>"            # or set CONFIG_SERVICE_TOKEN

Only the Python standard library is required.
"""

import argparse
import hashlib
import io
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

# --- Static facts taken from the codebase -----------------------------------

# WebSettings.cpp / GeneralConfig.json (technical.WebServices.<env>.WebConfigurationServiceUrl)
ENVIRONMENTS = {
    "dev": "https://api.dev.meshlib.io",
    "qa": "https://api.qa.meshlib.io",
    "production": "https://api.meshlib.io",
}

# auth-api exchanges a refresh token for an access token, whichever identity
# provider issued it: WebApiUrl + "/auth/refresh", as WebAuthorization.cpp does.

# Refresh token saved by the desktop app (WebAuthorization.cpp saveAuthToken):
# %APPDATA%/SmileInspector/Token/.token  ->  {"login":..., "token":<refreshToken>}
DEFAULT_TOKEN_FILE = os.path.join(
    os.environ.get("APPDATA", ""), "SmileInspector", "Token", ".token")

# Utils/SystemUtils.cpp applicationName(); accepted but not enforced.
KNOWN_APPLICATIONS = [
    "SmileInspector",
    "SmileInspectorViewer",
    "SmileInspectorPatientViewer",
    "OraCAD",
]

# ConfigurationService.cpp file-name constants.
CONFIG_FILE = "AppConfigDiff.json"   # getConfigFileName()
THEME_FILE = "UserTheme.json"        # getThemeFileName()
STYLES_FILE = "UserStyles.json"      # getStylesFileName()
ICONS_FILE = "IconsDiff.zip"         # getIconsFileName()
MANIFEST_FILE = "manifest.json"      # Utils/Dictionary.h MANIFEST_FILE_NAME

EMPTY_JSON_FILES = [THEME_FILE, STYLES_FILE]

# The closed repository of libraries, and where its parts lie in it. The manifest lists both library kinds, whose
# folders sit next to it, so neither of them owns it.
DEFAULT_LIBRARY_REPO = "../LibrarySmileInspector"
LIBRARY_REPO_TEETH_DIR = "libraries"
LIBRARY_REPO_ATTACHMENTS_DIR = "attachments"

# Base teeth libraries deployed unless --need_additional_library: the orthodontic two; the rest are of veneers.
BASE_TEETH_LIBRARIES = ["Simple.zip", "RealRoots.zip"]

MIME_JSON = "application/json"
MIME_ZIP = "application/zip"

REPO_ROOT = Path(__file__).resolve().parent.parent

HTTP_TIMEOUT = 600  # seconds (library zips can be several MB)


# --- Small helpers -----------------------------------------------------------

def log(msg):
    print(msg, flush=True)


def mime_for(name):
    return MIME_ZIP if name.lower().endswith(".zip") else MIME_JSON


def empty_zip_bytes():
    """Return the bytes of a valid, empty zip archive (22-byte EOCD record)."""
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w"):
        pass
    return buf.getvalue()


class ApiError(Exception):
    def __init__(self, message, status=None):
        super().__init__(message)
        self.status = status


def _request(method, url, token=None, json_body=None, raw_body=None,
             content_type=None, timeout=HTTP_TIMEOUT):
    """Perform an HTTP request and return (status, parsed_json_or_None)."""
    data = None
    headers = {"Accept": "application/json"}
    if json_body is not None:
        data = json.dumps(json_body).encode("utf-8")
        headers["Content-Type"] = "application/json"
    elif raw_body is not None:
        data = raw_body
        if content_type:
            headers["Content-Type"] = content_type
    if token:
        headers["Authorization"] = "Bearer " + token

    req = urllib.request.Request(url, data=data, method=method, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            body = resp.read()
            parsed = None
            if body:
                try:
                    parsed = json.loads(body.decode("utf-8"))
                except (ValueError, UnicodeDecodeError):
                    parsed = None
            return resp.status, parsed
    except urllib.error.HTTPError as e:
        detail = ""
        try:
            detail = e.read().decode("utf-8", errors="replace")
        except Exception:
            pass
        raise ApiError(f"HTTP {e.code} {method} {url}\n{detail}", status=e.code) from None
    except urllib.error.URLError as e:
        raise ApiError(f"Network error for {method} {url}: {e.reason}") from None


# --- Authentication ----------------------------------------------------------

def read_refresh_token_file(path):
    """Read the refresh token from the app's .token file ({login, token})."""
    p = Path(path)
    if not p.is_file():
        raise SystemExit(f"refresh token file not found: {p}")
    try:
        data = json.loads(p.read_text(encoding="utf-8"))
    except (ValueError, OSError) as e:
        raise SystemExit(f"cannot read refresh token file {p}: {e}")
    token = (data or {}).get("token", "").strip()
    if not token:
        raise SystemExit(f"no 'token' field in {p}")
    log(f"Using refresh token from {p} (login: {data.get('login', '?')})")
    return token


def auth_api_get_access_token(environment, refresh_token):
    """Exchange a refresh token for an access token through auth-api.

    Mirrors WebAuthorization.cpp: POST <WebApiUrl>/auth/refresh with
    {"refreshToken": ...}, returns accessToken.
    """
    url = f"{ENVIRONMENTS[environment]}/v1/auth/refresh"
    body = json.dumps({"refreshToken": refresh_token}).encode("utf-8")
    req = urllib.request.Request(url, data=body, method="POST",
                                headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            parsed = json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        detail = ""
        try:
            detail = e.read().decode("utf-8", errors="replace")
        except Exception:
            pass
        raise SystemExit(
            f"Token refresh failed (HTTP {e.code}) for env '{environment}'.\n"
            f"{detail}\n"
            f"Hint: the refresh token must come from the SAME environment; "
            f"re-login in the app if it expired.")
    token = parsed.get("accessToken")
    if not token:
        raise SystemExit(f"auth-api response has no accessToken: {parsed!r}")
    log(f"Obtained access token from auth-api (env: {environment}).")
    return token


def resolve_token(args):
    """Resolve the bearer access token from the chosen source, or None."""
    if args.token:
        return args.token
    if args.refresh_token:
        return auth_api_get_access_token(args.environment, args.refresh_token.strip())
    if args.refresh_token_file:
        refresh = read_refresh_token_file(args.refresh_token_file)
        return auth_api_get_access_token(args.environment, refresh)
    return None


# --- Configuration Service operations ---------------------------------------

def _presigned_put(presigned_url, content, mime):
    """Upload raw bytes to the presigned S3 URL (no Authorization header)."""
    status = _request("PUT", presigned_url, raw_body=content, content_type=mime)[0]
    if status not in (200, 201, 204):
        raise ApiError(f"Presigned PUT returned HTTP {status}")


def find_config_uid(base_url, token, app_name, config_name, version,
                    config_type="DEFAULT", account_uid=None, user_uid=None):
    """Return the uid of an existing configuration of config_type, or None."""
    params = {
        "type": config_type,
        "searchTerm": config_name,
        "page": 0,
        "size": 200,
    }
    if account_uid:
        params["accountUid"] = account_uid
    if user_uid:
        params["userUid"] = user_uid
    query = urllib.parse.urlencode(params)
    _, data = _request("GET", f"{base_url}/v1/configurations?{query}", token=token)
    for item in (data or {}).get("items", []):
        if (item.get("appName") == app_name
                and item.get("configName") == config_name
                and item.get("version") == version
                and (item.get("type") or "").lower() == config_type.lower()
                and (not account_uid or item.get("accountUid") == account_uid)
                and (not user_uid or item.get("userUid") == user_uid)):
            return item.get("uid")
    return None


def _create(base_url, token, app_name, config_name, version, mime, content,
            config_type="DEFAULT", account_uid=None, user_uid=None):
    body = {
        "appName": app_name, "configName": config_name, "version": version,
        "mimeType": mime, "type": config_type,
    }
    if account_uid:
        body["accountUid"] = account_uid
    if user_uid:
        body["userUid"] = user_uid
    _, init = _request(
        "POST", f"{base_url}/v1/configurations/uploads/presigned-urls",
        token=token, json_body=body)
    if not init or "presignedUrl" not in init or "uploadToken" not in init:
        raise ApiError(f"Unexpected presigned-urls response: {init!r}")
    _presigned_put(init["presignedUrl"], content, mime)
    _, done = _request(
        "POST", f"{base_url}/v1/configurations/uploads/complete",
        token=token, json_body={"uploadToken": init["uploadToken"]})
    log(f"     created (uid {(done or {}).get('uid', '?')})")


def _update(base_url, token, uid, mime, content):
    _, init = _request(
        "POST", f"{base_url}/v1/configurations/{uid}/uploads/presigned-urls",
        token=token, json_body={"mimeType": mime})
    if not init or "presignedUrl" not in init or "uploadToken" not in init:
        raise ApiError(f"Unexpected presigned-urls response: {init!r}")
    _presigned_put(init["presignedUrl"], content, mime)
    _request(
        "POST", f"{base_url}/v1/configurations/{uid}/uploads/complete",
        token=token, json_body={"uploadToken": init["uploadToken"]})
    log(f"     updated (uid {uid})")


def deploy_one(base_url, token, app_name, config_name, version, content,
               update=False, dry_run=False, config_type="DEFAULT",
               account_uid=None, user_uid=None):
    """Create a configuration; if it exists and update=True, update it in place."""
    mime = mime_for(config_name)
    scope = config_type
    if account_uid:
        scope += f", account {account_uid}"
    if user_uid:
        scope += f", user {user_uid}"
    log(f"  -> {config_name}  ({mime}, {len(content)} bytes, version {version}, "
        f"type {scope})")

    if dry_run:
        action = "create-or-update" if update else "create"
        log(f"     [dry-run] skipped ({action})")
        return

    try:
        _create(base_url, token, app_name, config_name, version, mime, content,
                config_type, account_uid, user_uid)
    except ApiError as e:
        if e.status != 409 or not update:
            raise
        log("     already exists (409) -> updating")
        uid = find_config_uid(base_url, token, app_name, config_name, version,
                              config_type, account_uid, user_uid)
        if not uid:
            raise ApiError(
                "exists (409) but could not locate the existing config uid to "
                "update") from None
        _update(base_url, token, uid, mime, content)


def collect_zip_files(folder):
    if not folder.is_dir():
        return []
    return sorted(p for p in folder.iterdir()
                  if p.is_file() and p.suffix.lower() == ".zip")


def resolve_library_repo(arg):
    """The closed library repository: --library-repo, relative to this repository's root unless absolute."""
    repo = Path(arg) if os.path.isabs(arg) else (REPO_ROOT / arg).resolve()
    if not repo.is_dir():
        raise SystemExit(f"library repository not found: {repo} - clone LibrarySmileInspector next to this "
                         f"repository or pass --library-repo <path>")
    return repo


def resolve_manifest(explicit, library_repo):
    """Return Path to manifest.json or None (the user will provide it later)."""
    if explicit:
        p = Path(explicit)
        if not p.is_file():
            raise SystemExit(f"--manifest path does not exist: {p}")
        return p
    p = library_repo / MANIFEST_FILE
    return p if p.is_file() else None


# --- Plan building & execution ----------------------------------------------

def manifest_for(manifest_path, contents):
    """Return the manifest bytes cut down to the libraries this run uploads.

    A record for a library the service does not hold is a promise the client
    cannot keep: it asks for the file, logs a failed download and falls back to
    the built-in copy, if there is one. So the manifest describes what went up
    and nothing else. The repository file keeps the whole catalogue; what the
    service gets is a projection of it.

    Every record also gets the checksum of the very bytes being uploaded, the
    sha256 the service itself reports for a stored file. Computed here rather
    than kept by hand, it cannot drift from its file - which a version written
    by hand does, and silently: a library replaced without raising it stays
    unread, because the client names its cached copy after the manifest and
    asks for nothing it already has.
    """
    data = json.loads(manifest_path.read_text(encoding="utf-8-sig"))
    files = data.get("files")
    if not isinstance(files, dict):
        log("  'files' is not an object -> uploaded unchanged")
        return manifest_path.read_bytes()

    kept = {}
    for name, desc in files.items():
        if name == MANIFEST_FILE:
            kept[name] = desc
            continue
        if name not in contents:
            continue
        desc = dict(desc)
        digest = hashlib.sha256(contents[name]).hexdigest()
        if desc.get("checksum") not in (None, digest):
            log(f"  {name}: the checksum in the manifest is stale, taking the file's")
        desc["checksum"] = digest
        kept[name] = desc

    dropped = sorted(set(files) - set(kept))
    if dropped:
        log(f"  {len(dropped)} record(s) left out, this run does not deploy them: "
            f"{', '.join(dropped)}")
    for name in sorted(set(contents) - set(files)):
        log(f"  WARNING: {name} is deployed but the manifest has no record of it, "
            f"so no application will ask for it")

    data["files"] = kept
    return json.dumps(data, indent=2, ensure_ascii=False).encode("utf-8")


def build_plan(args):
    """Return a list of (config_name, content_bytes) to deploy."""
    # The libraries are collected first: the manifest is built from what they turn
    # out to be, not the other way round.
    library_repo = resolve_library_repo(args.library_repo)
    log(f"library repository: {library_repo}")
    teeth_dir = Path(args.teeth_dir) if args.teeth_dir else library_repo / LIBRARY_REPO_TEETH_DIR
    teeth = collect_zip_files(teeth_dir)
    if not args.need_additional_library:
        base = {n.lower() for n in BASE_TEETH_LIBRARIES}
        selected = [p for p in teeth if p.name.lower() in base]
        log(f"teeth libraries: {len(selected)}/{len(teeth)} selected in {teeth_dir} "
            f"(base only: {', '.join(BASE_TEETH_LIBRARIES)}; "
            f"pass --need_additional_library for all)")
        teeth = selected
    else:
        log(f"teeth libraries: {len(teeth)} found in {teeth_dir} (all)")

    attach_dir = Path(args.attachments_dir) if args.attachments_dir else library_repo / LIBRARY_REPO_ATTACHMENTS_DIR
    attach = collect_zip_files(attach_dir)
    log(f"attachments libraries: {len(attach)} found in {attach_dir}")

    # Read once: the bytes are both what goes up and what the checksums are taken of.
    contents = {p.name: p.read_bytes() for p in teeth + attach}

    plan = []

    # 0) manifest.json (from the library repository / --manifest), holding those libraries only.
    manifest = resolve_manifest(args.manifest, library_repo)
    if manifest:
        log(f"manifest.json: {manifest}")
        plan.append((MANIFEST_FILE, manifest_for(manifest, contents)))
    else:
        log("manifest.json: NOT FOUND in the library repository and --manifest not given -> SKIPPED")
        log("  (provide it via --manifest <path> to include it)")

    # 1) AppConfigDiff.json of the library repository, our preset; empty without one. Then the empty documents.
    config_diff = library_repo / CONFIG_FILE
    if config_diff.is_file():
        log(f"{CONFIG_FILE}: {config_diff}")
        plan.append((CONFIG_FILE, config_diff.read_bytes()))
    else:
        log(f"{CONFIG_FILE}: none in the library repository -> empty")
        plan.append((CONFIG_FILE, b"{}"))
    for name in EMPTY_JSON_FILES:
        plan.append((name, b"{}"))

    # 2) empty IconsDiff.zip.
    plan.append((ICONS_FILE, empty_zip_bytes()))

    # 3) the libraries themselves.
    plan.extend(contents.items())

    return plan


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Deploy DEFAULT configurations for an application to the "
                    "Configuration Service.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""\
examples:
  # OraCAD, all teeth libraries:
  python scripts/deploy_default_configuration.py -e dev -a OraCAD -v 0.0.0.1 --refresh-token-file --manifest 'C:\\Users\\evg\\Downloads\\manifest.json' --need_additional_library

  # SmileInspectorViewer, base teeth libraries only:
  python scripts/deploy_default_configuration.py -e dev -a SmileInspectorViewer -v 0.0.0.1 --refresh-token-file --manifest 'C:\\Users\\evg\\Downloads\\manifest.json'

  # SmileInspector, base teeth libraries only:
  python scripts/deploy_default_configuration.py -e dev -a SmileInspector -v 0.0.0.1 --refresh-token-file --manifest 'C:\\Users\\evg\\Downloads\\manifest.json'
""")
    parser.add_argument("--environment", "-e", required=True,
                        choices=sorted(ENVIRONMENTS.keys()),
                        help="Target environment.")
    parser.add_argument("--application", "-a", required=True,
                        help="Application name (e.g. SmileInspector, "
                             "SmileInspectorViewer, OraCAD).")
    parser.add_argument("--version", "-v", required=True,
                        help="Version assigned to every DEFAULT config. The "
                             "effective config is served 'up to maxVersion', so a "
                             "low base version (e.g. 1.0.0.0) applies to all "
                             "app versions >= it.")
    parser.add_argument("--token", "-t", default=os.environ.get("CONFIG_SERVICE_TOKEN"),
                        help="Bearer JWT access token. Falls back to env "
                             "CONFIG_SERVICE_TOKEN. Takes priority over the "
                             "refresh-token options below.")
    parser.add_argument("--refresh-token-file", nargs="?", const=DEFAULT_TOKEN_FILE,
                        default=None, metavar="PATH",
                        help="Read a refresh token from a .token file and "
                             "exchange it for an access token. Bare flag uses the "
                             f"app's default: {DEFAULT_TOKEN_FILE}")
    parser.add_argument("--refresh-token", default=None,
                        help="Refresh token string to exchange for an "
                             "access token (alternative to --refresh-token-file).")
    parser.add_argument("--manifest", default=None,
                        help="Path to manifest.json. If omitted, the repo is "
                             "searched; if still not found it is skipped.")
    parser.add_argument("--library-repo", default=DEFAULT_LIBRARY_REPO,
                        help=f"Checkout of the closed LibrarySmileInspector, relative to this repository "
                             f"(default: {DEFAULT_LIBRARY_REPO}).")
    parser.add_argument("--teeth-dir", default=None,
                        help=f"Folder with teeth library *.zip "
                             f"(default: {LIBRARY_REPO_TEETH_DIR}/ of --library-repo).")
    parser.add_argument("--attachments-dir", default=None,
                        help=f"Folder with attachments library *.zip "
                             f"(default: {LIBRARY_REPO_ATTACHMENTS_DIR}/ of --library-repo).")
    parser.add_argument("--need_additional_library", action="store_true",
                        help="Deploy ALL teeth libraries found in the folder. "
                             f"Without it only the base libraries are deployed "
                             f"({', '.join(BASE_TEETH_LIBRARIES)}).")
    parser.add_argument("--type", required=True,
                        choices=["DEFAULT", "ACCOUNT", "USER"],
                        help="Configuration scope (effective merge priority "
                             "USER > ACCOUNT > DEFAULT). DEFAULT seeds the global "
                             "set; ACCOUNT requires --account-uid; USER requires "
                             "--user-uid. Required on purpose: there is no "
                             "default, so DEFAULT is never selected by accident.")
    parser.add_argument("--account-uid", default=None, metavar="UUID",
                        help="Account UUID. Required for --type ACCOUNT; may also "
                             "scope a --type USER config to an account.")
    parser.add_argument("--user-uid", default=None, metavar="UUID",
                        help="User UUID. Required for --type USER.")
    parser.add_argument("--update", action="store_true",
                        help="If a configuration already exists (HTTP 409), update "
                             "it in place instead of failing.")
    parser.add_argument("--dry-run", action="store_true",
                        help="Build and print the plan without calling the API.")
    args = parser.parse_args(argv)

    if args.type == "ACCOUNT" and not args.account_uid:
        parser.error("--type ACCOUNT requires --account-uid")
    if args.type == "USER" and not args.user_uid:
        parser.error("--type USER requires --user-uid")

    base_url = ENVIRONMENTS[args.environment].rstrip("/")

    token = None
    if not args.dry_run:
        token = resolve_token(args)
        if not token:
            parser.error(
                "no credentials: pass --token (or set CONFIG_SERVICE_TOKEN), "
                "or --refresh-token-file [PATH] / --refresh-token to exchange a "
                "refresh token; or use --dry-run to preview the plan")

    if args.application not in KNOWN_APPLICATIONS:
        log(f"WARNING: '{args.application}' is not a known application "
            f"({', '.join(KNOWN_APPLICATIONS)}); continuing anyway.")

    log("=" * 70)
    log(f"Deploy {args.type} configurations")
    log(f"  environment : {args.environment}  ({base_url})")
    log(f"  application : {args.application}")
    log(f"  version     : {args.version}")
    log(f"  type        : {args.type}")
    if args.account_uid:
        log(f"  accountUid  : {args.account_uid}")
    if args.user_uid:
        log(f"  userUid     : {args.user_uid}")
    mode = "DRY-RUN" if args.dry_run else "LIVE"
    if args.update:
        mode += " (update existing on 409)"
    log(f"  mode        : {mode}")
    log("=" * 70)

    plan = build_plan(args)
    log("-" * 70)
    log(f"Total files to deploy: {len(plan)}")
    log("-" * 70)

    failures = []
    for config_name, content in plan:
        try:
            deploy_one(base_url, token, args.application, config_name,
                       args.version, content, update=args.update,
                       dry_run=args.dry_run, config_type=args.type,
                       account_uid=args.account_uid, user_uid=args.user_uid)
        except ApiError as e:
            log(f"  !! FAILED: {config_name}\n{e}")
            failures.append(config_name)

    log("=" * 70)
    if failures:
        log(f"Done with {len(failures)} failure(s): {', '.join(failures)}")
        return 1
    log(f"Done. {len(plan)} configuration(s) "
        f"{'previewed' if args.dry_run else 'deployed'}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
