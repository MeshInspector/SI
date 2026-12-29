# i18n workflow — SmileInspector

Playbook for adding/extending Russian translations in SmileInspector using Claude Code. Two distinct phases, run in this order:

- **Phase A — Wrap new code** with i18n macros so the xgettext action can extract strings.
- **Phase B — Translate new msgid entries** in `locale_tr/ru/*.po` after the GitHub Actions extraction runs.

Treat this file as the operator-facing playbook AND the agent-facing rule set.

---

## Reference points (read once at the start of a session)

| What | Where |
|---|---|
| i18n macros for SmileInspector domain | `source/DataModelUtils/i18n.h` |
| MeshLib base macros (`_t`, `_tr`, `s_tr`, `f_tr`) | `thirdparty/MeshLib/source/MRViewer/MRI18n.h`, `MRMesh/MRMeshFwd.h` |
| Russian glossary (binding terminology) | `locale_tr/ru/GLOSSARY.md` |
| Translation catalogs (auto-populated by GH Action) | `locale_tr/ru/SmileInspector.po`, `locale_tr/ru/SmileInspectorPlugins.po` |
| MeshLib-domain override catalog (**manual**, not touched by GH Action) | `locale_tr/ru/MeshLib.po` |
| Compiled catalogs shipped to the app — built, never in git | `<build output>/locale/ru/LC_MESSAGES/<domain>.mo` (wasm: `<build output>/assets/locale/…`) |
| `.po` → `.mo` by hand, for a check only | `scripts/gettext/compile_translations.py` |
| Already-localized example files | `source/SmileInspectorCommonPlugins/CaseSummary/CaseSummaryPlugin.cpp`, `source/SmileInspectorPlugins/{SubmitBug,CloseCase,SaveCase}Plugin.cpp` |

### Domains & catalogs

There are **three** gettext domains, each with its own `.po`/`.mo`:

| Domain | Catalog | Populated by | Used for |
|---|---|---|---|
| `SmileInspector` | `SmileInspector.po` | GH Action (from `s_tr`/`_tr`/`f_tr`/`_t` in SI code) | Code strings routed through `DataModelUtils/i18n.h` |
| `SmileInspectorPlugins` | `SmileInspectorPlugins.po` | GH Action (from items JSONs) | Ribbon item captions/tooltips — incl. **MeshLib-origin buttons** listed in SI's `*Items.json`. The ribbon drawer translates each item via its own `item.localeDomainId` = this domain. |
| `MeshLib` (base, id 0) | `MeshLib.po` | **Hand-maintained** | MeshLib core strings that use the base `_tr` (e.g. ProgressBar "Cancel"). SI ships only the entries listed here. |

Why this matters: a MeshLib-authored **ribbon button** is translated by *us* because SI declares it in `*Items.json` (→ `SmileInspectorPlugins` domain). But a plain MeshLib `_tr("…")` call (ProgressBar, dialogs) targets the fixed **`MeshLib` domain (0)** and never consults our other catalogs — the only way to translate it is an entry in `MeshLib.po`. The `generic`-domain fallback does **not** apply to a valid domain-0 lookup.

**Rule of thumb — "who renders the string decides the domain":**

- If SI has its **own copy/fork** of the UI (its own `.cpp`, where `DataModelUtils/i18n.h` comes with the PCH, or a string in `*Items.json`), the string routes through **SmileInspector / SmileInspectorPlugins** and its translation lives in our main catalogs — no `MeshLib.po` needed.
- If the string is rendered by **unmodified MeshLib code** (base `_tr`), it uses the **MeshLib** domain and needs an entry in `MeshLib.po`.

Concrete example: the Settings menu is richly translated even though MeshLib also has a Settings plugin — because SI **forked** it into `source/SmileInspectorCommonPlugins/ViewerSettingsPlugin.cpp` (where the PCH brings `DataModelUtils/i18n.h`), so e.g. `_tr( "Multisample anti-aliasing (MSAA):" )` there is extracted into `SmileInspector.po`. The same English string also exists in upstream `MeshLib.po`, but SI never uses that copy. Contrast `MRProgressBar.cpp`'s "Cancel", which stays in MeshLib code → MeshLib domain → had to be added to `MeshLib.po`.

