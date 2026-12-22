#include "TeethTransforms.h"

#include "DataModelUtils.h"
#include "Event.h"
#include "JawPair.h"
#include "RoundingPrecision.h"
#include "StageController.h"
#include "Tooth.h"
#include "ToothStages.h"

#include "Geometry/VectorUtils.h"
#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/Logs.h"

#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRPlane3.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{

const auto angleCheck( const AngleType& val, const AngleType& from, const AngleType& to )
{
    const int rotationPrecisionMul = (int)std::pow( 10, DataModel::precisionRotationDefault() );
    const auto valNorm = (int)( val.degrees() * rotationPrecisionMul );
    const auto fromNorm = (int)( from.degrees() * rotationPrecisionMul );
    const auto toNorm = (int)( to.degrees() * rotationPrecisionMul );
    return ( valNorm >= fromNorm ) && ( valNorm <= toNorm );
};

const auto translationCheck( const LengthType& val, const LengthType& from, const LengthType& to )
{
    const int translationPrecisionMul = (int)std::pow( 10, DataModel::precisionTranslationDefault() );
    const auto valNorm = (int)( val.mm() * translationPrecisionMul );
    const auto fromNorm = (int)( from.mm() * translationPrecisionMul );
    const auto toNorm = (int)( to.mm() * translationPrecisionMul );
    return ( valNorm >= fromNorm ) && ( valNorm <= toNorm );
};

MR::FaceBitSet sCrownOrRootFaces( const DataModel::Tooth& tooth, const bool crownPart )
{
    const MR::Mesh& mesh = *tooth.meshPtr();
    MR::FaceBitSet faces = mesh.topology.getValidFaces();
    if ( const auto& crown = tooth.getCrownFaces(); crown && crown->any() )
    {
        const MR::FaceBitSet crownFaces = *crown & faces;
        const MR::FaceBitSet part = crownPart ? crownFaces : faces - crownFaces;
        // tooth of crown alone has no root: its bottom is bottom of crown
        if ( part.any() )
            faces = part;
    }
    return faces;
}

// Top of crown or bottom of root, as Segmentor finds them: centre of that part's box in tooth basis at its top or
// bottom, laid onto surface along occlusal. Front tooth crown takes middle of incisal edge instead
MR::Vector3f sCrownTopOrRootBottom( const DataModel::Tooth& tooth, const bool crownTop )
{
    const MR::Mesh& mesh = *tooth.meshPtr();
    MR::FaceBitSet faces = sCrownOrRootFaces( tooth, crownTop );

    const MR::AffineXf3f basis = tooth.getBasis();
    const MR::AffineXf3f basisInverse = basis.inverse();
    const MR::Vector3f occlusal = basis.A.col( 2 ).normalized();
    const MR::Box3f box = mesh.computeBoundingBox( &faces, &basisInverse );

    if ( crownTop && tooth.getToothID().isAnterior() )
    {
        // section across mesial axis through middle of crown, its point farthest along occlusal
        const MR::Vector3f center = basis( box.center() );
        const MR::Plane3f plane = MR::Plane3f::fromDirAndPt( basis.A.col( 0 ).normalized(), center );
        std::optional<MR::Vector3f> top;
        for ( const auto& section : MR::extractPlaneSections( { mesh, &faces }, plane ) )
        {
            for ( const auto& edgePoint : section )
            {
                const MR::Vector3f point = mesh.edgePoint( edgePoint );
                if ( !top || MR::dot( point - *top, occlusal ) > 0.f )
                    top = point;
            }
        }
        if ( top )
            return *top;
    }

    const MR::Vector3f center = basis( { box.center().x, box.center().y, crownTop ? box.max.z : box.min.z } );
    const auto hit = MR::rayMeshIntersect( { mesh, &faces }, MR::Line3f( center, crownTop ? -occlusal : occlusal ) );
    return hit ? hit.proj.point : center;
}

// Translation along axes of moved tooth matches compass only while compass turns with tooth
bool sTranslationInTargetBasis( const TeethTransforms::ToothMovementAxes& axes )
{
    return axes.basis == TeethTransforms::ToothMovementBasis::Current && axes.translationInTargetBasis;
}

