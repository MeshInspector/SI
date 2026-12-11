#include "AttachCTRootsPlugin.h"

#include "../MatchTeethPlugin.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DentalGeometry/CBCT/AttachCTRoots.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/LibrariesTeethManager.h"

#include "DataModel/CTTooth.h"
#include "DataModel/Library.h"
#include "DataModel/SkullVoxels.h"
#include "DataModel/Tooth.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPointToPointAligningTransform.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonRegisterItem.h"

// #pragma optimize( "", off )

namespace
{
constexpr const char* ATTACHCTROOTS_PLUGIN_NAME = "Attach CT Roots";
AttachCTRootsPlugin* sInstance{ nullptr };
} // namespace

AttachCTRootsPlugin::AttachCTRootsPlugin()
  : SmileBasePlugin( ATTACHCTROOTS_PLUGIN_NAME, WorkflowType::None, MR::StatePluginTabs::Other )
{
    sInstance = this;
}

AttachCTRootsPlugin::~AttachCTRootsPlugin()
{
    sInstance = nullptr;
}

AttachCTRootsPlugin* AttachCTRootsPlugin::instance()
{
    return sInstance;
}

Workflow::IWorkflowState::Work AttachCTRootsPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& /*jawPair*/ )
{
    return IWorkflowState::Work();
}

std::string AttachCTRootsPlugin::disableReason_() const
{
    bool anyMergeable = false;
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto& availableJaws = DataModel::getActiveJawTypes();
    for ( const auto jawType : availableJaws )
    {
        if ( const auto& teethContainer = DataModel::getTeeth( jawPair, jawType ); !teethContainer.empty() )
        {
            if ( const auto& ctTeethContainer = DataModel::getCTTeeth( jawPair, jawType ); !ctTeethContainer.empty() )
            {
                anyMergeable = true;

                const auto& jawObj = DataModel::getJaw( jawPair, jawType );
                if ( !jawObj || !jawObj->isAlignedToCbct() )
                    return _tr( "Align IO scans to CBCT first." );
            }
        }
    }
    return anyMergeable ? std::string() : _tr( "Not enougth data: teeth or CBCT teeth" );
}

bool AttachCTRootsPlugin::onSmilePluginEnable_()
{
    improveConnectionSurfacePart_ = false;
    MR::getViewerInstance().getGlobalHistoryStore()->clear();
    params_ = MLHelpers::getConfig<CBCT::ReplaceRootsParam, "technical.CBCT.ReplaceRootsParam">();
    return true;
}

bool AttachCTRootsPlugin::onSmilePluginDisable_()
{
    // The base reset shows only the trees, so the teeth this mode hid one by one have to be put back here
    if ( mismatchedMode_ )
        setMismatchedMode_( false );
    mismatchedCrownId_ = {};
    mismatchedRootId_ = {};
    mismatchedLibraryRootPicked_ = false;
    MR::getViewerInstance().getGlobalHistoryStore()->clear();
    saveActivityDurationMetric_();
    return true;
}

