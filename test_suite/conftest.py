import logging
import shutil
from pathlib import Path

import pytest

from .utils.app_class import SiApp, SiCliApp
from .constants import (
    CASES_DIR,
    SI_EXE_PATH,
    SI_APP_DIR,
    SI_CLI_APP_DIR,
    SI_CLI_EXE_PATH,
    SI_WEBSITE,
)

@pytest.fixture
def si_exe_path():
    return Path(SI_EXE_PATH)

@pytest.fixture
def si_dir():
    return Path(SI_APP_DIR)

@pytest.fixture
def si_website():
    return SI_WEBSITE


@pytest.fixture
def si_app(si_exe_path):
    return SiApp(si_exe_path)

@pytest.fixture
def si_cli_exe_path():
    return Path(SI_CLI_EXE_PATH)

@pytest.fixture
def si_cli_dir():
    return Path(SI_CLI_APP_DIR)

@pytest.fixture
def si_cli_app(si_cli_exe_path):
    return SiCliApp(si_cli_exe_path)

@pytest.fixture
def case_to_tmp_path(tmp_path):
    """
    Copying a case from cases/ into the pytest temp dir.
    """
    def _copy(case_file: str, name: str | None = None) -> Path:
        destination = tmp_path / (name or case_file)
        shutil.copy(Path(CASES_DIR) / case_file, destination)
        return destination
    return _copy


def pytest_configure(config):
    log_dir = Path(config.rootpath) / "logs"
    log_dir.mkdir(exist_ok=True)

    mesh_logger = logging.getLogger("mesh_validator")  # имя вашего логгера
    mesh_logger.setLevel(logging.DEBUG)

    fh = logging.FileHandler(log_dir / "mesh.log", encoding="utf-8")
    fh.setLevel(logging.DEBUG)
    fh.setFormatter(logging.Formatter(
        "%(asctime)s [%(levelname)s] %(name)s: %(message)s"
    ))
    mesh_logger.propagate = False