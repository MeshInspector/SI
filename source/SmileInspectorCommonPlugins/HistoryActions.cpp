#include "HistoryActions.h"

#include "DataModelUtils/ToothChartUtils.h"

#include "DentalGeometry/GingivaGeneration.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/Pontic.h"

#include "MRMesh/MRCombinedHistoryAction.h"
#include "MRViewer/MRAppendHistory.h"

namespace
{

// Pontics of @p jawPair standing on given teeth or next to them
DentalBitset sFindConnectedPontics( const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& tids )
{
    DentalBitset connectedPontics;
    auto pontics = DataModel::getPontics( jawPair );
    for ( std::shared_ptr<DataModel::Pontic> pontic : pontics )
    {
        if ( ( pontic->getPrevNeighborId().isValid() && tids[pontic->getPrevNeighborId()] ) ||
             ( pontic->getNextNeighborId().isValid() && tids[pontic->getNextNeighborId()] ) ||
             ( pontic->getToothID().isValid() && tids[pontic->getToothID()] ) )
            connectedPontics.set( pontic->getToothID(), true );
    }
    return connectedPontics;
}

std::string sActiveJawPairUid()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    return jawPair ? jawPair->getUid() : std::string{};
}

} // namespace

namespace SI::HistoryActions
{

TeethFinalXfChanged::TeethFinalXfChanged( const DentalBitset& tids ) : PonticStagesChanged( tids, false )
{
    const auto jawPair = jawPair_();
    for ( const auto tid : tids )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            auto transform = tooth->getStages().getFinalXf();
            transforms_[tid] = transform;
        }
    }
};

std::string TeethFinalXfChanged::name() const
{
    return "Teeth final XF changed";
}

DentalBitset TeethFinalXfChanged::action_()
{
    DentalBitset changedIds;
    const auto jawPair = jawPair_();
    for ( const auto id : transforms_.index() )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, id ) )
        {
            const auto backup = transforms_[id];
            if ( tooth->getStages().getFinalXf() != backup )
            {
                transforms_[id] = tooth->getStages().getFinalXf();
                tooth->getStages().setFinalXf( backup );
                changedIds.insert( id );
            }
        }
        else
        {
            Logs::error( "Failed to apply history event final XF change, tooth not exists; tid: {}", toString( id ) );
        }
    }
    if ( !changedIds.empty() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    }
    return changedIds;
}

void TeethFinalXfChanged::action( Type type )
{
    action_();
    PonticStagesChanged::action( type );
}

size_t TeethFinalXfChanged::heapBytes() const
{
    return 0 + PonticStagesChanged::heapBytes();
}

TeethXfChanged::TeethXfChanged(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& teethXf )
{
    teeth_ = teeth;
    transforms_ = teethXf;
};

std::string TeethXfChanged::name() const
{
    return "Teeth XF changed";
}

void TeethXfChanged::action( Type )
{
    for ( auto toothIt : teeth_ )
    {
        const auto tid = toothIt.id();
        if ( *toothIt )
        {
            const auto tooth = *toothIt;
            MR::AffineXf3f transform = transforms_[tid];
            transforms_[tid] = tooth->xf();
            tooth->setXf( transform );
        }
        else
        {
            Logs::error( "Failed to apply history event XF change, tooth not exists; tid: {}", toString( tid ) );
        }
    }
    DataModel::signal()( Event::Type::TeethXfChanged );
}

size_t TeethXfChanged::heapBytes() const
{
    return 0;
}

PonticStagesChanged::PonticStagesChanged( const DentalBitset& tids, bool needSaveNeighbours )
  : jawPairUid_( sActiveJawPairUid() ), needSaveNeighbours_( needSaveNeighbours )
{
    const auto jawPair = jawPair_();
    DentalBitset connectedPontics = sFindConnectedPontics( jawPair, tids );
    for ( const auto tid : connectedPontics )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            ponticStages_[tid] = tooth->getStages();
            if ( needSaveNeighbours_ )
            {
                if ( auto pontic = std::dynamic_pointer_cast<DataModel::Pontic>( tooth ) )
                {
                    auto prevId = pontic->getPrevNeighborId();
                    auto nextId = pontic->getNextNeighborId();
                    ponticNeighbours_[tid] = { prevId, nextId };
                }
            }
        }
    }
}

std::string PonticStagesChanged::name() const
{
    return "Pontic stages changed";
}

