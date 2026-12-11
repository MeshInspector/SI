from typing import Any
from .objects import ObjectMesh


class JawScan(ObjectMesh):
    TeethArea: Any
    TeethAreaIds: Any
    TeethAreaOrderedContours: Any
    TeethAreaPoints: Any
    JawType: str


class GingivaScan(ObjectMesh):
    pass