void AttachCTRootsPlugin::drawDialogContent_( ImGuiContext* )
{
    const float buttonWidth1 = ImGuiHelpers::calcItemWidth( 1 );

    SI::UI::sectionHeaderInline( s_tr( "Smoothing of manual and library roots" ) );
    SI::UI::slider( _tr( "Manual: inflate" ), params_.relaxInflateIterations, 0, 100 );
    SI::UI::setInfoTooltipIfHovered(
        _tr( "Inflate-relax passes for roots extracted in CBCT Segmentation and for library roots." ) );

    SI::UI::slider( _tr( "Manual: keep volume" ), params_.relaxKeepVolumeIterations, 0, 100 );
    SI::UI::setInfoTooltipIfHovered(
        _tr( "Volume-preserving relax passes for roots extracted in CBCT Segmentation and for library roots." ) );

    SI::UI::sectionHeaderInline( s_tr( "Smoothing of AI roots" ) );
    SI::UI::slider( _tr( "AI: inflate" ), params_.aiRootsRelaxInflateIterations, 0, 100 );
    SI::UI::setInfoTooltipIfHovered(
        _tr( "Inflate-relax passes for roots from AI CBCT segmentation. 0 skips this pass." ) );

    SI::UI::slider( _tr( "AI: keep volume" ), params_.aiRootsRelaxKeepVolumeIterations, 0, 100 );
    SI::UI::setInfoTooltipIfHovered(
        _tr( "Volume-preserving relax passes for roots from AI CBCT segmentation. 0 skips this pass." ) );

    if ( SI::UI::button(
             SI::UI::ButtonType::Standard, ( s_tr( "Attach CT Roots" ) + "##AttachCTRootsPlugin" ).c_str(),
             { buttonWidth1, 0.0f } ) )
    {
        SET_BUSY_BLOCK;
        auto start = std::chrono::high_resolution_clock::now();
        run_();
        auto stop = std::chrono::high_resolution_clock::now();
        std::chrono::nanoseconds duration = stop - start;
        Logs::debug( "Roots replace time {}.", duration.count() * 1e-9f );
    }

    if ( SI::UI::button(
             SI::UI::ButtonType::Standard, ( s_tr( "Reset to library roots" ) + "##AttachCTRootsPlugin" ).c_str(),
             { buttonWidth1, 0.0f } ) )
    {
        SET_BUSY_BLOCK;
        resetToLibraryRoots_();
    }

    drawMismatchedRoots_();

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        SI::UI::checkbox( _tr( "Dev: Improve Surface" ), &improveConnectionSurfacePart_ );
    }

    if ( SI::UI::button(
             SI::UI::ButtonType::Standard, ( s_tr( "Fix Intersections" ) + "##AttachCTRootsPlugin" ).c_str(),
             { buttonWidth1, 0.0f } ) )
    {
        autoFixIntersection_();
    }

    if ( SI::UI::collapsingHeader( _tr( "Manual IP contacts fix" ), ImGuiTreeNodeFlags_None ) )
    {
        MatchingTools::drawFixIntersectionTable(
            DataModel::getActiveJawPair(),
            []( ToothID tid1, ToothID tid2 )
            {
                const auto& matchingToolMethodsParams =
                    MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">();

                constexpr bool autoMode = false;
                constexpr bool forceResolve = true;
                MatchingTools::fixIntersectionsForContact(
                    DataModel::getActiveJawPair(), tid1, tid2,
                    matchingToolMethodsParams.fixInterproximalIntersectionParams, autoMode, forceResolve );
                MatchingTools::fixAllTopologicalProblemsOnTooth(
                    DataModel::getActiveJawPair(), tid1, matchingToolMethodsParams );
                MatchingTools::fixAllTopologicalProblemsOnTooth(
                    DataModel::getActiveJawPair(), tid2, matchingToolMethodsParams );
            } );
    }
}

bool AttachCTRootsPlugin::autoFixIntersection_()
{
    bool isSuccess = true;

    auto progressHolder = startProgressHolding_();

    std::function<void()> mainThreadPostProcessing = [progressHolder]()
    {
        const auto jawPair = DataModel::getActiveJawPair();
        const auto matchingParams =
            MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">();
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
        {
            // TODO: can be done in parallel, but setDirtyFlag (...) inside be a problem
            MatchingTools::fixAllTopologicalProblemsOnTooth( jawPair, tooth->getToothID(), matchingParams );
            tooth->setDirtyFlags( MR::DIRTY_ALL );
        }
    };

    auto matchToothProgressBarFunction = [this, mainThreadPostProcessing]() -> std::function<void()>
    {
        return autoFixIntersectionAction_( mainThreadPostProcessing );
    };

    constexpr ToothID allTeeth; // must be invalid. It's are, by default
    MatchingTools::addHistoryCheckPoint( DataModel::getActiveJawPair(), allTeeth, "Fix Intersections" );
    std::string progressBarMessage = _tr( "Fix Intersections" );
    MR::ProgressBar::orderWithMainThreadPostProcessing( progressBarMessage.c_str(), matchToothProgressBarFunction );

    return isSuccess;
}

