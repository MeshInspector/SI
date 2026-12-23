#include "AttachmentsLibraryEditorPlugin.h"

#include "SmileInspectorCommonPlugins/AttachmentChecksUI.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "DataModelUtils/i18n.h"

#include "Geometry/VectorUtils.h"

#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"

constexpr const char* cLastFolderHintKey = "LastLoadedAttachmentsEditor";

static MR::FaceBitSet getCodirectFBV( const MR::Mesh& mesh, const MR::Vector3f& dir, const float critDot )
{
    const MR::FaceBitSet& validFBV = mesh.topology.getValidFaces();
    MR::FaceBitSet codirectFBV( validFBV.size(), false );

    MR::BitSetParallelFor(
        validFBV,
        [&]( const MR::FaceId f )
        {
            if ( MR::dot( mesh.normal( f ), dir ) > critDot )
            {
                codirectFBV.set( f, true );
            }
        } );

    return codirectFBV;
}

// Typically touching region is a facet
static MR::FaceBitSet sDetectTouchingRegion(
    const MR::Mesh& attachment, const MR::Vector3f& toToothDir, const MR::FaceId pickedFace )
{
    const MR::FaceBitSet codirectFBV = getCodirectFBV( attachment, toToothDir, 0.99f );
    std::vector<MR::FaceBitSet> componentsFBV = MR::MeshComponents::getAllComponents( { attachment, &codirectFBV } );
    for ( auto& component : componentsFBV )
    {
        if ( component.test( pickedFace ) )
        {
            return std::move( component );
        }
    }

    return {};
}

AttachmentsLibraryEditorPlugin::AttachmentsLibraryEditorPlugin() : PluginParent( "Attachments Library Editor Plugin" )
{}

bool AttachmentsLibraryEditorPlugin::onSmilePluginEnable_()
{
    assert( !attachmentBasis_.has_value() );
    assert( pathToAttachment_.empty() );

    // 99% time required default setting
    centralPointIsOnFacet_ = true;

    return true;
}

bool AttachmentsLibraryEditorPlugin::onSmilePluginDisable_()
{
    attachmentBasis_.reset();
    pathToAttachment_.clear();

    if ( currentAttachment_ )
    {
        currentAttachment_->detachFromParent();
        currentAttachment_.reset();
    }

    return true;
}

bool AttachmentsLibraryEditorPlugin::onMouseDown_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    auto [obj, pick] = viewport.pick_render_object();
    if ( obj == currentAttachment_ )
    {
        updatePosition_( *currentAttachment_->meshPtr(), pick.point, centralPointIsOnFacet_ );
        updateBasisGfx_();
        return true;
    }

    return false;
}

void AttachmentsLibraryEditorPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( ImGui::Button( _tr( "Load attachment" ) ) )
    {
        MR::FileParameters params;
        params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );
        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& path )
            {
                auto mayBeMesh = MR::MeshLoad::fromAnySupportedFormat( path );
                if ( mayBeMesh.has_value() )
                {
                    LastFolderHelper::setLastFolder( cLastFolderHintKey, path.parent_path() );
                    MR::CommandLoop::appendCommand(
                        [this, path, meshPtr = std::make_shared<MR::Mesh>( std::move( mayBeMesh.value() ) )]
                        {
                            makeAttachmentObj_( meshPtr );

                            pathToAttachment_ = path;

                            MR::getViewerInstance().preciseFitDataViewport(
                                MR::ViewportMask::all(), MR::FitDataParams( 0.8f ) );
                            attachmentBasis_.reset();

                            // Typical default
                            centralPointIsOnFacet_ = true;

                            if ( basisGfx_ )
                            {
                                basisGfx_->detachFromParent();
                                basisGfx_.reset();
                            }

                            readShapeMeta_( path );
                        } );
                }
            },
            params );
    }

    if ( currentAttachment_ )
    {
        ImGui::Text( "%s: %s", _tr( "Loaded" ), MR::utf8string( pathToAttachment_.stem() ).c_str() );
        ImGui::Spacing();

        ImGui::Text( "%s", _tr( "Click on tooth touching facet." ) );

        if ( SI::UI::checkbox( _tr( "Point on Facet" ), &centralPointIsOnFacet_ ) )
        {
            if ( attachmentBasis_.has_value() )
            {
                updatePosition_(
                    *currentAttachment_->meshPtr(), attachmentBasis_.value().point, centralPointIsOnFacet_ );
                updateBasisGfx_();
            }
        }

        if ( attachmentBasis_.has_value() )
        {
            if ( ImGui::Button( _tr( "Rotate 45 degrees" ) ) )
            {
                DataModel::AttachmentBasis& basis = attachmentBasis_.value();
                basis.upDir = MR::Matrix3f::rotation( basis.toothDir, MR::PI_F / 4.f ) * basis.upDir;
                updateBasisGfx_();
            }

            ImGui::Separator();

            drawVolumeModifierChoice_();
            ImGui::Separator();
            drawCheckExceptions_();
            ImGui::Separator();

            if ( ImGui::Button( _tr( "Save" ) ) )
            {
                exportOrientation_();
            }
        }
    }
}

