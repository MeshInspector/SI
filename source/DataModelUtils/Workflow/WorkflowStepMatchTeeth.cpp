#include "WorkflowStepMatchTeeth.h"

#include "../Gingiva.h"
#include "../LibrariesTeethManager.h"
#include "../MainThread.h"
#include "WorkflowAvailability.h"

#include "DentalGeometry/CutRootsByGingiva.h"
#include "DentalGeometry/GingivaData.h"
#include "DentalGeometry/GingivaGeneration.h"
#include "DentalGeometry/TeethMatching.h"

#include "DataModel/FakeGingiva.h"
#include "DataModel/GingivaType.h"

#include "MRMesh/MRChangeMeshAction.h"

namespace
{

// What the gingiva is coloured with, as the configuration says
std::optional<ColorGumParams> sGingivaColoring()
{
    if ( !MLHelpers::getConfig<bool, "technical.VisualProperties.ColorizeGum">() )
        return std::nullopt;
    return MLHelpers::getConfig<ColorGumParams, "technical.VisualProperties.ColorizeGumParams">();
}

// The jaw whose teeth come from the library: both while the pair has none, else the one without; none - both have
std::optional<JawType> sJawToLoad( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !DataModel::hasTeeth( jawPair ) )
        return JawType::Unknown;
    if ( !DataModel::hasTeeth( jawPair, JawType::Upper ) )
        return JawType::Upper;
    if ( !DataModel::hasTeeth( jawPair, JawType::Lower ) )
        return JawType::Lower;
    return std::nullopt;
}

bool sAnyMatched( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair, jawType ) )
        if ( tooth->isMatchedToLibraryTooth() )
            return true;
    return false;
}

// Each gingiva of the pair built anew around the teeth where they stand, by the plugin that would serve it: the real
// one on a jaw set to it, the fake one elsewhere while the case type asks for it - made for a jaw with none yet, with
// the builder of its stages the roots cut asks for.
void sRebuildGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto coloring = sGingivaColoring();
    const auto realJaws = DataModel::getJawTypesWithGingivaType( jawPair, DataModel::GingivaType::RealGingiva );
    const bool fakeAsked =
        DataModel::getGingivaTypeByCaseType( jawPair->getCaseType() ) == DataModel::GingivaType::FakeGingiva;
    for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
    {
        const bool real = std::ranges::find( realJaws, jawType ) != realJaws.end();
        if ( real && DataModel::getRealGingiva( jawPair, jawType ) )
        {
            auto built = Gingiva::generate(
                jawPair, jawType, DataModel::GingivaType::RealGingiva, DataModel::ExactToothType::Any, coloring );
            if ( built )
                Gingiva::apply( *built );
            else
                Logs::warn( "Matching: real gingiva of the {} jaw: {}", toString( jawType ), built.error() );
            continue;
        }
        if ( real || !fakeAsked )
            continue;
        const auto fakeGingiva = ensureFakeGingiva( jawPair, jawType );
        if ( !fakeGingiva )
            continue;
        if ( !fakeGingiva->hasThreadSafeGingivaDeformer() )
            installStageGingivaBuilder( jawPair, DataModel::GingivaType::FakeGingiva );
        // margins follow the tooth meshes, which matching and the cut change
        fakeGingiva->setMargins( SI::calculateMargins( DataModel::getTeeth( jawPair, jawType ) ) );
        auto built = Gingiva::generate(
            jawPair, jawType, DataModel::GingivaType::FakeGingiva, DataModel::ExactToothType::Any, coloring );
        if ( built )
            Gingiva::apply( *built );
        else
            Logs::warn( "Matching: fake gingiva of the {} jaw: {}", toString( jawType ), built.error() );
    }
}

// The roots moved under the gingiva, as the dialog's cut moves them, with no history
void sApplyCutRoots( const std::shared_ptr<DataModel::JawPair>& jawPair, CaseExport::CutRootsByGingivaResult newPoints )
{
    if ( newPoints.empty() )
    {
        Logs::info( "Cut roots by gingiva: no root sticks out of the gingiva, nothing to reshape" );
        return;
    }
    EventDataTeethChanged eventData;
    for ( auto toothPoints : newPoints )
    {
        const auto tooth = DataModel::getTooth( jawPair, toothPoints.id() );
        if ( !tooth )
            continue;
        // the action moves the points into the mesh; nobody keeps it for undo
        [[maybe_unused]] const MR::ChangeMeshPointsAction moved(
            "Cut Roots By Gingiva", tooth, std::move( toothPoints.value() ) );
        eventData.toothIds.insert( toothPoints.id() );
    }
    // the gingiva follows the teeth geometry
    DataModel::signal()( { Event::Type::TeethMeshChanged, &eventData } );
}

} // namespace

namespace Workflow::MatchTeeth
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::MatchTeeth )
{}

void Step::setStartWork( std::optional<std::function<void()>> startWork )
{
    startWork_ = std::move( startWork );
}

