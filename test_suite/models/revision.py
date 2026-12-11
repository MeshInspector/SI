from typing import Any, Dict, List

from pydantic import field_validator

from .jaw import Jaw
from .objects import Product, SceneNode, StageRestriction, ToothChart
from .tooth import Tooth


class Revision(SceneNode):
    CBCTDataFolder: str
    CBCTDataName: str
    CaseType: str
    Children: Dict[str, Any]
    CreatedTime: str
    GlobalFacialDirection: List[float]
    GlobalOcclusalDirection: List[float]
    IPRData: List[Any]
    JawPairParentUid: str
    Product: Product
    RevisionCanBeUnlocked: bool
    RevisionLocked: bool
    RevisionName: str
    RevisionStatus: str
    StageRestrictions: Dict[int, StageRestriction]
    ToothChart: ToothChart
    TreatmentPlanStrategy: str
    TrimlineUserPointsType: str
    Uid: str
    UpdatedTime: str

    def get_jaws(self) -> List[Jaw]:
        jaws = []
        for child in self.Children.values():
            if "Jaw" in child.get("Type", []):
                jaws.append(Jaw.model_validate(child))
        return jaws

    @property
    def upper_jaw(self) -> Jaw:
        for jaw in self.get_jaws():
            if jaw.JawType == "Upper":
                return jaw
        raise KeyError("Upper jaw not found")

    @property
    def lower_jaw(self) -> Jaw:
        for jaw in self.get_jaws():
            if jaw.JawType == "Lower":
                return jaw
        raise KeyError("Lower jaw not found")

    def get_teeth_upper(self) -> List[Tooth]:
        return self.upper_jaw.teeth.get_list()

    def get_teeth_lower(self) -> List[Tooth]:
        return self.lower_jaw.teeth.get_list()

    def get_teeth_all(self) -> List[Tooth]:
        teeth_all = self.get_teeth_upper() + self.get_teeth_lower()
        return teeth_all

    def get_existing_teeth(self) -> List[Tooth]:
        status_map = self.ToothChart.status_map()
        return [
            tooth
            for tooth in self.get_teeth_all()
            if status_map.get(tooth.ToothID) != "NotExist"
        ]

    def get_existing_teeth_ids(self) -> set[int]:
        return {tooth.ToothID for tooth in self.get_existing_teeth()}

    @field_validator("StageRestrictions", mode="before")
    @classmethod
    def parse_stage_restrictions(cls, v):
        return {tooth: data for tooth, data in v}
