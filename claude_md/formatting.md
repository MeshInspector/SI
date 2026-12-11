# Formatting — SmileInspector

Two separate regimes live side by side, and they do not overlap:

- **C++ (`.h`/`.cpp` under `source/`)** — `source/.clang-format`, applied by `scripts/apply_clang_format.ps1`, enforced on CI.
- **JSON configs and workflow YAML** — `.editorconfig` in the repository root, applied by the editor, checked by `scripts/check_editorconfig.py`, enforced on CI.

---

## The governing principle

**The tree is formatted, and it stays formatted.** The rule is:

> Every `.h`/`.cpp` under `source/` agrees with `.clang-format`. A commit that breaks that is a
> regression and gets fixed before it lands.

Measured 10 Sep 2026 with `-Stats`:

| | Files | Disagree |
|---|---:|---:|
| `.h`/`.cpp` under `source/` | 975 | **0** |
| CRLF on disk | | 0 |
| no newline at EOF | | 0 |

It was not always so. Until 31 Aug 2026 a sixth of the tree disagreed and a mass reformat was
held off as too disruptive, so the rule read "a file gets formatted when a commit already touches
it" and the document carried a table of the debt per project. `299bfadc6` **Apply clang-format to
the whole source tree** (129 files) closed it, and `fcff06f48` settled the line endings. Both are
in `.git-blame-ignore-revs`. If you find advice anywhere about tolerating unformatted legacy
files, it predates those commits.

What this changes in practice: **`-Check` on a branch should be green, always.** A red run is
your change, not inherited mess, and the fix is `-Changed` on your own branch — never a
whole-tree format, which now has nothing to do anyway.

---

## `scripts/apply_clang_format.ps1`

| Mode | What it does |
|---|---|
| *(no flags)* | Formats every `.h`/`.cpp` under `source/`. A no-op on a clean tree; reach for `-Changed` instead so a surprise stays visible. |
| `-Changed` | Formats only the files this branch touches. The everyday mode. |
| `-WhatIf` | Lists what would change, writes nothing. Combine with `-Changed`. |
| `-Check` | `-Changed -WhatIf` plus `exit 1` when anything would change. What CI runs. |
| `-Base <rev>` | What `-Changed` compares against. Default `origin/main`. |
| `-Stats` | Measures the whole tree, changes nothing. Should read 0 on every line. |

`-Changed` collects files from four places, so nothing slips through: the branch diff
(`$Base...HEAD`), unstaged changes, staged changes, and untracked new files. Everything outside
`source/` is dropped, as is anything that is not `.h`/`.cpp` — `thirdparty/` is never touched.

Each flagged file is reported with the rule it breaks, because `.clang-format` asks for three
things at once and a bare `--dry-run` does not say which one failed:

```
\DataModel\Pontics.h                      -- CRLF
\DataModel\ToothType.h                    -- no newline at EOF, code style
\SmileInspectorCommonPlugins\Utf8Stuff.h  -- code style
```

The two mechanical rules are read from the bytes; `code style` is whatever survives on a copy
that already has LF endings and a trailing newline.

`-Stats` measures on normalised copies for the same reason — otherwise a single CRLF file
reports every one of its lines as a violation and drowns the number.

### In Visual Studio 2026, without leaving the IDE

Code Cleanup can do the same job for the file being edited:

1. Tools → Options → Text Editor → Code Cleanup
2. choose **Profile 1** from the combo list
3. press the **Configure Code Cleanup** button
4. move **Format document (C++)** from *Available fixers* into the box above it

It then runs over the current document on Ctrl+K, Ctrl+E, which is exactly the granularity the
rule wants: the file you are already changing gets formatted, nothing else does.

Two prerequisites, or it quietly does the wrong thing:

- ClangFormat support must stay enabled (Tools → Options → Text Editor → C/C++ → Formatting) —
  it is on by default, and it is what makes VS honour `source/.clang-format` instead of applying
  its own C++ rules.
- The IDE and the script should be on the same clang-format, for the reason in the next section.
  With the VS2026 bundle they are: it is the same binary `vswhere` hands the script.

Unlike the JSON case below, do **not** bind this to save-on-every-file for C++ — see the warning
there about `Allowed Extensions`.