So before adding a MeshLib string to `MeshLib.po`, first check whether SI already renders it from its own code/JSON (grep SI `source/` for the literal): if so, translate it in `SmileInspector`/`SmileInspectorPlugins` instead.

Do **not** read full `.po` files into context — they are 4000+ lines. Use `offset`+`limit` reads, `grep`, and targeted `Edit`s.

### How the catalogs get updated — `pot-update.yml`

Extraction is a **workflow of its own, and it is manual**: `.github/workflows/pot-update.yml` runs on
`workflow_dispatch` only — the weekly `schedule` beside it is commented out. Nothing in the build
pipeline (`entrypoint.yml`) touches the catalogs, so a branch that adds a string carries no `msgid`
for it until somebody dispatches that action.

One run, in order:

1. `update_translations.py` runs `xgettext` over `source/` into `locale_tr/SmileInspector.pot`, and
   `update_json_translations.py` pulls the ribbon captions out of the three `*Items.json` into
   `locale_tr/SmileInspectorPlugins.pot`. In a `fedora:43` container, for gettext 0.25.1 — the
   version that decides how the regenerated files wrap.
2. **Decides whether anything really changed**, diffing the `.pot` with `--ignore-matching-lines` for
   both `POT-Creation-Date` and `#: `. A pure line-number shift is deliberately not a change, and the
   run stops here.
3. `merge_po_from_pot.py` — `msgmerge --update` — folds the templates into every `locale_tr/*/*.po`:
   an existing `msgstr` survives by its `msgid`, a msgid that is gone becomes a `#~` comment, and the
   `#: ` references are rewritten.
4. Commits as `meshinspector-bot`, **force-pushes to the fixed branch `SI-3586-translate-all-output`**
   and opens a PR into `main`. The name is hardcoded in the workflow `env` and the push is `--force`,
   so every run replaces whatever the previous one left on that branch.

Three consequences for everyday work:

- **The `#: source/…:123` references are stale most of the time, and that is fine.** Only step 3
  refreshes them, on a branch of its own. Never renumber them by hand: the diff is pure noise and the
  next run overwrites it anyway. Give a new entry the line it has now and leave the neighbours alone.
- **Your branch never receives the extraction** — it arrives later, through that PR into `main`. So to
  ship a string translated on the same branch that introduces it, add the `msgid` to the `.po` by
  hand; step 3 reconciles it by `msgid` and keeps the `msgstr`.
- **Hand-translating on a branch does not fight the bot**, as long as you only fill `msgstr` and leave
  the `.pot` alone.

---

## Phase A — wrapping new code

### Macros

| Macro | When | Notes |
|---|---|---|
| `_tr( "..." )` | Inline UI label, consumed in same expression | Returns `const char*` into a **temporary** `std::string` — dangling outside the full expression |
| `s_tr( "..." )` | Storing the translated value in a variable or building a compound string | Returns owning `std::string` |
| `f_tr( "..." )` | Format string for `fmt::format(...)` | Wraps in `fmt::runtime(...)` |
| `_t( "..." )` | Compile-time **marker only** for strings stored now, rendered later (history scope names, static arrays of names) | No-op at runtime; xgettext extracts it |

`_t` comes from `MRMesh/MRMeshFwd.h` (transitively included everywhere). `_tr`/`s_tr`/`f_tr` come from `DataModelUtils/i18n.h` and are redefined to route to the SmileInspector domain. The header is in the PCH, so a `.cpp` needs no include for it; an explicit one in older files is redundant and goes when a change touches the file. They call `Utils::translate` (`Utils/Translator.h`): the translator a window installs at start (`AppUtils::ViewerSetupBase`) looks the text up in `MR::Locale`, and the console, which installs none, gets the English original. `i18n.h` also defines `MR_NO_I18N_MACROS`, so `MRI18n.h` included after it does not bring the macros of the MeshLib domain back; a file that calls `MR::Locale` itself includes `MRI18n.h` / `MRLocale.h`. DataModel and the layers below it do not translate: they return `_t`-marked msgids, and the caller showing the error passes it through `translateError` (cancellation passes untouched).