void PonticStagesChanged::action( Type )
{
    const auto changedIds = ponticAction_();
    if ( !changedIds.empty() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::PonticsStagingChanged, &eventData } );
    }
}

size_t PonticStagesChanged::heapBytes() const
{
    return 0;
}

std::shared_ptr<DataModel::JawPair> PonticStagesChanged::jawPair_() const
{
    return DataModel::getJawPairByUid( jawPairUid_ );
}

DentalBitset PonticStagesChanged::ponticAction_()
{
    const auto jawPair = jawPair_();

    DentalBitset changedIds;
    for ( const auto tid : ponticStages_.index() )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            if ( needSaveNeighbours_ )
            {
                if ( auto pontic = std::dynamic_pointer_cast<DataModel::Pontic>( tooth ) )
                {
                    auto prevId = pontic->getPrevNeighborId();
                    std::swap( ponticNeighbours_[tid].first, prevId );
                    pontic->setPrevNeighborId( prevId );

                    auto nextId = pontic->getNextNeighborId();
                    std::swap( ponticNeighbours_[tid].second, nextId );
                    pontic->setNextNeighborId( nextId );
                }
            }
            const auto backup = tooth->getStages();
            tooth->getStages() = ponticStages_[tid];
            ponticStages_[tid] = backup;
            changedIds.insert( tid );
        }
    }
    return changedIds;
}

TeethStagesChanged::TeethStagesChanged( const DentalBitset& tids ) : PonticStagesChanged( tids, false )
{
    const auto jawPair = jawPair_();
    for ( const auto tid : tids )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
            stages_[tid] = tooth->getStages();
    }
}

std::string TeethStagesChanged::name() const
{
    return "Teeth stages changed";
}

void TeethStagesChanged::action( Type type )
{
    // send signal
    if ( const auto changedIds = action_(); !changedIds.empty() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    }
    PonticStagesChanged::action( type );
}

DentalBitset TeethStagesChanged::action_()
{
    const auto jawPair = jawPair_();

    DentalBitset changedIds;
    for ( const auto tid : stages_.index() )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            const auto backup = tooth->getStages();
            tooth->getStages() = stages_[tid];
            stages_[tid] = backup;
            changedIds.insert( tid );
        }
    }
    return changedIds;
}

size_t TeethStagesChanged::heapBytes() const
{
    return 0 + PonticStagesChanged::heapBytes();
}

TeethStatusChanged::TeethStatusChanged( const DentalBitset& tids ) : PonticStagesChanged( tids, true )
{
    const auto jawPair = jawPair_();
    for ( const auto tid : tids )
    {
        if ( DataModel::getTooth( jawPair, tid ) )
        {
            statuses_[tid] = DataModel::getToothStatus( jawPair, tid );
            data_[tid] = DataModel::getToothStatusData( jawPair, tid );
        }
    }
}

std::string TeethStatusChanged::name() const
{
    return "Teeth status changed";
}

void TeethStatusChanged::action( Type type )
{
    const auto jawPair = jawPair_();
    for ( const auto tid : statuses_.index() )
    {
        if ( DataModel::getTooth( jawPair, tid ) )
        {
            const auto backup = DataModel::getToothStatus( jawPair, tid );
            const auto backupData = DataModel::getToothStatusData( jawPair, tid );

            DataModel::setToothStatus( jawPair, tid, statuses_[tid], data_[tid] );
            statuses_[tid] = backup;
            data_[tid] = backupData;
        }
    }
    PonticStagesChanged::action( type );
}

size_t TeethStatusChanged::heapBytes() const
{
    return 0;
}

StagesAndTeethStagesChanged::StagesAndTeethStagesChanged( const DentalBitset& tids ) : TeethStagesChanged( tids )
{
    data_ = {
        .initial_ = DataModel::StageController::instance().getInitial(),
        .upperFinal_ = DataModel::StageController::instance().getFinal( JawType::Upper ),
        .lowerFinal_ = DataModel::StageController::instance().getFinal( JawType::Lower ),
        .active_ = DataModel::StageController::instance().getActive() };
}

std::string StagesAndTeethStagesChanged::name() const
{
    return "Stages and teeth stages changed";
}