std::function<void()> AttachCTRootsPlugin::autoFixIntersectionAction_( std::function<void()> mainThreadPostProcessing )
{
    bool isSuccess = true;
    currentStep_ = 0;
    const auto& jawPair_ = DataModel::getActiveJawPair();
    const auto progress = MR::ProgressBar::callBackSetProgress;
    stepsCount_ = DataModel::getTeeth( jawPair_ ).count() - 1;

    const auto& teeth = DataModel::getTeethIds( jawPair_ );
    const auto fixIntersectionParams =
        MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">()
            .fixInterproximalIntersectionParams;

    if ( teeth.count() < 2 )
        return mainThreadPostProcessing;

    for ( auto it = std::next( teeth.begin() ); it != teeth.end(); ++it )
    {
        if ( MR::ProgressBar::isCanceled() )
        {
            cancelProgress_();
            return [this]()
            {
                const std::string pluginName = HelpersUI::getPluginRibbonName( this );
                HelpersUI::ImGuiShowModalDialog( {
                    .dialogType = HelpersUI::ModalDialogType::Error,
                    .name = pluginName + _tr( " Error!" ),
                    .texts =
                        { { s_tr( " Some IP contacts have not been checked." ) },
                          { s_tr( "Better restart Fix Intersection or reattach roots." ) } },
                } );
            };
        }
        auto prev = std::prev( it );
        ToothID tid1 = *it, tid2 = *prev;
        if ( tid1.isUpper() == tid2.isUpper() )
        {
            constexpr bool autoMode = true, forceResolve = false;

            isSuccess = MatchingTools::fixIntersectionsForContact(
                            jawPair_, tid1, tid2, fixIntersectionParams, autoMode, forceResolve ) &&
                isSuccess;
        }
        if ( progress )
        {
            progress( float( currentStep_ ) / stepsCount_ );
            currentStep_.fetch_add( 1 );
        }
    }
    return mainThreadPostProcessing;
}

void AttachCTRootsPlugin::visibilityOnEnable_()
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        Visibility::hideAll( jawPair );
        Visibility::setTeethTreesVisible( true, jawPair );
    }
}

bool AttachCTRootsPlugin::run_()
{
    SCOPED_HISTORY( _t( "Replace with CT roots" ) );
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto& availableJaws = DataModel::getActiveJawTypes();
    for ( const auto jawType : availableJaws )
    {
        if ( const auto& teethContainer = DataModel::getTeeth( jawPair, jawType ); !teethContainer.empty() )
        {
            for ( const auto& unit : teethContainer )
            {
                const auto& tooth = unit.value();
                if ( auto obj = std::dynamic_pointer_cast<MR::ObjectMesh>( tooth ) )
                {
                    MR::AppendHistory<MR::ChangeMeshAction>( "Replace roots", obj );
                }
            }
        }
    }

    return CBCT::replaceTeethRootsWithCtExtracted( improveConnectionSurfacePart_, params_ );
}

