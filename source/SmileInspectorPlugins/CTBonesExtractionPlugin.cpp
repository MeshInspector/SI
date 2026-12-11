#include "CTBonesExtractionPlugin.h"

#include "CBCTDataLoader.h"
#include "CustomMRVolumeRenderingPlugin.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "SmileInspectorBasicUtils/DefaultAppearance.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRMakePlane.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRBestView.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRVoxels/MRFloatGrid.h"
#include "MRVoxels/MRObjectVoxels.h"
#include "MRVoxels/MROffset.h"
#include "MRVoxels/MRVDBConversions.h"
#include "MRVoxels/MRVDBFloatGrid.h"

namespace
{

CTBonesExtractionPlugin* sInstance{ nullptr };

void subtractVoxelsOccupiedByMesh(
    MR::FloatGrid& withoutTeethGrid, const MR::Mesh& mesh, const MR::AffineXf3f& meshTranform,
    const MR::Vector3f& voxelSize, const float surfaceOffset, const float minValue )
{
    auto accessor = withoutTeethGrid->getAccessor();
    MR::FloatGrid meshGrid = MR::meshToLevelSet( mesh, meshTranform, voxelSize, surfaceOffset );

    auto rootActiveBB = meshGrid->evalActiveVoxelBoundingBox();
    auto min = rootActiveBB.min();
    auto max = rootActiveBB.max();
    auto roothAccessor = meshGrid->getConstAccessor();

    for ( int z = min.z(); z <= max.z(); ++z )
    {
        for ( int y = min.y(); y <= max.y(); ++y )
        {
            for ( int x = min.x(); x <= max.x(); ++x )
            {
                if ( roothAccessor.isValueOn( { x, y, z } ) )
                {
                    accessor.setValue( { x, y, z }, minValue );
                }
            }
        }
    }
}

void subtractCrownsFromSkull(
    MR::FloatGrid& withoutTeethGrid, const MR::Vector3f& voxelSize, const float surfaceOffset, const float minValue,
    MR::AffineXf3f xfToCropped )
{
    const auto& crowns = DataModel::getCrowns( DataModel::getActiveJawPair() );

    for ( const std::shared_ptr<DataModel::Crown>& crown : crowns )
    {
        MR::Mesh mesh = *crown->meshPtr();
        GeometryUtils::fillMeshHole( mesh );
        const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), crown->getToothID().jawType() );
        MR::AffineXf3f xfToSkull = jawObj->getCbctTransform();

        subtractVoxelsOccupiedByMesh(
            withoutTeethGrid, mesh, xfToCropped.inverse() * xfToSkull, voxelSize, surfaceOffset, minValue );
    }
}

void subtractSlabAlongPlane(
    MR::FloatGrid& withoutTeethGrid, const MR::Plane3f& planeInGrid, const MR::Vector3f& voxelSize,
    const float halfWidth, const float minValue )
{
    auto accessor = withoutTeethGrid->getAccessor();
    const auto activeBB = withoutTeethGrid->evalActiveVoxelBoundingBox();
    const auto min = activeBB.min();
    const auto max = activeBB.max();

    constexpr float cMinNormalComponent = 1e-3f;
    const float distancePerVoxelX = planeInGrid.n.x * voxelSize.x;
    const bool slabCrossesRows = std::abs( planeInGrid.n.x ) > cMinNormalComponent;

    for ( int z = min.z(); z <= max.z(); ++z )
    {
        for ( int y = min.y(); y <= max.y(); ++y )
        {
            const float rowDistance =
                planeInGrid.n.y * float( y ) * voxelSize.y + planeInGrid.n.z * float( z ) * voxelSize.z - planeInGrid.d;

            int firstX = min.x();
            int lastX = max.x();
            // the slab covers a single x-range of every voxel row, solving for it beats testing each voxel
            if ( slabCrossesRows )
            {
                const float border = ( -halfWidth - rowDistance ) / distancePerVoxelX;
                const float otherBorder = ( halfWidth - rowDistance ) / distancePerVoxelX;
                firstX = std::max( firstX, int( std::ceil( std::min( border, otherBorder ) ) ) );
                lastX = std::min( lastX, int( std::floor( std::max( border, otherBorder ) ) ) );
            }
            else if ( std::abs( rowDistance ) > halfWidth )
            {
                continue;
            }

            for ( int x = firstX; x <= lastX; ++x )
            {
                accessor.setValue( { x, y, z }, minValue );
            }
        }
    }
}