### Which clang-format

The result depends on the version: 17.x and 18.x wrap differently. Use the one that ships with
VS2026 (`VC\Tools\Llvm\x64\bin\clang-format.exe`, currently 22.1.3) — the script finds it through
`vswhere`, and CI runs on a VS2026 runner for the same reason. The version is pinned nowhere else.

---

## `scripts/sort_includes.py`

clang-format is told not to reorder includes - the blocks of CLAUDE.md are a hierarchy it cannot know -
so the ordering is a script of its own:

```
python scripts/sort_includes.py --changed          # the files this branch touches
python scripts/sort_includes.py --check --changed  # writes nothing, exits 1 if something would move
python scripts/sort_includes.py --diff FILE        # what it would write
```

It puts the file's own header first (a header's `exports.h` before it), separates the blocks by a blank
line in the order of the solution, sorts alphabetically inside each, strips the project and the slash
from a header of the project itself, and turns `<Utils/i18n.h>` into `"Utils/i18n.h"` - ours and
MeshLib's go in quotes whoever wrote them in brackets.

A file whose include region holds a preprocessor condition is left alone and named in the output:
sorting only the part above the condition leaves the rest stranded. Those are read by hand, and about
one in three of them needs a change.

The whole tree was sorted on 24 Sep 2026 (325 files; the 49 with a condition among their includes stay
to hand), so the same standing as clang-format applies: `--check` over the whole tree reads 0, and a file
that moves is a regression of the commit that touched it. Run it with `--changed` day to day and read the
result: the order is a hierarchy, and a header that is neither ours nor a known third party is only
guessed at by where the file lies.

---

## `source/.clang-format-ignore`

Skips files entirely — `--dry-run` reports nothing for them and `-i` leaves them byte-for-byte
alone. clang-format finds the file by walking up from each input, and `-Stats` copies it into the
mirror it measures on, so all three modes agree.

**What belongs there:** dense macro or template machinery that clang-format gets *wrong*, and code
taken over as is.
Not files whose formatted shape someone dislikes. The current entries:

| File | Why |
|---|---|
| `Utils/JsonReflections.h` | reads the `F` of `bool( F & Flags::x )` as a type and the `&` as a reference declarator, rewriting the line to `F& Flags::x` — same tokens, but it now reads as a declaration rather than a bitwise and |
| `Utils/GeneralMacros.h` | reflows the backslash continuations of the scope-guard macros, pulling each lambda onto the argument line |
| `DentalGeometry/AlignerGeneration.*`, `DentalGeometry/FillerGeneration.h`, `DataModelUtils/WebServices/SharedMemory.*`, `SmileInspectorPlugins/SectionPlugin.*`, `SmileInspectorPlugins/CBCT/{ChangeIso,VoxelsSlice,SetActiveVoxelsBox}Plugin.*`, `SmileInspectorPlugins/CBCT/SceneBoxWidget.*`, `SmileInspectorPlugins/ManualAlignViewportsHelper.*` | code taken over as is: it keeps its own layout and conventions (`using namespace MR` included) until it is rewritten |

The precedent for what does *not* qualify is `SmileInspectorViewerPlugins/TopPanelPlugin.cpp`:
clang-format breaks `addButton( std::make_shared<T>( ... ) )` across two lines and indents the
arguments a level deeper, which is a wash at best — and the file was formatted anyway.

For a single construct prefer the off/on directives below over excluding a whole file.

---

## Turning clang-format off for a region

The directive is a comment on a line of its own:

```cpp
    // clang-format off
    ...code left exactly as written...
    // clang-format on
```

Both forms of comment work (`/* clang-format off */` too), and the pair is conventionally indented
to the same level as the code it guards. An `off` without a matching `on` disables formatting to
the end of the file — deliberate in a few places, but usually a mistake.

The region drops out of the check entirely, not just out of `-i`: a line that produces three
warnings on its own produces none once wrapped.

The tree holds 14 such regions today. The one that earned the technique is `EM_ASM`: clang-format
reformats the JavaScript inside it and **breaks the wasm build** — see commit `ee52bc173` and the
live example at `SmileInspectorCommonPlugins/UIUtils.cpp:1046`, where the guard sits alongside a
`#pragma clang diagnostic` pair for the same block.