void AttachmentsLibraryEditorPlugin::readShapeMeta_( const std::filesystem::path& meshPath )
{
    attachmentBasis_.reset();
    volumeModificationParams_ = {};
    checkExceptions_ = {};

    std::filesystem::path jsonPath = meshPath;
    jsonPath.replace_extension( ".json" );
    std::error_code ec;
    if ( !std::filesystem::exists( jsonPath, ec ) )
        return;

    const auto root = MR::deserializeJsonValue( jsonPath );
    if ( !root || !root->isObject() )
    {
        Logs::error(
            "Attachments library editor: {} is not read: {}", PathUtils::pathToString( jsonPath ),
            root ? std::string( "not an object" ) : root.error() );
        MR::pushNotification(
            { .text = fmt::format(
                  f_tr( "Cannot load {}: {}" ), PathUtils::pathToString( jsonPath.filename() ),
                  root ? std::string( "not an object" ) : root.error() ),
              .type = MR::NotificationType::Error } );
        return;
    }
    if ( root->isMember( ATTACHMENT_BASIS ) )
    {
        attachmentBasis_ =
            MLHelpers::JsonReflection::deserializeObject<DataModel::AttachmentBasis>( ( *root )[ATTACHMENT_BASIS] );
        updateBasisGfx_();
    }
    if ( root->isMember( VOLUME_MODIFICATION_PARAMS ) )
        MLHelpers::JsonReflection::deserializeObject(
            volumeModificationParams_, ( *root )[VOLUME_MODIFICATION_PARAMS] );
    checkExceptions_ = DataModel::AttachmentCheckExceptions::fromJson( *root, PathUtils::pathToString( jsonPath ) );
}

void AttachmentsLibraryEditorPlugin::drawCheckExceptions_()
{
    ImGui::Text( "%s", _tr( "Default checks:" ) );
    ImGui::SameLine();
    SI::UI::infoImageWithTooltip(
        _tr( "The checks an attachment of this shape starts with when it is placed; Place Attachments can change "
             "them for each attachment. A check runs only when it is also switched on in the Checks tab of Place "
             "Attachments." ) );
    AttachmentChecksUI::drawCheckExceptions( checkExceptions_, _tr( "No checks for this shape" ) );
}