MR::Mesh skullGridToMesh( const MR::FloatGrid& skullGrid, const MR::Vector3f& voxelSize, const float isoValue )
{
    const MR::GridToMeshSettings gmSettings = { .voxelSize = voxelSize, .isoValue = isoValue };

    auto meshRes = MR::gridToMesh( skullGrid, gmSettings );
    if ( !meshRes.has_value() )
    {
        Logs::error( "gridToMesh failed during bone extraction: {}", meshRes.error() );
        return {};
    }
    return std::move( *meshRes );
}

std::optional<MR::Vector3f> getToothRootAnchor( const DataModel::Tooth& tooth )
{
    if ( !tooth.meshPtr() )
        return {};

    const MR::Mesh& toothMesh = *tooth.meshPtr();
    const MR::Vector3f& occlusalDirection = tooth.getOcclusalDirection();
    if ( occlusalDirection.lengthSq() <= 0.f )
        return toothMesh.findCenterFromPoints();

    const MR::VertId apexVert = MR::findDirMax( -occlusalDirection, toothMesh );
    if ( !apexVert.valid() )
        return toothMesh.findCenterFromPoints();
    return toothMesh.points[apexVert];
}

std::optional<MR::Vector3f> getToothCuspTip( const DataModel::Tooth& tooth )
{
    if ( !tooth.meshPtr() )
        return {};

    const MR::Vector3f& occlusalDirection = tooth.getOcclusalDirection();
    if ( occlusalDirection.lengthSq() <= 0.f )
        return {};

    const MR::Mesh& toothMesh = *tooth.meshPtr();
    const auto& crownFaces = tooth.getCrownFaces();
    const MR::MeshPart crownPart{ toothMesh, crownFaces ? &crownFaces.value() : nullptr };

    const MR::VertId cuspVert = MR::findDirMax( occlusalDirection, crownPart );
    if ( !cuspVert.valid() )
        return {};
    return toothMesh.points[cuspVert];
}

MR::Vector3f averagePoint( const std::vector<MR::Vector3f>& points )
{
    MR::Vector3f sum;
    for ( const MR::Vector3f& point : points )
    {
        sum += point;
    }
    return sum / float( points.size() );
}

float meanDistanceToRootAnchors( const MR::MeshPart& bonePart, const std::vector<MR::Vector3f>& rootAnchors )
{
    float distanceSum = 0.f;
    for ( const MR::Vector3f& anchor : rootAnchors )
    {
        distanceSum += std::sqrt( MR::findProjection( anchor, bonePart ).distSq );
    }
    return distanceSum / float( rootAnchors.size() );
}

struct JawBoneCandidate
{
    size_t componentIndex = 0;
    float meanDistanceToRoots = FLT_MAX;
};

JawBoneCandidate findComponentNearestToRoots(
    const MR::Mesh& skullMesh, const std::vector<MR::FaceBitSet>& components,
    const std::vector<MR::Vector3f>& rootAnchors )
{
    JawBoneCandidate nearest;
    for ( size_t i = 0; i < components.size(); ++i )
    {
        const float distance = meanDistanceToRootAnchors( { skullMesh, &components[i] }, rootAnchors );
        if ( distance < nearest.meanDistanceToRoots )
        {
            nearest.componentIndex = i;
            nearest.meanDistanceToRoots = distance;
        }
    }
    return nearest;
}

MR::Box3i toVoxelBox( const MR::Box3f& box, const MR::Vector3f& voxelSize )
{
    const MR::Vector3f reverseVoxelSize( 1.f / voxelSize.x, 1.f / voxelSize.y, 1.f / voxelSize.z );
    return MR::Box3i{
        MR::Vector3i( MR::mult( box.min, reverseVoxelSize ) ), MR::Vector3i( MR::mult( box.max, reverseVoxelSize ) ) };
}

} // namespace

struct CTBonesExtractionDialogStyle : public BaseDialogStyle
{
    CTBonesExtractionDialogStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.CTBonesExtractionPlugin.DialogStyle.dialogWidth">();
    }
};

CTBonesExtractionPlugin::CTBonesExtractionPlugin()
  : SmileBasePlugin( "Bones Extraction", WorkflowType::None, MR::StatePluginTabs::Mesh )
{
    sInstance = this;
}

CTBonesExtractionPlugin::~CTBonesExtractionPlugin() noexcept
{
    sInstance = nullptr;
}

CTBonesExtractionPlugin* CTBonesExtractionPlugin::instance()
{
    return sInstance;
}

