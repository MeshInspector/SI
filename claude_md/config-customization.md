# Customizing GeneralConfig.json via the configuration service

`source/Settings/GeneralConfig.json` doubles as the shipped base config and the
annotated template handed to accounts. Every field carries a one-line comment;
this note covers only what is repo-local — the merge mechanics. The full
per-group reference (export presets, trimline, gingiva, matching, generators,
web-service environments, occlusogram colours, shortcuts, etc.) lives in the
client-facing guide:
https://meshinspector.atlassian.net/wiki/external/YzIwYzgxMmM5YWI2NDgwZGE4NzU2OTgxMWQ1ZDk5NzE

How the account's files reach the application (scopes, manifest, caching) is in
[config-service.md](config-service.md); this note is about what the config diff does once it is there.

## The diff and how it merges

An account does not ship an edited copy of the whole file. It ships a small JSON
object — delivered as `AppConfigDiff.json` — that the configuration service lays
over the base config: `GeneralConfig.json` with the files of the application itself
over it, which may add fields of their own (`Source::mayAddFields`). The merge is
`combineJson` in
`source/Settings/global_config.cpp`:

- **Objects** are deep-merged key by key.
- **Arrays and scalars are replaced whole** — no element/index merge. A diff that
  changes one element of an array must restate the whole array. Such fields are
  flagged "a diff replaces the whole array wholesale" in the comments.
- A diff may **only** override keys that already exist in the base config. A key
  the code reads and the base lacks is rejected at load, and so is an unknown
  member of an object the code reads whole. Any other unknown key, a misspelled
  one above all, is ignored without a word. New entries may be added to the
  `personal.Shortcuts` map, whose children are not code-registered keys.
- The parser allows `//` comments and trailing commas (`allowComments` /
  `allowTrailingCommas` in `global_config.cpp`), which is why the annotated
  template loads unchanged.

An array replaced whole drops whatever the base adds to it later. The Fast
Forward lists `technical.Workflow.FastForward.Enabled.*` are such arrays: an
account that turns `technical.Gingiva.AllowRealGingiva` on, and so puts Real
Gingiva on its path after Matching, needs `RealGingiva` in its own
`Enabled.Orthodontical` for a run to build the gingiva — without it the run
passes the step by, and the jaws keep the artificial gingiva.

## Editing the comments

The comments are the per-field reference. When a config field changes, update its
comment in the same commit. Keep them to one line, on the field's own line.
Comments are **client-visible** (the file is the template): no ticket numbers,
author initials, internal-only notes, or other-account names. Mark a field whose
value materially affects runtime with a trailing `[perf]`.

Keep the client-facing guide (link above) in step when a group's structure
changes — it is the detailed reference accounts read.
