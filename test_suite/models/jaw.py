from typing import Any, Dict, Optional

from pydantic import field_validator

from .crown import Crowns
from .fake_gingiva import FakeGingiva
from .objects import SceneNode, Transform
from .scan import JawScan
from .tooth import Teeth


class Jaw(SceneNode):
    Articulation: Optional[Transform] = None
    CbctTransform: Transform

    JawType: str
    Children: Dict[str, Any]

    @field_validator("Articulation", "CbctTransform", mode="before")
    @classmethod
    def parse_transform(cls, v):
        return Transform(
            rotation=v[0],
            translation=v[1],
        )

    @property
    def jawscan(self) -> JawScan:
        for child in self.Children.values():
            if "JawScan" in child.get("Type", []):
                return JawScan.model_validate(child)
        raise KeyError("JawScan not found in Children")

    @property
    def fake_gingiva(self) -> FakeGingiva:
        for child in self.Children.values():
            if "FakeGingiva" in child.get("Type", []):
                return FakeGingiva.model_validate(child)
        raise KeyError("FakeGingiva not found in Children")

    @property
    def crowns(self) -> Crowns:
        for child in self.Children.values():
            if "Crowns" in child.get("Type", []):
                return Crowns.model_validate(child)
        raise KeyError("Crowns not found in Children")

    @property
    def teeth(self) -> Teeth:
        for child in self.Children.values():
            if "Teeth" in child.get("Type", []):
                return Teeth.model_validate(child)
        raise KeyError("Teeth not found in Children")