void CTBonesExtractionPlugin::drawDialogContent_( ImGuiContext* )
{
    const std::string thresholdTooltip = s_tr(
        "Density threshold used to extract bone surface from CBCT.\n"
        "Lower values include more soft material in the bone, higher values keep only denser material." );

    if ( boneExtractionParams_.separateThresholdPerJaw )
    {
        MR::UI::slider<MR::NoUnit>( _tr( "Upper bone threshold" ), isoValueUpper_, isoMin_, isoMax_ );
        MR::UI::setTooltipIfHovered( thresholdTooltip.c_str() );

        MR::UI::slider<MR::NoUnit>( _tr( "Lower bone threshold" ), isoValueLower_, isoMin_, isoMax_ );
        MR::UI::setTooltipIfHovered( thresholdTooltip.c_str() );
    }
    else
    {
        MR::UI::slider<MR::NoUnit>( _tr( "Bone threshold" ), isoValue_, isoMin_, isoMax_ );
        MR::UI::setTooltipIfHovered( thresholdTooltip.c_str() );
    }

    if ( SI::UI::checkbox( _tr( "Separate threshold per jaw" ), &boneExtractionParams_.separateThresholdPerJaw ) )
    {
        if ( boneExtractionParams_.separateThresholdPerJaw )
        {
            isoValueUpper_ = isoValue_;
            isoValueLower_ = isoValue_;
        }
        else
        {
            isoValue_ = 0.5f * ( isoValueUpper_ + isoValueLower_ );
        }
    }
    MR::UI::setTooltipIfHovered(
        _tr( "Extract each jaw with its own density threshold.\n"
             "Mandibular bone is denser than maxillary one, so a single threshold may fit only one of the jaws." ) );

    SI::UI::checkbox( _tr( "Use crop" ), &boneExtractionParams_.useCrop );

    ImGui::BeginDisabled( !boneExtractionParams_.useCrop );
    MR::UI::slider<MR::NoUnit>( _tr( "Crop Offset, mm" ), boneExtractionParams_.cropOffset, 5.f, 100.f );
    ImGui::EndDisabled();

    if ( auto advanced = SI::UI::CollapsingBlock( ( s_tr( "Advanced" ) + "##BonesExtraction" ).c_str() ) )
    {
        MR::UI::slider<MR::NoUnit>( _tr( "Expand, mm" ), boneExtractionParams_.boneOffsetExpansion, -10.f, 10.f );
        MR::UI::setTooltipIfHovered(
            _tr( "Bone Reconstruction Expansion.\n"
                 "Morphological expansion applied to the extracted bone mesh.\n"
                 "Higher values close holes and add more material to the bone surface." ) );

        MR::UI::slider<MR::NoUnit>( _tr( "Shrink, mm" ), boneExtractionParams_.boneOffsetShrink, -10.f, 10.f );
        MR::UI::setTooltipIfHovered(
            _tr( "Bone Reconstruction Shrink.\n"
                 "Morphological shrink applied after expansion.\n"
                 "Negative values trim the bone surface back, balancing the expansion above." ) );

        MR::UI::slider<MR::NoUnit>( _tr( "Offset, voxels" ), boneExtractionParams_.crownSurfaceOffset, 0.05f, 10.f );
        MR::UI::setTooltipIfHovered(
            _tr( "Crown Surface Offset.\n"
                 "Half-band width around tooth crowns subtracted from the CBCT before bone extraction.\n"
                 "Higher values move the bone boundary further away from the teeth." ) );

        SI::UI::checkbox( _tr( "Force jaw separation" ), &boneExtractionParams_.forcedJawSeparation );
        MR::UI::setTooltipIfHovered(
            _tr( "When the jaws come out fused, extract them again with the CBCT cut along the occlusal plane.\n"
                 "Fusion normally happens far from the teeth, in the zygoma and jaw joint area." ) );
    }

    if ( MR::UI::button( ( s_tr( "Extract bones" ) + "##BonesExtraction" ).c_str(), MR::Vector2f( -1, 0 ) ) )
    {
        SET_BUSY_BLOCK;
        extractBones_();
    }

    if ( croppedCbctObjLower_ && croppedCbctObjUpper_ )
    {
        if ( SI::UI::checkbox( ( s_tr( "Volume Render" ) + "##BonesExtraction" ).c_str(), &volumetricRenderingOn_ ) )
        {
            Logs::info( "Volume Rendering turned {}", volumetricRenderingOn_ ? "on" : "off" );

            croppedCbctObjUpper_->setVisible( volumetricRenderingOn_ && activeJawType_ == JawType::Upper );
            croppedCbctObjUpper_->select( activeJawType_ == JawType::Upper );
            croppedCbctObjLower_->setVisible( volumetricRenderingOn_ && activeJawType_ == JawType::Lower );
            croppedCbctObjLower_->select( activeJawType_ == JawType::Lower );
            Visibility::setSkullBoneVisible( !volumetricRenderingOn_, DataModel::getActiveJawPair(), JawType::Upper );
            Visibility::setSkullBoneVisible( !volumetricRenderingOn_, DataModel::getActiveJawPair(), JawType::Lower );

            const auto pluginVolumeRender =
                std::dynamic_pointer_cast<CustomizeSmileToolMixin<CustomMRVolumeRenderingPlugin>>(
                    MR::RibbonSchemaHolder::schema().items["Volume Render"].item );
            pluginVolumeRender->setDoAutoSelectOnStart( false );
            pluginVolumeRender->enable( volumetricRenderingOn_ );
        }

        if ( volumetricRenderingOn_ )
        {
            const auto jawScans = DataModel::getActiveJawScans();
            for ( const auto& jawScan : jawScans )
            {
                if ( !jawScan )
                {
                    continue;
                }
                const auto jawType = jawScan->getJawType();
                auto activeJawType = activeJawType_;
                if ( SI::UI::radioButton(
                         fmt::format( f_tr( "{} Jaw##BonesExtraction" ), toString( jawType ) ).c_str(),
                         (int*)&activeJawType, int( jawType ) ) )
                {
                    Logs::info( "Selected {} Jaw", toString( jawType ) );

                    activeJawType_ = jawType;
                    croppedCbctObjUpper_->setVisible( activeJawType_ == JawType::Upper );
                    croppedCbctObjUpper_->select( activeJawType_ == JawType::Upper );
                    croppedCbctObjLower_->setVisible( activeJawType_ == JawType::Lower );
                    croppedCbctObjLower_->select( activeJawType_ == JawType::Lower );

                    const auto pluginVolumeRender =
                        std::dynamic_pointer_cast<CustomizeSmileToolMixin<CustomMRVolumeRenderingPlugin>>(
                            MR::RibbonSchemaHolder::schema().items["Volume Render"].item );
                    pluginVolumeRender->enable( false );
                    pluginVolumeRender->enable( true );
                }
            }
        }
    }
}

