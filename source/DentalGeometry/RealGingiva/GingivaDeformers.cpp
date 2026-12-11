#include "GingivaDeformers.h"

#include "ArapGingivaDeformer.h"
#include "LaplacianGingivaDeformer.h"
#include "NearestTeethGingivaDeformer.h"
#include "StaticGingivaDeformer.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/Tooth.h"

#include "MRMesh/MRParallelFor.h"

namespace
{

struct StageGingivaBuilder
{
    // weak: the gingiva holding this builder lives under the pair
    std::weak_ptr<DataModel::JawPair> jawPair;
    std::shared_ptr<RealGingiva::PreparedDeformers> preparedDeformers;

    MR::Expected<DataModel::GingivaResult> operator()(
        const JawType jawType, const int stage, const bool /*isRealTime*/ ) const
    {
        const auto lockedJawPair = jawPair.lock();
        if ( !lockedJawPair )
            return MR::unexpected( "The jaw pair of the real gingiva is gone" );
        return RealGingiva::buildStageGingiva( lockedJawPair, jawType, stage, preparedDeformers.get() );
    }
};

DentalContainer<std::shared_ptr<const MR::Mesh>> sCollectToothMeshes(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teeth )
{
    DentalContainer<std::shared_ptr<const MR::Mesh>> toothMeshes;
    for ( const ToothID toothId : teeth )
        if ( const auto tooth = DataModel::getTooth( jawPair, toothId ); tooth && tooth->sharedMesh() )
            toothMeshes[toothId] = tooth->sharedMesh();
    return toothMeshes;
}

DataModel::GingivaDeformerInput sMakeDeformerInput(
    const RealGingiva::DeformSource& source, const DentalContainer<const MR::Mesh*>& toothMeshViews,
    const bool isRealTime )
{
    return {
        .zeroStageMesh = *source.zeroStageMesh,
        .markup = source.markup,
        .basis = source.basis,
        .zeroStageToothXfs = source.zeroStageToothXfs,
        .targetToothXfs = source.jawTargetToothXfs,
        .isRealTime = isRealTime,
        .toothMeshes = &toothMeshViews,
        .cancelled = source.cancelled };
}

MR::Expected<RealGingiva::ShownGingivaDeform> sDeformPoints(
    const DataModel::IGingivaDeformer& deformer, const DataModel::GingivaDeformerInput& input )
{
    RealGingiva::ShownGingivaDeform shownDeform{ .points = input.zeroStageMesh.points };
    if ( auto moved = deformer.deformPoints( input, shownDeform.points ); !moved )
        return MR::unexpected( std::move( moved.error() ) );
    return shownDeform;
}

MR::Expected<RealGingiva::ShownGingivaDeform> sDeformRemeshed(
    const DataModel::IGingivaDeformer& deformer, const DataModel::GingivaDeformerInput& input )
{
    auto remeshed = deformer.deform( input );
    if ( !remeshed )
        return MR::unexpected( std::move( remeshed.error() ) );
    return RealGingiva::ShownGingivaDeform{ .remeshed = std::move( *remeshed ) };
}

bool sIsSameMesh( const std::weak_ptr<const MR::Mesh>& oneMesh, const std::weak_ptr<const MR::Mesh>& otherMesh )
{
    return !oneMesh.owner_before( otherMesh ) && !otherMesh.owner_before( oneMesh );
}

} // namespace

namespace RealGingiva
{

DataModel::GingivaDeformerType chooseDeformerType(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::GingivaDeformerType configured )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    return realGingiva ? realGingiva->getDeformerType() : configured;
}

std::shared_ptr<DataModel::IGingivaDeformer> makeDeformer(
    const DataModel::GingivaDeformerType type, const DeformerParams& params )
{
    switch ( type )
    {
    case DataModel::GingivaDeformerType::Laplacian:
        return std::make_shared<LaplacianGingivaDeformer>( params );
    case DataModel::GingivaDeformerType::Arap:
        return std::make_shared<ArapGingivaDeformer>( params );
    case DataModel::GingivaDeformerType::FollowNearestTeeth:
        return std::make_shared<NearestTeethGingivaDeformer>( params );
    case DataModel::GingivaDeformerType::Static:
        break;
    }
    return std::make_shared<StaticGingivaDeformer>();
}

