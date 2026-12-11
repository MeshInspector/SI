# Geometry/MLSegmentation

Mesh-level building blocks for **ML-based tooth segmentation of intra-oral scans**.

Everything here works purely on `MR::Mesh` (+ `MR::Image`, `MR::FaceBitSet`, colors). No `MR::Object`,
no `DataModel`, no tooth numbering. This is the layer that is meant to be lifted into the separate
"production / inference" repo and extended there; the dental/app glue stays behind in
`DentalGeometry` and `SmileInspectorPlugins`.

## The problem we're solving

We segment teeth on a 3D scan by going through a 2D image and a neural network:

1. Look at a jaw from the occlusal side and render a **grayscale height map** (the scan's surface
   depth as a picture).
2. Send that picture to a segmentation network.
3. The network returns a **color image** where teeth are painted (see palette below).
4. Map the colored pixels back onto the scan's triangles → per-tooth **regions** (`FaceBitSet`s),
   which downstream code turns into crowns / colors / etc.

The same projection is used to build the **training dataset**: for cases where we already have crowns,
we know which triangles belong to which tooth, so we can render the "correct answer" color image (the
ground truth) next to the height map.

So there are two directions through the same geometry:

- **Training-data prep** (offline, on our cases): crowns → regions → GT color image + height map.
- **Inference / production** (the goal, built in the other repo): height map → network → color image
  → regions on the scan.

## Files

| File | What it is |
|---|---|
| `MLAutoSegmentation.{h,cpp}` | Core geometry: crown→regions, occlusal projection, project scan, decode a label image back to regions. |
| `MLSegmentationPalette.{h,cpp}` | The class ↔ color palette (green shades). Single source of truth for both rendering GT and decoding predictions. Knows nothing about tooth numbering. |
| `MLSegmentationLearningUtils.{h,cpp}` | Training-data only: turn regions + colors into a label image. Namespace `...::Learning`. |

## Core API (`namespace Geometry::MLSegmentation`)

- `computePartRegions(scan, parts, closeHops) -> std::vector<FaceBitSet>`
  One region per input part mesh (index-aligned; empty if a part doesn't project). Each part's
  vertices are projected onto the scan, hit faces are marked, then small holes are closed
  (`expand`/`shrink` by `closeHops`). Regions are **non-overlapping**: cores are laid first, then holes
  fill only still-free faces (first part wins). Parts must already be in the scan's coordinate space.

- `makeOcclusalProjection(mesh, viewDir, up, resolution) -> MeshToDistanceMapParams`
  Builds the projection basis. **The rows of the rotation matrix are the image basis in world space:**
  x = right, y = up, z = view ray (this is what `MeshToDistanceMapParams` expects — see its `.cpp`).
  `up` is re-perpendicularized to `viewDir`.

- `projectScanOcclusal(mesh, params) -> ProjectedScan { Image heightMap; Vector<FaceId,PixelId> pixelFaces; }`
  One projection pass produces both the grayscale height map (what we send to the net) and
  `pixelFaces` — the per-pixel → hit-face map (row-major, invalid where no face was hit). Keep
  `pixelFaces` in memory while the height map is off at the network.

- `decodeLabelsToRegions(mesh, pixelFaces, labels, classify, classCount) -> std::vector<FaceBitSet>`
  Maps the network's color image back to regions. `classify: MR::Color -> int` returns a class in
  `[1..classCount]` (`0`/out-of-range = background/none). Returns `classCount` bitsets, index = class−1.
  Non-overlapping, **first pixel wins** per face.

### Learning utils (`namespace Geometry::MLSegmentation::Learning`)

- `renderLabelImage(pixelFaces, regions, regionColors, resolution, background) -> Image`
  Ground-truth image: each pixel gets the color of the region its face belongs to, else `background`.
  `regionColors[i]` is the color of `regions[i]`. Only used for training data.

### Palette (`MLSegmentationPalette.h`)

- `classColor(int) -> MR::Color`, `classByColor(MR::Color) -> int` (inverse, snaps to nearest shade).
- Classes: `kGumClass = 0` (black background), `1..kClassCount` = distinct green shades (bright→dark),
  `kWhiteClass` = out-of-palette (white). Darkest shade is kept above a background threshold so no
  tooth reads as gum. The green-only scheme is deliberate; symmetric teeth land on different shades.

## Key conventions / gotchas

- **Class ≠ ToothID.** A "class" is just a palette slot / arch position. Mapping a class (or region)
  to an actual tooth (FDI/ToothID) is dental logic and lives in `DentalGeometry`, not here. Early
  networks may only tell segments apart (different colors) without giving identities.
- **Orientation.** Upper jaw is viewed along +occlusal, lower along −occlusal. For the lower jaw the
  image "up" is flipped so the facial direction points **down** on the saved PNG (flag
  `kLowerJawFacialDown` in `DentalGeometry`). The exact same orientation must be used on decode, or
  pixels map back to the wrong faces.
- **Round-trip consistency.** `decodeLabelsToRegions` / restore must reproject with the *same* params
  that produced the image. Inference/restore currently only uses the **non-augmented** (zero-tilt)
  view.
- **Height map** is grayscale from `convertDistanceMapToImage` (per-image min/max normalization) — the
  same for train and infer.

## How the app currently uses this (context, lives in `DentalGeometry` + plugins)

- **Prepare** (`MLPrepareRestoreSegmentation.cpp`, plugin `MLPrepareSegmentationPlugin`): transforms
  crowns to world-space meshes, `getPalleteColor(ToothID)` for each, `computePartRegions` once per
  jaw, then per augmentation angle `makeOcclusalProjection` → `projectScanOcclusal` →
  `Learning::renderLabelImage` → save `<case>_<jaw>_{hm,gt}_<phi>_<theta>.png` + a `<case>.json`.
- **Augmentation** (dental side): tilt the occlusal axis by `phi` (polar) at `theta` (azimuth). Set:
  base `(0,0)` view plus, for each magnitude `phi = k*phiStepDeg` (`k = 1..phiCount`), `thetaSteps`
  azimuths evenly over 360°. Facial is re-perpendicularized after tilting.
- **Restore** (`MLRestoreSegmentationPlugin`): loads a color image, reprojects the matching jaw at zero
  tilt, `decodeLabelsToRegions(..., classByColor, kWhiteClass)`, paints the scan by region.

## What's still missing for production (to build in the other repo)

Currently `decode` assumes the network outputs our fixed palette (`classify = classByColor`). For a
real inference service, likely still needed at this Geometry level:

- **Anonymous color-segment decode** — when the net gives arbitrary distinct colors (instance
  segmentation) without identities: group faces by distinct/quantized color into segments.
- **Robust per-face labeling** — majority vote among the pixels hitting a face (current decode is
  first-pixel-wins, fine for exact GT, fragile for noisy predictions).
- **Region cleanup** — largest connected component + hole close + drop specks, shared by decode and
  `computePartRegions`.
- **Color tolerance / quantization** — predictions won't hit exact palette values after a PNG
  round-trip.
- **In-memory PNG encode** of the height map to POST to the network (borderline; may live in the app
  layer with `MR::WebRequest` — no `std::thread`, WASM is single-threaded).