void CTBonesExtractionPlugin::visibilityOnEnable_()
{
    SmileBasePlugin::visibilityOnEnable_();

    const auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setGingivasVisible( false, jawPair );
}

void CTBonesExtractionPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CTBonesExtractionDialogStyle>();
}

void CTBonesExtractionPlugin::applyPluginSpecificColors_()
{
    for ( JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( auto bone = DataModel::getSkullBone( DataModel::getActiveJawPair(), jawType ) )
        {
            bool isUpper = ( jawType == JawType::Upper );
            MR::Color boneColor = isUpper
                ? MR::Color( MLHelpers::getConfig<MR::Vector3i, "technical.SkullBones.UpperBoneColor">() )
                : MR::Color( MLHelpers::getConfig<MR::Vector3i, "technical.SkullBones.LowerBoneColor">() );
            bone->setFrontColor( boneColor, false );
        }
    }
}

bool CTBonesExtractionPlugin::onSmilePluginEnable_()
{
    applyPluginSpecificColors_();

    boneExtractionParams_ = MLHelpers::getConfig<BoneExtractionParams, "technical.CBCT.Extraction">();

    if ( const auto cbct = DataModel::getCBCT( DataModel::getActiveJawPair() ) )
    {
        const auto& hist = cbct->histogram();
        isoMin_ = hist.getMin();
        isoMax_ = hist.getMax();
        isoValue_ = std::clamp( cbct->getIsoValue(), isoMin_, isoMax_ );
        isoValueUpper_ = isoValue_;
        isoValueLower_ = isoValue_;
    }
    return true;
}

bool CTBonesExtractionPlugin::onSmilePluginDisable_()
{
    const auto pluginVolumeRender = std::dynamic_pointer_cast<CustomizeSmileToolMixin<CustomMRVolumeRenderingPlugin>>(
        MR::RibbonSchemaHolder::schema().items["Volume Render"].item );
    pluginVolumeRender->setDoAutoSelectOnStart( true );

    removeCbctObjects_();

    for ( JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( auto bone = DataModel::getSkullBone( DataModel::getActiveJawPair(), jawType ) )
        {
            Coloring::applyDefaultAppearance( bone );
        }
    }
    saveActivityDurationMetric_();

    return true;
}

