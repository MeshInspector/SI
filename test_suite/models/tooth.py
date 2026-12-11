from pydantic import BaseModel, Field, AliasChoices, field_validator
from typing import Dict, List, Any, Optional
from .objects import SceneNode, ObjectMesh, Transform


class MovementFilter(BaseModel):
    showAllRotation: bool
    showAllTranslation: bool
    showAngulation: bool
    showBuccal: bool
    showInclination: bool
    showMesial: bool
    showOcclusal: bool
    showRotation: bool


class StageData(BaseModel):
    MotionType: str
    MovementFilter: MovementFilter
    Type: str
    Xf: Transform


class KeyPoint(BaseModel):
    index: int
    data: StageData

    @field_validator("data", mode="before")
    @classmethod
    def parse_stage_data(cls, v):
        if "Xf" in v and isinstance(v["Xf"], list):
            v = dict(v)
            v["Xf"] = Transform(
                rotation=v["Xf"][0],
                translation=v["Xf"][1],
            )
        return v


class ToothLandmarks(BaseModel):
    ToothLandmarkAxes: Dict[str, Optional[List[float]]]
    ToothLandmarkPoints: Dict[str, Optional[List[float]]]


class ToothStagesData(BaseModel):
    FinalXf: Transform
    InitialXf: Transform
    KeyPoints: List[KeyPoint] = Field(validation_alias=AliasChoices("KeyPoints", "Stages"))
    Strategy: str

    @field_validator("FinalXf", "InitialXf", mode="before")
    @classmethod
    def parse_transform(cls, v):
        return Transform(
            rotation=v[0],
            translation=v[1],
        )

    @field_validator("KeyPoints", mode="before")
    @classmethod
    def normalize_stages(cls, v):
        if isinstance(v, list):
            return [{"index": item[0], "data": item[1]} for item in v]
        return v


class AttachMentData(BaseModel):
    availabilityRange: Dict[str, int]
    libraryName: str
    shapeName: str
    volumeModificationType: str
    xfFromShape: Transform

    @field_validator("xfFromShape", mode="before")
    @classmethod
    def parse_transform(cls, v):
        return Transform(
            rotation=v[0],
            translation=v[1],
        )


class ToothChild(ObjectMesh):
    AttachmentData: AttachMentData


class Tooth(ObjectMesh):
    Crown: List[Any]
    Children: Optional[Dict[str, Any]] = None
    MatchedToLibraryTooth: bool
    ToothBuccalDirection: List[float]
    ToothID: int
    ToothLandmarks: ToothLandmarks
    ToothMesialDirection: Optional[List[float]]
    ToothOcclusalDirection: Optional[List[float]]
    ToothOrigin: List[float]
    ToothStagesData: ToothStagesData

    @property
    def children(self) -> List[ToothChild]:
        children: List[ToothChild] = []

        for child in self.Children.values():
            if "Attachment" in child.get("Type", []):
                children.append(ToothChild.model_validate(child))
            else:
                children.append(ObjectMesh.model_validate(child))

        return children

    def get_final_xf(self) -> Transform:
            return self.ToothStagesData.FinalXf


class Teeth(SceneNode):
    Children: Dict[str, Any]

    def get_list(self) -> List[Tooth]:
        teeth: List[Tooth] = []

        for child in self.Children.values():
            if "Tooth" in child.get("Type", []):
                teeth.append(Tooth.model_validate(child, extra="ignore"))

        return teeth

    def get_tooth(self, tooth_id: int) -> Tooth:
        for tooth in self.get_list():
            if tooth.ToothID == tooth_id:
                return tooth

        raise KeyError(f"Tooth with ToothID={tooth_id} not found")
