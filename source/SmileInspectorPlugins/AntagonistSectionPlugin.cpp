// This plugin tracks movements of teeth in final position mode.
// If a tooth is moved or selected for movement:
// 1) Multiple planes are constructed using its Buccal and Occlusal directions.
// 2) Section(s) of the antagonist teeth (or all teeth in the opposite jaw) are extracted along these planes.
// 3) The resulting section contours and decimated edge-only meshes are added as Ancillary objects.
// 4) All previously generated contours and meshes are removed.
// On deactivation, all Ancillary objects created by this plugin are deleted.
// It optionally limits processing to crown part, enables showing decimated meshes or just contours.

#include "AntagonistSectionPlugin.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/Arch.h"
#include "DataModel/DentalContainerThreadSafe.h"

#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonRegisterItem.h"

#include <tbb/parallel_for_each.h>

namespace
{
AntagonistTeethSectionPlugin* sInstance{ nullptr };
}

AntagonistTeethSectionPlugin::AntagonistTeethSectionPlugin() : SmileListenerPlugin( "Antagonist Section" )
{
    Logs::info( "AntagonistTeethSectionPlugin constructed" );
    sInstance = this;
}

AntagonistTeethSectionPlugin::~AntagonistTeethSectionPlugin()
{
    sInstance = nullptr;
}

AntagonistTeethSectionPlugin* AntagonistTeethSectionPlugin::instance()
{
    return sInstance;
}

namespace
{
// Fast plane vs AABB test using extreme corners along plane normal.
bool intersects( const MR::Plane3f& planeWorld, const MR::Box3f& boxWorld )
{
    const auto cornerMin = boxWorld.corner( MR::Box3f::getMinBoxCorner( planeWorld.n ) );
    const auto cornerMax = boxWorld.corner( MR::Box3f::getMaxBoxCorner( planeWorld.n ) );
    const float distanceMin = planeWorld.distance( cornerMin );
    const float distanceMax = planeWorld.distance( cornerMax );
    return distanceMin * distanceMax <= 0.0f;
}

// Builds a decimated copy of a mesh (optionally for a face region), then applies the world transform.
MR::Mesh prepareDecimatedMesh(
    const MR::Mesh& originalMesh, const MR::AffineXf3f& worldTransform, int targetFaceCount,
    const MR::FaceBitSet* regionFaces = nullptr )
{
    MR::Mesh meshCopy = originalMesh;

    MR::DecimateSettings decimateSettings;
    auto regionToUse = regionFaces ? *regionFaces : meshCopy.topology.getValidFaces();
    decimateSettings.maxDeletedFaces = int( regionToUse.count() ) - targetFaceCount;
    decimateSettings.region = &regionToUse;

    MR::decimateMesh( meshCopy, decimateSettings );
    meshCopy.transform( worldTransform );
    return meshCopy;
}
} // namespace