void CTBonesExtractionPlugin::extractBones_()
{
    Logs::info( "Starting bones extraction..." );

    removeCbctObjects_();

    std::shared_ptr<DataModel::SkullVoxels> cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );

    // Note: these voxels are being modified in extraction process
    std::shared_ptr<MR::ObjectVoxels> croppedCbct = boneExtractionParams_.useCrop
        ? cropCbct_( *cbct )
        : std::dynamic_pointer_cast<MR::ObjectVoxels>( cbct->clone() );

    MR::FloatGrid skullGrid = buildSkullGridWithoutTeeth_( *croppedCbct );
    std::optional<ExtractedJawBones> bones = extractJawBones_( skullGrid, *croppedCbct );

    if ( bones && !bones->bothJawsFound() && boneExtractionParams_.forcedJawSeparation )
    {
        if ( const std::optional<MR::Plane3f> separationPlane = computeJawSeparationPlane_( *croppedCbct ) )
        {
            Logs::info( "Extracting bones again with the jaws separated along the occlusal plane." );
            subtractSeparationSlab_( skullGrid, *croppedCbct, *separationPlane );

            if ( std::optional<ExtractedJawBones> separatedBones = extractJawBones_( skullGrid, *croppedCbct ) )
            {
                if ( !separatedBones->maxilla )
                    separatedBones->maxilla = bones->maxilla;
                if ( !separatedBones->mandible )
                    separatedBones->mandible = bones->mandible;
                bones = std::move( separatedBones );
            }
        }
    }

    if ( !bones || !bones->bothJawsFound() )
    {
        Logs::error( "Failed to decompose CBCT scan into two bones." );
        return;
    }

    for ( const auto& [jaw, boneMesh] :
          { std::make_pair( JawType::Lower, bones->mandible ), std::make_pair( JawType::Upper, bones->maxilla ) } )
    {
        const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), jaw );
        MR::AffineXf3f xfToSkull = jawObj->getCbctTransform();
        boneMesh->transform( xfToSkull.inverse() * croppedCbct->worldXf() );

        // repair bone and make it look more presentable
        MR::OffsetParameters params;
        params.voxelSize = 0.5f;

        auto offsetRes = MR::doubleOffsetMesh(
            *boneMesh, boneExtractionParams_.boneOffsetExpansion, boneExtractionParams_.boneOffsetShrink, params );
        if ( offsetRes.has_value() )
            *boneMesh = std::move( *offsetRes );
        else
            Logs::error( "Bone reconstruction offset failed for {} jaw: {}", toString( jaw ), offsetRes.error() );

        std::shared_ptr<DataModel::SkullBone> bone = std::make_shared<DataModel::SkullBone>();
        bone->setMesh( boneMesh );
        DataModel::addSkullBone( DataModel::getActiveJawPair(), jaw, bone );

        std::shared_ptr<MR::ObjectVoxels> croppedCbctObj_ =
            createCbctFromBoneArea_( *cbct, xfToSkull, jawIsoValue_( jaw ) );
        DataModel::getActiveJawPair()->addChild( croppedCbctObj_ );

        if ( jaw == JawType::Upper )
        {
            croppedCbctObjUpper_ = croppedCbctObj_;
        }
        else
        {
            croppedCbctObjLower_ = croppedCbctObj_;
        }
    }

    applyPluginSpecificColors_();

    Logs::info( "Bones extraction finished successfully." );
}

std::optional<CTBonesExtractionPlugin::ExtractedJawBones> CTBonesExtractionPlugin::extractJawBones_(
    const MR::FloatGrid& skullGrid, const MR::ObjectVoxels& skullVoxels ) const
{
    const std::vector<MR::Vector3f> upperRootAnchors = collectRootAnchors_( skullVoxels, JawType::Upper );
    const std::vector<MR::Vector3f> lowerRootAnchors = collectRootAnchors_( skullVoxels, JawType::Lower );
    if ( upperRootAnchors.empty() || lowerRootAnchors.empty() )
    {
        Logs::error( "Bones extraction requires segmented teeth on both jaws to tell the bones apart." );
        return {};
    }

    constexpr int cBoneCandidatesCount = 6;

    ExtractedJawBones bones;
    MR::Mesh skullMesh;
    std::vector<MR::FaceBitSet> components;
    float meshedIsoValue = FLT_MAX;
    std::optional<size_t> componentTakenByOtherJaw;

    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        const float isoValue = jawIsoValue_( jawType );
        if ( isoValue != meshedIsoValue )
        {
            skullMesh = skullGridToMesh( skullGrid, skullVoxels.voxelSize(), isoValue );
            if ( GeometryUtils::isEmpty( skullMesh ) )
            {
                Logs::error( "Mesh is empty. Try changing iso level of cbct skull." );
                return {};
            }
            meshedIsoValue = isoValue;
            components = MR::MeshComponents::getNLargeByAreaComponents(
                skullMesh, { .maxLargeComponents = cBoneCandidatesCount } );
            componentTakenByOtherJaw.reset();
            Logs::debug( "extractJawBones_: iso = {}, components count = {}", isoValue, components.size() );
        }

        const std::vector<MR::Vector3f>& jawRootAnchors =
            jawType == JawType::Upper ? upperRootAnchors : lowerRootAnchors;
        const std::vector<MR::Vector3f>& oppositeJawRootAnchors =
            jawType == JawType::Upper ? lowerRootAnchors : upperRootAnchors;

        const JawBoneCandidate candidate = findComponentNearestToRoots( skullMesh, components, jawRootAnchors );
        if ( candidate.meanDistanceToRoots > boneExtractionParams_.maxRootToBoneDistance )
        {
            Logs::warn(
                "No bone found near {} jaw roots, the nearest surface is {} mm away", toString( jawType ),
                candidate.meanDistanceToRoots );
            continue;
        }

        const MR::MeshPart bonePart{ skullMesh, &components[candidate.componentIndex] };
        const float distanceToOppositeRoots = meanDistanceToRootAnchors( bonePart, oppositeJawRootAnchors );

        // its own jaw roots stay much closer to a separated bone than the opposite jaw ones
        constexpr float cFusedJawsDistanceRatio = 3.f;
        const bool reachesOppositeJaw = distanceToOppositeRoots < boneExtractionParams_.fusedJawsDetectionDistance &&
            distanceToOppositeRoots < cFusedJawsDistanceRatio * candidate.meanDistanceToRoots;

        if ( componentTakenByOtherJaw == candidate.componentIndex || reachesOppositeJaw )
        {
            Logs::info(
                "{} jaw bone is {} mm from its own roots and {} mm from the opposite jaw ones, the jaws are fused",
                toString( jawType ), candidate.meanDistanceToRoots, distanceToOppositeRoots );
            break; // whatever is already found stays, the separation pass is expected to sort the jaws out
        }
        componentTakenByOtherJaw = candidate.componentIndex;

        std::shared_ptr<MR::Mesh> boneMesh = std::make_shared<MR::Mesh>();
        boneMesh->addMeshPart( bonePart );
        if ( jawType == JawType::Upper )
        {
            bones.maxilla = std::move( boneMesh );
        }
        else
        {
            bones.mandible = std::move( boneMesh );
        }
    }

    return bones;
}

