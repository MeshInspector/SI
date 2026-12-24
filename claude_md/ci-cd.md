# CI/CD — drafts, labels, environments, runners, autotests

`entrypoint.yml` ("Build, Test and Deploy") is the pipeline: `setenv.yml` decides what a run does,
`versioning-release.yml` gives it a version and a draft release, and the `build-test-*.yml` workflows build,
test and attach their output to that draft.

## Everything lives on draft releases, and none is ever published

A build that uploads (`UPLOAD_ARTIFACTS`) creates a **draft** GitHub release, and that draft is where the
build's output goes: installers, zips, the wasm archives, the SBOMs, `bom.txt`, and later the security reports.
**Drafts are never published.** "The release of version X" means its draft, and a "release" in GitHub's sense
does not exist in this repository. So:

- **What GitHub calls the latest release finds nothing.** `gh release list --exclude-drafts`, `releases/latest`
  and the `release: released` trigger never fire: `release-body-update.yml` is in practice a manual workflow, and
  the `github.event_name == 'release'` branch of `setenv.yml` is dead. A script that looks for a build looks
  among drafts — by its tag, or the newest draft of an environment that holds the files it needs.
- **Every commit on `main` has a git tag and a draft with its artifacts** (environment `dev`), so "the build of
  commit X" is a draft to look up, not a build to run.
- **The git tag is not the release tag.** The draft is named `Release v1.2.3.4-dev` with tag name
  `v1.2.3.4-dev`, but no git tag of that name exists — the draft's URL reads `untagged-…`. The git tag
  `versioning-release.yml` pushes on the commit is the same name plus **`d`**: `v1.2.3.4-devd`. Without the
  `d`, GitHub would take the tag for a release. Commit → draft goes through that tag: find `v*d` on the commit,
  drop the `d`, and the draft of that name exists.
