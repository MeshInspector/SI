import shutil
from pathlib import Path

import pytest

from .constants import CASES_DIR, MATCHED_CASE, COMMON_CASE

FINAL_POS_MODEL = "PNPP v15.1" # there is no support for default models in the batch yet

@pytest.mark.timeout(180)
def test_screenshots_batch(tmp_path, si_app):
    # 1. Copy the case files into the pytest temp folder.
    cases_src = Path(CASES_DIR)
    for case_file in (COMMON_CASE, MATCHED_CASE):
        shutil.copy(cases_src / case_file, tmp_path / case_file)

    # 2. Run the screenshots batch on the temp folder.
    process = si_app.run(
        ["--screenshots", str(tmp_path), "--final-pos-model", FINAL_POS_MODEL]
    )
    assert process.returncode == 0, f"SmileInspector execution failed, rc is {process.returncode}"

    # 3. A "screenshots" folder with at least one .png must appear inside the temp folder.
    screenshots_dir = tmp_path / "screenshots"
    assert screenshots_dir.is_dir(), f"'screenshots' folder was not created in {tmp_path}"
    png_files = list(screenshots_dir.glob("*.png"))
    assert len(png_files) == 20, f"Unexpected number of screenshots {screenshots_dir}, found {len(png_files)}, expected 20"
