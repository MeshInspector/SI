# Final Position ML — data preparation & training notes

How we prepare per-tooth data for the **Final Position** ML model and how the two
consumers of that data relate. Authoritative for the data-prep pipelines (console `-save`
and the SI-app export pathways), the export format, and the ML-basis normalisation (`preXf`, §3a).

## 0. Two consumers of crown data — keep them distinct

| | Offline **training export** (`exportForFinalPosModelLearning`) | Live **prediction service** (`FinalPosPlugin`) |
|---|---|---|
| Where | `source/DataModelUtils/ml/FinalPosMlExport.cpp` (`Ml`) | `source/SmileInspectorPlugins/FinalPosPlugin.cpp` |
| Point cloud | **All crown vertices** (raw, variable count) | **FPS-sampled** to a fixed count before the request |
| Transform frame | Console `-save`: **raw data-model frame**. SI-app pathways: **ML basis** via per-case `preXf` (§3a). Always ships `bases.json`. | **ML basis** — per-case `preXf` (the case's own OF basis → ML basis) |
| Purpose | Ground-truth dataset; the training pipeline does its own preprocessing | One inference call on the currently-open case |

**By design** (A1): the training export ships *all* crown points — it **never** FPS-samples.
Frame normalisation depends on the source:
- **console `-save`** (parser-derived cases that already sit in the ML basis) stays **raw** — no
  `preXf`; the training pipeline applies its own FPS + normalisation before training;
- the **SI-app pathways** (§3a) apply per-case `preXf` so the dataset matches exactly what the live
  `/predict` request sends.

So `exportForFinalPosModelLearning` conjugates by `preXf` **only** when `options.toMlBasisXf` is set
(the SI-app pathways); otherwise it stays raw (console). It never FPS-samples. (Note: a dormant
`doApplyFPS=false` branch + `kMlExportCrownCloudPointCount` remain in the code, never taken — kept
only as an optional hook; do not assume the export is sampled.)

The console calls this function through `-save`; the same function is exported from
`DataModelUtils` so the SI-app pathways call one shared implementation (the three pathways and
their differences are summarised under "TODO / open items").

## 1. Console pipeline (`SmileInspectorConsole`)

Headless, no GUI. One case per process invocation. Modes:

- **`-new`** — create a local case from jaw scans (same path as `NewCasePlugin`:
  `prepareScans` + `createCaseFromScans`).
- **`-open`** — open a local case, optionally import gingiva / teeth meshes / landmarks /
  revisions (staging), recompute the main revision, save in place.
- **`-reset`** — reset a case to the minimal "new" state.
- **`-save`** — **ML export**: open a case (no modification), write the training dataset
  (`Ml::exportForFinalPosModelLearning`). This is the data-prep entry point
  for the model.

Typical training-data flow: `-new` → `-open --teeth … --landmarks … --revisions …`
(builds crowns, anatomical bases, staging, picks main revision, marks extracted teeth) →
`-save --export-folder …` (writes the dataset).

## 2. Crown extraction algorithm (`addTeethFromDirectory`)

Per tooth (mesh file named `tooth_<N>`, **Universal** numbering 1–32):

1. **Load + heal** the tooth mesh (`prepareToothMesh`): if defect pre-scan finds nothing,
   the mesh is used as-is; otherwise holes/tunnels/self-intersections are repaired.
   The mesh is dense (packed) after load — crown-region code indexes vertices densely.
2. **Crown region** = the face subset above the gingiva line. Derived from the
   gingiva-hole ribbon / signed distance to the jaw scan, then `fillContour` →
   expand/shrink → largest connected component → a `FaceBitSet` stored on the tooth.
   Validated: non-empty, single boundary loop, no large overlap with other crowns.
3. **Anatomical basis** (per tooth, stored on `Tooth`):
   - `origin` = centroid of the crown-region points.
   - `occlusal` = average crown-face normal, aligned to the jaw occlusal direction.
   - `buccal` = `cross(occlusal, mesial-neighbour-direction)`, sign-corrected so it points
     outward (away from the **arch centroid**, which is reliably lingual/central);
     fallbacks to jaw facial when a tooth is isolated.
   The basis is required to be (near-)orthonormal at export.

## 3. ML export format (`exportForFinalPosModelLearning`)

`<export-folder>/<leaf>/` where `<leaf>` = the case file stem by default (console/batch) or an
explicit `options.outputSubfolderName` (the dev-mode UI button passes `<case>-ml-export`):
- `objs/Crown_<U>.obj` — crown mesh (key `<U>` = Universal, zero-padded 01–09).
- `clouds/Crown_<U>.xyz` — **all** crown vertices.
- `bases/Basis_<U>.ply` + `bases.json` — per-tooth `buccal`/`occlusal`/`origin`.
- `revisions/Revision_<N>.json` (+ `Revision_<N>_quats.json`) — per-setup, per-tooth
  **final** transform (matrix `A`/`b`, and quaternion+translation). Raw data-model frame, or
  conjugated into the ML basis when `preXf` is set (§3a).
- `metadata.json` — `MainRevision` (1-based), `StatusBlock`.
- `staging-for-revision<N>.json` (N = 1-based main revision) — full per-tooth staging of the main
  jaw pair: `MainRevision`, `StageCount`, and `Teeth` (per tooth `Strategy` + per-stage `XF`/`Type`,
  key-points-only serialization = the full per-stage trajectory after import). Conjugated by `preXf`
  when set. Suppressed by `exportStaging=false`; `stagingOnly=true` writes **only** this file.

**`ExportForMlOptions` knobs** (the three pathways differ only in these):
- `toMlBasisXf` — the per-case `preXf` (§3a). Unset = raw frame (console); set = normalise into the
  ML basis (SI-app pathways).
- `overrideMainJawPairIndex` — which jaw pair is "main" (crowns/bases/staging target + `MainRevision`).
  Unset = the case's stored `getMainJawPairIndex()`; the dev button's *actual* radio sets it to the
  active jaw pair.
- `outputSubfolderName` — leaf output-folder name (see above).
- `exportStaging` / `stagingOnly`, `exportMeshes` / `exportClouds` / `exportBases` / `exportFinalXfs`,
  `exportCrownsInFinalPose`, `exportMainRevisionOnly`, `revisionsJsonForMetadata`.

Teeth marked **Extracted** on the main revision are excluded from every site (crowns,
clouds, bases, and per-revision transforms), so the key set is consistent. (The per-revision
loop keys on the same `isToothPresented(mainJawPair, INT_MAX)` predicate as the crowns/bases
loop, so every exported transform has matching geometry and vice versa.)

`exportForFinalPosModelLearning` writes **nothing** if no setup has any tooth with a
non-identity final transform (a case with no movement carries no FinalPos signal). Each tooth
that does export is also required to have a non-null mesh.

## 3a. Basis normalisation (`preXf` / `buildCaseToMlBasisXf`)

The ML model is trained in a fixed **ML basis** (config `…FinalPosPlugin.AIPrediction.mlOcclusalDirection`
/ `mlFacialDirection`). `preXf` is the rotation that maps a case's data into that basis; the **same**
transform is used by the live `/predict` service and by the SI-app export pathways, so they stay
byte-identical.

`DataModel::buildCaseToMlBasisXf` (`source/DataModel/MlBasis.{h,cpp}`) builds `preXf` from the
**config** global basis only:

> `preXf.A = ( worldToBasis(-mlFacial, mlOccl) · worldToBasis(-cfgFacial, cfgOccl)⁻¹ ).A`  (rotation-only)

A case recorded along other axes than the config's is brought to the config's axes by `JawPair::xf()`
(see `JawPair.cpp`, "When opening a case with base axes different from those required by the config"),
and that transform is applied to the geometry before `preXf`, never inside it:

- **live prediction** — `DataModel::buildJawsToMlBasisXfs` gives one transform per jaw,
  `preXf · getJawGlobalTransform(jawPair, jaw)` = `preXf · JawPair::xf() · jaw articulation`. The
  articulation matters for Fast Forward, where the bite is found after segmentation and stays on the
  jaw instead of being baked into the scans; without it the upper arch reached the model upside down
  for scans that were never in a bite;
- **export** — `exportForFinalPosModelLearning` uses `toMlBasisXf · jpMain->xf()`. The jaw articulation
  is not applied yet: for hand-made cases it is baked into the scans and is identity anyway (see plan,
  item 18).

**Regression history:** `preXf` once came from the config basis alone, the config basis was switched to
equal the ML basis, and cases recorded in `occlusal +Z` reached the model ~90° rotated — teeth scattered
after AI Final Position. It was fixed by reading each case's own recorded axes inside `preXf`. That fix
is now replaced by applying `JawPair::xf()` to the geometry, which covers the same cases; reading the
recorded axes as well would turn such a case twice. **Do not** "fix" such a symptom by editing the app's
default basis.

When applied, `preXf` transforms: crown points/clouds by `preXf`, basis directions by `preXf.A`
(linear only), origins by `preXf`, and every final/stage transform is **conjugated**
`preXf · xf · preXf⁻¹` — mirroring the live service `prepareToothWorks`. The apply side
(`runAiFinalPositionPrediction_`) undoes it with `M⁻¹ · xf_ml · M` for the jaw's own `M`. In the console
batch (`-save --cases-root … --ml-basis`) `preXf` comes from the axes of the config, the same for every case.

## 4. Main revision & extracted teeth

- **Main revision** = the setup that maximises the number of teeth with a non-identity
  final transform (ties → smallest index). Setups with only 2 stages (initial/final, no
  intermediates) are excluded. If every setup is excluded, the operation fails (the case
  is not exported) — this is intended.
- **`status_block` is NOT trusted yet** (A4): we **parse** it and **log** what it suggests
  vs. the heuristic pick, and copy it into `metadata.json` as `StatusBlock`, but we do
  **not** use it to choose the main revision. Left as a future cross-check.
- **Extracted marking** (`detectAndMarkExtractedTeethOnMainRevision`): on the main revision,
  if two adjacent teeth heavily inter-penetrate in their final pose and exactly one of them
  has an identity final rotation (`A≈I`, i.e. it did not rotate), that one is marked
  Extracted; plus a third-molar rule. Rationale: a distal molar that did not move while its
  neighbour moved into it must have been removed.

## 5. Input from the case parser (`revisions_*.json` / `landmarks_*.json`)

The console `-open --teeth/--landmarks/--revisions` inputs are produced by the external
case parsers (OBJ meshes, `revisions_*.json` and `landmarks_*.json`). The contract
below was **validated end-to-end on real cases**: `-new` → `-open` → `-save`.

**Meshes (`<case>_objs[_<n>]/`)** — `tooth_<N>.obj` with `<N>` = **Universal** (matches the JSON
tooth keys exactly), plus `upperjaw_merged/lowerjaw_merged` (scans) and `upperjaw_cut/lowerjaw_cut`
(gingiva). The bat pairs `<case>_objs_<n>` with `revisions_<case>_<n>.json` / `landmarks_<case>_<n>.json`.

**`revisions_*.json`** — root: `Revision_01`..`Revision_NN` + `status_block`. Each revision is
one setup; per tooth (key = Universal id string, e.g. `"2"`, `"15"`):
- `matrix_a`, `matrix_b` — MeshLib `{XF:{A,b}}` transforms. **Ignored** by the importer (their
  exact semantics are undocumented by the parser; do not rely on them).
- `staging` — either an **empty object `{}`** (no movement for that tooth in that setup) or
  `{ Stage_01, Stage_02, … }`. `Stage_01` is the **initial** (pipeline index 0), `Stage_NN` → index
  `N-1`. Each stage value = `{ transform:{XF:{A,b}}, quaternion_xyzw, translation, sentinel_u32 }`;
  the importer reads **only** `transform` (the nested `XF`) and ignores the quaternion/translation/sentinel siblings.

**`Revision_01` is the baseline**: in real data *all* its teeth ship `staging = {}` (movement starts
in later revisions). It is a legitimate no-movement setup → identity, **not** an error.

**Staging-import rule** (`addStagingFromRevisionsBundle` → `meshLibStagingRootFromRevisionTeeth`):
per revision, a tooth contributes staging iff its key is Universal 1–32 **and** its `staging` is a
non-empty object whose stage keys all parse to an index with a usable affine and include index 0. If a
revision yields **no** such tooth:
- every tooth has empty/absent `staging` → **identity setup** (the `Revision_01` case) — legitimate;
- some Universal-keyed tooth carries **non-empty `staging` that fails to parse** → **hard error**
  ("malformed block"), so genuinely broken staging is never silently turned into identity (which
  would drop real movement labels). Staging under a non-Universal/stray key is ignored, not an error.

**Partial revisions** are normal: a revision may stage only some teeth (others ship `{}`). Unstaged
teeth keep their cloned base pose for that setup. In practice the **main revision** (picked per §4)
has *all* teeth staged, so the primary ML signal is complete; only non-main per-setup transforms are
affected by partial staging.

**`landmarks_*.json`** — Universal key → array of **7** `{x,y,z}` points. A coordinate that was `NaN`
in the source ships as the sentinel `1e30`; the console treats `|coord| > 100 mm` as missing (zero), so
the sentinel is dropped and real coords (~tens of mm) pass through. The basis update uses points
`[3]`/`[4]`/`[5]` (occlusal/buccal); see `addLandmarksFromPath` / `updateToothBasesWithLandmarksData`.

**`status_block`** — `{ "statuses": [ <one string per revision> ] }`. Parsed and copied to
`metadata.json` only when `-save`/import is given the revisions JSON, but **not trusted** for the
main-revision pick (A4).

## 6. Conventions & constraints

- **Tooth keys are Universal (1–32) in all data**; FDI appears **only in logs/error text**.
  The console's tooth-key reader (`toothIdFromMeshLibStyleJsonKey`, used for landmarks and the
  revisions/staging bundle) accepts **Universal 1–32 only** — FDI is intentionally rejected,
  since keys 11–32 are valid as both Universal and FDI and would map ambiguously (A6).
  The lower-level shared `ToothStagesUtils::applyStagingFromJson` still accepts unambiguous
  FDI 33–48 as a fallback, but that branch is unreachable from the console path because keys
  are pre-filtered to 1–32 first.