namespace
{
std::string joinToothList( const std::vector<ToothID>& ids )
{
    std::string list;
    for ( size_t i = 0; i < ids.size(); ++i )
        list += ( i ? ", " : "" ) + toString( ids[i] );
    return list;
}

std::optional<MR::Mesh> mergeLibraryRoot(
    const DataModel::Tooth& tooth, const MR::Mesh& libMesh, const CBCT::ReplaceRootsParam& params )
{
    const auto& optFaces = tooth.getCrownFaces();
    if ( !optFaces || optFaces->empty() )
        return std::nullopt;

    const MR::Mesh& caseMesh = *tooth.meshPtr();
    const MR::VertBitSet matchingVerts = GeometryUtils::findSharedTopologyVerts( caseMesh, libMesh );
    if ( (int)matchingVerts.count() < params.minLibraryMatchVerts )
        return std::nullopt;

    MR::PointToPointAligningTransform fit;
    for ( const MR::VertId v : matchingVerts )
        fit.add( libMesh.points[v], caseMesh.points[v] );

    MR::Mesh libFitted = libMesh;
    libFitted.transform( MR::AffineXf3f( fit.findBestRigidScaleXf() ) );

    const MR::Vector3f occlusalDir = tooth.getOcclusalDirection();
    const CBCT::ReplaceRootData rrd{ caseMesh, *optFaces, occlusalDir, libFitted, tooth.getToothID().fdi(), params };
    return CBCT::replaceRoot( rrd );
}

std::optional<MR::Mesh> mergeCtRoot(
    const DataModel::Tooth& tooth, const MR::Mesh& ctMesh, const CBCT::ReplaceRootsParam& params,
    const std::shared_ptr<DataModel::SkullVoxels>& vdbVolume )
{
    const auto& optFaces = tooth.getCrownFaces();
    if ( !optFaces || optFaces->empty() )
        return std::nullopt;

    const MR::Vector3f occlusalDir = tooth.getOcclusalDirection();
    CBCT::ReplaceRootData rrd{ *tooth.meshPtr(), *optFaces, occlusalDir, ctMesh, tooth.getToothID().fdi(), params };
    if ( vdbVolume )
    {
        rrd.vdbVolume = &vdbVolume->vdbVolume();
        rrd.worldXfTooth = tooth.worldXf();
        rrd.worldXfvoxels = vdbVolume->worldXf();
    }
    return CBCT::replaceRoot( rrd );
}

enum class LibraryRootReset
{
    Done,
    NoLibraryTooth, // e.g. wisdom teeth absent from the library
    NotMerged
};

LibraryRootReset resetToLibraryRoot(
    const DataModel::Tooth& tooth, const std::shared_ptr<MR::ObjectMesh>& toothObject,
    const std::shared_ptr<DataModel::Library>& library, const CBCT::ReplaceRootsParam& params )
{
    const auto tid = tooth.getToothID();
    const auto libTooth = DataModel::getTooth( library, tid );
    if ( !libTooth || !libTooth->meshPtr() )
        return LibraryRootReset::NoLibraryTooth;

    auto merged = mergeLibraryRoot( tooth, *libTooth->meshPtr(), params );
    if ( !merged )
    {
        Logs::warn( "Reset to library root: could not build library root for fdi {}", tid.fdi() );
        return LibraryRootReset::NotMerged;
    }

    MR::AppendHistory<MR::ChangeMeshAction>( "Reset to library root", toothObject );
    toothObject->setMesh( std::make_shared<MR::Mesh>( std::move( *merged ) ) );
    return LibraryRootReset::Done;
}

void showNoLibraryError( const std::string& dialogName )
{
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Error,
          .name = dialogName,
          .texts = { { s_tr( "Teeth library is not available." ) } } } );
}

void showSingleLibraryRootFailure( LibraryRootReset resetOutcome, ToothID crownId )
{
    const bool noLibraryTooth = resetOutcome == LibraryRootReset::NoLibraryTooth;
    const std::string message = noLibraryTooth
        ? fmt::format( f_tr( "No library tooth available for {} (it may be a wisdom tooth)." ), toString( crownId ) )
        : fmt::format(
              f_tr( "Could not build a library root for {} (no crown, too few matching vertices, or merge failed)." ),
              toString( crownId ) );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = noLibraryTooth ? HelpersUI::ModalDialogType::Warning : HelpersUI::ModalDialogType::Error,
          .name = s_tr( "Reset to library root" ),
          .texts = { { message } } } );
}