There is also `DisableFormat: true`, which switches formatting off for a whole directory through a
nested `.clang-format`. It is not used here — whole files go in the ignore list instead.

---

## `WhitespaceSensitiveMacros`

The third exclusion mechanism, and the easiest to forget because it lives inside `.clang-format`
itself rather than in a file of its own. Everything between the parentheses of a listed macro is
left byte-for-byte alone, at **every** call site, in files that are otherwise fully formatted.

The list earns its keep twice over. The emscripten entries (`EM_ASM` and friends) hold JavaScript,
which clang-format would mangle — it splits `===` into `== =`, compiles fine, and fails only when
emscripten parses the generated `.js`. The `MLHELPERS_*` entries hold Boost.PP sequences such as
`(a) (b) (c)`, where reflowing changes what the preprocessor sees.

The consequence worth knowing: **`-Stats` reading 0 does not mean there is no stray whitespace in
the tree.** 34 lines across 12 files carry trailing spaces inside `MLHELPERS_REFLECTED` argument
lists, and clang-format reports none of them, by design. `Geometry/FixSelfIntersections.h` and
`SmileInspectorPlugins/MatchTeethPlugin.h` hold the most. Leave them: they sit inside a construct the
configuration deliberately protects, and a hand edit there is exactly what the setting exists to prevent.

---

## `.gitattributes` — why line endings are pinned

```
*.h   text eol=lf
*.cpp text eol=lf
```

`.clang-format` sets `LineEnding: LF`, and clang-format flags a CRLF file line by line. Without
the attribute the CI runner checked out CRLF (Git for Windows defaults to `core.autocrlf=true`)
and the check failed on every changed file for a reason that had nothing to do with formatting.
The attribute settles it at checkout, on the runner and on developer machines alike.

Two traps worth knowing:

- `core.autocrlf` **cannot** fix a file that already sits in the index with CRLF — `crlf_to_git()`
  skips the conversion for exactly those. Such a file must be converted by hand. None are left,
  and the attribute stops new ones appearing.
- `git hash-object` does *not* perform that index check, so it happily reports the LF hash for a
  file `git add` would store as CRLF. Measure with `git ls-files --eol`, never with `hash-object`.

Older working copies may still hold CRLF on disk — git does not rewrite a file until it has to.
That is local only: `git status` stays clean because git normalises on read, but `-Stats` and a
local `-Check` will report those files. Harmless, and it clears on the next checkout that
rewrites them.

---

## The CI gate

`.github/workflows/format-check.yml`, called from `entrypoint.yml`. Runs on pull requests and on
pushes to `main`. Its one job is `format-check` as well, named after the file and after the job
that calls it. It holds both checks: the C++ one diffs the branch against its base — the target
branch for a pull request, `github.event.before` for a push — while the JSON and YAML one
measures the whole tree.

**It reports, it does not block.** No other job lists `format-check` in `needs`, so a red run
still builds, signs and deploys its installers. Tightening means adding `format-check` to the
`needs` of the jobs that publish — the two signing ones, the two notarising ones and the four
deployments.

Adding it is all it takes; do **not** reach for `!cancelled()` there, which an earlier version of
this file advised. Every one of those jobs carries an `if` with no status function in it, and
GitHub gives such a job an implicit `success()` over its `needs` — so a red `format-check` skips
it on its own. Spelling out a status function *replaces* that implicit check, and signing would
then proceed over a red run, which is the opposite of the point. The case the advice was written
for — a dependency that is skipped rather than failed, taking its dependents with it — does not
arise here: `format-check` is skipped only under the `skip-build` label, and every job downstream
tests for that same label anyway.

A red run now means exactly one thing — the branch introduced unformatted code — so it is worth
acting on rather than explaining away. Before `299bfadc6` red was routine, because entering one of
the 146 unformatted files forced a reformat that carried unrelated lines into the diff; that noise
is gone. Since nothing blocks on the gate yet, nobody is stopped by a red run either, which is the
argument for wiring it into `needs` now that green is achievable.

