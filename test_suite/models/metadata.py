from pydantic import BaseModel
from .objects import SceneNode
from typing import Dict, Optional


class ManifestFile(BaseModel):
    description: str
    descriptionJson: Optional[str] = None
    type: str
    uuid: str
    version: int


class ManifestJson(BaseModel):
    files: Dict[str, ManifestFile]


class Metadata(SceneNode):
    caseName: str
    cloudCMSId: str
    comment: str
    doctorFirstName: str
    doctorLastName: str
    externalId: str
    mainJawPairUid: str
    # Absent in cases created locally without the CMS (e.g. by SmileInspectorConsole -new).
    manifestJson: Optional[ManifestJson] = None
    openCaseCounter: int
    patientFirstName: str
    patientLastName: str
    revisionsStatusUpdated: str
    version: Optional[int] = None
