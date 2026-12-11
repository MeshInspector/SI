"""Writer for the SmileWrapper (``*_wrap.zip``) partner format.

Assembles ``smilewrapper.json`` and copies the ``.ctm`` meshes verbatim into
``teeth/`` and ``gingivas/``, then zips the result. Meshes are copied as-is (no
re-encoding); placement is carried by the JSON transforms. Transforms are passed
as ``[[[..],[..],[..]], [tx,ty,tz]]`` (MeshLib AffineXf3f JSON layout).

Deliberately dependency-light and decoupled from the OTP reader: it takes plain
ids / file paths / json transforms so it can be reused for other sources.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import sys
import tempfile
import zipfile
from dataclasses import dataclass, field
from typing import Optional

IDENTITY_XF = [[[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]], [0.0, 0.0, 0.0]]


@dataclass
class _Tooth:
    fdi: int
    ctm_path: str
    anatomical_xf: Optional[list]


@dataclass
class _Gingiva:
    stage: int
    orientation: str  # "upper" | "lower"
    ctm_path: str
    transform: list


class SmileWrapperWriter:
    """Accumulate teeth, per-stage transforms and gingiva, then :meth:`save`."""

    def __init__(self, case_number: str, num_stages: int, *, format_version: int = 2,
                 coverage: str = "full", software_version: str = "SmileInspector",
                 duration: str = "P0Y1M0D", scan_date: str = "", treatment_start_date: str = "",
                 mesh_xf: Optional[list] = None):
        self.case_number = case_number
        self.num_stages = num_stages
        # if set, this rigid transform is baked into every mesh's vertices on write (via meshlib);
        # otherwise meshes are copied byte-for-byte
        self.mesh_xf = mesh_xf
        self.format_version = format_version
        self.coverage = coverage
        self.software_version = software_version
        self.duration = duration
        self.scan_date = scan_date
        self.treatment_start_date = treatment_start_date
        self._teeth: dict[int, _Tooth] = {}
        self._gingivas: list[_Gingiva] = []
        # transforms[stage][fdi] = xf-json
        self._transforms: dict[int, dict[int, list]] = {}

    def add_tooth(self, fdi: int, ctm_path: str, anatomical_xf: Optional[list] = None):
        self._teeth[fdi] = _Tooth(fdi, ctm_path, anatomical_xf)

    def set_tooth_stage_transform(self, stage: int, fdi: int, xf: list):
        self._transforms.setdefault(stage, {})[fdi] = xf

    def add_gingiva(self, stage: int, orientation: str, ctm_path: str, transform: Optional[list] = None):
        self._gingivas.append(_Gingiva(stage, orientation, ctm_path, transform or IDENTITY_XF))

    # ------------------------------------------------------------------ #
    def save(self, out_zip: str, created_date: str):
        with tempfile.TemporaryDirectory(prefix="wrap_") as tmp:
            teeth_dir = os.path.join(tmp, "teeth")
            ging_dir = os.path.join(tmp, "gingivas")
            os.makedirs(teeth_dir, exist_ok=True)
            os.makedirs(ging_dir, exist_ok=True)

            teeth_entries = []
            for fdi in sorted(self._teeth):
                t = self._teeth[fdi]
                fn = f"{self.case_number}_{fdi}.ctm"
                dst = os.path.join(teeth_dir, fn)
                _emit_mesh(t.ctm_path, dst, self.mesh_xf)
                teeth_entries.append({
                    "filename": fn, "md5": _md5(dst), "stage": None, "tooth_id": fdi,
                })

            gingivas_by_stage: dict[int, list] = {}
            for g in self._gingivas:
                fn = f"{self.case_number}_{g.orientation}_{g.stage}_step.ctm"
                dst = os.path.join(ging_dir, fn)
                _emit_mesh(g.ctm_path, dst, self.mesh_xf)
                gingivas_by_stage.setdefault(g.stage, []).append({
                    "filename": fn, "md5": _md5(dst), "orientation": g.orientation,
                    "stage": g.stage, "transform": g.transform,
                })
            gingivas = [gingivas_by_stage.get(s, []) for s in range(self.num_stages)]

            transformations = []
            for s in range(self.num_stages):
                per = self._transforms.get(s, {})
                transformations.append({
                    "stage": s, "duration": self.duration,
                    "tooth_id": {str(fdi): per[fdi] for fdi in sorted(per)},
                })

            anatomical = {str(t.fdi): t.anatomical_xf for t in self._teeth.values() if t.anatomical_xf}

            doc = {
                "formatVersion": self.format_version,
                "metadata": {
                    "approved_wear_schedule": None,
                    "coverage": self.coverage,
                    "customer": {
                        "case_number": self.case_number,
                        "scan_date": self.scan_date or "scan_date",
                        "treatment_start_date": self.treatment_start_date or "start_date",
                    },
                    "file_history_log": [
                        {"software_name": "SmileInspector", "update_date": created_date,
                         "version": self.software_version},
                    ],
                    "num_stages": self.num_stages,
                    "supernumerary_fixed": True,
                    "tooth_numbering_system": "FDI",
                    # NB: key misspelling ("wrappred") is intentional - required by the format.
                    "wrappred_creation_date": created_date,
                },
                "source_files": {
                    "teeth": teeth_entries,
                    "gingivas": gingivas,
                    "replicas": [],
                },
                "transformations": transformations,
                "anatomical_basis": {"tooth_id": anatomical} if anatomical else {"tooth_id": {}},
                "margin_lines": None,
                "skeleton": {"tooth_id": {}},
                "additionalInfo": {},
            }

            json_path = os.path.join(tmp, "smilewrapper.json")
            with open(json_path, "w", encoding="utf-8") as f:
                json.dump(doc, f, indent=1)

            _zip_dir(tmp, out_zip)
        return out_zip


def _emit_mesh(src: str, dst: str, xf_json: Optional[list]):
    """Copy a mesh, optionally baking a rigid transform into its vertices.

    ``xf_json is None`` -> byte-for-byte copy. Otherwise the OpenCTM mesh is
    loaded, transformed and re-saved via meshlib (same CTM codec that produced it).
    """
    if xf_json is None:
        shutil.copyfile(src, dst)
        return
    import meshlib.mrmeshpy as mm
    mesh = mm.loadMesh(src)
    mesh.transform(_mm_xf(mm, xf_json))
    mm.saveMesh(mesh, dst)


def _mm_xf(mm, xf_json: list):
    A, b = xf_json
    return mm.AffineXf3f(
        mm.Matrix3f(mm.Vector3f(*A[0]), mm.Vector3f(*A[1]), mm.Vector3f(*A[2])),
        mm.Vector3f(*b))


def merge_tooth_with_attachments(tooth_ctm: str, attachments: list, out_ctm: str) -> bool:
    """Boolean attachments onto a tooth mesh (meshlib); write ``out_ctm`` if anything merged.

    ``attachments``: list of ``{"ctm": path, "xf": xf_json, "op": "union"|"difference"}``.
    Empty/degenerate attachment meshes are skipped. Meshes stay in the OTP frame.
    """
    import meshlib.mrmeshpy as mm
    mesh = mm.loadMesh(tooth_ctm)
    merged = False
    for att in attachments:
        am = mm.loadMesh(att["ctm"])
        if am.topology.numValidFaces() == 0:
            continue
        am.transform(_mm_xf(mm, att["xf"]))
        op = mm.BooleanOperation.Union if att["op"] == "union" else mm.BooleanOperation.DifferenceAB
        res = mm.boolean(mesh, am, op)
        if res.valid():
            mesh = res.mesh
            merged = True
        else:
            print(f"warning: attachment boolean failed ({att['op']}): {res.errorString}", file=sys.stderr)
    if merged:
        mm.saveMesh(mesh, out_ctm)
    return merged


def _md5(path: str) -> str:
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _zip_dir(src_dir: str, out_zip: str):
    with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _, files in os.walk(src_dir):
            for fn in files:
                full = os.path.join(root, fn)
                z.write(full, os.path.relpath(full, src_dir))
