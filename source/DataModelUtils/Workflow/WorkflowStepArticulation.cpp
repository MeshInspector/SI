#include "WorkflowStepArticulation.h"

#include "../DataModelCheckers.h"
#include "../MainThread.h"
#include "../WebServices/ArticulationProcessor.h"
#include "../WebServices/CMSCommunication.h"
#include "WorkflowAvailability.h"

#include "DataModel/OriginalScan.h"
#include "DataModel/SkullBone.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRChangeXfAction.h"

namespace
{

class ChangeXfToCBCTAction : public MR::HistoryAction
{
public:
    ChangeXfToCBCTAction( std::shared_ptr<DataModel::Jaw> jaw ) : jaw_( std::move( jaw ) )
    {
        cbctTransform_ = jaw_->getCbctTransform();
    }

    virtual std::string name() const override { return "Change Xf to CBCT skull"; }

    virtual void action( Type /*actionType*/ ) override
    {
        MR::AffineXf3f cbctTransformNow = jaw_->getCbctTransform();
        jaw_->setCbctTransform( cbctTransform_ );
        cbctTransform_ = cbctTransformNow;
    }

    [[nodiscard]] virtual size_t heapBytes() const override { return sizeof( *this ); }
private:
    std::shared_ptr<DataModel::Jaw> jaw_;
    MR::AffineXf3f cbctTransform_;
};

// The articulation is a field of its own, and an xf action does not carry it: without this one an undone
// articulation leaves the jaw saying it was articulated, whether the mesh was baked or only moved
class ChangeJawArticulationAction : public MR::HistoryAction
{
public:
    ChangeJawArticulationAction( std::shared_ptr<DataModel::Jaw> jaw ) : jaw_( std::move( jaw ) )
    {
        if ( jaw_->isArticulated() )
            articulation_ = jaw_->getArticulation();
    }

    virtual std::string name() const override { return "Change jaw articulation"; }

    virtual void action( Type /*actionType*/ ) override
    {
        std::optional<MR::AffineXf3f> articulationNow;
        if ( jaw_->isArticulated() )
            articulationNow = jaw_->getArticulation();

        if ( articulation_ )
            jaw_->setArticulation( *articulation_ );
        else
            jaw_->resetArticulation();

        articulation_ = articulationNow;
    }

    [[nodiscard]] virtual size_t heapBytes() const override { return sizeof( *this ); }
private:
    std::shared_ptr<DataModel::Jaw> jaw_;
    std::optional<MR::AffineXf3f> articulation_;
};

} // namespace

namespace Workflow::Articulation
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::Articulation )
{}

void Step::setStartWork( std::function<void()> startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Articulation";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;

    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;

    // Skip it when it has already been done. A case saved before the field became optional carries the key
    // anyway, so an old one reads as articulated and a run leaves it alone - deliberately
    if ( DataModel::isArticulated( jawPair ) )
        return work;

    work.hasWork = true;
    // Nobody handed the step a way of working, so it does the plain one and tells of a failure the way a
    // walk over the path reads it
    work.callback = startWork_ ? startWork_ : [this, jawPair]()
    {
        runHeadless( jawPair, {}, []( MR::Expected<void> ) {} );
    };
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
    std::function<void( MR::Expected<void> )> onDone )
{
    auto request = makeRequest( DataModel::Case::instance(), run.chargeMeteredAction );
    // Unattended run reads axes of pair off one jaw and deduces other, so it has nothing to vouch for; legacy
    // service cannot go without them
    request.useGlobalOcclusalDirection =
        request.webJobsParams.articulationApi != WebServices::ArticulationApiType::workflowJobs;
    // held until scene is changed, so walk and fast forward see step busy till then
    auto progressHolder = startProgressHolding_();

    // Scene part, on main thread
    auto finish = [this, jawPair, onDone = std::move( onDone )]( const AiArticulationResult& result )
    {
        if ( result.canceled )
        {
            cancelProgress_();
            return onDone( MR::unexpected( MR::stringOperationCanceled() ) );
        }
        if ( !result.error.empty() )
        {
            failProgress_( result.error );
            return onDone( MR::unexpected( result.error ) );
        }
        // Without motion pair stays unarticulated, and a run would ask service again and again, billed each time
        if ( !result.upperJawWorldMotion )
        {
            const std::string error = "AI articulation returned no motion";
            failProgress_( error );
            return onDone( MR::unexpected( error ) );
        }
        applyAiArticulation( jawPair, *result.upperJawWorldMotion );
        onDone( {} );
    };

    Threading::runInBackground(
        [jawPair, request]() { return runAiArticulation( jawPair, request ); },
        [progressHolder, finish = std::move( finish )]( const AiArticulationResult& result ) { finish( result ); } );
}

AiArticulationRequest makeRequest( const DataModel::Case& theCase, const bool chargeMeteredAction )
{
    const auto& cloudId = theCase.getCloudCMSId();
    return {
        .jobReferenceId = cloudId.empty() ? theCase.getCaseName() : cloudId,
        // workflow-jobs-service charges a job of its own once it completes
        .meteredCaseId = chargeMeteredAction && theCase.isFromCMS() &&
                WebServices::getWebJobsParams().articulationApi != WebServices::ArticulationApiType::workflowJobs
            ? cloudId
            : std::string{},
        .webJobsParams = WebServices::getWebJobsParams(),
        .workflowParams = WebServices::getWorkflowArticulationParams() };
}