void AntagonistTeethSectionPlugin::cacheDecimatedMeshes_()
{
    Logs::info(
        "AntagonistTeethSectionPlugin::cacheDecimatedMeshes_ begin (target faces: {})", params_.decimateTargetFaces );

    decimatedCache_.clear();
    DentalContainerThreadSafe<std::shared_ptr<MR::ObjectMesh>> decimatedCache( decimatedCache_ );

    // Here, we want to decimate all teeth meshes (from both jaws)
    // (so when changing active jaw, meshes are ready without uncheking checkbox)
    const std::vector<std::shared_ptr<DataModel::Tooth>> antagonistTeeth = findAntagonistTeeth_( nullptr );
    tbb::parallel_for_each(
        antagonistTeeth.begin(), antagonistTeeth.end(),
        [&]( std::shared_ptr<DataModel::Tooth> antagonistTooth ) -> void
        {
            if ( !antagonistTooth || !antagonistTooth->meshPtr() )
                return;

            const MR::FaceBitSet* crownRegionPtr = ( params_.crownOnly && antagonistTooth->getCrownFaces() )
                ? &( *antagonistTooth->getCrownFaces() )
                : nullptr;

            // Create new mesh containing either full tooth or just crown region
            MR::Mesh regionMesh;
            regionMesh.addMeshPart( { *antagonistTooth->meshPtr(), crownRegionPtr } );

            // Decimate in tooth's own frame: shown with its world xf, it follows tooth wherever it stands
            MR::Mesh decimatedMesh =
                prepareDecimatedMesh( regionMesh, MR::AffineXf3f{}, params_.decimateTargetFaces, crownRegionPtr );

            // Prepare ObjectMesh holder
            auto decimatedObject = std::make_shared<MR::ObjectMesh>();
            decimatedObject->setMesh( std::make_shared<MR::Mesh>( std::move( decimatedMesh ) ) );
            decimatedObject->setAncillary( true );
            decimatedObject->setPickable( false );
            decimatedObject->setName( "Decimated_" + antagonistTooth->name() );
            decimatedObject->setEdgesColor( params_.decimatedMeshesEdgeColor );

            // Render as edges only
            decimatedObject->setVisualizeProperty(
                false, MR::MeshVisualizePropertyType::Faces, MR::ViewportMask::all() );
            decimatedObject->setVisualizeProperty(
                true, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );
            decimatedCache.set( antagonistTooth->getToothID(), decimatedObject );
        } );

    Logs::info( "AntagonistTeethSectionPlugin::cacheDecimatedMeshes_ cached {} items", decimatedCache.count() );
}

bool AntagonistTeethSectionPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();

    // Load parameters from config (if available)
    params_ = MLHelpers::getConfig<
        AntagonistTeethSectionPlugin::AntagonistTeethSectionPluginParams, "technical.AntagonistTeethSectionPlugin">();
    Logs::info(
        "AntagonistTeethSectionPlugin enabled with params: followTooth={}, sectionCount={}, showDecimatedMeshes={}, "
        "decimateTargetFaces={}, crownOnly={}, showContours={}",
        params_.followTooth, params_.sectionCount, params_.showDecimatedMeshes, params_.decimateTargetFaces,
        params_.crownOnly, params_.showContours );

    if ( params_.showDecimatedMeshes )
        cacheDecimatedMeshes_();

    // Subscribe to DataModel events to keep sections in sync with tooth changes
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // Teeth are picked and moved only in Final Position and Staging: leaving them closes this too
            if ( event.type() == Event::Type::WorkflowModeChanged && !AppState::isTeethEditingActive() )
            {
                enable( false );
                return;
            }

            if ( !movingTooth_ )
                return;

            const auto movingTooth = movingTooth_->asType<DataModel::Tooth>();
            if ( !movingTooth )
                return;

            // A picked pontic moves with an event of its own
            const bool xfChanged =
                event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::PonticsXfChanged;
            const bool meshChanged = event.type() == Event::Type::TeethMeshChanged;
            const bool statusChanged = event.type() == Event::Type::TeethStatusChanged;

            if ( xfChanged || meshChanged || statusChanged )
            {
                if ( const auto* data = reinterpret_cast<const EventDataTeethChanged*>( event.data() ) )
                {
                    for ( auto toothId : data->toothIds )
                    {
                        if ( toothId == movingTooth->getToothID() )
                        {
                            Logs::info( "AntagonistTeethSectionPlugin: model change received, updating sections..." );
                            updateAntagonistSections_();
                        }
                    }
                }
            }
        } );
    if ( const auto compassPlugin = ExperimentalCompassPlugin::instance() )
    {
        compassConnection_ = compassPlugin->signal.connect(
            [this]( const CompassEvent& event )
            {
                if ( event.type() != CompassEvent::Type::ChangeActiveObject &&
                     event.type() != CompassEvent::Type::ResetActiveObject )
                    return;

                // Any change of active object, to nothing included, lets go of tooth and its sections first
                const auto data = (const CompassEventData*)event.data();
                onToothTransformEnd_( data ? data->picked.obj : nullptr );
                clearOldContours_();
                if ( event.type() != CompassEvent::Type::ChangeActiveObject || !data || !data->picked )
                    return;

                if ( const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( data->picked.obj ) )
                {
                    onToothTransformStart_( toothObj );
                    Logs::info( "AntagonistTeethSectionPlugin: active tooth changed, updating sections..." );
                    updateAntagonistSections_();
                }
            } );

        if ( compassPlugin->isActive() )
        {
            if ( const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( compassPlugin->getPickedObject() ) )
            {
                onToothTransformStart_( toothObj );
                updateAntagonistSections_();
            }
        }
    }
    return true;
}