std::shared_ptr<const DataModel::IGingivaDeformer> makePreparedDeformer(
    const DataModel::GingivaDeformerType type, const DeformerParams& params, const MR::Mesh& zeroStageMesh,
    const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const DataModel::BaseRingLayout* baseRing )
{
    auto deformer = makeDeformer( type, params );
    if ( const auto prepared = deformer->prepare( zeroStageMesh, markup, basis, baseRing ); !prepared )
    {
        Logs::error(
            "Real gingiva deformer {} failed to prepare, the static one is used instead: {}",
            magic_enum::enum_name( type ), prepared.error() );
        deformer = std::make_shared<StaticGingivaDeformer>();
    }
    return deformer;
}

std::shared_ptr<const DataModel::IGingivaDeformer> makePreparedDeformer( const DeformerRequest& request )
{
    assert( request.zeroStage && request.zeroStage->meshPtr() );
    return makePreparedDeformer(
        request.type, request.params, *request.zeroStage->meshPtr(), request.zeroStage->getMarkup(),
        request.zeroStage->getBasis(), request.zeroStage->getBaseRingLayout() );
}

std::vector<DeformerRequest> collectDeformerRequests(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes )
{
    std::vector<DeformerRequest> requests;
    for ( const JawType jawType : jawTypes )
    {
        const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
        if ( !realGingiva )
            continue;
        auto zeroStage = realGingiva->getZeroStage();
        if ( zeroStage && zeroStage->meshPtr() )
            requests.push_back(
                { .jawType = jawType,
                  .zeroStage = std::move( zeroStage ),
                  .type = realGingiva->getDeformerType(),
                  .params = realGingiva->getDeformerParams() } );
    }
    return requests;
}

std::shared_ptr<const DataModel::IGingivaDeformer> PreparedDeformers::get( const DeformerRequest& request )
{
    const std::shared_ptr<JawDeformers> jawDeformers = findOrAddJawDeformers_( request );
    std::shared_ptr<const DataModel::IGingivaDeformer> deformer = findPrepared_( *jawDeformers, request.type );
    if ( !deformer )
    {
        std::lock_guard prepareLock( jawDeformers->prepareMutex );
        deformer = findPrepared_( *jawDeformers, request.type );
        if ( !deformer )
        {
            deformer = makePreparedDeformer( request );
            std::lock_guard lock( mutex_ );
            jawDeformers->byType[request.type] = deformer;
        }
    }
    return deformer;
}

bool PreparedDeformers::isPrepared( const DeformerRequest& request ) const
{
    const std::weak_ptr<const MR::Mesh> zeroStageMesh = request.zeroStage->sharedMesh();
    std::lock_guard lock( mutex_ );
    const auto jawDeformers = byJaw_.find( request.jawType );
    return jawDeformers != byJaw_.end() && sIsSameMesh( jawDeformers->second->zeroStageMesh, zeroStageMesh ) &&
        jawDeformers->second->params == request.params && jawDeformers->second->byType.contains( request.type );
}

std::shared_ptr<PreparedDeformers::JawDeformers> PreparedDeformers::findOrAddJawDeformers_(
    const DeformerRequest& request )
{
    const std::weak_ptr<const MR::Mesh> zeroStageMesh = request.zeroStage->sharedMesh();
    std::lock_guard lock( mutex_ );
    std::shared_ptr<JawDeformers>& jawDeformers = byJaw_[request.jawType];
    // a preparation still running for the entry replaced finishes into one nobody finds any more
    if ( !jawDeformers || !sIsSameMesh( jawDeformers->zeroStageMesh, zeroStageMesh ) ||
         jawDeformers->params != request.params )
    {
        jawDeformers = std::make_shared<JawDeformers>();
        jawDeformers->zeroStageMesh = zeroStageMesh;
        jawDeformers->params = request.params;
    }
    return jawDeformers;
}

std::shared_ptr<const DataModel::IGingivaDeformer> PreparedDeformers::findPrepared_(
    const JawDeformers& jawDeformers, const DataModel::GingivaDeformerType type ) const
{
    std::lock_guard lock( mutex_ );
    const auto deformer = jawDeformers.byType.find( type );
    return deformer != jawDeformers.byType.end() ? deformer->second : nullptr;
}

