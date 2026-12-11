#pragma once

#include "exports.h"

#include "CaseExport.h"
#include "TrimlineDentalUtils.h"

#include "DataModel/Attachment.h"
#include "DataModel/FixtureBase.h"
#include "DataModel/Gingiva.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/StageAndJaw.h"

#include "Settings/global_config.h"
#include "Utils/MergeType.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"

#include <map>
#include <optional>
#include <vector>

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace MR::FillingSurface::TPMS
{
struct MeshParams;
} // namespace MR::FillingSurface::TPMS

namespace CaseExport
{

inline const DataModel::GingivaBasis& getPrintableModelTargetBasis()
{
    return MLHelpers::getConfig<DataModel::GingivaBasis, "technical.Export.TargetBasis">();
}

struct HollowModelParams
{
    bool closed = false;
    float wallThickness = FLT_MAX;
    float voxelSize = FLT_MAX;
    bool filledWithGrid = false;
    float gridIso = FLT_MAX; // Width of the grid walls
    float gridFrequency = FLT_MAX; // Amount of grid walls per unit length

    bool operator==( const HollowModelParams& other ) const = default;

    MLHELPERS_REFLECTED(("Closed", closed)
        ("WallThickness", wallThickness)
        ("VoxelSize", voxelSize)
        ("FilledWithGrid", filledWithGrid)
        ("GridIso", gridIso)
        ("GridFrequency", gridFrequency))
};

// related to LabelOnGingivaParams
struct AlignedLabelParams
{
    std::vector<float> fontHeights;
    float facialTextNormalFactor = FLT_MAX;
    float textMaximumMovement = FLT_MAX;

    bool operator==( const AlignedLabelParams& other ) const = default;

    MLHELPERS_REFLECTED(("FontHeights", fontHeights)
        ("FacialTextNormalFactor", facialTextNormalFactor)
        ("TextMaximumMovement", textMaximumMovement))
};

// related to LabelOnGingivaParams
struct LabelOnBaseParams
{
    float maxTextLength = FLT_MAX;
    float maxTextHeight = FLT_MAX;
    float textAboveBoxHeight = FLT_MAX;
    float textToBoxIntersection = FLT_MAX;
    float textBoxBorder = FLT_MAX;
    float boxDepth = FLT_MAX;
    float boxAboveGingivaHeight = FLT_MAX;

    bool operator==( const LabelOnBaseParams& other ) const = default;

    MLHELPERS_REFLECTED(("MaxTextLength", maxTextLength)
        ("MaxTextHeight", maxTextHeight)
        ("TextAboveBoxHeight", textAboveBoxHeight)
        ("TextToBoxIntersection",textToBoxIntersection)
        ("TextBoxBorder",textBoxBorder)
        ("BoxDepth",boxDepth)
        ("BoxAboveGingivaHeight",boxAboveGingivaHeight))
};

// the patient's side of the model the label on gingiva goes on, the same for both jaws
enum class LabelOnGingivaSide
{
    Right,
    Left
};

// presets written before the side existed carry no such field; they read as Right, where the label always was
inline LabelOnGingivaSide adl_defaultDeserializedEnumValue( LabelOnGingivaSide )
{
    return LabelOnGingivaSide::Right;
}

// how the label on the upper gingiva stands: as it always has, or turned by 180 degrees in its own plane
enum class LabelOnUpperGingivaOrientation
{
    Standard,
    UpsideDown
};

// presets written before the orientation existed carry no such field; they read as Standard, as the label always was
inline LabelOnUpperGingivaOrientation adl_defaultDeserializedEnumValue( LabelOnUpperGingivaOrientation )
{
    return LabelOnUpperGingivaOrientation::Standard;
}

// Text height of engraving set by hand, mm: bounds of sliders, and default when neither preset nor config gives one
inline constexpr float cMinTextHeight = 0.25f;
inline constexpr float cMaxTextHeight = 5.f;
inline constexpr float cDefaultTextHeight = 2.5f;

struct LabelOnGingivaParams
{
    bool addBase = false;
    std::string text;
    LabelOnGingivaSide side = LabelOnGingivaSide::Right;
    // the lower jaw ignores it
    LabelOnUpperGingivaOrientation upperOrientation = LabelOnUpperGingivaOrientation::Standard;
    float textDistanceFromBottom = FLT_MAX;
    std::filesystem::path fontPath; // file name, see Utils::Platform::findFontFile
    std::filesystem::path fontFile; // fontPath resolved by caller, not serialized
    // As on tooth: on - letters at most predefinedHeight tall; off - height fitted. Optional: older presets lack them
    std::optional<bool> usePredefinedHeight;
    std::optional<float> predefinedHeight;