MR::Vector3f sCrownMesialOrDistal( const DataModel::Tooth& tooth, const bool mesial )
{
    const MR::Mesh& mesh = *tooth.meshPtr();
    const MR::FaceBitSet faces = sCrownOrRootFaces( tooth, true );

    const MR::AffineXf3f basis = tooth.getBasis();
    const MR::AffineXf3f basisInverse = basis.inverse();
    const MR::Box3f box = mesh.computeBoundingBox( &faces, &basisInverse );

    const MR::Vector3f edgeDirection = mesial ? tooth.getMesialDirection() : -tooth.getMesialDirection();
    const bool edgeAlongPositiveX = MR::dot( edgeDirection, basis.A.col( 0 ) ) > 0.f;
    const float xExtreme = edgeAlongPositiveX ? box.max.x : box.min.x;

    const MR::Vector3f boxFacePoint = basis( { xExtreme, box.center().y, box.center().z } );
    const auto hit = MR::rayMeshIntersect( { mesh, &faces }, MR::Line3f( boxFacePoint, -edgeDirection ) );
    return hit ? hit.proj.point : boxFacePoint;
}

} // namespace

namespace TeethTransforms
{

const std::string& modeToText( const ToothTransformDeltaMode mode )
{
    static const std::string initialToActive = _t( "Initial to active" );
    static const std::string initialToFinal = _t( "Initial to final" );
    static const std::string previousToActive = _t( "Previous to active" );
    static const std::string unknown = "Unknown";

    if ( mode == ToothTransformDeltaMode::InitialToActive )
        return initialToActive;

    if ( mode == ToothTransformDeltaMode::InitialToFinal )
        return initialToFinal;

    if ( mode == ToothTransformDeltaMode::PreviousToActive )
        return previousToActive;

    assert( false );

    return unknown;
}

bool axesTurnWithTooth( const ToothMovementAxes& axes )
{
    return axes.basis == ToothMovementBasis::Current;
}

MR::Vector3f getToothBasisOriginLocal( const DataModel::Tooth& tooth, const ToothMovementBasisOrigin origin )
{
    if ( origin == ToothMovementBasisOrigin::Center || !tooth.meshPtr() )
        return tooth.getOrigin();

    if ( origin == ToothMovementBasisOrigin::Mesial || origin == ToothMovementBasisOrigin::Distal )
    {
        const bool mesial = origin == ToothMovementBasisOrigin::Mesial;
        if ( const auto landmark = tooth.getLandmarkPoint(
                 mesial ? DataModel::ToothLandmarkPoint::MIP : DataModel::ToothLandmarkPoint::DIP ) )
            return *landmark;
        return sCrownMesialOrDistal( tooth, mesial );
    }

    const bool crownTop = origin == ToothMovementBasisOrigin::Crown;
    // point set by hand wins over the one worked out
    if ( const auto landmark = tooth.getLandmarkPoint(
             crownTop ? DataModel::ToothLandmarkPoint::IPT : DataModel::ToothLandmarkPoint::RAP ) )
        return *landmark;
    return sCrownTopOrRootBottom( tooth, crownTop );
}

MR::AffineXf3f getToothReferenceBasis(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::Tooth& tooth, const ToothMovementAxes& axes )
{
    const MR::AffineXf3f toothBasis = tooth.getBasis();
    // mesh of tooth stands in that frame as stage transform puts it: at initial stage for Initial, as it is else.
    // Absolute is dental axes themselves laid along jaw, whatever initial transform of tooth is
    const MR::AffineXf3f meshToFrame =
        axes.basis == ToothMovementBasis::Initial ? tooth.getStages().getInitialXf() : MR::AffineXf3f{};
    MR::AffineXf3f basis = meshToFrame * toothBasis;

    if ( axes.basis == ToothMovementBasis::Absolute && jawPair )
    {
        const MR::Vector3f occlusal =
            DataModel::getJawOcclusalDirectionLocal( jawPair, tooth.getToothID().jawType() ).normalized();
        // buccal of tooth laid across occlusal of jaw, so the two stay orthonormal
        const MR::Vector3f buccal = VectorUtils::normalComponentOfTo( basis.A.col( 1 ), occlusal );
        if ( !VectorUtils::isDegenerateLength( buccal ) )
            basis = XfUtils::worldToBasis( buccal.normalized(), occlusal, basis.b );
    }

    basis.b = meshToFrame( getToothBasisOriginLocal( tooth, axes.origin ) );
    return basis;
}

MR::AffineXf3f getToothCompassXf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::Tooth& tooth, const ToothMovementAxes& axes )
{
    const MR::AffineXf3f toothWorldXf = tooth.worldXf();
    if ( axes.basis == ToothMovementBasis::Current )
        return toothWorldXf * getToothReferenceBasis( jawPair, tooth, axes );

    // jaw frame: world xf of tooth without its stage transform; origin follows tooth where it stands now
    const MR::AffineXf3f jawWorldXf = toothWorldXf * tooth.xf().inverse();
    const MR::Matrix3f axesNow = ( jawWorldXf * getToothReferenceBasis( jawPair, tooth, axes ) ).A;
    return { axesNow, toothWorldXf( getToothBasisOriginLocal( tooth, axes.origin ) ) };
}