- Single-threaded friendly: no `std::thread`; export is synchronous file I/O.
- The export operates on the **already-open** `DataModel::Case` singleton (one case at a time).

## TODO / open items

- **Shared export library** (B1) — **DONE**. `exportForML` was moved out of the console into
  `Ml::exportForFinalPosModelLearning()`
  (`source/DataModelUtils/ml/FinalPosMlExport.{h,cpp}`), so the console and the SI-app pathways
  call one implementation. It lives in DataModelUtils because it reads the open case
  (`Case::instance()`), which no layer below may do; the console, the plugins and the app all link it.
- **Three export pathways — DONE.** Same `exportForFinalPosModelLearning` core; they differ only in
  case source, which revision is "main", the basis applied, and the leaf folder name:
  1. **Console `-save`** over a folder (via the `*BatchZips`/`StagingBatch` bats) — cases are
     parser-derived and already in the **ML basis**, so the export stays **raw** (no `preXf`). Main
     revision is the recomputed ML heuristic (`calculateMainRevision`); `--staging-only` writes only
     `staging-for-revision<N>.json`. Leaf folder = case stem.
  2. **Console batch in the ML basis** `-save --cases-root <folder> --export-folder <folder>/ml-export
     --ml-basis [--staging-only]` (SI-4638; the application's `--export-for-ml` / `ExportForMlBatchMode`
     before it, `scripts/console/SmileInspectorConsoleExportForMlBatch.bat`): each `*.zip` of the folder,
     open → export → close → next, OK/SKIP/FAIL summary, the run fails if any case did. Main revision is
     **never** recomputed — uses the case's stored `getMainJawPairIndex()`. Applies `preXf` (§3a), the same
     for every case. Also a `task.json` (`"scenario": "save"`, `"cases_root"`, `"ml_basis"`, …).
  3. **`SmileInspectorApp` dev-mode button** ("Export for ML…", `isDeveloperModeEnabled()` section in
     `FinalPosPlugin`) — full pack for the **current** case; radio **actual (default) / main** picks the
     target revision (actual = active jaw pair via `overrideMainJawPairIndex`). Same per-case `preXf`;
     leaf folder = **`<case>-ml-export`** (`outputSubfolderName`).
