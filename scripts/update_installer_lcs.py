"""Pick the LocalCacheService (LCS) installer for a deployment environment.

The installer bundles differ per environment only in which LCS .msi is chained and in
the UpgradeCode used to detect an already installed LCS. Both are written here into a
generated LcsPayload.wxi next to every Bundle.wxs, so bumping the LCS version means
dropping new files into redist/ - no build file has to be edited.

Usage: update_lcs_payload.py <dev|qa|production>

Files in redist/ are expected to be named
    LocalCacheServiceInstaller_v<version><suffix>.msi
with <suffix> taken from redist/lcs_environments.json (empty for production). When
several versions are present the highest one wins.

The .msi files live in git-lfs and CI checks the repository out without lfs support, so
only a pointer is on disk. Once the file for this environment is known it is pulled on
its own - fetching every .msi in redist/ would triple the download for no reason.
"""

import json
import os
import re
import subprocess
import sys

BASE_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")

REDIST_DIR = os.path.join(BASE_PATH, "redist")
ENVIRONMENTS_FILE = os.path.join(REDIST_DIR, "lcs_environments.json")

# Every bundle chains the same LCS package, so all of them get the same generated
# include - just like update_installer_version.py writes Version.wxi for each of them.
BUNDLE_DIRS = [
    os.path.join(BASE_PATH, "source", "Installer", "Bundle"),
]

FILE_PREFIX = "LocalCacheServiceInstaller_v"
# First line of a git-lfs pointer file, i.e. of an .msi that has not been pulled yet.
LFS_POINTER_PREFIX = b"version https://git-lfs.github.com/spec/v1"
# Path as it has to appear in Bundle.wxs: relative to the bundle directory, which sits
# three levels below the repository root for every bundle above.
WIX_REDIST_PREFIX = "..\\..\\..\\redist\\"


def normalize_guid(guid):
    return guid.strip().strip("{}").upper()


def is_lfs_pointer(msi_path):
    with open(msi_path, "rb") as msi_file:
        return msi_file.read(len(LFS_POINTER_PREFIX)) == LFS_POINTER_PREFIX


def materialize_from_lfs(msi_path, installer_file):
    """Replace a git-lfs pointer with the file it points at.
    Only the one installer this build needs is pulled.
    """
    include_pattern = "redist/" + installer_file
    print("'{}' is a git-lfs pointer - pulling it".format(include_pattern))

    command = ["git", "lfs", "pull", "--include=" + include_pattern]
    try:
        exit_code = subprocess.call(command, cwd=BASE_PATH)
    except OSError:
        sys.exit(
            "\n".join(
                [
                    "'{}' cannot be run.".format(" ".join(command)),
                    "The .msi files in redist/ are stored in git-lfs, so git-lfs has to be installed",
                    "on this machine ('git lfs install' once per machine).",
                ]
            )
        )

    if exit_code != 0:
        sys.exit("'{}' failed with exit code {}".format(" ".join(command), exit_code))

    if is_lfs_pointer(msi_path):
        sys.exit(
            "\n".join(
                [
                    "'{}' is still a git-lfs pointer after pulling it.".format(include_pattern),
                    "The lfs object is missing on the remote, or this checkout has no access to it.",
                ]
            )
        )
    print("pulled {} bytes".format(os.path.getsize(msi_path)))