    // Height given, or the one fitting starts with where preset lacks it: what slider shows is what export takes
    float predefinedHeightOrDefault() const
    {
        const auto& heights = alignedLabelParams.fontHeights;
        return predefinedHeight.value_or( heights.empty() ? cDefaultTextHeight : heights.front() );
    }

    // Letter height asked for, if any; 0 or less is bad settings, refused by makeTextMeshForLabelOnGingiva
    std::optional<float> exactHeight() const
    {
        return usePredefinedHeight.value_or( false ) ? std::optional<float>( predefinedHeightOrDefault() )
                                                     : std::nullopt;
    }

    AlignedLabelParams alignedLabelParams;
    LabelOnBaseParams labelOnBaseParams; // if addBase == true

    bool operator==( const LabelOnGingivaParams& other ) const = default;

    MLHELPERS_REFLECTED(("AddBase", addBase)("Text", text)("Side", side)("UpperOrientation", upperOrientation)
        ("TextDistanceFromBottom", textDistanceFromBottom)
        ("FontPath", fontPath)
        ("UsePredefinedHeight", usePredefinedHeight)("PredefinedHeight", predefinedHeight)
        ("AlignedLabelParams", alignedLabelParams)
        ("LabelOnBaseParams", labelOnBaseParams))
};

struct LabelOnToothParams
{
    std::string text;
    int toothCountToCheck = INT_MAX;
    float extrusion = FLT_MAX;
    std::filesystem::path fontPath; // file name, see Utils::Platform::findFontFile
    std::filesystem::path fontFile; // fontPath resolved by caller, not serialized
    bool usePredefinedHeight = false;
    float predefinedHeight = FLT_MAX;
    bool allowBuccalSide = false;
    bool allowLingualSide = false;
    bool checkLingualSideFirst = false;
    bool shiftToCrownBottom = false;
    float cosThresholdToGetOcclusalRegion = FLT_MAX;
    float cosThresholdToGetMesialRegion = FLT_MAX;
    float cosThresholdToGetBuccalRegion = FLT_MAX;
    float symbolsMeshLength = FLT_MAX;
    int maxSymbolsCount = INT_MAX;

    bool operator==( const LabelOnToothParams& other ) const = default;

    MLHELPERS_REFLECTED(("Text", text)
        ("ToothCountToCheck", toothCountToCheck)
        ("Extrusion", extrusion)
        ("FontPath", fontPath)
        ("UsePredefinedHeight", usePredefinedHeight)
        ("PredefinedHeight", predefinedHeight)
        ("AllowBuccalSide", allowBuccalSide)
        ("AllowLingualSide", allowLingualSide)
        ("CheckLingualSideFirst", checkLingualSideFirst)
        ("ShiftToCrownBottom", shiftToCrownBottom)
        ("CosThresholdToGetOcclusalRegion", cosThresholdToGetOcclusalRegion)
        ("CosThresholdToGetMesialRegion", cosThresholdToGetMesialRegion)
        ("CosThresholdToGetBuccalRegion", cosThresholdToGetBuccalRegion)
        ("SymbolsMeshLength", symbolsMeshLength)
        ("MaxSymbolsCount", maxSymbolsCount))
};

enum FillerGenerationMode : size_t
{
    Contours = 0,
    LowProfileContours,
    ConvexHull
};

enum FillerProfileProjectionMode : size_t
{
    NoProjection = 0,
    InitialContour, // pull the section contour onto the tooth before the filler body is built
    BuiltFillerSections // pull the sections of the built filler onto the teeth, laplacian-smoothed
};

// Pulls back the parts of the filler profile that hang outside the real tooth surface
// (the convex hull profile does that on the lingual side of incisors and leaves a sharp wall there).
struct FillerProfileProjectionParams
{
    FillerProfileProjectionMode mode = FillerProfileProjectionMode::NoProjection;
    float maxProtrusion = FLT_MAX; // mm, a profile point farther outside the tooth is pulled back
    float maxProjectionDistance = FLT_MAX; // mm, how far the tooth surface is searched under a protruding point
    float surfaceInset = FLT_MAX; // mm, how deep under the tooth surface a pulled point is placed
    float sectionBandWidth = FLT_MAX; // mm, how far from the filler section the profile is corrected
    int smoothingHops = INT_MAX; // laplacian region width around the pulled points, in edges
    int contourSmoothingMargin = INT_MAX; // contour points on each side of a pulled one joining the relax
    int contourSmoothingIterations = INT_MAX; // relax iterations over the pulled span of the contour
    float allowedShiftToPullRatio =
        FLT_MAX; // how far past the largest pull a vertex may move before it reads as blown up

