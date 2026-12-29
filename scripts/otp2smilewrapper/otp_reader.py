"""Reader for the SmileInspector OTP (`.otps`) case/preview format.

An OTP file is a ZIP of a serialized MeshLib / DentalObject scene:

  * ``<Root>.json`` - the object tree. Reflection-friendly: every node is a dict
    with a ``"Type"`` list (base..most-derived), scalar/array fields, and a
    ``"Children"`` map keyed by child index (as a string). Every node also
    carries ``"Key"`` == ``"<index>_<Name>"``.
  * ``*.ctm`` - one OpenCTM mesh per mesh-bearing object. A mesh object with
    ``Key`` ``K`` and ancestor keys ``A0..An`` stores its mesh at
    ``A0/.../An/K.ctm`` and its own children under the sibling folder
    ``A0/.../An/K/``.

This module parses the tree generically (:class:`Node`) and exposes dental-aware
views (:class:`JawPair`, :class:`Jaw`, :class:`Tooth`, :class:`Stage`) plus the
transform math needed to reconstruct per-stage tooth placement.

IMPORTANT - authoritative fields
    Fields inherited from the MeshLib base data model (``XF``, ``Visibility``,
    colors, even ``Name``) are OPTIONAL in OTP and may be absent or stale - do
    NOT rely on them, and never use ``XF`` for placement. Rely only on the
    dental fields: ``ToothID``, ``ToothOrigin``, ``Tooth*Direction``,
    ``ToothStagesData`` (``InitialXf`` / ``FinalXf`` / ``KeyPoints[].Xf``),
    ``StageIndex``, ``GlobalOcclusalDirection`` / ``GlobalFacialDirection``.

Staging is NOT stored per stage in OTP: only sparse keypoints. Per-stage tooth
placement here is interpolated (keypoint slerp, mirroring the app). A sturdier
alternative is to have the app write explicit per-stage keypoints under a config
key (stripped on load by the base app) for easy third-party consumption.
"""

from __future__ import annotations

import json
import os
import tempfile
import zipfile
from dataclasses import dataclass, field
from typing import Iterator, Optional

import numpy as np

# --------------------------------------------------------------------------- #
# Transforms
#
# MeshLib serializes an AffineXf3f as ``[A, b]`` where ``A`` is a 3x3 matrix
# written as three rows and ``b`` is a translation vec3; a point maps as
# ``p' = A @ p + b`` (row-major, column vector).
# --------------------------------------------------------------------------- #


@dataclass(frozen=True)
class Affine:
    """Rigid/affine transform ``p' = A @ p + b``."""

    A: np.ndarray  # (3, 3)
    b: np.ndarray  # (3,)

    @staticmethod
    def identity() -> "Affine":
        return Affine(np.eye(3), np.zeros(3))

    @staticmethod
    def from_json(value) -> "Affine":
        A, b = value
        return Affine(np.asarray(A, dtype=float), np.asarray(b, dtype=float))

    def to_json(self) -> list:
        return [self.A.tolist(), self.b.tolist()]

    def apply(self, p: np.ndarray) -> np.ndarray:
        return self.A @ p + self.b

    def inverse(self) -> "Affine":
        Ainv = np.linalg.inv(self.A)
        return Affine(Ainv, -Ainv @ self.b)

    def __matmul__(self, other: "Affine") -> "Affine":
        return Affine(self.A @ other.A, self.A @ other.b + self.b)


def _mat_to_quat(A: np.ndarray) -> np.ndarray:
    """Rotation matrix -> unit quaternion ``[w, x, y, z]`` (Shepperd's method)."""
    m = A
    tr = m[0, 0] + m[1, 1] + m[2, 2]
    if tr > 0:
        s = np.sqrt(tr + 1.0) * 2
        w = 0.25 * s
        x = (m[2, 1] - m[1, 2]) / s
        y = (m[0, 2] - m[2, 0]) / s
        z = (m[1, 0] - m[0, 1]) / s
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = np.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        w = (m[2, 1] - m[1, 2]) / s
        x = 0.25 * s
        y = (m[0, 1] + m[1, 0]) / s
        z = (m[0, 2] + m[2, 0]) / s
    elif m[1, 1] > m[2, 2]:
        s = np.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        w = (m[0, 2] - m[2, 0]) / s
        x = (m[0, 1] + m[1, 0]) / s
        y = 0.25 * s
        z = (m[1, 2] + m[2, 1]) / s
    else:
        s = np.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        w = (m[1, 0] - m[0, 1]) / s
        x = (m[0, 2] + m[2, 0]) / s
        y = (m[1, 2] + m[2, 1]) / s
        z = 0.25 * s
    q = np.array([w, x, y, z])
    return q / np.linalg.norm(q)


