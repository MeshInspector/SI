from typing import Dict, List, Any
from .objects import SceneNode
from .revision import Revision
from .metadata import Metadata


class Root(SceneNode):
    Children: Dict[str, Any]
    FormatVersion: float

    def is_revision(self, node: dict) -> bool:
        return "JawPair" in node.get("Type", [])

    def is_metadata(self, node: dict) -> bool:
        return "CaseMetadata" in node.get("Type", [])

    @property
    def revisions(self) -> List[Revision]:
        revisions = []
        for child in self.Children.values():
            if self.is_revision(child):
                revisions.append(Revision.model_validate(child))
        return revisions

    @property
    def metadata(self) -> Metadata:
        for child in self.Children.values():
            if self.is_metadata(child):
                return Metadata.model_validate(child)
        raise KeyError("Metadata not found in Children")