XfUtils::TransformValues getToothDeltaTransform(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId, const ToothTransformDeltaMode mode,
    const ToothMovementAxes& axes /*= {}*/ )
{
    // the two read the same angles and differ in the axes the translation is written in
    const auto decompose = sTranslationInTargetBasis( axes ) ? &XfUtils::getDeltaXfValuesInTargetBasis
                                                             : &XfUtils::getDeltaXfValuesInReferenceBasis;
    if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
    {
        if ( mode == ToothTransformDeltaMode::InitialToActive )
        {
            auto toothActiveXf = DataModel::calcToothActiveTransform( toothId );
            auto toothFinalBasis = getToothReferenceBasis( jawPair, *tooth, axes );
            auto toothInitialXf = tooth->getStages().getInitialXf();
            return decompose( toothFinalBasis, toothActiveXf, toothInitialXf, toothId );
        }
        else if ( mode == ToothTransformDeltaMode::InitialToFinal )
        {
            auto toothInitialXf = tooth->getStages().getInitialXf();
            auto toothFinalBasis = getToothReferenceBasis( jawPair, *tooth, axes );
            auto toothFinalXf = tooth->getStages().getFinalXf();
            return decompose( toothFinalBasis, toothFinalXf, toothInitialXf, toothId );
        }
        else if ( mode == ToothTransformDeltaMode::PreviousToActive )
        {
            auto toothActiveXf = DataModel::calcToothActiveTransform( toothId );
            auto toothFinalXf = getToothReferenceBasis( jawPair, *tooth, axes );
            int previousIndex = std::clamp(
                DataModel::StageController::instance().getActive().index - 1, 0,
                DataModel::StageController::instance().getFinal().index );
            auto toothPreviousXf = DataModel::calcToothStageTransform( jawPair, toothId, previousIndex );
            return decompose( toothFinalXf, toothActiveXf, toothPreviousXf, toothId );
        };
    }
    assert( false );

    return {};
}

XfUtils::TransformValues getToothDeltaTransformBetweenKeypoints(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage1, const int stage2 )
{
    if ( tooth )
    {
        const DataModel::ToothStages& stages = tooth->getStages();

        if ( stages.hasKeyPoint( stage1 ) && stages.hasKeyPoint( stage2 ) )
        {
            const auto keypointXf1 = DataModel::calcToothStageTransform( tooth, stage1 );
            const auto keypointXf2 = DataModel::calcToothStageTransform( tooth, stage2 );
            auto toothFinalXf = tooth->getBasis();
            return XfUtils::getDeltaXfValuesInReferenceBasis(
                toothFinalXf, keypointXf2, keypointXf1, tooth->getToothID() );
        }
    }

    assert( false );

    return {};
}

XfUtils::TransformValues getToothDeltaTransformFromKeypointToFinal(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage )
{
    if ( tooth )
    {
        const DataModel::ToothStages& stages = tooth->getStages();

        if ( stages.hasKeyPoint( stage ) )
        {
            const auto keypointXf1 = DataModel::calcToothStageTransform( tooth, stage );
            const auto keypointXfFinal = tooth->getStages().getFinalXf();
            auto toothFinalXf = tooth->getBasis();
            return XfUtils::getDeltaXfValuesInReferenceBasis(
                toothFinalXf, keypointXfFinal, keypointXf1, tooth->getToothID() );
        }
    }

    assert( false );
    return {};
}