int indexOfTooth( const std::vector<ToothID>& ids, const ToothID id )
{
    for ( int i = 0; i < int( ids.size() ); ++i )
        if ( ids[i] == id )
            return i;
    return -1;
}
} // namespace

void AttachCTRootsPlugin::resetToLibraryRoots_()
{
    const auto library = Libraries::getLibrary( DataModel::getActiveCaseType() );
    if ( !library )
    {
        showNoLibraryError( s_tr( "Reset to library roots" ) );
        return;
    }

    SCOPED_HISTORY( _t( "Reset to library roots" ) );
    const auto& jawPair = DataModel::getActiveJawPair();
    std::vector<ToothID> noLibraryTooth;
    std::vector<ToothID> notMerged;
    for ( const auto jawType : DataModel::getActiveJawTypes() )
    {
        for ( const auto& unit : DataModel::getTeeth( jawPair, jawType ) )
        {
            const auto& tooth = unit.value();
            if ( !tooth || !tooth->meshPtr() )
                continue;
            const auto obj = std::dynamic_pointer_cast<MR::ObjectMesh>( tooth );
            if ( !obj )
                continue;
            const auto resetOutcome = resetToLibraryRoot( *tooth, obj, library, params_ );
            if ( resetOutcome == LibraryRootReset::NoLibraryTooth )
                noLibraryTooth.push_back( tooth->getToothID() );
            else if ( resetOutcome == LibraryRootReset::NotMerged )
                notMerged.push_back( tooth->getToothID() );
        }
    }

    std::string message;
    if ( !notMerged.empty() )
        message = fmt::format(
            f_tr( "Could not build a library root (no crown, too few matching vertices, or merge failed): {}" ),
            joinToothList( notMerged ) );
    if ( !noLibraryTooth.empty() )
    {
        if ( !message.empty() )
            message += "\n";
        message += fmt::format(
            f_tr( "No library tooth available (e.g. wisdom teeth): {}" ), joinToothList( noLibraryTooth ) );
    }

    if ( !message.empty() )
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = notMerged.empty() ? HelpersUI::ModalDialogType::Warning : HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Reset to library roots" ),
              .texts = { { message } } } );
}

void AttachCTRootsPlugin::setMismatchedMode_( bool on )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    if ( on && !visibilitySaved_ )
    {
        visibleTeethBeforeMismatched_.clear();
        visibleCtTeethBeforeMismatched_.clear();
        for ( const auto& unit : DataModel::getTeeth( jawPair ) )
            if ( const auto& tooth = unit.value(); tooth && tooth->isVisible() )
                visibleTeethBeforeMismatched_.insert( unit.id() );
        for ( const auto& unit : DataModel::getCTTeeth( jawPair ) )
            if ( const auto& ctTooth = unit.value(); ctTooth && ctTooth->isVisible() )
                visibleCtTeethBeforeMismatched_.insert( unit.id() );
        ctTeethTreesVisibleBeforeMismatched_ = Visibility::isCTTeethTreeVisible( jawPair, JawType::Upper ) ||
            Visibility::isCTTeethTreeVisible( jawPair, JawType::Lower );
        visibilitySaved_ = true;
    }

    mismatchedMode_ = on;
    updateMismatchedVisibility_();

    if ( !on )
        visibilitySaved_ = false;
}

void AttachCTRootsPlugin::updateMismatchedVisibility_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    // Clearing the viewport is only worth it once both halves are named; until then it stays as it was
    const bool single = mismatchedMode_ && mismatchedCrownId_.isValid() &&
        ( mismatchedRootId_.isValid() || mismatchedLibraryRootPicked_ );

    for ( const auto& unit : DataModel::getTeeth( jawPair ) )
        Visibility::setToothVisible(
            single ? unit.id() == mismatchedCrownId_ : visibleTeethBeforeMismatched_[unit.id()], jawPair, unit.id() );
    for ( const auto& unit : DataModel::getCTTeeth( jawPair ) )
        if ( const auto& ctTooth = unit.value() )
            ctTooth->setVisible( single ? unit.id() == mismatchedRootId_ : visibleCtTeethBeforeMismatched_[unit.id()] );

    Visibility::hideAll( jawPair );
    Visibility::setTeethTreesVisible( true, jawPair );
    Visibility::setCTTeethTreesVisible( single || ctTeethTreesVisibleBeforeMismatched_, jawPair );
}

