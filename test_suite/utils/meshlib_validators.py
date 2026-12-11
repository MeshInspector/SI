import os
from pathlib import Path
from meshlib import mrmeshpy as mm
import pytest_check as check
import logging

mesh_logger = logging.getLogger("mesh_validator")

def mesh_validate(mesh: mm.Mesh | Path | str, mesh_id, components = 1, no_holes = True, no_tunnels = True, no_self_col = True,
                  no_degen_faces = False):
    # Retrieve the current pytest test name if available
    test_name = os.environ.get("PYTEST_CURRENT_TEST") or "unknown_test"
    mesh_logger.info(f"Starting validation for: \nmesh_id={mesh_id}\ntest_name={test_name}")

    if isinstance(mesh, str) or isinstance(mesh, Path):
        mesh = mm.loadMesh(str(mesh))
    mesh_obj = mm.ObjectMesh() # Object that required for some checks in MeshLib
    mesh_obj.setMesh(mesh)

    with check.check(f"mesh={mesh_id}"):

        self_col_tri = mm.findSelfCollidingTriangles(mesh).size()
        mesh_logger.info(f"self_col_tri={self_col_tri}")
        if no_self_col:
            assert self_col_tri == 0, f"Mesh should have no self-colliding triangles, actual value is {self_col_tri}"

        degen_faces = mm.findDegenerateFaces(mesh).count()
        mesh_logger.info(f"degen_faces={degen_faces}")
        if no_degen_faces:
            assert degen_faces == 0, f"Mesh should have no degenerate faces, actual value is {degen_faces}"

        num_tunnels = mesh_obj.numHandles()
        mesh_logger.info(f"num_tunnels={num_tunnels}")
        if no_tunnels:
            assert num_tunnels == 0, f"Mesh should have no tunnels, found {num_tunnels}"

        num_holes = mesh_obj.numHoles()
        mesh_logger.info(f"num_holes={num_holes}")
        if no_holes:
            assert num_holes == 0, f"Mesh should have zero holes, found {num_holes}"

        num_comp = mesh_obj.numComponents()
        mesh_logger.info(f"num_components={num_comp}")
        assert num_comp == components, f"Mesh should have {components} components, found {num_comp}"