def _quat_to_mat(q: np.ndarray) -> np.ndarray:
    w, x, y, z = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def slerp_about(a: Affine, b: Affine, t: float, pivot: np.ndarray) -> Affine:
    """Interpolate two rigid transforms: slerp rotation, lerp the pivot's image.

    Mirrors ``MR::Quaternionf::slerp(a, b, t, pivot)`` used by SmileInspector's
    ``interpolateToothStageTransform`` (rotate about ``pivot``, move the pivot
    linearly between ``a(pivot)`` and ``b(pivot)``).
    """
    if t <= 0.0:
        return a
    if t >= 1.0:
        return b
    qa, qb = _mat_to_quat(a.A), _mat_to_quat(b.A)
    if np.dot(qa, qb) < 0.0:  # take the shorter arc
        qb = -qb
    dot = float(np.clip(np.dot(qa, qb), -1.0, 1.0))
    if dot > 0.9995:  # nearly parallel -> linear
        q = qa + t * (qb - qa)
    else:
        theta = np.arccos(dot)
        q = (np.sin((1 - t) * theta) * qa + np.sin(t * theta) * qb) / np.sin(theta)
    q /= np.linalg.norm(q)
    R = _quat_to_mat(q)
    pt = (1 - t) * a.apply(pivot) + t * b.apply(pivot)
    return Affine(R, pt - R @ pivot)


def rotation_between_frames(occ_from, fac_from, occ_to, fac_to) -> Affine:
    """Pure-rotation :class:`Affine` mapping one dental frame onto another.

    Builds an orthonormal basis ``[facial, occlusal, facial x occlusal]`` from
    each ``(occlusal, facial)`` pair; the result ``R`` satisfies
    ``R @ occ_from == occ_to`` and ``R @ fac_from == fac_to``.
    """
    def basis(occ, fac) -> np.ndarray:
        o = np.asarray(occ, dtype=float)
        o = o / np.linalg.norm(o)
        f = np.asarray(fac, dtype=float)
        f = f - np.dot(f, o) * o
        f = f / np.linalg.norm(f)
        return np.column_stack([f, o, np.cross(f, o)])

    return Affine(basis(occ_to, fac_to) @ basis(occ_from, fac_from).T, np.zeros(3))


# --------------------------------------------------------------------------- #
# Generic reflection node
# --------------------------------------------------------------------------- #