void AttachCTRootsPlugin::drawMismatchedRoots_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    SI::UI::sectionHeaderInline( s_tr( "Attach roots with mismatched numbers" ) );

    bool pairing = mismatchedMode_;
    if ( SI::UI::checkbox( _tr( "Attach a root whose number differs" ), &pairing ) )
        setMismatchedMode_( pairing );

    if ( !mismatchedMode_ )
        return;

    std::vector<ToothID> crownIds;
    std::vector<std::string> crownNames;
    for ( const auto& unit : DataModel::getTeeth( jawPair ) )
    {
        crownIds.push_back( unit.id() );
        crownNames.push_back( toString( unit.id() ) );
    }

    std::vector<ToothID> rootIds;
    std::vector<std::string> rootNames;
    for ( const auto& unit : DataModel::getCTTeeth( jawPair ) )
    {
        rootIds.push_back( unit.id() );
        rootNames.push_back( toString( unit.id() ) );
    }

    if ( crownIds.empty() || rootIds.empty() )
    {
        ImGui::TextUnformatted( _tr( "Nothing to pair: the case has no teeth or no CT teeth." ) );
        return;
    }

    bool pairChanged = false;

    int crownIndex = indexOfTooth( crownIds, mismatchedCrownId_ );
    if ( SI::UI::combo( _tr( "Crown" ), &crownIndex, crownNames ) && crownIndex >= 0 &&
         crownIndex < int( crownIds.size() ) )
    {
        mismatchedCrownId_ = crownIds[crownIndex];
        pairChanged = true;
    }

    const int libraryRootIndex = int( rootIds.size() );
    rootNames.push_back( s_tr( "Library root" ) );
    int rootIndex = mismatchedLibraryRootPicked_ ? libraryRootIndex : indexOfTooth( rootIds, mismatchedRootId_ );
    if ( SI::UI::combo( _tr( "CT root" ), &rootIndex, rootNames ) && rootIndex >= 0 && rootIndex <= libraryRootIndex )
    {
        mismatchedLibraryRootPicked_ = rootIndex == libraryRootIndex;
        mismatchedRootId_ = mismatchedLibraryRootPicked_ ? ToothID{} : rootIds[rootIndex];
        pairChanged = true;
    }

    if ( pairChanged )
        updateMismatchedVisibility_();

    const float buttonWidth = ImGuiHelpers::calcItemWidth( 1 );

    const bool ready = mismatchedCrownId_.isValid() && ( mismatchedRootId_.isValid() || mismatchedLibraryRootPicked_ );
    if ( SI::UI::button(
             SI::UI::ButtonType::Standard, ( s_tr( "Apply" ) + "##AttachCTRootsPlugin" ).c_str(), { buttonWidth, 0.f },
             nullptr, ready ? nullptr : _tr( "Pick a crown and a CT root first." ) ) )
    {
        SET_BUSY_BLOCK;
        if ( mismatchedLibraryRootPicked_ )
            resetMismatchedCrownToLibraryRoot_();
        else
            applyMismatchedRoot_();
    }

    if ( SI::UI::button(
             SI::UI::ButtonType::Cancel, ( s_tr( "Reset to library root" ) + "##AttachCTRootsPlugin" ).c_str(),
             { buttonWidth, 0.f },
             _tr( "Give the picked crown the root of the teeth library, when the CT has none for it." ),
             mismatchedCrownId_.isValid() ? nullptr : _tr( "Pick a crown first." ) ) )
    {
        SET_BUSY_BLOCK;
        resetMismatchedCrownToLibraryRoot_();
    }

    const bool anyPicked = mismatchedCrownId_.isValid() || mismatchedRootId_.isValid() || mismatchedLibraryRootPicked_;
    if ( SI::UI::button(
             SI::UI::ButtonType::Cancel, ( s_tr( "Reset numbers" ) + "##AttachCTRootsPlugin" ).c_str(),
             { buttonWidth, 0.f }, nullptr, anyPicked ? nullptr : _tr( "No number is picked." ) ) )
    {
        mismatchedCrownId_ = {};
        mismatchedRootId_ = {};
        mismatchedLibraryRootPicked_ = false;
        updateMismatchedVisibility_();
    }
}