bool AntagonistTeethSectionPlugin::onSmilePluginDisable_()
{
    Logs::info( "AntagonistTeethSectionPlugin disabled" );

    clearOldContours_();

    compassConnection_.disconnect();
    dataConnection_.disconnect();
    onToothTransformEnd_( nullptr );
    jawPair_.reset();
    return true;
}

void AntagonistTeethSectionPlugin::preDraw_()
{
    // Animation moves teeth without any event
    for ( const auto& section : sections_ )
    {
        section.object->setXf( section.antagonistTooth->worldXf() );
        // Visibility of the tooth itself, not of its jaw: the sections are meant to be seen over a hidden jaw
        section.object->setVisibilityMask(
            section.antagonistTooth->parent() ? section.antagonistTooth->visibilityMask() : MR::ViewportMask{} );
    }
}

void AntagonistTeethSectionPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !movingTooth_ )
    {
        HelpersUI::WithStyle instructionStyle( SI::UI::cDialogInstructionStyle );
        ImGui::TextWrapped( "%s", _tr( "Select a tooth to see sections of its antagonists." ) );
    }

    bool needUpdate = false;
    bool needRecache = false;

    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        // In simple mode, we have only radio button:
        //     wireframe <--> planes
        // by default, wireframe is active

        int modeDecimatedMeshesMode = 0;
        int modeSectionContoursMode = 1;
        int activeMode = params_.showDecimatedMeshes ? 0 : 1;

        if ( SI::UI::radioButton( _tr( "Wireframes" ), &modeDecimatedMeshesMode, activeMode ) )
        {
            params_.showDecimatedMeshes = true;
            params_.showContours = false;
            needUpdate = true;
            Logs::info( "AntagonistTeethSectionPlugin: Show Decimated Meshes -> true, Show Section Contours -> false" );
            cacheDecimatedMeshes_();
        }
        SI::UI::setInfoTooltipIfHovered( _tr( "Show Decimated Meshes" ) );

        if ( SI::UI::radioButton( _tr( "Contours" ), &modeSectionContoursMode, activeMode ) )
        {
            params_.showDecimatedMeshes = false;
            params_.showContours = true;
            needUpdate = true;

            Logs::info( "AntagonistTeethSectionPlugin: Show Decimated Meshes -> false, Show Section Contours -> true" );
            updateAntagonistSections_();
        }
        SI::UI::setInfoTooltipIfHovered( _tr( "Show Section Contours" ) );
    }
    else
    {
        // Developer-mode UI controls for plugin behavior

        if ( SI::UI::checkbox( _tr( "Follow selected tooth" ), &params_.followTooth ) )
        {
            needUpdate = true;
            Logs::info( "AntagonistTeethSectionPlugin: Follow selected tooth -> {}", params_.followTooth );
        }
        if ( ImGui::InputInt( _tr( "Section Count" ), &params_.sectionCount ) )
        {
            needUpdate = true;
            Logs::info( "AntagonistTeethSectionPlugin: Section Count -> {}", params_.sectionCount );
        }
        if ( SI::UI::checkbox( _tr( "Show Decimated Meshes" ), &params_.showDecimatedMeshes ) )
        {
            needUpdate = true;
            needRecache = true;
            Logs::info( "AntagonistTeethSectionPlugin: Show Decimated Meshes -> {}", params_.showDecimatedMeshes );
        }
        if ( ImGui::InputInt( _tr( "Decimated Target Face Count" ), &params_.decimateTargetFaces ) )
        {
            needUpdate = true;
            needRecache = true;
            Logs::info(
                "AntagonistTeethSectionPlugin: Decimated Target Face Count -> {}", params_.decimateTargetFaces );
        }

        if ( SI::UI::checkbox( _tr( "Show Section Contours" ), &params_.showContours ) )
        {
            updateAntagonistSections_();
        }

        if ( SI::UI::checkbox( _tr( "Crown Only" ), &params_.crownOnly ) )
        {
            needUpdate = true;
            needRecache = true;
            Logs::info( "AntagonistTeethSectionPlugin: Crown Only -> {}", params_.crownOnly );
        }

        if ( SI::UI::checkbox( _tr( "Arch mode (arch normal)" ), &params_.archMode ) )
        {
            needUpdate = true;
        }
    }

    if ( needUpdate )
    {
        if ( params_.showDecimatedMeshes && needRecache )
            cacheDecimatedMeshes_();
        updateAntagonistSections_();
    }
}