### The dictionary, and the `_FMT` suffix

`source/Utils/Dictionary.h` holds the English source strings shared by more than one site, each marked with
`_t` so xgettext extracts it while the constant still carries the raw English. It is in the PCH
(`Precompiled.h`), so a `.cpp` needs no include for it. A string used at one site only may stay a
file-scope `constexpr const char*` beside its code — that is the common pattern in the plugins.

**A constant whose name ends in `_FMT` holds a format string.** It carries `{}` and is filled in at the
display site with `fmt::format( f_tr( CONSTANT ), … )`; the untranslated constant goes straight to
`fmt::format` for the log line beside it. The suffix is the only warning a caller gets — a format string
passed to `s_tr` and shown as it stands prints the braces, and a plain string handed to `fmt::format` with
arguments does not compile — and two neighbours may differ by the placeholder alone:

```cpp
constexpr const char* CASE_ALREADY_LOCKED_BY_ANOTHER_USER = _t( "Case is already locked by another user." );
// the same, for where the message stands on its own and nothing around it says which case it is about
constexpr const char* CASE_ALREADY_LOCKED_BY_ANOTHER_USER_FMT = _t( "Case {} is already locked by another user." );
```

Both forms earn their place: the plain one is for a list, where the row the message belongs to already
says which case it is about, the `_FMT` one for a notification that stands alone.

### Strict rules — wrap

