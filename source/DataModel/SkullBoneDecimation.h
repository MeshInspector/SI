#pragma once
#include "exports.h"

#include "JawType.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRProgressCallback.h"

#include <memory>
#include <optional>

namespace DataModel
{

class JawPair;

// "technical.SkullBones.Decimation": when and how far a CBCT bone is decimated.
struct SkullBoneDecimationSettings
{
    bool OnAICBCT = true; // decimate the bones the AI CBCT segmentation returns
    bool OnHeatMap = true; // decimate the bones when the bone heat map is switched on
    bool OnSave = true; // decimate the bones written into a case or a doctor preview
    float TeethBoxMargin = 6.f; // mm the bounding box of the teeth is expanded by to make the region near them
    int VertsNearTeeth = 60000; // vertices kept in the region near the teeth
    int VertsElsewhere = 10000; // vertices kept in the rest of the bone
    float TriggerRatio = 1.5f; // a bone is decimated once it has this many times the vertices decimation keeps
    MLHELPERS_REFLECTED(
        ( "OnAICBCT", OnAICBCT )( "OnHeatMap", OnHeatMap )( "OnSave", OnSave )( "TeethBoxMargin", TeethBoxMargin )(
            "VertsNearTeeth", VertsNearTeeth )( "VertsElsewhere", VertsElsewhere )( "TriggerRatio", TriggerRatio ) )
};

DATAMODEL_API SkullBoneDecimationSettings loadSkullBoneDecimationSettings();

// True when the bone mesh holds more than TriggerRatio times the vertices the decimation keeps.
DATAMODEL_API bool skullBoneNeedsDecimation( const MR::Mesh& boneMesh, const SkullBoneDecimationSettings& settings );

// Box of the jaw's teeth at their initial and final positions in the mesh's coordinates; nullopt without teeth.
DATAMODEL_API std::optional<MR::Box3f> teethBoxInBoneMesh(
    const std::shared_ptr<JawPair>& jawPair, JawType jawType, const MR::AffineXf3f& jawToBoneMesh );

// Decimated copy of a bone mesh, detailed around teethBox; null when the progress callback cancelled it.
DATAMODEL_API std::shared_ptr<MR::Mesh> decimateSkullBoneMesh(
    const MR::Mesh& boneMesh, JawType jawType, const MR::Box3f& teethBox, const SkullBoneDecimationSettings& settings,
    const MR::ProgressCallback& progress = {} );

} // namespace DataModel