class Node:
    """A node of the OTP object tree with mesh-path resolution."""

    def __init__(self, raw: dict, base_dir: str, path_keys: tuple[str, ...]):
        self._raw = raw
        self._base_dir = base_dir
        self._path_keys = path_keys  # ancestor keys incl. this node's Key

    # -- reflection ------------------------------------------------------- #
    @property
    def raw(self) -> dict:
        return self._raw

    @property
    def types(self) -> list[str]:
        t = self._raw.get("Type")
        return [str(x) for x in t] if isinstance(t, list) else ([str(t)] if t else [])

    @property
    def type_name(self) -> str:
        return self.types[-1] if self.types else ""

    def is_a(self, type_name: str) -> bool:
        return type_name in self.types

    @property
    def name(self) -> str:
        return self._raw.get("Name", "")

    @property
    def key(self) -> Optional[str]:
        return self._raw.get("Key")

    def get(self, field_name: str, default=None):
        return self._raw.get(field_name, default)

    def xf(self) -> Optional[Affine]:
        v = self._raw.get("XF")
        return Affine.from_json(v) if v else None

    # -- children --------------------------------------------------------- #
    def children(self) -> Iterator[tuple[str, "Node"]]:
        ch = self._raw.get("Children")
        if not isinstance(ch, dict):
            return
        for k, v in ch.items():
            if isinstance(v, dict):
                child_key = v.get("Key", k)
                yield k, Node(v, self._base_dir, self._path_keys + (child_key,))

    def find_all(self, type_name: str) -> Iterator["Node"]:
        for _, child in self.children():
            if child.is_a(type_name):
                yield child
            yield from child.find_all(type_name)

    def find(self, type_name: str) -> Optional["Node"]:
        return next(self.find_all(type_name), None)

    def first_child(self) -> Optional["Node"]:
        return next((c for _, c in self.children()), None)

    # -- mesh ------------------------------------------------------------- #
    @property
    def mesh_path(self) -> Optional[str]:
        """Absolute path of this node's ``.ctm`` mesh, or ``None`` if absent.

        A node may reference a shared mesh via ``Link`` (e.g. attachments ->
        ``SharedModels/..``); otherwise the mesh sits at the node's tree path.
        """
        link = self._raw.get("Link")
        if link:
            p = os.path.join(self._base_dir, *link.split("/")) + ".ctm"
            return p if os.path.isfile(p) else None
        if not self._path_keys:
            return None
        p = os.path.join(self._base_dir, *self._path_keys) + ".ctm"
        return p if os.path.isfile(p) else None


# --------------------------------------------------------------------------- #
# Dental views
# --------------------------------------------------------------------------- #

_UPPER_QUADRANTS = (1, 2)