    bool operator==( const FillerProfileProjectionParams& other ) const = default;

    MLHELPERS_REFLECTED(("Mode", mode)
        ("MaxProtrusion", maxProtrusion)
        ("MaxProjectionDistance", maxProjectionDistance)
        ("SurfaceInset", surfaceInset)
        ("SectionBandWidth", sectionBandWidth)
        ("SmoothingHops", smoothingHops)
        ("ContourSmoothingMargin", contourSmoothingMargin)
        ("ContourSmoothingIterations", contourSmoothingIterations)
        ("AllowedShiftToPullRatio", allowedShiftToPullRatio))
};

struct FillerParams
{
    bool fixOcclusalSurfaceOverlap_ = false;
    float occlusalSurfaceDetectionTolerance_ = 0.0f;
    FillerGenerationMode generationMode_ = FillerGenerationMode::Contours;
    FillerProfileProjectionParams profileProjection_;
    bool relaxSelfIntersections_ = false; // smooth the self-intersections left on the filler after all corrections

    bool operator==( const FillerParams& other ) const = default;

    MLHELPERS_REFLECTED(("GenerationMode", generationMode_)
        ("FixOcclusalSurfaceOverlap", fixOcclusalSurfaceOverlap_)
        ("OcclusalSurfaceDetectionTolerance", occlusalSurfaceDetectionTolerance_ )
        ("ProfileProjection", profileProjection_)
        ("RelaxSelfIntersections", relaxSelfIntersections_))
};

struct ExpandShrinkParams
{
    float offset = FLT_MAX;
    float voxelSize = FLT_MAX;

    bool operator==( const ExpandShrinkParams& other ) const = default;

    MLHELPERS_REFLECTED(("Offset", offset)("VoxelSize", voxelSize ))
};

struct ExpandParams
{
    float offset = FLT_MAX;
    float voxelSize = FLT_MAX;

    bool operator==( const ExpandParams& other ) const = default;

    MLHELPERS_REFLECTED(("Offset", offset)("VoxelSize", voxelSize ))
};

struct ExportToothData
{
    std::shared_ptr<MR::Mesh> mesh;
    MR::Vector3f mesial;
    MR::Vector3f buccal;
    MR::Vector3f occlusal;

    MR::FaceBitSet attachmentsFaces;

    // Crown faces of this export tooth, unset when the tooth has no crown region.
    std::optional<MR::FaceBitSet> crownFaces;
};

struct RawExportTeethData
{
    MR::AffineXf3f toXf;

    DentalContainer<ExportToothData> teeth;