void AttachmentsLibraryEditorPlugin::updatePosition_(
    const MR::Mesh& mesh, const MR::Vector3f& pickPoint, const bool onFacet )
{
    const MR::MeshProjectionResult mpr = MR::findProjection( pickPoint, mesh );
    const MR::MeshTriPoint mtp = mpr.mtp( mesh.topology );
    const MR::FaceId& pickedFace = mpr.proj.face;
    // Convert to mtp to find better normal in case we placed point not to facet.
    // Some attachments to not have facets ( just triangles approximating curvy surface like "Activator type 8.stl"
    // file.)
    MR::Vector3f n = onFacet ? mesh.normal( pickedFace ) : mesh.normal( mtp );

    MR::FaceBitSet fbvTouching = sDetectTouchingRegion( mesh, n, pickedFace );
    assert( fbvTouching.test( pickedFace ) );
    MR::VertBitSet vbvTouching = MR::getIncidentVerts( mesh.topology, fbvTouching );

    currentAttachment_->selectFaces( fbvTouching );

    MR::Mesh selectedCopy;
    selectedCopy.addMeshPart( { mesh, &fbvTouching } );

    // Little subdivision to get comparable triangles for better directions detection
    MR::SubdivideSettings subdivideSettings;
    subdivideSettings.maxEdgeLen = 0.1f;
    subdivideSettings.maxEdgeSplits = 10000000;
    MR::subdivideMesh( selectedCopy, subdivideSettings );

    MR::PointAccumulator accum;
    // This is more stable than just vertices (weights used inside proportional to triangles area)
    MR::accumulateFaceCenters( accum, selectedCopy );

    MR::AffineXf3f xf = accum.getBasicXf3f();
    std::array<MR::Vector3f, 3> candidates = {
        xf.A * MR::Vector3f::plusX(), xf.A * MR::Vector3f::plusY(), xf.A * MR::Vector3f::plusZ() };

    auto bestPerpendicularIt = std::min_element(
        std::begin( candidates ), std::end( candidates ), [&n]( const MR::Vector3f& dir1, const MR::Vector3f& dir2 )
        { return std::abs( MR::dot( n, dir1 ) ) < std::abs( MR::dot( n, dir2 ) ); } );

    // We just do not know which perpendicular stands for up-down
    // User must fix it manually.
    MR::Vector3f upDir = *bestPerpendicularIt;
    // Ensure strict perpendicularity
    upDir = VectorUtils::normalComponentOfTo( upDir, n ).normalized();

    // User may be not very accurate in clicking central point
    // Lets improve it.
    MR::Vector3f centralPoint = MR::findProjection( xf( MR::Vector3f() ), mesh ).proj.point;
    attachmentBasis_.emplace( DataModel::AttachmentBasis{ .point = centralPoint, .toothDir = n, .upDir = upDir } );
}

void AttachmentsLibraryEditorPlugin::updateBasisGfx_()
{
    const DataModel::AttachmentBasis& basis = attachmentBasis_.value();

    if ( basisGfx_ )
    {
        basisGfx_->detachFromParent();
        basisGfx_.reset();
    }

    basisGfx_ = std::make_shared<MR::Object>();
    currentAttachment_->addChild( basisGfx_ );
    std::shared_ptr<MR::ObjectMesh> sphereGfx = std::make_shared<MR::ObjectMesh>();
    sphereGfx->setPickable( false );
    sphereGfx->setAncillary( true );
    sphereGfx->setFrontColor( MR::Color::green(), false );
    std::shared_ptr<MR::Mesh> sphereMesh = std::make_shared<MR::Mesh>( MR::makeUVSphere( 0.05f ) );
    sphereMesh->transform( MR::AffineXf3f::translation( basis.point ) );
    sphereGfx->setMesh( std::move( sphereMesh ) );

    basisGfx_->addChild( sphereGfx );

    auto addAxisGfx = []( MR::Object& parent, const MR::Vector3f& c, const MR::Vector3f& dir, const char caption[] )
    {
        constexpr float cAxisLength = 5.f;
        std::shared_ptr<MR::ObjectLines> dirGfx = std::make_shared<MR::ObjectLines>();
        dirGfx->setPickable( false );
        dirGfx->setAncillary( true );
        MR::Vector3f endPoint = c + cAxisLength * dir;
        dirGfx->setPolyline( std::make_shared<MR::Polyline3>( MR::Contours3f{ { c, endPoint } } ) );
        std::shared_ptr<MR::ObjectLabel> dirLabel = std::make_shared<MR::ObjectLabel>();
        dirLabel->setLabel( MR::PositionedText( caption, endPoint ) );
        dirGfx->addChild( dirLabel );
        parent.addChild( dirGfx );
    };

    addAxisGfx( *basisGfx_, basis.point, basis.upDir, _tr( "Up" ) );
    addAxisGfx( *basisGfx_, basis.point, MR::cross( basis.toothDir, basis.upDir ), _tr( "Right" ) );
    addAxisGfx( *basisGfx_, basis.point, -basis.toothDir, _tr( "From tooth" ) );
}