void AntagonistTeethSectionPlugin::onToothTransformStart_( const std::shared_ptr<MR::Object>& object )
{
    // Track currently moving tooth and clear previous visuals
    if ( auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( object ) )
    {
        movingTooth_ = object;
        movingToothId_ = tooth->getToothID();
        // Logs::info( "AntagonistTeethSectionPlugin: moving tooth started -> {}", movingToothId_.toString() );
        clearOldContours_();
    }
}

void AntagonistTeethSectionPlugin::onToothTransformEnd_( const std::shared_ptr<MR::Object>& )
{
    // Logs::info( "AntagonistTeethSectionPlugin: moving tooth finished" );
    movingTooth_.reset();
    movingToothId_ = {};
}

std::string AntagonistTeethSectionPlugin::disableReason_() const
{
    if ( !AppState::isTeethEditingActive() )
        return s_tr( "Open Final Position or Staging to see sections of antagonists." );
    return SmileBasePlugin::disableReason_();
}

// Core update: creates section polylines (optionally), and optionally shows decimated edge-only antagonist meshes.
// It supports two modes:
//  - followTooth=true: use planes built from the moving tooth dental axes;
//  - followTooth=false: use planes built from each antagonist tooth, but only keep planes that intersect moving tooth
//  box.
// In both modes, decimated antagonists are shown only for teeth that actually produce at least one section path.
void AntagonistTeethSectionPlugin::updateAntagonistSections_()
{
    // Sections of a tooth let go of are gone too, whatever asks for an update
    clearOldContours_();
    if ( !movingTooth_ )
        return;

    // Compute moving tooth world transform and its world-space bounding box
    const MR::AffineXf3f movingToothWorldTransform = movingTooth_->worldXf();
    const MR::Box3f movingToothWorldBox = std::dynamic_pointer_cast<DataModel::Tooth>( movingTooth_ )
                                              ->meshPtr()
                                              ->computeBoundingBox( &movingToothWorldTransform );

    // Choose reference for plane construction
    const std::shared_ptr<MR::Object> referenceForPlanes = params_.followTooth ? movingTooth_ : nullptr;

    int totalContoursAdded = 0;
    int totalAntagonistsShown = 0;

    // Iterate over antagonist teeth
    for ( const auto& antagonistTooth : findAntagonistTeeth_( movingTooth_ ) )
    {
        if ( !antagonistTooth || !antagonistTooth->meshPtr() )
            continue;

        { // Plane may cross teeth form the other side of a jaw,
            // i.e. when moving fdi 46, planes may cross both 26 and 46, which is not desired for us
            const MR::Vector3f aPt = antagonistTooth->worldXf()( antagonistTooth->meshPtr()->findCenterFromBBox() );
            const MR::Vector3f bPt = movingToothWorldBox.center();
            const float drSq = ( aPt - bPt ).lengthSq();
            if ( drSq > params_.drLimIrrelevantCrosses * params_.drLimIrrelevantCrosses )
            {
                continue;
            }
        }

        const MR::AffineXf3f antagonistWorldXf = antagonistTooth->worldXf();
        const auto planesToUse = generatePlanes_( referenceForPlanes ? referenceForPlanes : antagonistTooth );
        bool anyContoursForAntagonist = false;

        for ( const auto& planeWorld : planesToUse )
        {
            // In non-follow mode, skip planes that do not intersect moving tooth world box at all
            if ( !params_.followTooth && !intersects( planeWorld, movingToothWorldBox ) )
                continue;

            // Restrict to crown if requested
            const MR::FaceBitSet regionFaces = ( params_.crownOnly && antagonistTooth->getCrownFaces() )
                ? *antagonistTooth->getCrownFaces()
                : antagonistTooth->meshPtr()->topology.getValidFaces();

            // Convert the plane to antagonist local space
            const MR::Plane3f planeLocal = invTransformed( planeWorld, antagonistWorldXf );

            // Extract paths of plane-mesh intersection
            const auto sectionPaths = extractPlaneSections( { *antagonistTooth->meshPtr(), &regionFaces }, planeLocal );
            if ( sectionPaths.empty() )
                continue;

            anyContoursForAntagonist = true;

            // Optionally create polyline objects for each extracted path
            if ( params_.showContours )
            {
                for ( const auto& path : sectionPaths )
                {
                    MR::Polyline3 polyline;
                    polyline.addFromSurfacePath( *antagonistTooth->meshPtr(), path );

                    auto lineObject = std::make_shared<MR::ObjectLines>();
                    lineObject->setPolyline( std::make_shared<MR::Polyline3>( polyline ) );
                    lineObject->setAncillary( true );
                    lineObject->setPickable( false );
                    lineObject->setFrontColor( params_.followTooth ? MR::Color::green() : MR::Color::red(), true );
                    lineObject->setName( "AntagonistSection" );

                    addSection_( antagonistTooth, std::move( lineObject ) );
                    ++totalContoursAdded;
                }
            }
        }

        // Show a cached decimated mesh only if this antagonist produced at least one contour
        if ( params_.showDecimatedMeshes && anyContoursForAntagonist )
        {
            if ( const auto& decimatedMesh = decimatedCache_[antagonistTooth->getToothID()] )
            {
                addSection_( antagonistTooth, decimatedMesh->clone() );
                ++totalAntagonistsShown;
            }
            else
            {
                Logs::warn( "AntagonistTeethSectionPlugin: no decimated cache for tooth {}", antagonistTooth->name() );
            }
        }
    }

    Logs::info(
        "AntagonistTeethSectionPlugin::updateAntagonistSections_: contours={}, decimated shown={}, "
        "followTooth={}, sectionCount={}, crownOnly={}, showContours={}, showDecimated={}",
        totalContoursAdded, totalAntagonistsShown, params_.followTooth, params_.sectionCount, params_.crownOnly,
        params_.showContours, params_.showDecimatedMeshes );
}