Credentials are checked apart from this job, by `.github/workflows/secret-scan.yml`:
`scripts/check_secrets.py` over every commit of the branch, a merge commit included for what the
merge itself writes. It runs whatever the labels say - `skip-build` included - on a GitHub-hosted
runner in seconds, so its job is the one a rule of the branch can require. It prints where a match
is and what it looks like, never the value. Both scripts read the added lines through
`scripts/git_added_lines.py`, so a fix to how a diff is read lands in both.

The same job runs `scripts/check_deprecated_calls.py` over the lines the branch adds — not over
the files. `mesh()` of a mesh object no longer builds - C4996 is an error on Windows, and
`-Werror=deprecated-declarations` on Linux and wasm - but `data().mesh` and `varMeshPtr()` are
deprecated by us, not by the compiler: the script is what catches them. The script holds a table of
patterns; a new deprecation is one more row, and a row may name the files allowed the call, as
`data().mesh` is allowed in `DentalMeshObject.h`, where `sharedMesh()` reads it. It sees text, not types, so a method of ours named
`mesh()` is flagged as well; a match after `//` is not.

---

## JSON and YAML — a separate regime

One `.editorconfig` in the repository root, two sections, the same six properties in each:

```
[/source/**.json]        the 29 configuration files
[/.github/**.yml]        the 23 workflows

charset = utf-8, end_of_line = lf, indent_size = 2, indent_style = space
insert_final_newline = true, trim_trailing_whitespace = true
```

**Both globs are anchored with a leading `/`, and must stay that way.** A leading slash pins the
pattern to the directory holding the `.editorconfig`, here the repository root. Without it,
`[*.json]` and `[*.yml]` would match by filename at any depth and reach into `thirdparty/`, which
carries `.github/*.yml` in inja, lunasvg and magic_enum; only MeshLib shields its
own `source/`. Our rules have no business formatting a submodule.

Applied by the editor — in Visual Studio 2026, Format Document (Ctrl+K, Ctrl+D). Nothing checks it on
CI, and `apply_clang_format.ps1` never looks at JSON. Prettier was tried and rejected: it fights
the VS formatter.

**All 52 files obey the rule as of 10 Sep 2026, and must keep obeying it** — the same standing as
the C++ side, and for the same reason: a file that breaks it is a regression, not inherited mess,
so it gets fixed in the commit that introduced it. Both sides now sit in the same CI job, so both
are checked the same way; what differs is only the scope, and the section on CI below says why.

Three of the six properties ever broke. Seven JSON files ended without a newline; twenty-nine JSON
lines and twenty-three YAML lines carried spaces after a comment or a complete token; and two
files, `NightguardsUI.json` and `RetainerUI.json`, indented a `"List"` block with a step of four
inside a file written with a step of two. Charset and line endings were clean throughout —
`.gitattributes` sees to those.

Both failure modes hide from a casual look. Trailing spaces are invisible in review and travel by
copy-paste: the same `boost::url formatting view   ` comment had reached four files here and the
StarSmile-configuration repository — watch for them when a comment ends a line. A wrong indent
step survives any check that only asks whether the indent is even, which is how those 40 lines
passed a first sweep unnoticed; the step has to be measured against the nesting depth.

## `scripts/check_editorconfig.py`

Verifies all six properties on every covered file. No arguments checks everything; paths narrow
it down, and a path outside the coverage is dropped rather than reported.

```
python scripts/check_editorconfig.py
python scripts/check_editorconfig.py source/Settings/GeneralConfig.json
```

Each violation names the `.editorconfig` property it breaks, so the report and the config use one
vocabulary, and a summary follows in the shape `apply_clang_format.ps1` prints:

```
source/SmileInspectorApp/NightguardsUI.json:20: indent_size -- indent 12, expected 10
source/SmileInspectorViewer/SmileInspectorViewerWasmConfig.json:4: insert_final_newline

would be reformatted: 2
source/SmileInspectorApp/NightguardsUI.json                     -- indent_size
source/SmileInspectorViewer/SmileInspectorViewerWasmConfig.json -- insert_final_newline
```

The detail after `--` appears only where it adds something: how far off the indent is, which byte
broke the decoding. The exit code is 1 when anything is off, so it drops straight into a hook or a
CI step, and the file count goes to stderr to stay out of a pipe. It works from any directory —
the root comes from `git rev-parse --show-toplevel`.

