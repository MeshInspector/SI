#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "Utils/Reflection.h"

/*
 * Plugin extracts upper and lower bones from a CT scan and adds them to the datamodel
 */

namespace MR
{

class FloatGrid;
class ObjectMesh;
class ObjectPoints;
class ObjectVoxels;

} // namespace MR

struct BoneExtractionParams
{
    bool useCrop = true;
    float cropOffset = 20.f;
    float boneOffsetExpansion = 3.f;
    float boneOffsetShrink = -2.f;
    float crownSurfaceOffset = 3.f;
    bool forcedJawSeparation = true;
    float separationSlabWidth = 1.f;
    float fusedJawsDetectionDistance = 8.f;
    float maxRootToBoneDistance = 15.f;
    bool separateThresholdPerJaw = false;
    MLHELPERS_REFLECTED(
        ( "UseCrop", useCrop )
        ( "CropOffset", cropOffset )
        ( "BoneOffsetExpansion", boneOffsetExpansion )
        ( "BoneOffsetShrink", boneOffsetShrink )
        ( "CrownSurfaceOffset", crownSurfaceOffset )
        ( "ForcedJawSeparation", forcedJawSeparation )
        ( "SeparationSlabWidth", separationSlabWidth )
        ( "FusedJawsDetectionDistance", fusedJawsDetectionDistance )
        ( "MaxRootToBoneDistance", maxRootToBoneDistance )
        ( "SeparateThresholdPerJaw", separateThresholdPerJaw ) )
};

class CTBonesExtractionPlugin : public SmileBasePlugin
{
public:
    CTBonesExtractionPlugin();
    virtual ~CTBonesExtractionPlugin() noexcept;

    static CTBonesExtractionPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void visibilityOnEnable_() override;

    virtual void createDialogStyle_() override;

    struct ExtractedJawBones
    {
        std::shared_ptr<MR::Mesh> maxilla;
        std::shared_ptr<MR::Mesh> mandible;
        bool bothJawsFound() const { return maxilla && mandible; }
    };

    void applyPluginSpecificColors_();
    void extractBones_();
    void removeCbctObjects_();
    std::shared_ptr<MR::ObjectVoxels> cropCbct_( const MR::ObjectVoxels& cbct );
    // grid copy with the voxels occupied by the tooth crowns nullified in it
    MR::FloatGrid buildSkullGridWithoutTeeth_( const MR::ObjectVoxels& skullVoxels );
    // nullifies a layer of voxels along the plane, detaching whatever crosses it
    void subtractSeparationSlab_(
        MR::FloatGrid& skullGrid, const MR::ObjectVoxels& skullVoxels, const MR::Plane3f& separationPlane ) const;
    // meshes the grid and matches the resulting components against the roots of each jaw
    std::optional<ExtractedJawBones> extractJawBones_(
        const MR::FloatGrid& skullGrid, const MR::ObjectVoxels& skullVoxels ) const;
    std::optional<MR::Plane3f> computeJawSeparationPlane_( const MR::ObjectVoxels& skullVoxels ) const;
    MR::AffineXf3f xfJawToSkullGrid_( const MR::ObjectVoxels& skullVoxels, JawType jawType ) const;
    std::vector<MR::Vector3f> collectRootAnchors_( const MR::ObjectVoxels& skullVoxels, JawType jawType ) const;
    std::vector<MR::Vector3f> collectCuspTips_( const MR::ObjectVoxels& skullVoxels, JawType jawType ) const;
    float jawIsoValue_( JawType jawType ) const;
    std::shared_ptr<MR::ObjectVoxels> createCbctFromBoneArea_(
        const MR::ObjectVoxels& cbct, MR::AffineXf3f xfToSkull, float isoValue );

    std::shared_ptr<MR::ObjectVoxels> croppedCbctObjLower_;
    std::shared_ptr<MR::ObjectVoxels> croppedCbctObjUpper_;
    bool volumetricRenderingOn_ = false;
    JawType activeJawType_ = JawType::Upper;

    BoneExtractionParams boneExtractionParams_;

    float isoValue_ = 0.f;
    float isoValueUpper_ = 0.f;
    float isoValueLower_ = 0.f;
    float isoMin_ = 0.f;
    float isoMax_ = 1.f;
};