    struct RawAttachment
    {
        std::string libraryName;
        std::string shapeName;
        std::shared_ptr<MR::Mesh> mesh;
        DataModel::Attachment::VolumeModificationType volumeModificationType =
            DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION;
    };
    DentalContainer<std::vector<RawAttachment>> attachments;
};

struct ToothGingivaProtrusionFixInput
{
    MR::Mesh gingivaMesh;
    DataModel::GingivaRegions gingivaRegions;
    MR::Vector3f gingivaOcclusalDir;
};

// ------------------------------------------------------------------------------------------------

DENTALGEOMETRY_API MR::AffineXf3f getXfToConvert(
    const DataModel::PrintableModelCoordinateSystem systemType,
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const std::optional<DataModel::GingivaBasis>& basis = {},
    const bool doPlaceBasisOriginOnCuttingPlane = true );

DENTALGEOMETRY_API MR::AffineXf3f getXfToConvert(
    const DataModel::PrintableModelCoordinateSystem systemType, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const MR::Mesh& meshInLocalCoords, const std::optional<DataModel::GingivaBasis>& basis = {},
    const bool doPlaceBasisOriginOnCuttingPlane = true );

// for either PrintableModel or Veneer (convert from local coordinates to XY base coordinate system)
// basis - basis used for model generation ( occ, facial, origin ), if not set use (local occ, local facial, local
// origin) basis
DENTALGEOMETRY_API void convertToXYBase(
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const std::optional<DataModel::GingivaBasis>& basis = {},
    const bool doPlaceBasisOriginOnCuttingPlane = true );

// same with a ready transform from getXfToConvert, so that objects converted with it share one origin
DENTALGEOMETRY_API void transformToXYBase(
    const std::shared_ptr<DataModel::DentalMeshObject>& object, const MR::AffineXf3f& localToTargetXf );

// for either PrintableModel or Veneer (convert from local coordinates to global coordinate system)
DENTALGEOMETRY_API void convertToGlobalCoordinates(
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType );

DENTALGEOMETRY_API MR::Vector3f placeBasisOriginOnCuttingPlane(
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const DataModel::GingivaBasis& basis );

DENTALGEOMETRY_API MR::Vector3f placeBasisOriginOnCuttingPlane(
    const MR::Mesh& mesh, const DataModel::GingivaBasis& basis );

// Accurate overload: projects the XY-center onto the actual physical bottom plane instead of using
// bbox.min.z, which can be off by 1.5–3 mm when the cut is not perfectly horizontal.
DENTALGEOMETRY_API MR::Vector3f placeBasisOriginOnCuttingPlane(
    const MR::Mesh& mesh, const DataModel::GingivaBasis& basis, const MR::FaceBitSet& bottomFaces );

// MR::FillingSurface::fill with the sponge shifted by phaseShift mm along every axis; at 0 it builds what fill does
DENTALGEOMETRY_API MR::Expected<MR::Mesh> fillWithShiftedSponge(
    const MR::Mesh& target, const MR::FillingSurface::TPMS::MeshParams& tpmsParams, const float phaseShift );

// drops what Fill With Grid leaves apart from the model body: grid scraps and air pockets; keeps appended shells
DENTALGEOMETRY_API void removeGridScraps(
    MR::Mesh& mesh, const MR::FaceBitSet& innerFaces, const MR::FaceId firstBottomFace );

DENTALGEOMETRY_API MR::Plane3f getPrintableModelBottomPlane(
    const MR::Mesh& modelMesh, const MR::FaceBitSet& bottomFaces );

// plane to cut objects merged into the printable model (teeth, fillers), parallel to the bottom of baseMesh
// and shifted inside it by technical.Export.CuttingPlaneShift; its normal points occlusally
DENTALGEOMETRY_API MR::Plane3f getExportObjectCuttingPlane(
    const MR::Mesh& baseMesh, const MR::FaceBitSet& bottomFaces, const MR::Vector3f& occlusalDir );

// Build a proper world-to-basis transform from a GingivaBasis.
// Re-orthogonalizes facialDir against occlusalDir before calling XfUtils::worldToBasis,
// which is necessary for model-derived bases that may not be perfectly orthogonal.
DENTALGEOMETRY_API MR::AffineXf3f getWorldToBasisXf( const DataModel::GingivaBasis& basis );

DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> makeRawExportGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelXf = {} );

// only the additive attachments are merged into the teeth, see computePrintableModelWithSubtractedAttachments()
DENTALGEOMETRY_API MR::Expected<DentalContainer<ExportToothData>> prepareExportTeethByCutting(
    RawExportTeethData&& raw, const ToothGingivaProtrusionFixInput& gingivaInputData,
    const bool doAddAttachmentsToTeeth );