// Build planes using local buccal/occlusal/mesial axes around tooth center.
std::vector<MR::Plane3f> AntagonistTeethSectionPlugin::generatePlanesAroundTooth_(
    const std::shared_ptr<MR::Object>& toothObject ) const
{
    auto toothPtr = std::dynamic_pointer_cast<DataModel::Tooth>( toothObject );
    if ( !toothPtr || !toothPtr->meshPtr() )
        return {};

    // Local axes (normalized)
    const MR::Vector3f buccalDirLocal = toothPtr->getBuccalDirection();
    const MR::Vector3f occlusalDirLocal = toothPtr->getOcclusalDirection();
    const MR::Vector3f mesialDirLocal = toothPtr->getMesialDirection();

    // Plane normal is orthogonal to buccal and occlusal, taken to world as moved tooth stands
    const MR::Vector3f planeNormalWorld =
        ( toothPtr->worldXf().A * cross( buccalDirLocal, occlusalDirLocal ) ).normalized();

    // Center in world space
    const MR::Vector3f centerWorld = toothPtr->worldXf()( toothPtr->getOrigin() );

    // Half-span along mesial for spacing
    const MR::VertId maxAlongMesial = MR::findDirMax( mesialDirLocal, *toothPtr->meshPtr() );
    const MR::VertId maxAlongNegMesial = MR::findDirMax( -mesialDirLocal, *toothPtr->meshPtr() );

    float halfSpanAlongMesial = 0.0f;
    if ( maxAlongMesial.valid() && maxAlongNegMesial.valid() )
    {
        halfSpanAlongMesial =
            dot( toothPtr->meshPtr()->points[maxAlongMesial] - toothPtr->meshPtr()->points[maxAlongNegMesial],
                 mesialDirLocal ) *
            0.5f;
    }

    const int sidePlaneCount = params_.sectionCount;
    const float stepWorld = ( sidePlaneCount >= 0 ) ? ( halfSpanAlongMesial / float( sidePlaneCount + 1 ) ) : 0.0f;

    std::vector<MR::Plane3f> planesOut;
    planesOut.reserve( 1 + sidePlaneCount * 2 );

    // Central plane
    planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormalWorld, centerWorld ) );

    // Symmetric offsets along cross(buccal, occlusal)
    for ( int i = 1; i <= sidePlaneCount; ++i )
    {
        const MR::Vector3f offset = planeNormalWorld * ( stepWorld * float( i ) );
        planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormalWorld, centerWorld + offset ) );
        planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormalWorld, centerWorld - offset ) );
    }

    return planesOut;
}

