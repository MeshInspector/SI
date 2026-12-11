import zipfile
import json
from pathlib import Path
from ..models.root import Root

class CaseDataHandler:
    def __init__(self, case_path, extraction_path=None, mesh_ext=".ctm"):
        self.case_path = case_path
        self.root_json = self._load_json_from_zip()
        self.root = Root.model_validate(self.root_json)
        self.root_children = self.root.Children
        self.mesh_ext = mesh_ext

        if extraction_path is not None:
            self.extraction_path = Path(extraction_path)
            self.extract_case()

    def _load_json_from_zip(self):
        assert Path(self.case_path).exists(), f"Case file does not exist: {self.case_path}"
        with zipfile.ZipFile(self.case_path, 'r') as zip_ref:
            self.files = zip_ref.namelist()
            with zip_ref.open('Root.json') as json_file:
                return json.load(json_file)

    def extract_case(self):
        self.extraction_path.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(self.case_path, 'r') as zip_ref:
            zip_ref.extractall(self.extraction_path)
        mesh_files = list(self.extraction_path.rglob(f"*{self.mesh_ext}"))
        assert len(mesh_files) > 0, f"No mesh files with extension '{self.mesh_ext}' found in {self.extraction_path}"