std::optional<MR::Plane3f> CTBonesExtractionPlugin::computeJawSeparationPlane_(
    const MR::ObjectVoxels& skullVoxels ) const
{
    const std::vector<MR::Vector3f> upperRootAnchors = collectRootAnchors_( skullVoxels, JawType::Upper );
    const std::vector<MR::Vector3f> lowerRootAnchors = collectRootAnchors_( skullVoxels, JawType::Lower );
    if ( upperRootAnchors.empty() || lowerRootAnchors.empty() )
    {
        Logs::error( "Cannot build the jaw separation plane: teeth are missing on one of the jaws." );
        return {};
    }

    const MR::Vector3f upperRootsCenter = averagePoint( upperRootAnchors );
    const MR::Vector3f lowerRootsCenter = averagePoint( lowerRootAnchors );
    const MR::Vector3f mandibleToMaxilla = upperRootsCenter - lowerRootsCenter;

    constexpr float cMinRootsCentersDistance = 1.f; // mm, way below the real distance between the jaws
    if ( mandibleToMaxilla.length() < cMinRootsCentersDistance )
    {
        Logs::error( "Cannot build the jaw separation plane: the jaws roots are at the same place." );
        return {};
    }

    MR::Plane3f separationPlane =
        MR::Plane3f::fromDirAndPt( mandibleToMaxilla.normalized(), 0.5f * ( upperRootsCenter + lowerRootsCenter ) );

    std::vector<MR::Vector3f> cuspTips = collectCuspTips_( skullVoxels, JawType::Upper );
    const std::vector<MR::Vector3f> lowerCuspTips = collectCuspTips_( skullVoxels, JawType::Lower );
    cuspTips.insert( cuspTips.end(), lowerCuspTips.begin(), lowerCuspTips.end() );

    constexpr size_t cMinCuspTipsToFitPlane = 6;
    constexpr float cMinPlaneAlignment = 0.87f; // cosine of 30 degrees off the direction between the jaws
    if ( cuspTips.size() >= cMinCuspTipsToFitPlane )
    {
        MR::PointAccumulator cuspTipsAccumulator;
        for ( const MR::Vector3f& cuspTip : cuspTips )
        {
            cuspTipsAccumulator.addPoint( cuspTip );
        }

        MR::Plane3f occlusalPlane = cuspTipsAccumulator.getBestPlanef().normalized();
        if ( dot( occlusalPlane.n, mandibleToMaxilla ) < 0.f )
            occlusalPlane = -occlusalPlane;

        // a fit over cusps of few remaining teeth can tilt or degenerate, then the roots based plane is the safer one
        if ( dot( occlusalPlane.n, mandibleToMaxilla.normalized() ) > cMinPlaneAlignment &&
             occlusalPlane.distance( upperRootsCenter ) > 0.f && occlusalPlane.distance( lowerRootsCenter ) < 0.f )
            separationPlane = occlusalPlane;
    }

    return separationPlane;
}