def fdi_is_upper(fdi: int) -> bool:
    return (abs(fdi) // 10) in _UPPER_QUADRANTS


# ToothChart statuses meaning the tooth is not part of the case (skip on export)
ABSENT_TOOTH_STATUSES = frozenset({"Extracted", "NotExist"})


@dataclass
class ToothStages:
    """Per-stage placement source for a tooth (mirrors ``ToothStagesData``)."""

    initial: Affine
    final: Affine
    keypoints: dict[int, Affine]  # stage index -> absolute placement

    @property
    def count(self) -> int:
        """Stages the tooth is staged for, initial included (``ToothStages::count``)."""
        return max(self.keypoints) + 1 if self.keypoints else 0

    @property
    def moves(self) -> bool:
        return not (np.array_equal(self.initial.A, self.final.A) and np.array_equal(self.initial.b, self.final.b))

    def transform(self, stage: int, origin: np.ndarray) -> Affine:
        """Placement at ``stage`` via keypoint slerp (see interpolate math)."""
        if not self.keypoints:
            return self.initial if stage < 1 else self.final
        stages = sorted(self.keypoints)
        prev = max((s for s in stages if s <= stage), default=None)
        nxt = min((s for s in stages if s >= stage), default=None)
        if prev is None:
            return self.initial if stage < 1 else self.final
        if nxt is None or nxt == prev:
            return self.keypoints[prev]
        w = (stage - prev) / (nxt - prev)
        return slerp_about(self.keypoints[prev], self.keypoints[nxt], w, origin)

    @staticmethod
    def from_node(node: Node) -> "ToothStages":
        d = node.get("ToothStagesData", {}) or {}
        kps: dict[int, Affine] = {}
        for entry in d.get("KeyPoints", []) or []:
            if isinstance(entry, list) and len(entry) == 2 and isinstance(entry[1], dict):
                idx, payload = entry
                if "Xf" in payload:
                    kps[int(idx)] = Affine.from_json(payload["Xf"])
        return ToothStages(
            initial=Affine.from_json(d["InitialXf"]) if "InitialXf" in d else Affine.identity(),
            final=Affine.from_json(d["FinalXf"]) if "FinalXf" in d else Affine.identity(),
            keypoints=kps,
        )


@dataclass
class Attachment:
    """An attachment placed on a tooth. Data lives under the ``AttachmentData`` dental field."""

    node: Node

    @property
    def _data(self) -> dict:
        return self.node.get("AttachmentData") or {}

    @property
    def volume_modification_type(self) -> str:
        return self._data.get("volumeModificationType", "NO_VOLUME_MODIFICATION")

    @property
    def modifies_volume(self) -> bool:
        return self.volume_modification_type in ("VOLUME_ADD", "VOLUME_SUBTRACT")

    @property
    def xf_from_shape(self) -> Affine:
        v = self._data.get("xfFromShape")
        return Affine.from_json(v) if v else Affine.identity()

    @property
    def availability(self) -> tuple[int, int]:
        r = self._data.get("availabilityRange") or {}
        return int(r.get("stageStart", 0)), int(r.get("stageEnd", 2 ** 31 - 1))

    def is_available_on_stage(self, stage: int) -> bool:
        start, end = self.availability
        return start <= stage <= end

    def available_in_range(self, start: int, end: int) -> bool:
        """True if the attachment is available on at least one stage in ``[start, end]``."""
        a, b = self.availability
        return a <= end and b >= start

    @property
    def mesh_path(self) -> Optional[str]:
        return self.node.mesh_path


@dataclass
class Tooth:
    node: Node

    @property
    def fdi(self) -> int:
        return int(self.node.get("ToothID"))

    @property
    def origin(self) -> np.ndarray:
        return np.asarray(self.node.get("ToothOrigin", [0, 0, 0]), dtype=float)

    @property
    def axes(self) -> dict[str, np.ndarray]:
        return {
            "buccal": np.asarray(self.node.get("ToothBuccalDirection", [1, 0, 0]), dtype=float),
            "mesial": np.asarray(self.node.get("ToothMesialDirection", [0, 1, 0]), dtype=float),
            "occlusal": np.asarray(self.node.get("ToothOcclusalDirection", [0, 0, 1]), dtype=float),
        }

    @property
    def mesh_path(self) -> Optional[str]:
        return self.node.mesh_path

    @property
    def stages(self) -> ToothStages:
        return ToothStages.from_node(self.node)

    def stage_transform(self, stage: int) -> Affine:
        return self.stages.transform(stage, self.origin)

    def attachments(self) -> list[Attachment]:
        return [Attachment(n) for n in self.node.find_all("Attachment")]


@dataclass
class Stage:
    node: Node

    @property
    def index(self) -> int:
        return int(self.node.get("StageIndex"))

    @property
    def gingiva(self) -> Optional[Node]:
        return self.node.find("StageGingiva")


@dataclass
class Jaw:
    node: Node

    @property
    def is_upper(self) -> bool:
        # decide from a dental signal (FDI quadrant); Name is a non-authoritative MR field
        teeth = self.teeth()
        if teeth:
            return fdi_is_upper(teeth[0].fdi)
        return "Upper" in self.node.name

    @property
    def orientation(self) -> str:
        return "upper" if self.is_upper else "lower"

    @property
    def articulation(self) -> Affine:
        """Jaw placement in the JawPair frame (``Jaw::articulation_``); identity when not articulated."""
        v = self.node.get("Articulation")
        return Affine.from_json(v) if v else Affine.identity()

    def teeth(self) -> list[Tooth]:
        teeth_node = self.node.find("Teeth")
        if not teeth_node:
            return []
        return [Tooth(n) for n in teeth_node.find_all("Tooth")]

    def stages(self) -> list[Stage]:
        stages_node = self.node.find("Stages")
        if not stages_node:
            return []
        return sorted((Stage(n) for n in stages_node.find_all("Stage")), key=lambda s: s.index)

    def fake_gingiva(self) -> Optional[Node]:
        return self.node.find("FakeGingiva")

    def bone(self) -> Optional[Node]:
        return self.node.find("SkullBone")


@dataclass
class JawPair:
    node: Node

    @property
    def uid(self) -> Optional[str]:
        return self.node.get("Uid")

    @property
    def case_type(self) -> Optional[str]:
        return self.node.get("CaseType")

    @property
    def revision_name(self) -> str:
        """Setup name as the app shows it (``Setup 1``, ...); empty in cases older than revisions."""
        return self.node.get("RevisionName") or ""

    @property
    def revision_status(self) -> str:
        """``None`` / ``Approved`` / ``Rejected`` (``DataModel::RevisionStatus``)."""
        return self.node.get("RevisionStatus") or "None"

    @property
    def is_approved(self) -> bool:
        return self.revision_status == "Approved"

    def jaw_aligner_count(self, upper: bool) -> int:
        """Aligners of one jaw: the last stage its teeth are staged for, as the Case Summary counts them.

        Mirrors ``getTeethStagesCount - 1``: every tooth carries initial and final key points, so a jaw
        whose present teeth do not move counts no aligners.
        """
        tooth_statuses = self.tooth_statuses()
        stage_count = 0
        moves = False
        for jaw in self.jaws():
            if jaw.is_upper != upper:
                continue
            for tooth in jaw.teeth():
                stages = tooth.stages
                stage_count = max(stage_count, stages.count)
                if tooth_statuses.get(tooth.fdi) not in ABSENT_TOOTH_STATUSES and stages.moves:
                    moves = True
        if not moves:
            stage_count = min(stage_count, 1)
        return max(0, stage_count - 1)

    def staged_stage_count(self) -> int:
        """Stages the app gives the setup: up to the last aligner of either jaw; with no jaw treated, the
        editable initial/final pair, except for a retainer, which is never staged."""
        last_stage = max(self.jaw_aligner_count(upper=True), self.jaw_aligner_count(upper=False))
        if last_stage == 0 and self.case_type != "Retainer":
            last_stage = 1
        return last_stage + 1

    def tooth_statuses(self) -> dict[int, str]:
        """FDI -> ToothChart status (``Exist`` / ``Locked`` / ``Extracted`` / ``NotExist``)."""
        chart = self.node.get("ToothChart") or {}
        result: dict[int, str] = {}
        for entry in chart.get("Statuses", []) or []:
            if isinstance(entry, list) and len(entry) == 2:
                result[int(entry[0])] = str(entry[1])
        return result

    def global_occlusal_direction(self) -> np.ndarray:
        return np.asarray(self.node.get("GlobalOcclusalDirection", [0, 0, 1]), dtype=float)

    def global_facial_direction(self) -> np.ndarray:
        return np.asarray(self.node.get("GlobalFacialDirection", [0, -1, 0]), dtype=float)

    def jaws(self) -> list[Jaw]:
        return [Jaw(n) for n in self.node.find_all("Jaw")]

    def num_stages(self) -> int:
        n = 0
        for jaw in self.jaws():
            for st in jaw.stages():
                n = max(n, st.index + 1)
        return n


class OtpScene:
    """Loaded OTP scene. Use :meth:`open` (accepts an ``.otps`` file or a dir)."""

    def __init__(self, root: Node, base_dir: str, _tmp: Optional[tempfile.TemporaryDirectory]):
        self.root = root
        self.base_dir = base_dir
        self._tmp = _tmp

    @classmethod
    def open(cls, path: str) -> "OtpScene":
        tmp = None
        if os.path.isdir(path):
            base_dir = path
        else:
            tmp = tempfile.TemporaryDirectory(prefix="otp_")
            with zipfile.ZipFile(path) as z:
                z.extractall(tmp.name)
            base_dir = tmp.name
        json_path = _find_scene_json(base_dir)
        with open(json_path, encoding="utf-8") as f:
            raw = json.load(f)
        root_key = raw.get("Key", os.path.splitext(os.path.basename(json_path))[0])
        return cls(Node(raw, base_dir, (root_key,)), base_dir, tmp)

    def jaw_pairs(self) -> list[JawPair]:
        pairs = [JawPair(self.root)] if self.root.is_a("JawPair") else []
        pairs += [JawPair(n) for n in self.root.find_all("JawPair")]
        return pairs

    def close(self):
        if self._tmp:
            self._tmp.cleanup()
            self._tmp = None

    def __enter__(self) -> "OtpScene":
        return self

    def __exit__(self, *exc):
        self.close()


def _find_scene_json(base_dir: str) -> str:
    candidates = [f for f in os.listdir(base_dir) if f.lower().endswith(".json")]
    if not candidates:
        raise FileNotFoundError(f"no scene .json in {base_dir}")
    # prefer a top-level Root.json if present
    for c in candidates:
        if c.lower() == "root.json":
            return os.path.join(base_dir, c)
    return os.path.join(base_dir, candidates[0])