void StagesAndTeethStagesChanged::action( Type type )
{
    if ( DataModel::StageController::instance().isBlocked() )
    {
        Logs::error( "Stage Controller is blocked" );
        return;
    }

    // backup
    auto backup = ControllerData{
        .initial_ = DataModel::StageController::instance().getInitial(),
        .upperFinal_ = DataModel::StageController::instance().getFinal( JawType::Upper ),
        .lowerFinal_ = DataModel::StageController::instance().getFinal( JawType::Lower ),
        .active_ = DataModel::StageController::instance().getActive() };

    // restore stage controller data
    DataModel::StageController::instance().keepOnlyInitialAndFinal();
    (void)DataModel::StageController::instance().setFinal( data_.upperFinal_, JawType::Upper );
    (void)DataModel::StageController::instance().setFinal( data_.lowerFinal_, JawType::Lower );

    // change teeth stages
    if ( const auto changedIds = TeethStagesChanged::action_(); !changedIds.empty() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    }
    (void)DataModel::StageController::instance().switchTo( data_.active_ );

    data_ = std::move( backup );
    PonticStagesChanged::action( type );
}

size_t StagesAndTeethStagesChanged::heapBytes() const
{
    return 0;
}

IPRChanged::IPRChanged() : jawPairUid_( sActiveJawPairUid() )
{
    if ( const auto& jawPair = DataModel::getJawPairByUid( jawPairUid_ ) )
        IPRData_ = jawPair->getIPR();
}

std::string IPRChanged::name() const
{
    return "IPR changed";
}

void IPRChanged::action( Type )
{
    const auto& jawPair = DataModel::getJawPairByUid( jawPairUid_ );
    if ( !jawPair )
        return; // the setup has left the case

    const auto backup = jawPair->getIPR();
    jawPair->setIPR( IPRData_ );
    IPRData_ = backup;

    DentalBitset changedIds;
    for ( const auto& [toothPairId, _] : IPRData_ )
    {
        changedIds.set( toothPairId.toothId, true );
        changedIds.set( toothPairId.nextToothId, true );
    }

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::IPR_Changed, &eventData } );
}

size_t IPRChanged::heapBytes() const
{
    return 0;
}

std::string ArchChanged::name() const
{
    return "Arch changed";
}

void ArchChanged::action( Type )
{
    std::shared_ptr<IArchForm> archForm = arch_->getArchForm()->clone();
    arch_->setArchForm( archForm_ );
    archForm_ = archForm;
}

size_t ArchChanged::heapBytes() const
{
    return 0;
}

DentalMeshPartialChangeAndUpdateDentalDataWithBackup::DentalMeshPartialChangeAndUpdateDentalDataWithBackup(
    const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, std::shared_ptr<MR::Mesh> newMesh )
{
    dentalMeshObject_ = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( objectMesh );

    std::shared_ptr<DataModel::DentalMeshObject::DentalDataWithMesh> backupWithMesh;
    if ( dentalMeshObject_ )
    {
        // backup dental data
        backupWithMesh = dentalMeshObject_->beforeGeometryChange();
        if ( backupWithMesh )
            backup_ = backupWithMesh->dentalData;
    }

    // change mesh
    partialChangeMeshAction_ =
        std::make_shared<MR::PartialChangeMeshAction>( name, objectMesh, MR::setNew, std::move( newMesh ) );

    // change dental data
    if ( dentalMeshObject_ )
        dentalMeshObject_->onGeometryChanged( backupWithMesh );
}

std::string DentalMeshPartialChangeAndUpdateDentalDataWithBackup::name() const
{
    return partialChangeMeshAction_->name();
}

void DentalMeshPartialChangeAndUpdateDentalDataWithBackup::action( Type type )
{
    // action may change dental data we make copy of data before
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> tempBackup;
    if ( dentalMeshObject_ && backup_ )
    {
        dentalMeshObject_->setDirtyGeometry( true );
        tempBackup = dentalMeshObject_->cloneDentalData();
    }

    partialChangeMeshAction_->action( type );
    if ( dentalMeshObject_ && backup_ )
    {
        // we want to protect from corruption dental data while mesh changing and we restore dental data before
        // geometry changed (this code may be removed later after all the problems with unauthorized data
        // modification are resolved.)
        dentalMeshObject_->swapDentalData( tempBackup );
        // restore data from history backup
        dentalMeshObject_->swapDentalData( backup_ );

        dentalMeshObject_->setDirtyGeometry( false );
    }
    if ( dentalMeshObject_ )
    {
        // send signal
        EventDataDentalGeometryChanged eventData{ dentalMeshObject_.get() };
        DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
    }
}