MR::AffineXf3f CTBonesExtractionPlugin::xfJawToSkullGrid_(
    const MR::ObjectVoxels& skullVoxels, const JawType jawType ) const
{
    const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), jawType );
    return skullVoxels.worldXf().inverse() * jawObj->getCbctTransform();
}

std::vector<MR::Vector3f> CTBonesExtractionPlugin::collectRootAnchors_(
    const MR::ObjectVoxels& skullVoxels, const JawType jawType ) const
{
    const MR::AffineXf3f xfToGrid = xfJawToSkullGrid_( skullVoxels, jawType );

    std::vector<MR::Vector3f> rootAnchors;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( DataModel::getActiveJawPair(), jawType ) )
    {
        if ( !tooth )
            continue;
        if ( const std::optional<MR::Vector3f> rootAnchor = getToothRootAnchor( *tooth ) )
            rootAnchors.push_back( xfToGrid( *rootAnchor ) );
    }
    return rootAnchors;
}

std::vector<MR::Vector3f> CTBonesExtractionPlugin::collectCuspTips_(
    const MR::ObjectVoxels& skullVoxels, const JawType jawType ) const
{
    const MR::AffineXf3f xfToGrid = xfJawToSkullGrid_( skullVoxels, jawType );

    std::vector<MR::Vector3f> cuspTips;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( DataModel::getActiveJawPair(), jawType ) )
    {
        if ( !tooth )
            continue;
        if ( const std::optional<MR::Vector3f> cuspTip = getToothCuspTip( *tooth ) )
            cuspTips.push_back( xfToGrid( *cuspTip ) );
    }
    return cuspTips;
}

float CTBonesExtractionPlugin::jawIsoValue_( const JawType jawType ) const
{
    if ( !boneExtractionParams_.separateThresholdPerJaw )
        return isoValue_;
    return jawType == JawType::Upper ? isoValueUpper_ : isoValueLower_;
}

void CTBonesExtractionPlugin::removeCbctObjects_()
{
    if ( croppedCbctObjUpper_ )
    {
        croppedCbctObjUpper_->detachFromParent();
        croppedCbctObjUpper_.reset();
    }

    if ( croppedCbctObjLower_ )
    {
        croppedCbctObjLower_->detachFromParent();
        croppedCbctObjLower_.reset();
    }
}

std::shared_ptr<MR::ObjectVoxels> CTBonesExtractionPlugin::cropCbct_( const MR::ObjectVoxels& cbct )
{
    MR::Box3i newActiveBox( MR::Vector3i(), cbct.dimensions() );

    MR::Box3f bboxNearJaw; // for now for upper and lower together
    for ( const auto& jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), jawType );
        const auto& jawScan = DataModel::getJawScan( DataModel::getActiveJawPair(), jawType );
        MR::Box3f box = jawScan->getBoundingBox();
        box = MR::transformed( box, jawObj->getCbctTransform() );
        bboxNearJaw.include( box );
    }

    bboxNearJaw = bboxNearJaw.expanded( MR::Vector3f::diagonal( boneExtractionParams_.cropOffset ) );

    MR::AffineXf3f xfToAlignedCroppedWithFull = MR::AffineXf3f::translation( bboxNearJaw.min );
    newActiveBox = toVoxelBox( bboxNearJaw, cbct.voxelSize() );
    MR::FloatGrid croppedGrid = MR::cropped( cbct.grid(), newActiveBox );

    std::shared_ptr<MR::ObjectVoxels> croppedCbct = std::make_shared<MR::ObjectVoxels>();
    croppedCbct->construct( croppedGrid, cbct.voxelSize() );
    (void)croppedCbct->setIsoValue( cbct.getIsoValue() ); // TODO: process potential error
    croppedCbct->setFrontColor( cbct.getFrontColor( false ), false );
    croppedCbct->setGlobalAlpha( cbct.getGlobalAlpha() );
    croppedCbct->setPickable( true );
    croppedCbct->setName( "Cropped CBCT" );
    croppedCbct->setWorldXf( xfToAlignedCroppedWithFull );
    return croppedCbct;
}

MR::FloatGrid CTBonesExtractionPlugin::buildSkullGridWithoutTeeth_( const MR::ObjectVoxels& skullVoxels )
{
    const MR::FloatGrid& skullGrid = skullVoxels.grid();
    MR::FloatGrid withoutTeethGrid = MR::MakeFloatGrid( skullGrid->deepCopy() );

    // helps detaching bones from each other by nullifying voxels
    subtractCrownsFromSkull(
        withoutTeethGrid, skullVoxels.voxelSize(), boneExtractionParams_.crownSurfaceOffset,
        skullVoxels.histogram().getMin(), skullVoxels.worldXf() );

    return withoutTeethGrid;
}