void DeformSource::copyToothMeshes()
{
    // varMesh() edits a tooth's mesh in place unless another object links it; a worker's pointer does not count there
    std::vector<ToothID> toothIds;
    for ( const ToothID toothId : toothMeshes.index() )
        toothIds.push_back( toothId );
    MR::ParallelFor(
        toothIds,
        [this, &toothIds]( const size_t toothIdx )
        {
            std::shared_ptr<const MR::Mesh>& toothMesh = toothMeshes[toothIds[toothIdx]];
            toothMesh = std::make_shared<const MR::Mesh>( *toothMesh );
        } );
}

MR::Expected<DeformSource> collectDeformSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers )
{
    const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    if ( !realGingiva )
        return MR::unexpected( fmt::format( "No real gingiva for the {} jaw", toString( jawType ) ) );
    const auto zeroStage = realGingiva->getZeroStage();
    if ( !zeroStage || !zeroStage->meshPtr() )
        return MR::unexpected(
            fmt::format( "Real gingiva of the {} jaw has no zero-stage model", toString( jawType ) ) );

    const DeformerRequest request{
        .jawType = jawType,
        .zeroStage = zeroStage,
        .type = realGingiva->getDeformerType(),
        .params = realGingiva->getDeformerParams() };
    DentalContainer<MR::AffineXf3f> jawTargetToothXfs = targetToothXfs & DentalBitset::Presets::jawTeeth( jawType );
    auto toothMeshes = sCollectToothMeshes( jawPair, jawTargetToothXfs.index() );
    return DeformSource{
        .jawType = jawType,
        .zeroStageMesh = zeroStage->sharedMesh(),
        .markup = zeroStage->getMarkup(),
        .basis = zeroStage->getBasis(),
        .zeroStageToothXfs = zeroStage->getToothXfs(),
        .deformer = preparedDeformers ? preparedDeformers->get( request ) : makePreparedDeformer( request ),
        .jawTargetToothXfs = std::move( jawTargetToothXfs ),
        .toothMeshes = std::move( toothMeshes ) };
}

MR::Expected<DataModel::GingivaResult> deformRealGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers /*= nullptr*/ )
{
    const auto source = collectDeformSource( jawPair, jawType, targetToothXfs, preparedDeformers );
    if ( !source )
        return MR::unexpected( source.error() );
    const DentalContainer<const MR::Mesh*> toothMeshViews = source->viewToothMeshes();
    return source->deformer->deform( sMakeDeformerInput( *source, toothMeshViews, false ) );
}

MR::Expected<ShownGingivaDeform> deformShownRealGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& targetToothXfs, PreparedDeformers* preparedDeformers,
    const bool remeshAllowed )
{
    const auto source = collectDeformSource( jawPair, jawType, targetToothXfs, preparedDeformers );
    if ( !source )
        return MR::unexpected( source.error() );
    return deformShownRealGingiva( *source, remeshAllowed );
}

MR::Expected<ShownGingivaDeform> deformShownRealGingiva( const DeformSource& source, const bool remeshAllowed )
{
    const DentalContainer<const MR::Mesh*> toothMeshViews = source.viewToothMeshes();
    const DataModel::GingivaDeformerInput input = sMakeDeformerInput( source, toothMeshViews, true );
    const bool remeshes = source.deformer->changesTopology();
    auto shownDeform = remeshes && remeshAllowed ? sDeformRemeshed( *source.deformer, input )
                                                 : sDeformPoints( *source.deformer, input );
    if ( shownDeform )
        shownDeform->remeshPending = remeshes && !remeshAllowed;
    return shownDeform;
}

MR::Expected<DataModel::GingivaResult> buildStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    PreparedDeformers* preparedDeformers /*= nullptr*/ )
{
    // only the teeth the stage presents: a deformer treats a tooth extracted by then as missing
    const DentalBitset presentedTeeth =
        DataModel::getTeethPresented( jawPair, stage, jawType, DataModel::ExactToothType::Any ).index();
    return deformRealGingiva(
        jawPair, jawType, DataModel::calcTeethStageOrCurrentTransforms( jawPair, presentedTeeth, stage ),
        preparedDeformers );
}

void installStageGingivaBuilder(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::shared_ptr<PreparedDeformers> preparedDeformers )
{
    for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
    {
        if ( const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ) )
            realGingiva->setThreadSafeGingivaDeformer( StageGingivaBuilder{ jawPair, preparedDeformers } );
    }
}

} // namespace RealGingiva
