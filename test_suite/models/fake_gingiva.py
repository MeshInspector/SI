from pydantic import BaseModel
from typing import List, Optional
from .objects import ObjectMesh


class PostProcessParams(BaseModel):
        doExcludeCrownsRegion: bool
        doExcludeInterproximalRegion: bool
        initialRelaxIters: int
        selfisCheckIters: int
        selfisExpandHops: int
        selfisRelaxIters: int


class GeneratorParams(BaseModel):
    # the base moved to the jaw in case version 8: null there, a number in a case of version 7
    baseLingualShift: Optional[float] = None
    baseOcclusalShift: Optional[float] = None
    baseWidth: Optional[float] = None
    bezier1OffsetRatio_: float
    bezier1ZRatio_: float
    bezier2OffsetRatio_: float
    bezier2ZRatio_: float
    bottomInclinationAngle: Optional[float] = None
    closeBottom: bool
    gapSmoothingRate_: float
    gingivaGridZResolution: float
    marginGridResolution: List[int]
    postProcessParams: PostProcessParams
    teethGapGridXResolution : int


class FakeGingiva(ObjectMesh):
    GeneratorParams: GeneratorParams
    GeneratorParamsFacialDirection: Optional[List[float]] = None
    GeneratorParamsOcclusalDirection: Optional[List[float]] = None
    GeneratorParamsOcclusalPlanePoint: Optional[List[float]] = None