void CTBonesExtractionPlugin::subtractSeparationSlab_(
    MR::FloatGrid& skullGrid, const MR::ObjectVoxels& skullVoxels, const MR::Plane3f& separationPlane ) const
{
    const MR::Vector3f& voxelSize = skullVoxels.voxelSize();

    // a thinner slab lets a diagonal staircase of voxels still connect the jaws
    const float minHalfWidth = 1.5f * std::max( { voxelSize.x, voxelSize.y, voxelSize.z } );
    const float slabHalfWidth = std::max( 0.5f * boneExtractionParams_.separationSlabWidth, minHalfWidth );

    subtractSlabAlongPlane( skullGrid, separationPlane, voxelSize, slabHalfWidth, skullVoxels.histogram().getMin() );
}

std::shared_ptr<MR::ObjectVoxels> CTBonesExtractionPlugin::createCbctFromBoneArea_(
    const MR::ObjectVoxels& cbct, MR::AffineXf3f xfToSkull, const float isoValue )
{
    // SKrav: For now we just crop cbct with bbox. Some more sophisticated algorithm to leave only
    // volume around bones may be needed in the future.
    // const MR::FloatGrid& skullGrid = cbct->grid();
    // MR::FloatGrid insideBoneGrid = MR::MakeFloatGrid( skullGrid->deepCopy() );

    MR::Box3i newActiveBox( MR::Vector3i(), cbct.dimensions() );

    // for now for upper and lower together
    MR::Box3f bboxNearJaw;
    for ( const auto& jaw : { JawType::Upper, JawType::Lower } )
    {
        const auto& jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), jaw );
        const auto& jawScan = DataModel::getJawScan( DataModel::getActiveJawPair(), jaw );
        MR::Box3f box = jawScan->getBoundingBox();
        box = MR::transformed( box, jawObj->getCbctTransform() );
        bboxNearJaw.include( box );
    }

    MR::AffineXf3f xfToAlignedCroppedWithFull = MR::AffineXf3f::translation( bboxNearJaw.min );
    newActiveBox = toVoxelBox( bboxNearJaw, cbct.voxelSize() );
    MR::FloatGrid croppedGrid = MR::cropped( cbct.grid(), newActiveBox );

    MR::FloatGrid insideBoneGrid = croppedGrid;

    std::shared_ptr<MR::ObjectVoxels> insideBoneCbct = std::make_shared<MR::ObjectVoxels>();
    insideBoneCbct->construct( insideBoneGrid, cbct.voxelSize() );
    (void)insideBoneCbct->setIsoValue( isoValue ); // TODO: process potential error
    insideBoneCbct->setFrontColor( cbct.getFrontColor( false ), false );
    insideBoneCbct->setGlobalAlpha( cbct.getGlobalAlpha() );
    insideBoneCbct->setPickable( true );
    insideBoneCbct->setName( "CBCT part around bone" );
    insideBoneCbct->setWorldXf( xfToSkull.inverse() * xfToAlignedCroppedWithFull );
    insideBoneCbct->setVisible( false );

    // Parameters looking better in Smile Inspector color scheme
    MR::ObjectVoxels::VolumeRenderingParams volumeRenderingParams;
    volumeRenderingParams.lutType = MR::ObjectVoxels::VolumeRenderingParams::LutType::OneColor;
    volumeRenderingParams.oneColor = MR::Color::black();
    insideBoneCbct->setVolumeRenderingParams( volumeRenderingParams );

    return insideBoneCbct;
}

std::string CTBonesExtractionPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();

    if ( const auto checkCBCTScanExists = CBCTDataLoader::checkCBCTScanAvailable( DataModel::getActiveJawPair() );
         !checkCBCTScanExists )
        return checkCBCTScanExists.error();

    if ( const auto checkJawScanExists = DataModel::checkJawScanExists( DataModel::getActiveJawPair() );
         !checkJawScanExists )
        return checkJawScanExists.error();

    if ( !DataModel::checkJawScanExists( DataModel::getActiveJawPair(), JawType::Upper ) ||
         !DataModel::checkJawScanExists( DataModel::getActiveJawPair(), JawType::Lower ) )
    {
        // Hardly possible case in a real life (CT scan and only 1 jaw scan).
        return _tr( "Case must have scans for both jaws to extract bones." );
    }

    if ( !DataModel::hasTeeth( DataModel::getActiveJawPair(), JawType::Upper ) ||
         !DataModel::hasTeeth( DataModel::getActiveJawPair(), JawType::Lower ) )
    {
        return _tr( "Case must have segmented teeth on both jaws to extract bones." );
    }

    return "";
}

MR_REGISTER_RIBBON_ITEM( CTBonesExtractionPlugin )
