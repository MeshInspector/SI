import json
from pathlib import Path

import pytest_check as check
import numpy as np
from numpy.testing import assert_allclose

from .meshlib_validators import mesh_validate
from .case_data_handler import CaseDataHandler


def is_vector_unit(vector):
    return np.isclose(np.linalg.norm(vector), 1, atol=1e-3)

# check if the transform is rigid
def has_det_one(matrix, tol=1e-3):
    matrix = np.asarray(matrix)
    det = np.linalg.det(matrix)
    return np.isclose(det, 1.0, atol=tol)

def matrix_has_ortho_basis(matrix, tol=1e-3):
    matrix = np.asarray(matrix)
    # Check pairwise orthogonality between columns
    col1, col2, col3 = matrix[:, 0], matrix[:, 1], matrix[:, 2]

    return (
            np.isclose(np.dot(col1, col2), 0, atol=tol)
            and np.isclose(np.dot(col1, col3), 0, atol=tol)
            and np.isclose(np.dot(col2, col3), 0, atol=tol)
            and np.isclose(np.linalg.norm(col1), 1, atol=tol)
            and np.isclose(np.linalg.norm(col2), 1, atol=tol)
            and np.isclose(np.linalg.norm(col3), 1, atol=tol)
    )

class CaseValidator:
    def __init__(self, case_path, missing_teeth=None, extraction_path=None, mesh_ext=".ctm"):
        self.case_path = case_path
        self.missing_teeth = missing_teeth if missing_teeth else [18, 28, 38, 48]
        self.case_data = CaseDataHandler(self.case_path, extraction_path=extraction_path, mesh_ext=mesh_ext)
        self.extraction_path = extraction_path
        self.mesh_ext = mesh_ext

    def validate_teeth_presence(self):
        revision = self.case_data.root.revisions[0]
        teeth_presence = revision.ToothChart.status_map()
        for tooth in self.missing_teeth:
            check.equal(
                teeth_presence[tooth],
                "NotExist",
                f"Tooth {tooth} is present in the case, but should be absent",
            )

        exist_teeth = revision.get_existing_teeth_ids()
        for tooth in exist_teeth:
            teeth_status = teeth_presence[tooth]
            if teeth_status not in ("Exist", "Locked", "Extracted", "LockedFinPos"):
                check.fail(
                    f"Tooth {tooth} with status {teeth_status} is absent in the case, but should be present"
                )

    def validate_teeth_normals(self, setup_idx: int = 0):
        teeth = self.case_data.root.revisions[setup_idx].get_teeth_all()
        for tooth in teeth:
            for direction in [
                "ToothBuccalDirection",
                "ToothMesialDirection",
                "ToothOcclusalDirection",
            ]:
                transform = tooth.__getattribute__(direction)
                if transform is None:
                    continue
                check.is_true(
                    is_vector_unit(transform),
                    f"{transform} is not a unit vector for {direction} of tooth {tooth.ToothID}: {transform}",
                )

    def teeth_staging_dont_scale(self, setup_idx: int = 0):
        for tooth in self.case_data.root.revisions[setup_idx].get_teeth_all():
            final_rotation = tooth.ToothStagesData.FinalXf.rotation
            check.is_true(
                has_det_one(final_rotation),
                f"Tooth {tooth.ToothID} has non-unit determinant in FinalXf: {final_rotation}",
            )
            check.is_true(matrix_has_ortho_basis(matrix=final_rotation),
                          f"Tooth {tooth.ToothID} has non-orthogonal basis in FinalXf: {final_rotation}")
            for keypoint in tooth.ToothStagesData.KeyPoints:
                xf = keypoint.data.Xf.rotation
                check.is_true(
                    has_det_one(xf),
                    f"Tooth {tooth.ToothID} has non-unit determinant in Xf: {xf}",
                )
                check.is_true(matrix_has_ortho_basis(matrix=xf),
                              f"Tooth {tooth.ToothID} has non-orthogonal basis in FinalXf: {xf}")

    def check_last_stages_has_final_type(self, setup_idx: int = 0):
        for tooth in self.case_data.root.revisions[setup_idx].get_teeth_all():
            keypoints = tooth.ToothStagesData.KeyPoints
            check.is_true(
                keypoints[-1].data.Type == "Final",
                f"Tooth {tooth.ToothID} has no Final stage",
            )

    def validate_finished_case(self):
        self.validate_teeth_normals()
        self.teeth_staging_dont_scale()
        self.validate_teeth_presence()
        self.check_last_stages_has_final_type()
        self.validate_basic_files_presence()
        self.validate_case_meshes()

    def validate_basic_files_presence(self, f_res=".ctm"):
        for filename in [
            f"0_JawScan{f_res}",
            f"1_GingivaScan{f_res}",
            f"2_Fake Gingiva{f_res}",
        ]:
            check.is_true(any(filename in f for f in self.case_data.files), f"File {filename} not found in case archive")

    def validate_case_meshes(self):
        if not self.extraction_path:
            raise ValueError("Extraction path is not specified")
        path = Path(self.extraction_path)
        files = path.rglob(f"*{self.mesh_ext}")
        if not files:
            raise ValueError(f"No mesh files with extension '{self.mesh_ext}' found in {path}")
        for f in files:
            str_f = str(f)
            if "GingivaScan" in str_f:
                pass # Gingiva scan can contain any errors, so we don't check it'
            elif "JawScan" in str_f:
                pass # Jaw Scan scan can contain any errors, so we don't check it'
            elif "Attachment" in str_f:
                pass # Attachments can contain any errors (and they do it), so we don't check it'
            elif "fake gingiva" in str_f.lower():
                mesh_validate(f, mesh_id=str(f), no_tunnels=True, no_holes=True, no_self_col=False)
            elif "Crown" in str(f.name):
                mesh_validate(f, mesh_id=str(f), no_tunnels=True, no_holes=False)
            else:
                # the rest meshes are teeth with names like 57_31.ctm
                mesh_validate(f, mesh_id=str(f), no_tunnels=True, no_holes=True)

    def assert_stages_number(
        self, stages_upper_jaw: int, stages_lower_jaw: int, setup_idx: int = 0
    ):
        revision = self.case_data.root.revisions[setup_idx]

        max_upper_stage = 0
        for tooth in revision.get_teeth_upper():
            stage_num = tooth.ToothStagesData.KeyPoints[-1].index
            max_upper_stage = max(max_upper_stage, stage_num)
        check.equal(
            max_upper_stage,
            stages_upper_jaw,
            "Wrong number of stages for upper jaw",
        )

        max_lower_stage = 0
        for tooth in revision.get_teeth_lower():
            stage_num = tooth.ToothStagesData.KeyPoints[-1].index
            max_lower_stage = max(max_lower_stage, stage_num)
        check.equal(
            max_lower_stage,
            stages_lower_jaw,
            "Wrong number of stages for lower jaw",
        )

    def assert_fipos_to_reffile(self, filepath: Path):
        ref_dict = json.load(open(filepath))
        self.assert_fipos_to_ref(ref_dict)

    def assert_fipos_to_ref(self, ref_dict, setup_idx: int = 0):
        revision = self.case_data.root.revisions[setup_idx]
        exist_teeth = revision.get_existing_teeth()
        for tooth in exist_teeth:
            fipos = tooth.get_final_xf()
            ref_fipos = ref_dict[str(tooth.ToothID)]
            assert_allclose(fipos.rotation, ref_fipos[0], rtol=0, atol=1e-3)
            assert_allclose(fipos.translation, ref_fipos[1], rtol=0, atol=1e-3)