// Build planes using jaw arch normal and global occlusal direction.
// Falls back to generatePlanesAroundTooth_ if arch is unavailable or invalid.
std::vector<MR::Plane3f> AntagonistTeethSectionPlugin::generatePlanesUsingArch_(
    const std::shared_ptr<MR::Object>& toothObject ) const
{
    if ( params_.sectionCount < 1 )
        return {};

    auto toothPtr = std::dynamic_pointer_cast<DataModel::Tooth>( toothObject );
    if ( !toothPtr || !toothPtr->meshPtr() )
        return {};

    const MR::Vector3f centerWorld = toothPtr->worldXf()( toothPtr->getOrigin() );

    const JawType jawType = toothPtr->getToothID().jawType();
    const auto archHolder = DataModel::getArch( jawPair_, jawType );
    if ( !archHolder )
    {
        Logs::warn( "AntagonistTeethSectionPlugin::generatePlanesUsingArch_: arch holder is null" );
        return generatePlanesAroundTooth_( toothObject );
    }
    const auto archForm = archHolder->getArchForm();
    if ( !archForm )
    {
        Logs::warn( "AntagonistTeethSectionPlugin::generatePlanesUsingArch_: arch form is null" );
        return generatePlanesAroundTooth_( toothObject );
    }

    // Arch lies in its own frame: tooth center goes there to find t, arch directions come back to world
    const MR::AffineXf3f archXf = archHolder->worldXf();
    const float tOnArch = archForm->getClosestPoint( archXf.inverse()( centerWorld ) );
    const MR::Vector3f archOuter = archXf.linearOnly( archForm->outerOrthoNorm( tOnArch ) ).normalized();
    const MR::Vector3f archNormal = archXf.linearOnly( archForm->getBasePlane().n ).normalized();

    if ( archOuter.lengthSq() == 0.0f || archNormal.lengthSq() == 0.0f )
    {
        Logs::warn( "AntagonistTeethSectionPlugin::generatePlanesUsingArch_: invalid arch outer or normal dir" );
        return generatePlanesAroundTooth_( toothObject );
    }

    // Plane normal is arch tangent: cuts across arch as it stands on screen
    const MR::Vector3f planeNormal = cross( archOuter, archNormal ).normalized();

    // Keep spacing logic consistent: measure half-span along mesial axis
    const MR::Vector3f mesialDirLocal = toothPtr->getMesialDirection().normalized();
    const MR::VertId vPos = MR::findDirMax( mesialDirLocal, *toothPtr->meshPtr() );
    const MR::VertId vNeg = MR::findDirMax( -mesialDirLocal, *toothPtr->meshPtr() );

    float halfSpanAlongMesial = 0.0f;
    if ( vPos.valid() && vNeg.valid() )
    {
        halfSpanAlongMesial =
            dot( toothPtr->meshPtr()->points[vPos] - toothPtr->meshPtr()->points[vNeg], mesialDirLocal ) * 0.5f;
    }

    const int sidePlaneCount = params_.sectionCount;
    const float stepWorld = ( sidePlaneCount >= 0 ) ? ( halfSpanAlongMesial / float( sidePlaneCount + 1 ) ) : 0.0f;

    std::vector<MR::Plane3f> planesOut;
    planesOut.reserve( 1 + sidePlaneCount * 2 );

    // Central plane
    planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormal, centerWorld ) );

    // Parallel offsets along the plane normal
    for ( int i = 1; i <= sidePlaneCount; ++i )
    {
        const MR::Vector3f offset = planeNormal * ( stepWorld * float( i ) );
        planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormal, centerWorld + offset ) );
        planesOut.push_back( MR::Plane3f::fromDirAndPt( planeNormal, centerWorld - offset ) );
    }

    return planesOut;
}