void AttachCTRootsPlugin::applyMismatchedRoot_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair || !mismatchedCrownId_.isValid() || !mismatchedRootId_.isValid() )
        return;

    const auto tooth = DataModel::getTooth( jawPair, mismatchedCrownId_ );
    const auto ctTooth = DataModel::getCTTooth( jawPair, mismatchedRootId_ );
    const auto obj = std::dynamic_pointer_cast<MR::ObjectMesh>( tooth );

    std::optional<MR::Mesh> merged;
    if ( tooth && tooth->meshPtr() && ctTooth && ctTooth->meshPtr() && obj )
    {
        const auto objectVolume = DataModel::getCBCT( jawPair );
        const std::shared_ptr<DataModel::SkullVoxels> vdbVolume =
            improveConnectionSurfacePart_ && objectVolume && objectVolume->vdbVolume().valid() ? objectVolume : nullptr;

        Logs::info(
            "Attach CT roots: attaching CT root {} to crown {}, numbers mismatched", mismatchedRootId_.fdi(),
            mismatchedCrownId_.fdi() );
        merged = mergeCtRoot( *tooth, *ctTooth->meshPtr(), CBCT::paramsForCTTooth( params_, *ctTooth ), vdbVolume );
    }

    if ( !merged )
    {
        Logs::warn(
            "Attach CT roots: could not attach CT root {} to crown {}", mismatchedRootId_.fdi(),
            mismatchedCrownId_.fdi() );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Attach CT roots" ),
              .texts = { { fmt::format(
                  f_tr( "Could not attach CT root {} to crown {}." ), toString( mismatchedRootId_ ),
                  toString( mismatchedCrownId_ ) ) } } } );
        return;
    }

    SCOPED_HISTORY( _t( "Attach a CT root with a mismatched number" ) );
    MR::AppendHistory<MR::ChangeMeshAction>( "Attach CT root", obj );
    obj->setMesh( std::make_shared<MR::Mesh>( std::move( *merged ) ) );
}

void AttachCTRootsPlugin::resetMismatchedCrownToLibraryRoot_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair || !mismatchedCrownId_.isValid() )
        return;

    const auto library = Libraries::getLibrary( DataModel::getActiveCaseType() );
    if ( !library )
    {
        showNoLibraryError( s_tr( "Reset to library root" ) );
        return;
    }

    const auto tooth = DataModel::getTooth( jawPair, mismatchedCrownId_ );
    const auto obj = std::dynamic_pointer_cast<MR::ObjectMesh>( tooth );
    if ( !tooth || !tooth->meshPtr() || !obj )
        return;

    Logs::info( "Attach CT roots: resetting crown {} to its library root", mismatchedCrownId_.fdi() );
    SCOPED_HISTORY( _t( "Reset a tooth to its library root" ) );
    const auto resetOutcome = resetToLibraryRoot( *tooth, obj, library, params_ );
    if ( resetOutcome != LibraryRootReset::Done )
        showSingleLibraryRootFailure( resetOutcome, mismatchedCrownId_ );
}

MR_REGISTER_RIBBON_ITEM( AttachCTRootsPlugin )