def read_msi_properties(msi_path, properties):
    """Read properties out of an .msi via msi.dll.

    Returns {} only when the check cannot run at all, which is a non-Windows host. A
    file that is present but is not a readable installer package is a hard error: the
    bundle would otherwise be built around it and ship broken.
    """
    if sys.platform != "win32":
        print("not on Windows - skipping the .msi cross-check")
        return {}

    import ctypes
    from ctypes import wintypes

    msi = ctypes.WinDLL("msi.dll")
    MSIHANDLE = ctypes.c_uint32
    PMSIHANDLE = ctypes.POINTER(MSIHANDLE)
    ERROR_MORE_DATA = 234

    msi.MsiOpenDatabaseW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, PMSIHANDLE]
    msi.MsiDatabaseOpenViewW.argtypes = [MSIHANDLE, wintypes.LPCWSTR, PMSIHANDLE]
    msi.MsiViewExecute.argtypes = [MSIHANDLE, MSIHANDLE]
    msi.MsiViewFetch.argtypes = [MSIHANDLE, PMSIHANDLE]
    msi.MsiRecordGetStringW.argtypes = [
        MSIHANDLE, ctypes.c_uint, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)
    ]
    msi.MsiCloseHandle.argtypes = [MSIHANDLE]

    def record_string(record):
        size = wintypes.DWORD(0)
        # A first call with an empty buffer only asks for the required length.
        result = msi.MsiRecordGetStringW(record, 1, None, ctypes.byref(size))
        if result not in (0, ERROR_MORE_DATA):
            return None
        size.value += 1
        buffer = ctypes.create_unicode_buffer(size.value)
        if msi.MsiRecordGetStringW(record, 1, buffer, ctypes.byref(size)) != 0:
            return None
        return buffer.value

    database = MSIHANDLE(0)
    # MSIDBOPEN_READONLY is a null pointer rather than a string.
    if msi.MsiOpenDatabaseW(os.path.abspath(msi_path), None, ctypes.byref(database)) != 0:
        sys.exit(
            "\n".join(
                [
                    "'{}' cannot be opened as an installer package.".format(os.path.basename(msi_path)),
                    "The file is on disk but Windows Installer does not recognise it, so the bundle",
                    "would chain a payload that cannot be installed. Replace the file with a valid",
                    "LCS installer.",
                ]
            )
        )

    values = {}
    try:
        for name in properties:
            view = MSIHANDLE(0)
            query = "SELECT `Value` FROM `Property` WHERE `Property`='{}'".format(name)
            if msi.MsiDatabaseOpenViewW(database, query, ctypes.byref(view)) != 0:
                continue
            try:
                if msi.MsiViewExecute(view, MSIHANDLE(0)) != 0:
                    continue
                record = MSIHANDLE(0)
                if msi.MsiViewFetch(view, ctypes.byref(record)) != 0:
                    continue
                try:
                    value = record_string(record)
                finally:
                    msi.MsiCloseHandle(record)
                if value is not None:
                    values[name] = value
            finally:
                msi.MsiCloseHandle(view)
    finally:
        msi.MsiCloseHandle(database)

    return values


def load_environment(deploy_env):
    with open(ENVIRONMENTS_FILE, "r") as environments_file:
        environments = json.load(environments_file)["environments"]

    if deploy_env not in environments:
        sys.exit(
            "unknown environment '{}'; {} defines: {}".format(
                deploy_env, os.path.relpath(ENVIRONMENTS_FILE, BASE_PATH), ", ".join(sorted(environments))
            )
        )
    return environments[deploy_env], environments


def select_installer(deploy_env, suffix, environments):
    # Production carries no suffix, so its pattern would also match _dev / _qa files;
    # those are excluded explicitly instead of by a looser regexp.
    other_suffixes = [
        env["suffix"] for name, env in environments.items() if name != deploy_env and env["suffix"]
    ]

    pattern = re.compile(
        r"^" + re.escape(FILE_PREFIX) + r"(\d+(?:\.\d+)*)" + re.escape(suffix) + r"\.msi$",
        re.IGNORECASE,
    )

    candidates = []
    for name in sorted(os.listdir(REDIST_DIR)):
        match = pattern.match(name)
        if not match:
            continue
        stem = name[: -len(".msi")]
        if any(stem.lower().endswith(other.lower()) for other in other_suffixes):
            continue
        version = match.group(1)
        candidates.append((tuple(int(part) for part in version.split(".")), version, name))

    if not candidates:
        sys.exit(
            "no LCS installer for environment '{}' in {} (expected {}<version>{}.msi)".format(
                deploy_env, os.path.relpath(REDIST_DIR, BASE_PATH), FILE_PREFIX, suffix
            )
        )

    candidates.sort()
    if len(candidates) > 1:
        versions = ", ".join(candidate[1] for candidate in candidates)
        print("available for '{}': {}".format(deploy_env, versions))
    return candidates[-1][1], candidates[-1][2]