MR::AffineXf3f addToothDeltaTransform(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId, const ToothTransformDeltaMode mode,
    const XfUtils::TransformValues& deltaXfValuesInReferenceBasis, const ToothMovementAxes& axes /*= {}*/ )
{
    // reverse of what getToothDeltaTransform read, in the same axes
    const auto compose = sTranslationInTargetBasis( axes ) ? &XfUtils::addDeltaXfValuesInTargetBasisToXf
                                                           : &XfUtils::addDeltaXfValuesInReferenceBasisToXf;
    if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
    {
        if ( mode == ToothTransformDeltaMode::InitialToActive || mode == ToothTransformDeltaMode::InitialToFinal )
        {
            auto toothFinalBasis = getToothReferenceBasis( jawPair, *tooth, axes );
            auto toothInitialXf = tooth->getStages().getInitialXf();

            return compose( toothFinalBasis, deltaXfValuesInReferenceBasis, toothInitialXf, toothId );
        }
        else if ( mode == ToothTransformDeltaMode::PreviousToActive )
        {
            auto toothFinalBasis = getToothReferenceBasis( jawPair, *tooth, axes );
            int previousIndex = std::clamp(
                DataModel::StageController::instance().getActive().index - 1, 0,
                DataModel::StageController::instance().getFinal().index );
            auto toothPreviousXf = DataModel::calcToothStageTransform( jawPair, toothId, previousIndex );

            return compose( toothFinalBasis, deltaXfValuesInReferenceBasis, toothPreviousXf, toothId );
        };
    }
    assert( false );

    return {};
}

void setToothDeltaTransformBetweenKeypoints(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage1, const int stage2,
    const XfUtils::TransformValues& deltaXfValuesInReferenceBasis )
{
    if ( tooth )
    {
        const DataModel::ToothStages& stages = tooth->getStages();
        if ( stages.hasKeyPoint( stage1 ) && stages.hasKeyPoint( stage2 ) )
        {
            auto toothFinalBasis = tooth->getBasis();
            auto toothPreviousXf = DataModel::calcToothStageTransform( tooth, stage1 );
            const auto newXf = XfUtils::addDeltaXfValuesInReferenceBasisToXf(
                toothFinalBasis, deltaXfValuesInReferenceBasis, toothPreviousXf, tooth->getToothID() );
            DataModel::setToothStageTransform( tooth, stage2, newXf );
        }
    }
}

std::vector<ElementaryMovementType> checkTreatmentRestrictions(
    const XfUtils::TransformValues& extractedTransforms, const DataModel::ClinicalRestriction& restrictions )
{
    std::vector<ElementaryMovementType> inconsistentTransforms;
    if ( !angleCheck(
             extractedTransforms.angulation, restrictions.negativeLimits.angulation,
             restrictions.positiveLimits.angulation ) )
        inconsistentTransforms.push_back( ElementaryMovementType::AngulationRotation );
    if ( !angleCheck(
             extractedTransforms.inclination, restrictions.negativeLimits.inclination,
             restrictions.positiveLimits.inclination ) )
        inconsistentTransforms.push_back( ElementaryMovementType::InclinationRotation );
    if ( !angleCheck(
             extractedTransforms.rotation, restrictions.negativeLimits.rotation,
             restrictions.positiveLimits.rotation ) )
        inconsistentTransforms.push_back( ElementaryMovementType::OwnRotation );
    if ( !translationCheck(
             extractedTransforms.buccal, restrictions.negativeLimits.buccal, restrictions.positiveLimits.buccal ) )
        inconsistentTransforms.push_back( ElementaryMovementType::BuccalTranslation );
    if ( !translationCheck(
             extractedTransforms.mesial, restrictions.negativeLimits.mesial, restrictions.positiveLimits.mesial ) )
        inconsistentTransforms.push_back( ElementaryMovementType::MesialTranslation );
    if ( !translationCheck(
             extractedTransforms.occlusal, restrictions.negativeLimits.occlusal,
             restrictions.positiveLimits.occlusal ) )
        inconsistentTransforms.push_back( ElementaryMovementType::OcclusalTranslation );

    return inconsistentTransforms;
}

DataModel::ClinicalRestriction calcRestrictionsForRange(
    const DataModel::ClinicalRestriction& restrictions, int stagesCount )
{
    DataModel::ClinicalRestriction extendedRestrictions = restrictions;
    extendedRestrictions.positiveLimits = extendedRestrictions.positiveLimits * stagesCount;
    extendedRestrictions.negativeLimits = extendedRestrictions.negativeLimits * stagesCount;

    return extendedRestrictions;
}