| Site | Action |
|---|---|
| `UI::button( "X", ... )`, `UI::checkbox`, `UI::combo`, `UI::radioButton`, `UI::separator`, `UI::inputText` (label) | `_tr( "X" )` |
| `setTooltipIfHovered`, `setDisabledTooltipIfHovered`, `setInfoTooltipIfHovered` | `_tr( "X" )` |
| `ImGui::Text( "X" )` | Rewrite to `ImGui::Text( "%s", _tr( "X" ) )` — never pass translated string as `printf`-format arg |
| `ImGui::TextColored/TextWrapped/TextDisabled` with literal | Same `"%s"` rule |
| `ImGui::TextUnformatted( "X" )` | Wrap with `_tr` directly — no `"%s"` needed (it's literal) |
| Stored struct fields displayed later: `.name=`, `.text=`, `.header=`, `dialogSettings_.header=` | `s_tr( "X" )` if field is `std::string`; `_tr` if `const char*` |
| `MR::ProgressBar::order*( "name", ... )` | `_tr( "name" )` |
| `MR::pushNotification({ .text = "X", ... })` | `s_tr( "X" )` (literal only) |
| `fmt::format( "X {}", v )` for user-visible text | `fmt::format( f_tr( "X {}" ), v )` |
| `isAvailable()` / `disableReason()` returning literal error strings | `s_tr( "X" )` at return statement |
| File dialog filters: `{ "ZIP File", "*.zip" }` | `{ s_tr( "ZIP File" ), "*.zip" }` |
| `SCOPED_HISTORY( "X" )` (outer scope name shown to user) | `SCOPED_HISTORY( _t( "X" ) )` |
| Top-level `AppendHistory<T>( "X", ... )` (NOT inside a scope) | `AppendHistory<T>( _t( "X" ), ... )` |
| `constexpr const char* cActionName = "X";` used as history-action name | `constexpr const char* cActionName = _t( "X" );` |

### Strict rules — do NOT wrap

| Site | Reason |
|---|---|
| Plugin constructor names: `SmileBasePlugin("X", ...)`, `RibbonMenuItem("X")`, `StateBasePlugin("X", ...)` | JSON/registration keys in `SmileInspectorPlugins.json` — must stay stable |
| Bare `"##suffix"` ImGui IDs | Internal widget identity |
| `Logs::info/warn/error/debug/trace`, `spdlog::*` | Not user-facing |
| JSON field names, enum-to-string keys, config keys | Must stay stable across locales |
| `setName("X")` on scene objects | Scene-graph identifiers |
| File paths, regex, format-spec-only strings (`"%s"`, `":"`, `"+"`) | No translatable content |
| Inner `AppendHistory<T>` nested inside an active `SCOPED_HISTORY`/`ScopeHistory` | Dev-only — user sees only outer scope name |
| Variables, expressions, ternaries, function-call results passed to history macros | `_t` requires a plain literal |
| Shortcut/hotkey registration IDs | Lookup keys |

### Tricky idioms

**Compound `##` popup/widget IDs.** ImGui hashes the full string for identity; OpenPopup and BeginPopupModal must receive the SAME string. Translate ONCE into a local, reuse it:
```cpp
const auto popupId = s_tr( "Title" ) + "##unique";
ImGui::OpenPopup( popupId.c_str() );
if ( ImGui::BeginPopupModal( popupId.c_str(), ... ) ) { ... }
```
NEVER `_tr("Title##unique")` and especially NEVER call `_tr` separately in OpenPopup and BeginPopupModal — translations could differ from English literal and the popup wouldn't open.

**`const char*` lifetime.** `_tr(...)` returns `const char*` into a temporary `std::string` destroyed at end of full expression. Therefore:
```cpp
// WRONG — dangling
const char* msg = _tr( "X" );
showError( msg );  // already dangling

// RIGHT — use s_tr for storage
const std::string msg = s_tr( "X" );
showError( msg.c_str() );
```

**Multi-part sentence concatenation.** Merge into one `f_tr`:
```cpp
// Bad — translator sees two fragments
_tr( "Theme with name" ) + " " + name + _tr( " already exists" )

// Good
fmt::format( f_tr( "Theme with name {} already exists" ), name )
```

**Static arrays / combo items.** Mark with `_t` at declaration, translate at use site:
```cpp
static const std::vector<std::string> kModes { _t( "Auto" ), _t( "Manual" ) };
UI::combo( _tr( "Mode" ), &idx, MR::Locale::translateAll( kModes ) );
```

---

## Phase A — execution strategy (efficient)

### When the change is one or a few files
Do it manually. Single-file work doesn't benefit from agent overhead.

### When you have many files (>5)
Dispatch parallel `general-purpose` agents, **6 agents max per round**, grouped by feature area. Each agent gets:
- Full list of files to edit (3–10 files per agent)
- The "wrap" and "do NOT wrap" tables above as inline instructions
- The "Tricky idioms" section
- Pointers to the 3 reference example files
- Explicit "return short report: count per file + borderline cases"

Agents work on **disjoint file sets** and can run in parallel (same Agent call, multiple tool blocks). Do NOT have two agents touching the same file.

### Post-pass verification
```bash
# ImGui::Text( _tr ) violations
grep -nE "ImGui::Text\s*\(\s*_tr\s*\(" *.cpp

# Dangling const char* from _tr
grep -nE "const\s+char\s*\*\s+\w+\s*=\s*_tr\s*\(" *.cpp

# Bare compound ##-IDs in popups (need s_tr + concat)
grep -nE 'OpenPopup\s*\(\s*"[^"]*##|BeginPopupModal\s*\(\s*"[^"]*##' *.cpp
```

---

## Phase B — translating .po files

The GitHub Actions extraction populates `locale_tr/ru/SmileInspector.po` and `SmileInspectorPlugins.po` with new `msgid` blocks whose `msgstr ""` is empty. Your job is to fill them in.

### Step 1 — count the work
```bash
awk '/^msgstr ""$/ { line=NR; getline next_line; if (next_line !~ /^"/) print line }' \
  locale_tr/ru/SmileInspector.po | wc -l
# Same for SmileInspectorPlugins.po
```
This counts truly-empty `msgstr ""` (excluding multi-line continuation prefixes which look like `msgstr ""` followed by `"..."` content lines — those are legitimate PO format, not untranslated entries).

### Step 2 — update the glossary
If new domain terms appeared, add them to `locale_tr/ru/GLOSSARY.md` BEFORE starting translation, so all translators (you and any agents) use the canonical Russian term.

### Step 3 — choose strategy by file size

| Empty msgstr count | Strategy |
|---|---|
| ≤ 50 | Do it yourself with sequential `Edit` calls. Read in 200-line chunks. |
| 50 – 300 | One sequential agent for the whole file. |
| > 300 | Split into 3–4 line ranges; dispatch agents **sequentially** (NOT parallel — same file). |

### Step 4 — agent prompt template

For each agent, use this template (fill in `<RANGE>`, `<COUNT_HINT>`):

> Translate empty msgstr entries in a Russian .po file for a dental orthodontic CAD application.
>
> File: `C:/source/ClaudeCode/SmileInspector/locale_tr/ru/SmileInspector.po`
> Your section: lines `<RANGE>`. Do NOT edit outside this range.
> Approximately `<COUNT_HINT>` empty msgstr in your range.
>
> **Glossary (binding):** Read `C:/source/ClaudeCode/SmileInspector/locale_tr/ru/GLOSSARY.md` first. Follow strictly. Key bindings: case→заказ, Trimline→Линия отреза, Setup→Сетап, Filler→Филлер, Articulation→Артикуляция, Antagonist→Антагонист, CBCT→КЛКТ, Nightguard→Ночная капа, Veneer→Винир, Sculpting→Скульптинг.
>
> **Rules:**
> - Preserve `{}`, `{0}`, `{:.2f}` fmt placeholders verbatim.
> - Preserve `\n`, `\t`, `\"` escapes.
> - Preserve trailing punctuation (`.`, `?`, `!`) of original.
> - Buttons/actions → infinitive (Сохранить, Удалить, Применить).
> - Headers/labels → nominative noun (Настройки).
> - Tooltips/sentences → full sentence with period.
> - Keep latin: FDI, STL, JSON, ZIP, LMB/RMB, CTRL/SHIFT/ALT/SPACE, AI.
> - Use "ё" explicitly.
>
> **Multi-line msgid handling:**
> ```
> msgid ""
> "First "
> "second."
> msgstr ""
> ```
> →
> ```
> msgid ""
> "First "
> "second."
> msgstr ""
> "Первая "
> "вторая."
> ```
>
> **Skip:** entries with non-empty msgstr, `#, fuzzy` entries, the PO header at the top, comments.
>
> **Apply via Edit.** Anchor each Edit on the `msgid "..."` line + the immediately following `msgstr ""` (and continuation lines for multi-line). msgid is unique within the file so old_string is unambiguous.
>
> **Apply many Edits per response** — don't stop early. Expect ~`<COUNT_HINT>` edits in your range.
>
> Do not run builds. Do not touch other files. Do not commit.
> Report: count translated, confirm no truly-empty msgstr left in range.

### Step 5 — verify completion
```bash
# Must print 0 for each file
awk '/^msgstr ""$/ { line=NR; getline next_line; if (next_line !~ /^"/) print }' \
  locale_tr/ru/SmileInspector.po | wc -l
awk '/^msgstr ""$/ { line=NR; getline next_line; if (next_line !~ /^"/) print }' \
  locale_tr/ru/SmileInspectorPlugins.po | wc -l
```

### Step 6 — fix existing wrong translations
If the operator (or a previous pass) added bad translations, fix them as a separate sweep. Pattern: `grep` for the wrong Russian text or the suspicious msgid, then targeted `Edit`. Example errors seen historically: copy-paste mistakes (`"Direction"` → `"Описание"`), inconsistent "кейс"/"заказ" usage.

---

## Phase C — compile `.po` → `.mo`

The app loads compiled `.mo` catalogs, not `.po`. **The build compiles them; only the `.po` is committed.** `.mo` are not in git (`/locale/` is ignored), so a translation never drags a binary along and two branches never conflict on one. To see a changed translation, rebuild the application.

- **CMake** (Linux, mac, wasm): `mr_add_translations( si_translations REQUIRED … )` of MeshLib (`I18nHelpers.cmake`) in the root `CMakeLists.txt`; every application depends on `si_translations`, so wasm `--preload-file` packs catalogs just built.
- **MSBuild** (Windows): target `SmileCompileTranslations` in `source/common.props`, after build of every application, into the shared `build\<Config>_x64\locale`. The installer takes them from there.
- **Input** `locale_tr/<locale>/<domain>.po`: a new `.po` yields its `.mo` with no change to either build. Each one goes through `msgfmt --check`; a broken `.po` fails the build. A `.mo` is compiled again only when its `.po` is newer.
- **Output** `<build output>/locale/<locale>/LC_MESSAGES/<domain>.mo` (wasm: under `assets/`), where `MR::Locale` looks for them.
- **`msgfmt` is required**, the build fails without it: Windows takes it from vcpkg `gettext[tools]` (`installed\x64-windows-meshlib\tools\gettext\bin`, in our `requirements/windows.txt`), Linux from apt `gettext` (`linux/install_buildtime.sh`), mac from brew `gettext`, wasm from apt `gettext`, installed by the "Prepare emsdk" step of the wasm workflows (see `UpdateMeshLib.md`).

Verify a specific entry landed in a `.mo`:
```bash
msgunfmt build/Release_x64/locale/ru/LC_MESSAGES/SmileInspector.mo | grep -A1 "<msgid text>"
```

`scripts/gettext/compile_translations.py locale_tr <dir>` compiles the same catalogs by hand, for such a check outside a build.

### Translating MeshLib core strings (`MeshLib.po`)

For a base-domain string (a plain MeshLib `_tr(...)`, e.g. ProgressBar "Cancel"): add the `msgid`/`msgstr` to `locale_tr/ru/MeshLib.po` (create it if missing — reuse the standard PO header). No code change: the `MeshLib` domain is already registered and its catalog path is `resources/locale`. MeshLib ships only its template (`thirdparty/MeshLib/locale/MeshLib.pot`), no Russian catalog to lift entries from. This file is **hand-maintained** — the GH Action never writes it, so add entries manually and commit them.

---

## Cost and time tips

These came from the original full-pass session — applying them saves significant time and tokens on later passes.

- **Don't read .po files in full.** Even reading 4k lines once into context inflates every subsequent tool call. Always use `offset`+`limit`.
- **Don't re-read files after `Edit`.** The harness tracks state for you.
- **Agents are independent contexts.** Big work (dozens of files of code, or hundreds of .po entries) is much cheaper as parallel agents than serial in main session — main session keeps a tight context.
- **One Write for fully-rewritten files.** If translating a `<200-line` .po fresh (e.g., new locale), bulk-Write the whole translated file in one call instead of 200 Edits.
- **Group similar code files per agent.** A "case lifecycle" agent (Open/Close/Save/New) shares vocabulary; a "CBCT plugins" agent shares another. Less cross-context overhead per agent.
- **Tell agents the report length.** "Return a short report: count per file + borderline cases" prevents agents from producing 5-page summaries that cost tokens to absorb.
- **TodoWrite for >3 distinct work items** in main session. Don't bother for trivial single-file edits.
- **Agents can't share state.** Each gets a cold start. Repeat the glossary path and rules in every prompt.

---

## Operator quick-start

If you are a human operator who wants to run this workflow now:

1. **Pull latest code** so the GH Action's extracted msgids are current in `locale_tr/ru/*.po`.
2. **Open Claude Code** in the `SmileInspector/` directory.
3. Either:
   - **For new code that needs wrapping:** paste — *"Wrap user-facing strings in `<file or directory>` with i18n macros per `.claude/i18n-workflow.md`. Follow Phase A."*
   - **For new translations needed:** paste — *"Fill empty msgstr entries in `locale_tr/ru/SmileInspector.po` (and `SmileInspectorPlugins.po`) per `.claude/i18n-workflow.md`. Follow Phase B. Use the glossary as binding."*
4. Claude will read this file and the glossary, and dispatch agents as appropriate.
5. **Verify** with the grep/awk commands in Step 5 / "Post-pass verification" above. Quick eyeball pass on 10 random translated entries for tone and correctness.
6. **Update glossary** if you noticed any new terms or want to override Claude's term choice.
7. **Commit the `.po` only** (Phase C): the build compiles the `.mo`; rebuild the application to see the translations in it.

If results look uneven, paste corrections back and ask Claude to re-apply the corrected term consistently — `grep` + bulk `Edit` is much faster than re-doing the translation.
