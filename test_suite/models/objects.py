from pydantic import BaseModel
from typing import List, Tuple, Any, Dict, Optional


class Color4f(BaseModel):
    w: float
    x: float
    y: float
    z: float


class FaceMaterial(BaseModel):
    Diffuse: Color4f


class FaceColors(BaseModel):
    BackFaces: FaceMaterial
    SelectedMode: FaceMaterial
    UnselectedMode: FaceMaterial


class Colors(BaseModel):
    Borders: Color4f
    Edges: Color4f
    Faces: FaceColors


class Limit(BaseModel):
    Angulation: float
    Buccal: float
    Inclination: float
    Mesial: float
    Occlusal: float
    Rotation: float


class StageRestriction(BaseModel):
    MaxAngle: float
    NegativeLimits: Limit
    PositiveLimits: Limit


class ToothChart(BaseModel):
    Statuses: List[Tuple[int, str]]

    def status_map(self) -> Dict[int, str]:
        return {tid: status for tid, status in self.Statuses}

class SceneNode(BaseModel):
    Key: str
    Name: str
    Locked: bool
    ParentLocked: bool
    Selected: bool
    Tags: List[Any]
    Type: List[str]
    Visibility: int
    XF: Optional[Any] = None


class EdgeBitSet(BaseModel):
    size: int
    vertpairs: str


class FaceBitSet(BaseModel):
    bits: str
    size: int


class ObjectMesh(SceneNode):
    ColoringType: str
    Colors: Colors
    FaceBased: bool
    FaceColors: Any = None
    InvertNormals: bool = False
    Link: str | None
    MeshCreasesUndirEdgeBitSet: EdgeBitSet
    MeshProtection: Any # TODO Define separate dataclass if needed
    OnlyOddFragments: int
    PointSize: float
    PolygonOffset: int
    SelectionEdgeBitSet: EdgeBitSet
    SelectionFaceBitSet: FaceBitSet
    ShadingEnabled : int
    ShowBordersHighlight : int
    ShowFaces : int
    ShowLines : int
    ShowName : int
    ShowPoints : int
    ShowSelectedEdges : int
    ShowSelectedFaces : int
    ShowTexture : int
    TexturePerFace: Any
    UVCoordinates: Any
    UseDefaultSceneProperties: bool
    VertColors: Any = None


class Transform(BaseModel):
    rotation: List[List[float]]
    translation: List[float]

class Product(BaseModel):
    lowerRange: List[int]
    upperRange: List[int]