AiArticulationResult runAiArticulation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AiArticulationRequest& request,
    const std::function<void( const std::string& stage )>& onStage /*= {}*/,
    const MR::ProgressCallback progressCb /*= {}*/ )
{
    AiArticulationResult result;

    if ( !request.meteredCaseId.empty() )
    {
        const auto charged =
            WebServices::chargeMeteredAction( request.meteredCaseId, WebServices::MeteredAction::AI_ARTICULATION_GL );
        if ( !charged )
        {
            result.error = charged.error();
            return result;
        }
    }

    WebServices::ArticulationProcessor articulation( request.webJobsParams, request.workflowParams );

    articulation.initialize( jawPair, request.jobReferenceId, request.useGlobalOcclusalDirection );
    // the callback is asked after every step, so a cancel - the user's, or the application ending - is noticed while
    // the service still works; the stage names it hands out go on only when they change
    const bool completed = articulation.executeCycle(
        [&onStage, report = Threading::stoppable( progressCb ),
         named = std::string{}]( const float progress, const std::string& stage ) mutable
        {
            if ( named != stage )
            {
                named = stage;
                if ( onStage )
                    onStage( stage );
            }
            return report( progress );
        } );
    result.debugArtifactsFolder = articulation.retrieveDebugArtifactsFolder();

    if ( !completed )
    {
        result.canceled = true;
        return result;
    }

    const auto status = articulation.retrieveStatus();
    if ( status.first <= 0 )
    {
        result.error = status.second;
        return result;
    }

    result.upperJawWorldMotion = articulation.retrieveResult();
    return result;
}

void applyAiArticulation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::AffineXf3f& upperJawWorldMotion,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions /*= nullptr*/ )
{
    const auto jawUpper = DataModel::getJaw( jawPair, JawType::Upper );
    if ( !jawUpper )
        return;

    if ( historyActions )
        pushJawXfActions( *historyActions, jawUpper );

    // Service moved upper jaw in world basis of the scans sent: bring the move into jaw pair frame
    const MR::AffineXf3f pairToWorld =
        DataModel::getGlobalFacialOcclusalBasisToWorldFacialOcclusalBasisTransform() * jawPair->xf();
    const MR::AffineXf3f articulation = pairToWorld.inverse() * upperJawWorldMotion * pairToWorld *
        DataModel::getJawTransform( jawPair, JawType::Upper, 0, false );
    jawUpper->setArticulation( articulation );
    jawUpper->setXf( articulation );

    if ( DataModel::checkScansNotSegmented( jawPair ) )
    {
        bakeArticulationIntoScan( jawPair, JawType::Upper, historyActions );
        bakeArticulationIntoScan( jawPair, JawType::Lower, historyActions );
    }
}

AiArticulationResult articulate(
    const DataModel::Case& theCase, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const bool chargeMeteredAction /*= false*/, const MR::ProgressCallback progressCb /*= {}*/ )
{
    auto result = runAiArticulation( jawPair, makeRequest( theCase, chargeMeteredAction ), {}, progressCb );
    if ( result.error.empty() && !result.canceled && result.upperJawWorldMotion )
        applyAiArticulation( jawPair, *result.upperJawWorldMotion );

    return result;
}

void pushJawXfActions(
    std::vector<std::shared_ptr<MR::HistoryAction>>& historyActions, const std::shared_ptr<DataModel::Jaw>& jaw )
{
    historyActions.push_back( std::make_shared<ChangeJawArticulationAction>( jaw ) );
    historyActions.push_back( std::make_shared<MR::ChangeXfAction>( "Jaw xf", jaw ) );
}

void bakeArticulationIntoScan(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions /*= nullptr*/ )
{
    if ( jawType == JawType::Unknown )
    {
        bakeArticulationIntoScan( jawPair, JawType::Upper, historyActions );
        bakeArticulationIntoScan( jawPair, JawType::Lower, historyActions );
        return;
    }
    if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
    {
        if ( jaw->getArticulation() == MR::AffineXf3f{} )
            return;

        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            const auto bone = DataModel::getSkullBone( jawPair, jawType );
            const auto skull = DataModel::getCBCT( jawPair );
            const auto originalScan = DataModel::getOriginalScan( jawPair, jawType );

            if ( historyActions )
            {
                pushJawXfActions( *historyActions, jaw );
                historyActions->push_back(
                    std::make_shared<MR::ChangeMeshPointsAction>( "Save articulation xf to jaw scan", jawScan ) );

                if ( originalScan )
                {
                    historyActions->push_back(
                        std::make_shared<MR::ChangeXfAction>( "Save articulation xf to original scan", originalScan ) );
                }

                if ( bone )
                {
                    historyActions->push_back(
                        std::make_shared<MR::ChangeMeshPointsAction>(
                            "Save articulation xf to extracted CT bone", bone ) );
                }

                if ( skull )
                {
                    historyActions->push_back( std::make_shared<ChangeXfToCBCTAction>( jaw ) );
                }
            }

            const MR::AffineXf3f xfToApply = jaw->getArticulation();
            jawScan->varMesh()->transform( xfToApply );
            jawScan->setDirtyFlags( MR::DIRTY_POSITION );
            jaw->setXf( {} );
            DataModel::setArticulation( jawPair, jawType );

            if ( originalScan )
                originalScan->addBakedXf( xfToApply );

            if ( bone )
            {
                bone->varMesh()->transform( xfToApply );
                bone->setDirtyFlags( MR::DIRTY_MESH );
            }
            if ( !DataModel::hasTeethOrCrowns( jawPair, jawType ) )
                DataModel::transformCTTeeth( jawPair, jawType, xfToApply, historyActions );

            if ( skull ) // No not write anything if no CBCT
            {
                jaw->setCbctTransform( jaw->getCbctTransform() * xfToApply.inverse() );
            }
        }
    }
}

} // namespace Workflow::Articulation