def verify_installer(msi_path, expected_upgrade_code, version):
    """Cross-check the picked .msi against what the mapping file promises."""
    properties = read_msi_properties(msi_path, ["ProductName", "ProductVersion", "UpgradeCode"])
    if not properties:
        return version

    print("    ProductName    = {}".format(properties.get("ProductName", "<absent>")))
    print("    ProductVersion = {}".format(properties.get("ProductVersion", "<absent>")))
    print("    UpgradeCode    = {}".format(properties.get("UpgradeCode", "<absent>")))

    actual_upgrade_code = properties.get("UpgradeCode")
    if actual_upgrade_code is None:
        sys.exit("'{}' carries no UpgradeCode".format(os.path.basename(msi_path)))

    if normalize_guid(actual_upgrade_code) != normalize_guid(expected_upgrade_code):
        sys.exit(
            "\n".join(
                [
                    "UpgradeCode mismatch for '{}':".format(os.path.basename(msi_path)),
                    "  expected {} (from {})".format(
                        normalize_guid(expected_upgrade_code), os.path.relpath(ENVIRONMENTS_FILE, BASE_PATH)
                    ),
                    "  found    {}".format(normalize_guid(actual_upgrade_code)),
                    "The bundle detects an already installed LCS by UpgradeCode, so a changed code",
                    "silently breaks that detection. Confirm the new code with the LCS team and update",
                    os.path.relpath(ENVIRONMENTS_FILE, BASE_PATH) + " if the change is intentional.",
                ]
            )
        )

    # The file name only labels the version; the .msi itself is the authority for it.
    product_version = properties.get("ProductVersion")
    if product_version and product_version != version:
        print(
            "warning: '{}' is named v{} but its ProductVersion is {}; using {}".format(
                os.path.basename(msi_path), version, product_version, product_version
            )
        )
        return product_version
    return version


def write_payload_info(bundle_dir, deploy_env, installer_file, upgrade_code, version):
    payload_path = os.path.join(bundle_dir, "LcsPayload.wxi")
    payload_file = open(payload_path, "w")
    payload_file.write("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n")
    payload_file.write("<!-- Generated by scripts/update_lcs_payload.py. Do not edit by hand. -->\n")
    payload_file.write(" <Include>\n")
    payload_file.write("   <?define LcsEnvironment=\"" + deploy_env + "\" ?>\n")
    payload_file.write("   <?define LcsInstallerFile=\"" + WIX_REDIST_PREFIX + installer_file + "\" ?>\n")
    payload_file.write("   <?define LcsUpgradeCode=\"" + upgrade_code + "\" ?>\n")
    payload_file.write("   <?define LcsVersion=\"" + version + "\" ?>\n")
    payload_file.write(" </Include>\n")
    payload_file.close()
    print("{} written".format(os.path.relpath(payload_path, BASE_PATH)))


if len(sys.argv) < 2 or not sys.argv[1].strip():
    sys.exit("usage: update_lcs_payload.py <dev|qa|production|next>")

deploy_env = sys.argv[1].strip()
print("input env:", deploy_env)

environment, environments = load_environment(deploy_env)
upgrade_code = normalize_guid(environment["upgrade_code"])

version, installer_file = select_installer(deploy_env, environment["suffix"], environments)
print("selected LCS installer:", installer_file)

installer_path = os.path.join(REDIST_DIR, installer_file)
if is_lfs_pointer(installer_path):
    materialize_from_lfs(installer_path, installer_file)

version = verify_installer(installer_path, upgrade_code, version)

for bundle_dir in BUNDLE_DIRS:
    write_payload_info(bundle_dir, deploy_env, installer_file, upgrade_code, version)
