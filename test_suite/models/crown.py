from typing import Dict, List, Any
from .objects import SceneNode, ObjectMesh


class Crown(ObjectMesh):
    ToothID: int


class Crowns(SceneNode):
    Children: Dict[str, Any]

    def all(self) -> List[Crown]:
        crowns: List[Crown] = []

        for child in self.Children.values():
            if "Crown" in child.get("Type", []):
                crowns.append(Crown.model_validate(child))
        
        return crowns
    
    def get_crown(self, tooth_id: int) -> Crown:
        for crown in self.all():
            if crown.ToothID == tooth_id:
                return crown

        raise KeyError(f"Crown with ToothID={tooth_id} not found")