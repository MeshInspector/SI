# otp2smilewrapper

Convert a SmileInspector **OTP** (`.otps`) case into the partner **SmileWrapper**
(`*_wrap.zip`) format.

## Modules

- **`otp_reader.py`** — clean, reusable reader of the OTP scene. Generic
  reflection `Node` tree + `.ctm` mesh-path resolution, and dental views
  (`JawPair` / `Jaw` / `Tooth` / `Attachment` / `Stage`) including the per-stage tooth transform
  math (keypoint slerp, mirrors `interpolateToothStageTransform`). Does **not**
  decode meshes — only resolves their `.ctm` paths.
- **`smilewrapper_writer.py`** — assembles `smilewrapper.json`, writes `.ctm`
  meshes into `teeth/` + `gingivas/` (verbatim, or with a rigid transform baked
  into their vertices via meshlib), md5s, zips. Decoupled from the reader.
- **`convert.py`** — CLI bridging the two.

## Usage

```
python convert.py <case.otps | otp_dir> [-o out_wrap.zip] [--case-number N]
                   [--setup all|approved|N] [--stage-start A] [--stage-end B] [--no-reorient]
```

Requires Python 3, `numpy`, and `meshlib` (`pip install numpy meshlib`). `meshlib`
is used for reorientation (baking the rotation into meshes) and for the attachment
boolean; `--no-reorient` with no attachments needs only `numpy`.

`--setup` chooses the setups (`JawPair` revisions) to export, each to archives of its own:

- `all` (default) — every setup of the case; a setup with no stages is skipped (stderr);
- `approved` — only the setup whose `RevisionStatus` is `Approved`;
- `N` — the setup named `... N` (`3` for `Setup 3`; a case older than revisions has `Setup <position>`);
  two setups whose names end with the same number (`Setup 2`, `Setup_2`) make `N` ambiguous, an error.

An explicitly chosen setup that is missing or has no stages is an error listing the setups of the case.

The setup goes into the name of its archive: `<case>_<setup>_<status>_u<U>l<L>_<time>_wrap.zip`,
e.g. `0908379921_Setup-2_Approved_u23l15_23-12-2026T10-00-00.+0300Z_wrap.zip`. `<setup>` is the
`RevisionName` with spaces and `_` turned into `-`; `<status>` is `Approved`, `Rejected` or
`NotApproved`; `U` / `L` are the aligners of the upper / lower jaw as the Case Summary counts them
(`getTeethStagesCount - 1`: the last stage the jaw's teeth are staged for, 0 for a jaw whose present
teeth do not move). They describe the whole setup, whatever `--stage-start` / `--stage-end` say.
With `-o x_wrap.zip` the setup part is inserted before `_wrap`: `x_Setup-2_Approved_u23l15_wrap.zip`.
Two setups whose names give the same file name (`Setup 2`, `Setup_2`, or `Setup A`, `setup a`, case
being ignored as on Windows and macOS) are told apart by the position of the second in the case:
`_Setup-2-p3_...` (stderr says so); should that name be taken too, a counter follows: `-p3-2`.

`--stage-start` / `--stage-end` export an inclusive OTP stage range (default: all
stages). Output stages are re-indexed from 0, and an attachment is applied when it
is available on at least one stage in the range. The range is checked against every selected setup
before anything is written: under `--setup all` a setup it does not fit is skipped
(stderr), a setup chosen explicitly is an error.

## Mapping

| SmileWrapper | Source in OTP |
|---|---|
| `source_files.teeth[].filename` | tooth `.ctm`, reoriented into the canonical frame |
| `transformations[stage].tooth_id[FDI]` | `calcToothStageTransform` (keypoint slerp), conjugated into the canonical frame — identity at stage 0 |
| `source_files.gingivas[stage][jaw]` | per-stage `StageGingiva` `.ctm`, reoriented; `transform` = the jaw's `Articulation`, conjugated into the canonical frame (smileos-ot applies it to the whole jaw on that stage) |
| `anatomical_basis.tooth_id[FDI]` | tooth axes (buccal/mesial/occlusal) + `ToothOrigin`, reoriented |
| tooth `.ctm` geometry | base tooth mesh + volume-modifying attachments booleaned in |
| `metadata.num_stages` | max `StageIndex` + 1 |

Only present teeth are exported: teeth with `ToothChart` status `Extracted` or
`NotExist` are skipped (`Locked` teeth are present and kept).

A subset of stages can be exported with `--stage-start` / `--stage-end`
(inclusive); the output is re-indexed to a 0-based `num_stages` run.

## Known assumptions / limitations

- **Coordinate frame**: by default the output is reoriented to the SmileWrapper
  canonical frame (occlusal `+Y`, facial `+Z`). Because the viewer places teeth
  from mesh vertices (not the per-stage transforms), the rotation is **baked into
  the mesh vertices** (teeth and gingiva) via meshlib, and the XFs are normalized
  (`transformations[0]` = identity; per-stage tooth movement and the jaw
  articulation conjugated into the new frame). `--no-reorient` keeps the OTP frame and
  copies meshes byte-for-byte.
- **Attachments** — the SmileWrapper format has no attachment field, so each
  volume-modifying attachment is booleaned into its tooth mesh (`VOLUME_ADD` →
  union, `VOLUME_SUBTRACT` → difference; placed by `xfFromShape`) before the
  reorientation is baked. Attachments with no volume change or an empty mesh are
  skipped; a boolean that fails leaves the tooth unchanged (warning on stderr).
  A tooth carries a single mesh for all stages, so when the set of merged
  attachments changes between stages (an attachment's `availabilityRange`), the
  exported range is split into runs of stages with the same attachments and each
  run is written to an archive of its own: `x_Setup-1_Approved_u32l32_wrap.zip` becomes
  `x_Setup-1_Approved_u32l32_stages_00_25_wrap.zip`, `..._stages_26_32_wrap.zip`, … (OTP stage
  numbers, inclusive; each archive re-indexed from 0). The split is per setup. A setup whose
  attachments never change still gives one archive.
- **Mesial direction**: a tooth whose `ToothMesialDirection` is null gets
  `occlusal × buccal` in `anatomical_basis` (warning on stderr).
- **`anatomical_basis`** is best-effort (axes as matrix columns); convention not
  verified against smileos-ot.
- `margin_lines` / `skeleton` / `additionalInfo` are emitted empty/null.
- The JawPair `VirtualBite` (per-stage bite jump) is not exported; only the static
  jaw `Articulation` goes into `gingiva.transform`.
- Final compatibility must be confirmed by loading the result in smileos-ot.