// Master selection between arch-based and tooth-axes-based plane generation.
std::vector<MR::Plane3f> AntagonistTeethSectionPlugin::generatePlanes_(
    const std::shared_ptr<MR::Object>& toothObject ) const
{
    return params_.archMode ? generatePlanesUsingArch_( toothObject ) : generatePlanesAroundTooth_( toothObject );
}

void AntagonistTeethSectionPlugin::addSection_(
    const std::shared_ptr<DataModel::Tooth>& antagonistTooth, std::shared_ptr<MR::Object> sectionObject )
{
    sectionObject->setXf( antagonistTooth->worldXf() );
    MR::SceneRoot::get().addChild( sectionObject );
    sections_.push_back( { antagonistTooth, std::move( sectionObject ) } );
}

void AntagonistTeethSectionPlugin::clearOldContours_()
{
    for ( const auto& section : sections_ )
        section.object->detachFromParent();
    sections_.clear();
    Logs::info( "AntagonistTeethSectionPlugin: cleared previous ancillary children" );
}

std::vector<std::shared_ptr<DataModel::Tooth>> AntagonistTeethSectionPlugin::findAntagonistTeeth_(
    const std::shared_ptr<MR::Object>& referenceTooth = nullptr )
{
    const auto toothPtr = std::dynamic_pointer_cast<DataModel::Tooth>( referenceTooth );
    if ( referenceTooth && !toothPtr )
    {
        Logs::warn( "AntagonistTeethSectionPlugin::findAntagonistTeeth_: reference is non-empty but not a tooth" );
        return {};
    }

    // Pontics included: one standing opposite is antagonist as much as a tooth
    DentalContainer<std::shared_ptr<DataModel::Tooth>> allTeethOnOppositeJawOrBothJaws;
    if ( toothPtr )
    {
        const JawType oppositeJaw = getOppositeJaw( toothPtr->getToothID().jawType() );
        allTeethOnOppositeJawOrBothJaws = DataModel::getTeeth( jawPair_, oppositeJaw, DataModel::ExactToothType::Any );
    }
    else
    {
        allTeethOnOppositeJawOrBothJaws =
            DataModel::getTeeth( jawPair_, JawType::Unknown, DataModel::ExactToothType::Any );
    }

    std::vector<std::shared_ptr<DataModel::Tooth>> result;
    result.reserve( allTeethOnOppositeJawOrBothJaws.count() );
    for ( const auto& candidateTooth : allTeethOnOppositeJawOrBothJaws )
    {
        result.push_back( *candidateTooth );
    }
    return result;
}

MR_REGISTER_RIBBON_ITEM( AntagonistTeethSectionPlugin );