size_t DentalMeshPartialChangeAndUpdateDentalDataWithBackup::heapBytes() const
{
    return 0;
}

// ------------------------ DentalMeshRebuild ----------------------------------------

DentalMeshRebuild::DentalMeshRebuild(
    const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, std::shared_ptr<MR::Mesh> newMesh,
    bool needDentalDataUpdate )
{
    dentalMeshObject_ = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( objectMesh );

    std::shared_ptr<DataModel::DentalMeshObject::DentalDataWithMesh> backupWithMesh;
    if ( dentalMeshObject_ )
    {
        // backup dental data
        backupWithMesh = dentalMeshObject_->beforeGeometryChange();
        if ( backupWithMesh )
        {
            backup_ = backupWithMesh->dentalData;
            backupWithMesh->modificationType = DataModel::DentalMeshObject::DentalDataWithMesh::NewMesh;
        }
    }
    // change mesh
    changeMeshAction_ = std::make_shared<MR::ChangeMeshAction>( name, objectMesh, std::move( newMesh ) );

    // change dental data
    if ( needDentalDataUpdate && dentalMeshObject_ )
        dentalMeshObject_->onGeometryChanged( backupWithMesh );
}

std::string DentalMeshRebuild::name() const
{
    return changeMeshAction_->name();
}

void DentalMeshRebuild::action( Type type )
{
    // action may change dental data we make copy of data before
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> tempBackup;
    if ( dentalMeshObject_ && backup_ )
    {
        dentalMeshObject_->setDirtyGeometry( true );
        tempBackup = dentalMeshObject_->cloneDentalData();
    }

    changeMeshAction_->action( type );
    if ( dentalMeshObject_ && backup_ )
    {
        // we want to protect from corruption dental data while mesh changing and we restore dental data before
        // geometry changed (this code may be removed later after all the problems with unauthorized data
        // modification are resolved.)
        dentalMeshObject_->swapDentalData( tempBackup );
        // restore data from history backup
        dentalMeshObject_->swapDentalData( backup_ );

        dentalMeshObject_->setDirtyGeometry( false );
    }
    if ( dentalMeshObject_ )
    {
        // send signal
        EventDataDentalGeometryChanged eventData{ dentalMeshObject_.get() };
        DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
    }
}

size_t DentalMeshRebuild::heapBytes() const
{
    return changeMeshAction_->heapBytes();
}

// ------------------------ DentalObjectAddRemoveAction ----------------------------------------

DentalObjectAddRemoveAction::DentalObjectAddRemoveAction(
    const std::string& name, const std::shared_ptr<DataModel::DentalMeshObject>& object,
    MR::ChangeSceneAction::Type changeType )
  : MR::ChangeSceneAction( name, object, changeType ), changeType_( changeType ), dentalObj_( object )
{}

void DentalObjectAddRemoveAction::action( MR::HistoryAction::Type type )
{
    const bool isAdder = changeType_ == MR::ChangeSceneAction::Type::AddObject;
    const bool isUndo = type == MR::HistoryAction::Type::Undo;

    if ( isAdder == isUndo )
    {
        if ( !dentalObj_->parent() )
        {
            MLHelpers::fatalError( "Object is already detached from parent" );
        }

        MR::ChangeSceneAction::action( type );
        if ( dentalObj_->parent() )
        {
            MLHelpers::fatalError( "Object is still attached to parent" );
        }

        // send signal, after the object has left the scene as CaseObjects does
        EventDataObjectRemoved eventData{ dentalObj_ };
        DataModel::signal()( { Event::Type::ObjectRemoved, &eventData } );
    }
    else
    {
        if ( dentalObj_->parent() )
        {
            MLHelpers::fatalError( "Object is already attached to parent" );
        }

        MR::ChangeSceneAction::action( type );
        if ( !dentalObj_->parent() )
        {
            MLHelpers::fatalError( "Object is  still not attached to parent" );
        }

        // send signal
        EventDataObjectAdded eventData{ dentalObj_ };
        DataModel::signal()( { Event::Type::ObjectAdded, &eventData } );
    }
}

AttachmentAvailabilityRangeChanged::AttachmentAvailabilityRangeChanged(
    const std::string& name, const std::shared_ptr<DataModel::Attachment>& attachment,
    std::optional<DataModel::Attachment::AvailabilityRange> rangeBefore )
  : name_( name ), attachment_( attachment )
{
    if ( rangeBefore )
        range_ = *rangeBefore;
    else if ( attachment_ )
        range_ = attachment_->getAvailabilityRange();
}