- **Basis (A2) — DONE (per-case).** `preXf` is built per open case from the case's own stored OF
  directions (`buildCaseToMlBasisXf`, §3a), factored out of `FinalPosPlugin::getXfToPredictionServiceBasis_`
  (which now delegates to it). `ExportForMlOptions` carries `toMlBasisXf` (set → normalise + conjugate;
  unset → raw) and `overrideMainJawPairIndex`. **Acceptance check passed:** the SI-app export of the five
  reference cases is byte-identical (max coord diff `0.0`) to what the live `/predict` request sends, and
  a real `+Z`-basis case that previously scattered now normalises correctly to `+Y`.
- **TODO — batch skip policy (verify).** The export returns `ExportOutcome::NoFinalPosSignal` and writes nothing for no-movement
  cases (an error text matched by the batch before SI-4638). The console batch treats it as a **SKIP** (log +
  continue), **not** a failure; a single `-save --case` still fails with that message. Confirm this is correct — a genuine no-FinalPos-signal case should
  be skipped, but make sure we are not silently skipping cases that *should* export (e.g. a mis-set main revision
  whose final XFs are all identity).
- **`status_block`**: once validated against real data, optionally let it override / sanity-
  check the heuristic main-revision pick.
- **Idempotency key (live `/predict`).** `FinalPosPlugin` currently sends a random UUID per click.
  Derive it instead from a checksum over the inputs that fully determine the prediction (per-tooth
  mesh topology, crown FaceBitSet regions, current xfs, `preXf` / `predictFromCurrent`) so identical
  state reuses the server's cached response and any real change invalidates it.
- **Crown-cleanup unification.** `crownFacesFromSignedDistanceToJaw` (console) duplicates the
  expand/shrink/largest-component logic of `MatchTeethPlugin` / `SegmentationPlugin::separateTeeth_`;
  unify them. Related: lower `kTransferCrownToJawMaxDist` (currently 500 mm) in `CaseConsoleOps.cpp`.
- **Console config name.** Rename the console's config set (`GeneralConfig.json` +
  `SmileInspectorAppConfig.json`) to a dedicated `SmileInspectorConsoleConfig`.