void AttachmentsLibraryEditorPlugin::makeAttachmentObj_( std::shared_ptr<MR::Mesh> mesh )
{
    if ( currentAttachment_ )
    {
        currentAttachment_->detachFromParent();
        currentAttachment_.reset();
    }
    currentAttachment_ = std::make_shared<MR::ObjectMesh>();
    currentAttachment_->setMesh( std::move( mesh ) );
    currentAttachment_->setFlatShading( true );
    currentAttachment_->setFrontColor( MR::Color( 0.7f, 0.7f, 1.f ), false );
    MR::SceneRoot::get().addChild( currentAttachment_ );
}

void AttachmentsLibraryEditorPlugin::exportOrientation_()
{
    std::filesystem::path folder = pathToAttachment_.parent_path();
    std::filesystem::path file = pathToAttachment_.filename();
    file.replace_extension( ".json" );

    const DataModel::AttachmentBasis& basis = attachmentBasis_.value();

    // the shape may carry fields of its own beside the orientation, such as the checks it takes no part in
    Json::Value root;
    std::error_code existsError;
    if ( std::filesystem::exists( folder / file, existsError ) )
    {
        auto existingRoot = MR::deserializeJsonValue( folder / file );
        if ( existingRoot && existingRoot->isObject() )
            root = std::move( *existingRoot );
        else
            Logs::warn(
                "Attachment shape json {} is not read, written anew", PathUtils::pathToString( folder / file ) );
    }
    root[ATTACHMENT_BASIS] = MLHelpers::JsonReflection::serializeObject( basis );
    root[VOLUME_MODIFICATION_PARAMS] = MLHelpers::JsonReflection::serializeObject( volumeModificationParams_ );
    checkExceptions_.writeInto( root );

    try
    {
        std::ofstream out;
        out.exceptions( std::ofstream::badbit | std::ofstream::failbit );
        out.open( folder / file );

        out << root;
        out.flush();
        out.close();
    }
    catch ( const std::exception& e )
    {
        // Only errno brings meaningful information!
        std::string msg = fmt::format( f_tr( "Failed to write basis: {}" ), strerror( errno ) );
        MR::pushNotification( { .text = msg, .type = MR::NotificationType::Error } );

        // Log also what
        Logs::error( "{}", msg + " (" + MR::systemToUtf8( e.what() ) + ")" );
    }
}

void AttachmentsLibraryEditorPlugin::drawVolumeModifierChoice_()
{
    ImGui::Text( "%s", _tr( "Volume modification:" ) );

    int currentModificationType = (int)volumeModificationParams_.defaultVolumeModificationType;
    int modificationType = currentModificationType;

    {
        const auto label = s_tr( "Additive" ) + "##editor";
        SI::UI::radioButton(
            label.c_str(), &modificationType, (int)DataModel::Attachment::VolumeModificationType::VOLUME_ADD );
    }

    {
        const auto label = s_tr( "Subtractive" ) + "##editor";
        SI::UI::radioButton(
            label.c_str(), &modificationType, (int)DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT );
    }

    {
        const auto label = s_tr( "Nothing" ) + "##editor";
        SI::UI::radioButton(
            label.c_str(), &modificationType,
            (int)DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION );
    }

    if ( modificationType != currentModificationType )
    {
        volumeModificationParams_.defaultVolumeModificationType =
            (DataModel::Attachment::VolumeModificationType)modificationType;
    }
}

MR_REGISTER_RIBBON_ITEM( AttachmentsLibraryEditorPlugin )