std::string AttachmentAvailabilityRangeChanged::name() const
{
    return name_;
}

void AttachmentAvailabilityRangeChanged::action( Type )
{
    if ( !attachment_ )
        return;

    const auto rangeToRestore = range_;
    range_ = attachment_->getAvailabilityRange();
    attachment_->setAvailabilityRange( rangeToRestore );

    EventDataAttachmentAvailbilityRangeChanged eventData{ attachment_ };
    DataModel::signal()( { Event::Type::AttachmentAvailabilityRangeChanged, &eventData } );
}

size_t AttachmentAvailabilityRangeChanged::heapBytes() const
{
    return name_.capacity();
}

AttachmentCheckExceptionsChanged::AttachmentCheckExceptionsChanged(
    const std::string& name, const std::vector<std::shared_ptr<DataModel::Attachment>>& attachments )
  : name_( name )
{
    for ( const auto& attachment : attachments )
        if ( attachment )
            exceptions_.emplace_back( attachment, attachment->getCheckExceptions() );
}

std::string AttachmentCheckExceptionsChanged::name() const
{
    return name_;
}

void AttachmentCheckExceptionsChanged::action( Type )
{
    if ( exceptions_.empty() )
        return;

    for ( auto& [attachment, exceptions] : exceptions_ )
    {
        const DataModel::AttachmentCheckExceptions exceptionsToRestore = exceptions;
        exceptions = attachment->getCheckExceptions();
        attachment->setCheckExceptions( exceptionsToRestore );
    }
    DataModel::signal()( Event::Type::AttachmentChecksChanged );
}

size_t AttachmentCheckExceptionsChanged::heapBytes() const
{
    return name_.capacity() + exceptions_.capacity() * sizeof( exceptions_.front() );
}

DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup::DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup(
    const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, MR::ObjectMeshData&& newMeshData )
{
    dentalMeshObject_ = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( objectMesh );

    std::shared_ptr<DataModel::DentalMeshObject::DentalDataWithMesh> backupWithMesh;
    if ( dentalMeshObject_ )
    {
        // backup dental data
        backupWithMesh = dentalMeshObject_->beforeGeometryChange();
        if ( backupWithMesh )
            backup_ = backupWithMesh->dentalData;
    }

    // change mesh data
    partialChangeMeshDataAction_ =
        std::make_shared<MR::PartialChangeMeshDataAction>( name, objectMesh, std::move( newMeshData ) );

    // change dental data
    if ( dentalMeshObject_ )
        dentalMeshObject_->onGeometryChanged( backupWithMesh );
}

std::string DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup::name() const
{
    return partialChangeMeshDataAction_->name();
}

void DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup::action( Type type )
{
    // action may change dental data we make copy of data before
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> tempBackup;
    if ( dentalMeshObject_ && backup_ )
    {
        dentalMeshObject_->setDirtyGeometry( true );
        tempBackup = dentalMeshObject_->cloneDentalData();
    }

    partialChangeMeshDataAction_->action( type );
    if ( dentalMeshObject_ && backup_ )
    {
        // we want to protect from corruption dental data while mesh changing and we restore dental data before
        // geometry changed (this code may be removed later after all the problems with unauthorized data
        // modification are resolved.)
        dentalMeshObject_->swapDentalData( tempBackup );
        // restore data from history backup
        dentalMeshObject_->swapDentalData( backup_ );

        dentalMeshObject_->setDirtyGeometry( false );
    }
    if ( dentalMeshObject_ )
    {
        // send signal
        EventDataDentalGeometryChanged eventData{ dentalMeshObject_.get() };
        DataModel::signal()( { Event::Type::DentalGeometryChanged, &eventData } );
    }
}

size_t DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup::heapBytes() const
{
    return 0;
}

void changeToothStatusWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus statusNew,
    const std::optional<DataModel::ToothChart::StatusData>& data,
    std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback )
{
    ToothChartUtils::changeToothStatus(
        jawPair, tid, statusNew, data, std::move( onStatusChangeCallback ),
        [tid]( const bool resetsStages )
        {
            DentalBitset changedIds;
            changedIds.insert( tid );
            if ( resetsStages )
            {
                MR::AppendHistory<MR::CombinedHistoryAction>(
                    std::string( "Tooth status change and reset stages" ),
                    std::vector<std::shared_ptr<MR::HistoryAction>>{
                        std::make_shared<TeethStagesChanged>( changedIds ),
                        std::make_shared<TeethStatusChanged>( changedIds ), std::make_shared<IPRChanged>() } );
            }
            else
            {
                MR::AppendHistory<TeethStatusChanged>( changedIds );
            }
        } );
}