The two scripts differ in emphasis on purpose. The clang one prints the summary alone, because
`code style` is a property of the whole file and one `-Changed` run fixes it. Here there is no
fixer and the edits are by hand, so the numbered lines come first and the summary is there for the
scale.

**The file list and the properties both come out of `.editorconfig`.** The script reads the
section headers for globs and the body of each section for what to enforce, so adding a section
there widens the check with no edit to the script, and a property nobody declares is not checked.
Sections whose glob is not anchored with a leading `/` are skipped — an unanchored one would pull
in `thirdparty/`, which is the whole reason the globs are written the way they are.

Two things are worth knowing about how it checks:

- **The indent needs the nesting depth, so it needs a parser**, and that parser skips `//` and
  `/* */` because the configs use both freely — `GeneralConfig.json` carries a commented-out
  `"GridTable"` block whose braces would otherwise be counted and throw every following line off
  by one level.
- **`indent_size` is applied to JSON only.** In YAML the property governs the structure, not what
  sits inside a `run: |` block; ten lines across four workflows continue a shell or PowerShell
  command at an odd column, and they are not violations.

Run against the tree as it stood before the 10 Sep sweep it reports 45 violations across five
files — 24 trailing spaces, 20 indents, one missing newline — which is what it is for.

### On CI

It runs as the second step of `format-check.yml`, alongside the clang-format
one, rather than as a job of its own. That job already pays for the expensive part —
`actions/checkout` with `fetch-depth: 0`, which the clang-format check needs because it diffs
against the base — and a separate job would pay for a checkout again to run something that takes
seconds. Python is there: the Windows build, on the same runner, drives its whole pipeline through
`py -3.12`.

```yaml
      - name: Check the JSON and the YAML
        if: ${{ !cancelled() }}
        shell: pwsh
        run: py -3.12 scripts/check_editorconfig.py
```

**`if: ${{ !cancelled() }}` is load-bearing.** A step after a failed one is skipped by default, so
without it a C++ formatting error would hide every JSON and YAML error behind it and you would
learn about them only on the next push. The guard makes both report in one run, and the job still
fails if either did. `always()` would do the same but would also keep running after somebody
cancels the workflow.

Note the difference in scope between the two steps, and keep it. The clang-format one is
**diff-based**, a leftover from when the tree carried debt and entering an unformatted file forced
an unrelated reformat. This one is **whole-tree**: all 52 files comply at all times, so it also
catches a brand-new JSON added wrong, which a diff against the base would let through only if the
author happened to touch nothing else.

The job was called `clang-format` until it stopped being only that. If a red run ever fails to
appear on a pull request that should have one, look at the repository's required status checks
first — those name jobs, and a rename leaves a stale entry waiting for a check that no longer
reports.

Everything else in the tree is uncovered on purpose. The eight `test_suite/cases/ref_fipos/*.json`
fixtures keep their missing newline and that is not a violation. Neither is the XML family —
`.vcxproj`, `.vcxproj.filters`, `.props`, `.wixproj`, `.sln` — where 19 of 20 project files end
without a newline and the `.sln` indent with tabs: Visual Studio and WiX write those, and a rule
would fight the generator exactly as Prettier fought the VS formatter. The four `.frag` shaders
are simply not done yet.

To stop having to remember the shortcut, install the **Format Document on Save** extension, then
in Tools → Options pick **Format Document On Save → General** and set **Allowed Extensions** to
`.json`.

Replacing the default `.*` is the whole point, not a detail: left as `.*` the extension formats
`.h`/`.cpp` on every save too, which reformats whole files nobody asked about and breaks the rule
this document opens with.

Note the JSON configs use `//` comments and trailing commas, so a strict `json.loads` will refuse
them — strip comments first when validating a file programmatically.

---

## Mass reformatting and git blame

A commit that rewrites lines without changing what they say belongs in `.git-blame-ignore-revs`.

**Record the hash only after the commit has landed.** Merges here rebase, so the branch-side hash
does not survive; an entry added in the same pull request points at a commit that no longer
exists, and `git blame --ignore-revs-file` then silently ignores nothing. Merge first, read the
hash off `main`, add it in a follow-up.