void Step::setSceneHold( SceneHold sceneHold )
{
    sceneHold_ = std::move( sceneHold );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty() &&
        Libraries::checkDefaultTeethLibraryAvailable( DataModel::getActiveCaseType() ).has_value();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Matching";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;
    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;
    if ( Matching::isMatched( jawPair ) && Matching::hasArchForEachJaw( jawPair ) )
        return work;

    work.hasWork = true;
    // only an open dialog works when told to; with none, a window opens it, and a run calls runHeadless
    work.callback = startWork_.value_or( std::function<void()>{} );
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& /*run*/,
    std::function<void( MR::Expected<void> )> onDone )
{
    // matched already, the arches alone are left: matching again would lose what was edited since
    if ( Matching::isMatched( jawPair ) )
    {
        Matching::addTeethArches( jawPair );
        return onDone( checkArches_( jawPair ) );
    }
    const auto library = jawPair ? Libraries::getLibrary( jawPair->getCaseType() ) : nullptr;
    if ( !library )
    {
        const std::string error = "Matching: no teeth library for the case type";
        failProgress_( error );
        return onDone( MR::unexpected( error ) );
    }
    // matching works on the initial arrangement
    auto& stages = DataModel::StageController::instance();
    if ( !stages.isInitialActive() )
        (void)stages.switchTo( stages.getInitial() );
    auto matcher = std::make_shared<Matching::TeethMatcher>(
        jawPair, MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">() );
    matcher->setLibrary( library );
    // the teeth of a jaw that has none come from the library, fitted by their bounding boxes first
    const auto jawToLoad = sJawToLoad( jawPair );
    bool fitByBox = false;
    if ( jawToLoad )
    {
        // a crown the library has no tooth for fails the step, the case left as it was
        if ( auto loaded = matcher->loadTeethFromLibrary( *jawToLoad, library ); !loaded )
        {
            failProgress_( loaded.error() );
            return onDone( std::move( loaded ) );
        }
        fitByBox = !sAnyMatched( jawPair, *jawToLoad );
    }
    const JawType boxJaw = jawToLoad.value_or( JawType::Unknown );
    // held until scene is changed, so walk and fast forward see step busy till then; shared by copies of finish,
    // which lets it go before onDone
    auto progressHolder = std::make_shared<ProgressHolder>( startProgressHolding_() );

    if ( sceneHold_.hold )
        sceneHold_.hold();
    auto finish = [this, progressHolder, onDone = std::move( onDone )]( MR::Expected<void> done ) mutable
    {
        if ( sceneHold_.release )
            sceneHold_.release();
        progressHolder->reset();
        onDone( std::move( done ) );
    };

    // read here: a worker reads no setting
    const auto steps = MLHelpers::getConfig<Matching::Steps, "technical.Plugins.Matching.MatchToothSteps">();

    Threading::runInBackground(
        [matcher, fitByBox, boxJaw, steps]()
        {
            // stopped by the application ending, as by the user
            const auto progress = Threading::stoppable( {} );
            if ( fitByBox )
                matcher->runOnTeeth(
                    Matching::Action::occlusalBoundingBoxFaceMatch, boxJaw, true,
                    [&progress]() { return progress( 0.f ); } );
            if ( !matcher->runSteps( steps, progress ) )
                return false;
            return !matcher->fixNeighbourIntersections( progress ).canceled;
        },
        [this, jawPair, finish]( const bool done ) mutable
        {
            if ( !done )
            {
                cancelProgress_();
                return finish( MR::unexpected( MR::stringOperationCanceled() ) );
            }
            for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
            {
                tooth->setDirtyFlags( MR::DIRTY_ALL );
                tooth->setMatchedToLibraryTooth( true );
            }
            // the gingiva the roots are cut by, around the matched teeth
            sRebuildGingiva( jawPair );

            auto finishMatching = [this, jawPair, finish]() mutable
            {
                if ( !Matching::hasArchForEachJaw( jawPair ) )
                    Matching::addTeethArches( jawPair );
                // and anew around the roots as they are cut
                sRebuildGingiva( jawPair );
                finish( checkArches_( jawPair ) );
            };
            if ( !MLHelpers::getConfig<bool, "technical.Plugins.Matching.CutTeethRootsByGingiva">() )
                return finishMatching();
            // read here: a worker reads no setting
            const auto cutParams =
                MLHelpers::getConfig<CaseExport::CutRootsByGingivaParams, "technical.Export.CutTeethRootsByGingiva">();
            auto fakeGingivaParams = CaseExport::collectFakeGingivaParamsToCutRootsBy( jawPair );
            Threading::runInBackground(
                [jawPair, cutParams, fakeGingivaParams = std::move( fakeGingivaParams )]()
                {
                    // stopped by the application ending
                    return CaseExport::computeTeethRootsCutByGingiva(
                        jawPair, cutParams, fakeGingivaParams, Threading::stoppable( {} ) );
                },
                [jawPair, finishMatching]( MR::Expected<CaseExport::CutRootsByGingivaResult> cut ) mutable
                {
                    if ( cut )
                        sApplyCutRoots( jawPair, std::move( *cut ) );
                    else
                        Logs::warn( "Matching: cutting roots by gingiva failed: {}", cut.error() );
                    finishMatching();
                } );
        } );
}

MR::Expected<void> Step::checkArches_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( Matching::hasArchForEachJaw( jawPair ) )
        return {};
    // a walk asking again would match again: it stops here instead
    const std::string error = "Matching: the arch of a jaw could not be built from its teeth";
    failProgress_( error );
    return MR::unexpected( error );
}

} // namespace Workflow::MatchTeeth