XfUtils::TransformValues fixupTransform(
    const XfUtils::TransformValues& existingTransform, const DataModel::ClinicalRestriction& restrictions )
{
    XfUtils::TransformValues fixedTransform;

    fixedTransform.angulation.value = std::clamp(
        existingTransform.angulation.value, restrictions.negativeLimits.angulation.value,
        restrictions.positiveLimits.angulation.value );

    fixedTransform.inclination.value = std::clamp(
        existingTransform.inclination.value, restrictions.negativeLimits.inclination.value,
        restrictions.positiveLimits.inclination.value );

    fixedTransform.rotation.value = std::clamp(
        existingTransform.rotation.value, restrictions.negativeLimits.rotation.value,
        restrictions.positiveLimits.rotation.value );

    fixedTransform.buccal.value = std::clamp(
        existingTransform.buccal.value, restrictions.negativeLimits.buccal.value,
        restrictions.positiveLimits.buccal.value );

    fixedTransform.mesial.value = std::clamp(
        existingTransform.mesial.value, restrictions.negativeLimits.mesial.value,
        restrictions.positiveLimits.mesial.value );

    fixedTransform.occlusal.value = std::clamp(
        existingTransform.occlusal.value, restrictions.negativeLimits.occlusal.value,
        restrictions.positiveLimits.occlusal.value );

    return fixedTransform;
}

XfUtils::TransformValues applyMovementFilter(
    const XfUtils::TransformValues& transformValues, const DataModel::MovementFilter& filter )
{
    XfUtils::TransformValues filteredValues = transformValues;

    if ( !filter.showOcclusal )
    {
        filteredValues.occlusal = 0.f;
    }
    if ( !filter.showMesial )
    {
        filteredValues.mesial = 0.f;
    }
    if ( !filter.showBuccal )
    {
        filteredValues.buccal = 0.f;
    }

    if ( !filter.showRotation )
    {
        filteredValues.rotation = 0.f;
    }
    if ( !filter.showInclination )
    {
        filteredValues.inclination = 0.f;
    }
    if ( !filter.showAngulation )
    {
        filteredValues.angulation = 0.f;
    }

    return filteredValues;
}

MR::AffineXf3f filterMotionFromTransform(
    const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, std::shared_ptr<DataModel::Tooth> tooth,
    DataModel::ToothMotionType motionType )
{
    if ( tooth && motionType != DataModel::ToothMotionType::All )
    {
        auto toothFinalBasis = tooth->getBasis();
        XfUtils::TransformValues transformValues =
            XfUtils::getDeltaXfValuesInReferenceBasis( toothFinalBasis, targetXf, sourceXf, tooth->getToothID() );

        if ( motionType == DataModel::ToothMotionType::Translation )
        {
            // exclude rotation
            transformValues.inclination = 0.f;
            transformValues.angulation = 0.f;
            transformValues.rotation = 0.f;
        }
        else if ( motionType == DataModel::ToothMotionType::Rotation )
        {
            // exclude translation
            transformValues.mesial = 0.f;
            transformValues.buccal = 0.f;
            transformValues.occlusal = 0.f;
        }

        MR::AffineXf3f resultXf = XfUtils::addDeltaXfValuesInReferenceBasisToXf(
            toothFinalBasis, transformValues, sourceXf, tooth->getToothID() );

        return resultXf;
    }

    return targetXf;
}

void updateTeethFinalTransformsInDataModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalContainer<MR::AffineXf3f>& transforms )
{
    Logs::trace( "Update teeth final transforms in data model" );

    DentalBitset changedIds;
    for ( const auto& transform : transforms )
    {
        const auto tid = transform.id();
        if ( !DataModel::isToothMovableInFinePos( jawPair, tid ) )
            continue;
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            if ( *transform != tooth->getStages().getFinalXf() )
            {
                tooth->getStages().setFinalXf( *transform );
                changedIds.insert( tid );
            }
        }
    }
    if ( !changedIds.empty() )
    {
        EventDataTeethChanged eventData{ changedIds };
        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
    }
}

void updateTeethFinalTransformsInDataModelFromCurrentXf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teeth )
{
    Logs::trace( "Update tooth position" );

    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto tid : teeth )
    {
        if ( !DataModel::isToothMovableInFinePos( jawPair, tid ) )
            continue;
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            if ( tooth->xf() != tooth->getStages().getFinalXf() )
                transforms[tid] = tooth->xf();
        }
    }
    updateTeethFinalTransformsInDataModel( jawPair, transforms );
}

} // namespace TeethTransforms