JawGingivaTypeChanged::JawGingivaTypeChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType )
{
    if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        gingivaType_ = jaw->getGingivaType();
}

std::string JawGingivaTypeChanged::name() const
{
    return name_;
}

void JawGingivaTypeChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    const auto jaw = DataModel::getJaw( jawPair, jawType_ );
    if ( !jaw )
        return;
    const DataModel::GingivaType gingivaTypeNow = jaw->getGingivaType();
    DataModel::setJawGingivaType( jawPair, jawType_, gingivaType_ );
    gingivaType_ = gingivaTypeNow;
}

size_t JawGingivaTypeChanged::heapBytes() const
{
    return name_.capacity();
}

RealGingivaReplaced::RealGingivaReplaced(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType ),
    realGingiva_( DataModel::getRealGingiva( jawPair, jawType ) )
{}

std::string RealGingivaReplaced::name() const
{
    return name_;
}

void RealGingivaReplaced::action( Type )
{
    const auto jawPair = jawPair_.lock();
    if ( !jawPair )
        return;
    auto realGingivaNow = DataModel::getRealGingiva( jawPair, jawType_ );
    if ( realGingiva_ )
        DataModel::addRealGingiva( jawPair, jawType_, realGingiva_ );
    else
        DataModel::removeRealGingiva( jawPair, jawType_ );
    realGingiva_ = std::move( realGingivaNow );
}

size_t RealGingivaReplaced::heapBytes() const
{
    // the gingiva put back is the action's alone while it is out of the case
    return name_.capacity() + ( realGingiva_ && !realGingiva_->parent() ? realGingiva_->heapBytes() : 0 );
}

JawGingivaBaseChanged::JawGingivaBaseChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::GingivaBaseSettings& otherBase )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType ), otherBase_( otherBase )
{}

std::string JawGingivaBaseChanged::name() const
{
    return name_;
}

void JawGingivaBaseChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    if ( !DataModel::getJaw( jawPair, jawType_ ) )
        return;
    const DataModel::GingivaBaseSettings baseNow = SI::getGingivaBaseOfJaw( jawPair, jawType_ );
    DataModel::setGingivaBase( jawPair, jawType_, otherBase_ );
    otherBase_ = baseNow;
}

size_t JawGingivaBaseChanged::heapBytes() const
{
    return name_.capacity();
}

ZeroStageGeometryChanged::ZeroStageGeometryChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType )
{
    if ( const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ) )
        if ( const auto zeroStage = realGingiva->getZeroStage() )
            otherGeometry_ = zeroStage->getGeometry();
}

std::string ZeroStageGeometryChanged::name() const
{
    return name_;
}

void ZeroStageGeometryChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType_ );
    const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
    if ( !zeroStage )
        return;
    DataModel::RealGingivaGeometry geometryNow = zeroStage->getGeometry();
    DataModel::setZeroStageGeometry( jawPair, jawType_, std::move( otherGeometry_ ) );
    otherGeometry_ = std::move( geometryNow );
}

size_t ZeroStageGeometryChanged::heapBytes() const
{
    const DataModel::GingivaRegions& regions = otherGeometry_.markup.exportRegions;
    size_t bytes = name_.capacity() + otherGeometry_.zeroStageMesh.heapBytes() +
        otherGeometry_.markup.deformable.heapBytes() + otherGeometry_.wallSeeds.heapBytes() +
        regions.crown.heapBytes() + regions.interproximal.heapBytes() + regions.wall.heapBytes() +
        regions.bottom.heapBytes() + regions.bottomBoundary.heapBytes() +
        size_t( otherGeometry_.zeroStageToothXfs.count() ) * sizeof( MR::AffineXf3f );
    for ( const auto& patch : otherGeometry_.markup.underTooth )
        bytes += patch->heapBytes();
    return bytes;
}

RealGingivaDeformerTypeChanged::RealGingivaDeformerTypeChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType )
{
    if ( const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ) )
        deformerType_ = realGingiva->getDeformerType();
}