// doCorrectAttachmentsFit extrudes the bottom of every additive attachment into its tooth, so that no
// undercut is left between them; see DentalGeometry/AttachmentFitCorrection.h
DENTALGEOMETRY_API MR::Expected<RawExportTeethData> makeRawExportTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelXf = {}, const bool doCorrectAttachmentsFit = false );

// The printable model of stageAndJaw; empty on failure, which is logged. DataModel::makePrintableModel
// makes the object from it.
DENTALGEOMETRY_API std::optional<DataModel::PrintableModelGeometry> generatePrintableModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const bool doCorrectAttachmentsFit = false );

DENTALGEOMETRY_API DentalContainer<MR::FaceBitSet> makeCrownsWithAttachments(
    const DataModel::PrintableModelRegions& regions );

DENTALGEOMETRY_API bool computeAndSetPrintableModelTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& printableModel, const TRIMLINE_USER_POINTS_TYPE trimlineType,
    const DataModel::ScallopedTrimlineParams& trimlineParams );

// Cuts the pressure points out of the whole model; runs after the fillers merge, so no filler refills a recess.
// nullopt when there is nothing to cut; DataModel::makeExtendedPrintableModel makes the object from the extension.
DENTALGEOMETRY_API MR::Expected<std::optional<DataModel::PrintableModelExtension>>
computePrintableModelWithSubtractedAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel, const MR::ProgressCallback progressCallback );

// The hollow mesh of the model, a printable model or a matrix, with its regions; nullopt on failure. An already hollow
// model comes back unchanged. DataModel::makeExtendedPrintableModel makes the object from it.
DENTALGEOMETRY_API std::optional<DataModel::PrintableModelExtension> computeHollowPrintableModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel, const HollowModelParams& hollowModelParams,
    const MR::ProgressCallback progressCallback );

// The model offset out and back (expand/shrink) or out only (expand), with its regions and trimline carried over;
// nullopt on failure. DataModel::makeExtendedPrintableModel makes the object from it.
DENTALGEOMETRY_API std::optional<DataModel::PrintableModelExtension> computeExpandShrinkOnPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const ExpandShrinkParams& expandShrinkParams,
    const HollowModelParams& hollowModelParams );

DENTALGEOMETRY_API std::optional<DataModel::PrintableModelExtension> computeExpandOnPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const ExpandParams& expandParams,
    const HollowModelParams& hollowModelParams );

// The model, a printable model or a matrix, with the label engraved on the gingiva or on the tooth; nullopt when
// it has the label already. DataModel::makeExtendedPrintableModel makes the object from the extension.
DENTALGEOMETRY_API MR::Expected<std::optional<DataModel::PrintableModelExtension>>
computePrintableModelWithLabelOnGingiva(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const LabelOnGingivaParams& labelOnGingivaParams, const MR::ProgressCallback progressCallback );

DENTALGEOMETRY_API MR::Expected<std::optional<DataModel::PrintableModelExtension>>
computePrintableModelWithLabelOnTooth(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const LabelOnToothParams& labelOnToothParams, const MR::ProgressCallback progressCallback );

// The model, a printable model or a matrix, with the fixture base; nullopt when it has one already or has no basis.
// DataModel::makeExtendedPrintableModel makes the object from the extension.
// Moves the fixture base inside the printable model basis by the offset of the jaw; identity if there is none.
DENTALGEOMETRY_API MR::AffineXf3f getFixtureBasePlacementOffsetXf(
    const DataModel::FixtureBase::Settings& fixtureBaseSettings, const JawType jawType );

// Offsets the export dialog starts from and resets to, from technical.Export.FixtureBaseDefaultOffsets.
DENTALGEOMETRY_API std::map<JawType, DataModel::FixtureBase::PlacementOffset> getDefaultFixtureBasePlacementOffsets();

DENTALGEOMETRY_API MR::Expected<std::optional<DataModel::PrintableModelExtension>> computePrintableModelWithFixtureBase(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const std::optional<DataModel::FixtureBase::Settings>& fixtureBaseSettings,
    const DataModel::FixtureBase::AppConfigParams& fixtureBaseAppConfigParams,
    const MR::ProgressCallback progressCallback );

} // namespace CaseExport