- **Tag scheme.** `v<major>.<minor>.<patch>.<increment>`; how the numbers are counted is in
  [Version numbers](#version-numbers-and-cutting-a-release-branch). The environment is a suffix — `-dev`, `-qa`,
  `-next`; **production has none** (`v1.2.3.4`). A pull request built with `full-ci` gets the `pr-test` namespace:
  `v1.2.3.4-pr-test-dev`, draft of its own, so no real build is touched.
- **The draft of a PR build is of a merge commit that is on no branch** (`refs/pull/N/merge`). That is how
  a script tells PR drafts from `main`'s: is the commit reachable from a branch.
- **Uploads use `gh release upload --clobber`.** A re-run replaces a file, and anyone with write access can
  replace or delete it. Drafts do not expire (run artifacts do: 90 days by default, 7 or 1 where a workflow sets
  `retention-days`), but they are a working area of CI, not a tamper-proof archive: whether the SBOMs and
  reports kept for the FDA (10 years) need a second, locked store is an open decision, and nothing past the
  draft exists yet. A stored SBOM is the only record of what went into a build — the vcpkg tree, Homebrew,
  apt and emsdk are read off the runner at build time and cannot be re-derived from the commit later.

## Version numbers and cutting a release branch

`versioning-release.yml` counts the version from git alone; no file holds it. The base is the highest plain
`vX.Y.Z` tag reachable from the commit — `v1.18.1.78-devd` and its like are not looked at — and
`paulhatch/semantic-version` adds to it by the markers in the messages of the commits after the tag:

| Commits after the tag `v1.18.0` | Version |
|---|---|
| no marker | `1.18.1.N` — the patch is always one above the tag |
| `(PATCH)` | `1.18.2.0` on that commit, and one patch more for every further `(PATCH)` |
| `(MINOR)` | `1.19.0.0` on that commit; a `(PATCH)` before it no longer counts, one after it gives `1.19.1.0` |
| `(MAJOR)` | `2.0.0.0`, by the same rule |

- **`(PATCH)` is ours, not the action's**: it has patterns for the other two only, and the step "Apply patch bumps"
  after it counts this one. The step is skipped for the `pr-test` namespace, so a PR build does not show the bump.
- **Only the first `(MINOR)` or `(MAJOR)` after a tag counts.** For a second one, tag the release first.
- **A marker works anywhere in the message, the body of a squashed PR included.** Write it only to bump; a commit
  that merely talks about markers spells them without the parentheses.
- **A commit with a `vX.Y.Z` tag of its own takes the version of the tag**, also when its build is run again.

To cut a release, with `main` on 1.18.1:

1. Branch `release/SmileInspector/1.18.1` from `main` and push it. The push starts a `qa` build.
2. Push a commit with `(PATCH)` to `main`; an empty one will do. It builds as `1.18.2.0`, and the branch, which
   does not hold it, stays on `1.18.1.N`.

No tag is needed. If one is put instead of the marker, as `v1.18.1` was, it goes on a commit of `main` that is
**not** on the release branch: on their common commit it would move the branch to 1.18.2 as well. Not both on one
commit: with `v1.18.1` on a commit already built as `1.18.2.0`, the next one gets `1.18.2.0` again.

## Environments

`setenv.yml` picks one, in this order: `next`, `production`, `qa` — only by `workflow_dispatch` (or an input of a
calling workflow) — then a push to `release/SmileInspector/**` → `qa`, and everything else → `dev`. So pull
requests and `main` are always `dev`; `production` and `next` are only ever dispatched by hand.

The GitHub environments `production` and `next` require a reviewer and are limited to branches, `qa` is
limited to branches, `dev` has no protection. A job that enters `production` / `next` waits for approval — which
is why the Ubuntu build, whose docker job enters the environment, runs for `dev` and `qa` only.

## Labels and what triggers a run

| Label | Effect |
|---|---|
| `full-ci` | A PR build that uploads: version namespace `pr-test`, its own draft, the python and C++ UI tests on Windows, the Ubuntu build. The way to test anything that touches a draft before merging. |
| `skip-build` | Every job of `entrypoint.yml` is skipped. |

- **Setting a label does not start a build; a push does** (`synchronize`). To re-run CI on a PR, push an empty
  commit **to that PR** — a new PR would build `main` without the change.
- **`workflow_dispatch` and `schedule` exist only for a workflow whose file is on `main`.** A new workflow cannot
  be dispatched from its branch until a file of that name is on the default branch: merge a placeholder first
  (`security-analysis.yml` on `main` was one, PR #25), then `gh workflow run <file> --ref <branch>`. A workflow
  that reads a draft also needs one for the branch's commit — put `full-ci` on its PR and pass the `pr-test`
  tag.
- `format-check` reports and blocks nothing: no job depends on it.

## Autotests on CI

All of them run in the Windows build (`build-test-windows.yml`), Release only. How to run them locally:
[test_suite/README.md](../test_suite/README.md).

| What | When | How |
|---|---|---|
| **Unit tests**, `source/SmileInspectorTests` (gtest) | every `dev` build, with or without `full-ci` | built after the installer with `-p:BuildProjectReferences=false`, never shipped; seconds; the results are in the log of the step |
| **Python tests**, `test_suite`: `test_batch.py`, `test_ui_links.py` | `RUN_TESTS`: a push to `main`, or a PR with `full-ci` | pytest, 30 min limit |
| **C++ UI tests**, `source/SmileInspectorUiTests` | `RUN_TESTS` and `dev` | the real app on Mesa `llvmpipe`; 20 min limit — a crashed app hangs the runner, the limit ends it; artifact `cpp-ui-tests` with the app log; durations on the run's summary |

What the UI and python tests need on the runner: the Mesa `opengl32.dll` / `libgallium_wgl.dll` from
`s3://data-autotest/si_data/` (no GPU), the teeth matching library `Simple.zip` cloned from the closed
`MeshInspector/LibrarySmileInspector`, and a sign-in of the test user (`TESTUSER_NAME` / `TESTUSER_PASSWORD`
→ `scripts/devops/auth-for-tests.py`); `test_suite` reads its meshes from LFS. Elsewhere: macOS has its
start-and-exit test commented out; the Ubuntu build runs a start-and-exit test of both docker images; wasm runs
no tests.

## Runners and the open repository

The repository is **public for legal reasons** and builds on **self-hosted runners shared with private
repositories**, on purpose. Labels: `[vs-2026, georgia, smileinspector]` (Windows build),
`[self-hosted, X64, Linux, smileinspector, georgia]` (wasm, Ubuntu), `[self-hosted, macos, arm64, build,
smileinspector]` (mac), `aws-micro` (setenv, versioning), `[aws-cli, ec2github-role]` (deployment — the instance
role gives AWS access without a secret), `windows-x64-codesign` / `macos-arm-codesign` (signing).

What keeps outsiders off them is the repository's settings: only collaborators can open a pull request, and
runs from outside contributors need approval. A gate in the workflows for PRs from forks (`internal_build`,
PR #9) was **not merged** — nothing in the YAML tells a fork apart. Therefore:

- **Never add `pull_request_target`, `workflow_run` or `issue_comment` triggers.** They run in the context of
  the base repository, with its secrets, on code from the PR.
- A job that needs write access declares `permissions:` itself; don't count on the default token.

## Long jobs

- MSVC `/analyze` over our projects (PR #24, `scripts/run_msvc_analyze.ps1`): ~40–60 min on the CI runner,
  MeshLib from scratch included, ~1 h locally against 15 min for a normal build. It shares the
  `[vs-2026, georgia, smileinspector]` pool with the builds and slows down beside a `full-ci` build.
- The Windows build has a 90 min limit, wasm 180, Ubuntu 240, mac 60.