std::string RealGingivaDeformerTypeChanged::name() const
{
    return name_;
}

void RealGingivaDeformerTypeChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType_ );
    if ( !realGingiva )
        return;
    const DataModel::GingivaDeformerType deformerTypeNow = realGingiva->getDeformerType();
    DataModel::setRealGingivaDeformerType( jawPair, jawType_, deformerType_ );
    deformerType_ = deformerTypeNow;
}

size_t RealGingivaDeformerTypeChanged::heapBytes() const
{
    return name_.capacity();
}

RealGingivaDeformerParamsChanged::RealGingivaDeformerParamsChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType )
{
    if ( const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ) )
        deformerParams_ = realGingiva->getDeformerParams();
}

std::string RealGingivaDeformerParamsChanged::name() const
{
    return name_;
}

void RealGingivaDeformerParamsChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType_ );
    if ( !realGingiva )
        return;
    DataModel::DeformerParams deformerParamsNow = realGingiva->getDeformerParams();
    DataModel::setRealGingivaDeformerParams( jawPair, jawType_, deformerParams_ );
    deformerParams_ = std::move( deformerParamsNow );
}

size_t RealGingivaDeformerParamsChanged::heapBytes() const
{
    return name_.capacity();
}

RealGingivaTrimlineChanged::RealGingivaTrimlineChanged(
    const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
  : name_( name ), jawPair_( jawPair ), jawType_( jawType ),
    trimline_( DataModel::getRealGingivaTrimline( jawPair, jawType ) )
{}

std::string RealGingivaTrimlineChanged::name() const
{
    return name_;
}

void RealGingivaTrimlineChanged::action( Type )
{
    const auto jawPair = jawPair_.lock();
    if ( !DataModel::getGingivaScan( jawPair, jawType_ ) )
        return;
    std::optional<DataModel::RealGingivaTrimline> trimlineNow = DataModel::getRealGingivaTrimline( jawPair, jawType_ );
    DataModel::setRealGingivaTrimline( jawPair, jawType_, std::move( trimline_ ) );
    trimline_ = std::move( trimlineNow );
}

size_t RealGingivaTrimlineChanged::heapBytes() const
{
    return name_.capacity() + ( trimline_ ? trimline_->keyPoints.capacity() * sizeof( MR::Vector3f ) : 0 );
}

void setRealGingivaTrimlineWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    std::optional<DataModel::RealGingivaTrimline> trimline, const std::string& historyName )
{
    if ( !DataModel::getGingivaScan( jawPair, jawType ) ||
         DataModel::getRealGingivaTrimline( jawPair, jawType ) == trimline )
        return;
    MR::AppendHistory<RealGingivaTrimlineChanged>( historyName, jawPair, jawType );
    DataModel::setRealGingivaTrimline( jawPair, jawType, std::move( trimline ) );
}

void setRealGingivaDeformerTypeWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::GingivaDeformerType deformerType, const std::string& historyName )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    if ( !realGingiva || realGingiva->getDeformerType() == deformerType )
        return;
    MR::AppendHistory<RealGingivaDeformerTypeChanged>( historyName, jawPair, jawType );
    DataModel::setRealGingivaDeformerType( jawPair, jawType, deformerType );
}

void setRealGingivaDeformerParamsWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::DeformerParams& deformerParams, const std::string& historyName )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    if ( !realGingiva || realGingiva->getDeformerParams() == deformerParams )
        return;
    MR::AppendHistory<RealGingivaDeformerParamsChanged>( historyName, jawPair, jawType );
    DataModel::setRealGingivaDeformerParams( jawPair, jawType, deformerParams );
}

void setJawGingivaTypeWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DataModel::GingivaType gingivaType,
    const std::string& historyName )
{
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    if ( !jaw || jaw->getGingivaType() == gingivaType )
        return;
    MR::AppendHistory<JawGingivaTypeChanged>( historyName, jawPair, jawType );
    DataModel::setJawGingivaType( jawPair, jawType, gingivaType );
}

void correctExtractedOnStageTeethStatusWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx )
{
    const auto changedIds = ToothChartUtils::teethExtractedPastStage( jawPair, newFinalStageIdx );
    if ( changedIds.empty() )
        return;
    MR::AppendHistory<TeethStatusChanged>( changedIds );
    ToothChartUtils::correctExtractedOnStageTeethStatus( jawPair, newFinalStageIdx );
}

} // namespace SI::HistoryActions
