# Build provenance — `bom.txt`

Every macOS build writes down what it was made from. The file is `SmileInspector_mac_<version>_bom.txt`
(bill of materials; OraCAD, in its own repository, writes `OraCAD_mac_…` the same way) and it is **attached to the release**, beside the
`.pkg` it describes — the draft release every build creates, the one whose URL reads `untagged-…` until
it is published. It shares the lifetime of the package it describes, which is the point: a release
someone deleted is a build that no longer exists, and needs no bill of materials. That is also why it is
not uploaded as a build artifact — artifacts expire, and a second copy buys nothing.

It is **not** shipped inside the application bundle, though it easily could be. The package list names
every third-party library and its version, which tells anyone holding a bundle which published CVEs to
go looking for; the commit hashes are harmless by comparison. On the release it is as private as the
repository. The cost is that a build already installed on someone's machine cannot be asked what it was
made of — you have to find its release. If that turns out to matter, the better answer is to write the
same lines into the application's startup log, which reaches us with support requests anyway.

## What it holds

```
application: 1.16.0.42
built:       2026-09-17 09:14:02 UTC
host:        Darwin arm64

SmileInspector: 4d7ad2
MeshLib:        ba5425

compiler: Apple clang version 17.0.0 (clang-1700.0.13.5)
cmake:    cmake version 4.4.0

--- brew linked packages (/Users/runner/.homebrew) ---
boost 1.92.0
opencascade 7.9.3
openexr 3.4.2_1
openvdb 13.1.0
…
```

The sources by commit, the toolchain by version, and — on macOS — every package Homebrew had linked. The
commits are abbreviated the way git abbreviates them: six characters, lengthened automatically once six
stop being unique, so each is still a valid argument to `git checkout`.

Linked, not installed: the Cellar keeps every version ever pulled — the first build to write one of these
files listed six copies of openexr — and only the one `opt/<formula>` points at is on the include path.
`brew list --versions` prints them all and says nothing about which won, so the file walks the `opt`
symlinks instead.

`opt` also holds the aliases, and they lie: `boost@1.88` there points at `Cellar/boost/1.92.0`, so a
plain reading of the symlinks claimed three versions of boost and an `llvm@20` that was really `llvm`.
A link is kept only when the keg it points at carries its own name — which keeps the genuinely versioned
formulas, `llvm@14` and `python@3.12` among them, since each of those owns a keg of that name.

## Why the brew list is the point

Versions are pinned in the repository on every platform but one:

| Platform | OpenVDB | Pinned by |
| --- | --- | --- |
| wasm | 10.1.0 | a submodule of MeshLib, at a commit |
| Windows, Linux | 12.0.1 | the baseline in `MeshLib/thirdparty/vcpkg/vcpkg.json` (tag 2026.10.16), which the workflow checks against its own `VCPKG_VERSION` |
| macOS | whatever brew has that day | **nothing** |

`MeshLib/requirements/macos.txt` names packages without versions, and `brew install` fetches what the
formula holds today. A build of the same commit therefore differs from one made a week earlier, and
nothing in the repository records the difference. `bom.txt` records it.

This is not hypothetical: on 2026-09-16 a brew upgrade of OpenVDB from 13.0 to 13.1 broke every macOS
build for a day, and the versions had to be reconstructed from the timestamps of symlinks in the Cellar.

## How it is produced

`scripts/write_bom.sh` writes the file; both macOS workflows call it once the build is done, then push it
to the release the same way the `.pkg` goes there:

```yaml
- name: Upload the bill of materials to the release
  run: |
    echo ${{ secrets.GITHUB_TOKEN }} | gh auth login --with-token
    gh release upload --clobber ${{inputs.tag}} \
                      SmileInspector_mac_${{inputs.app_version}}_bom.txt
```

The tag exists by then — the release is created by a job the build depends on; the step is also guarded
on a non-empty tag, since the workflow can be dispatched by hand with no release behind it. Nothing that
gets packaged is touched, so codesigning, `pkgbuild` and notarization are unaffected.

Both steps run only when `UPLOAD_ARTIFACTS` is set, which for a pull request means the **`full-ci`**
label — without it a PR build never reaches them. That label is also the way to exercise this path
before merging: it sets the version namespace to `pr-test`, so the file lands on a draft release of its
own and no real release is touched.

The script runs anywhere, not only on CI. Locally:

```sh
APP_VERSION=dev ./scripts/write_bom.sh /tmp/bom.txt
```

On a machine without Homebrew the package section is simply left out.

## Reading it

Take it off the release the build belongs to — it is a couple of kilobytes:

```sh
# what that build was made from
gh release download v1.16.0.42 --pattern '*_bom.txt' && cat *_bom.txt

# what changed between two builds
diff bom-1.15.2.txt bom-1.16.0.txt

# and what actually landed in the bundle, as a cross-check
otool -L SmileInspector.app/Contents/libs/*.dylib
```

`bom.txt` says what the machine held; `otool` says what was copied. They should agree.

## Not yet done

* **Windows** has its record in another form: an SPDX SBOM of the installed vcpkg tree, attached to the
  release as `SmileInspector_windows_<version>.spdx.json` (`scripts/sbom/README.md`). It names every port
  and its resolved version, though not the toolchain.
* **macOS** has the SPDX SBOM too, beside this file: `SmileInspector_mac_<version>.spdx.json`, read off the
  bundle. The two answer different questions - `bom.txt` what the machine offered, toolchain included, the
  SBOM what went into the `.app` - so neither replaces the other.
* **wasm** has an SPDX SBOM per release archive, read off the link of the application: every library it
  takes and the emsdk with its ports, at their versions.
* **Linux** has the SPDX SBOM of the console image, `SmileInspectorConsole_ubuntu24_<version>.spdx.json`: what the
  executable loads, read with `ldd` as the image picks it, Ubuntu's packages at the versions dpkg gives. The full
  image has none.
* **The installers.** The file reaches a user who installs the `.app`; whether the MSI and the web build
  should carry one too is an open question.
