#include "VelocityVectorsWidget.h"

#include "SmileInspectorCommonPlugins/TeethMovementTableWidget.h"

#include "Geometry/ArrowMeshUtils.h"

#include "MRMesh/MRArrow.h"
#include "MRMesh/MRMeshIntersect.h"

namespace
{

std::shared_ptr<MR::ObjectMesh> makeTranslationArrow(
    const MR::Color& color, const std::string& name, const MR::Vector3f& base, const MR::Vector3f& vert )
{
    auto arrow = std::make_shared<MR::ObjectMesh>();
    arrow->setAncillary( true );
    arrow->setFrontColor( color, false );
    arrow->setBackColor( color );
    arrow->setPickable( false );
    arrow->setFlatShading( true );
    arrow->setVisible( true );
    arrow->setName( name );
    arrow->setMesh( std::make_shared<MR::Mesh>( MR::makeArrow( base, vert, 0.2f, 0.4f, 0.8f ) ) );
    return arrow;
}

std::shared_ptr<MR::ObjectMesh> makeRotationArrow(
    const MR::Color& color, const std::string& name, const MR::Vector3f& base, const MR::Vector3f& vert, float angle,
    bool inverted )
{
    auto arrow = std::make_shared<MR::ObjectMesh>();
    arrow->setAncillary( true );
    arrow->setFrontColor( color, false );
    arrow->setBackColor( color );
    arrow->setPickable( false );
    arrow->setFlatShading( true );
    arrow->setVisible( true );
    arrow->setName( name );

    MR::Mesh rotationArrowsMesh;
    rotationArrowsMesh.addMesh( MR::makeArrow( base, vert, 0.2f, 0.4f, 0.8f ) );

    MR::Mesh satelliteArrowMesh = ArrowMeshUtils::makeRotationArrowMesh( 1.f, 0.1f, angle, 0.0f, true, 0.2f, 0.6f );
    const MR::Vector3f rotationAxis = vert - base;
    MR::Vector3f satelliteNormal = inverted ? MR::Vector3f::minusZ() : MR::Vector3f::plusZ();
    const MR::AffineXf3f satelliteXf = MR::AffineXf3f::translation( ( vert + base ) / 2.f ) *
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( satelliteNormal, rotationAxis ) );
    satelliteArrowMesh.transform( satelliteXf );

    rotationArrowsMesh.addMesh( satelliteArrowMesh );

    arrow->setMesh( std::make_shared<MR::Mesh>( rotationArrowsMesh ) );
    return arrow;
}

}; // namespace

struct VelocityVectorsWidgetConfiguration
{
    float arrowThickness;

    MR::Vector4i translationArrowColor;
    float translationArrowMinLength;
    float translationArrowLengthMultiplier;

    MR::Vector4i rotationArrowColor;
    float rotationAxisArrowLength;
    float satelliteArrowLength;
    float minimalSatelliteArrowSector;

    MLHELPERS_REFLECTED ( ("ArrowThickness", arrowThickness)
        ("TranslationArrowColor", translationArrowColor)
        ("TranslationArrowMinLength", translationArrowMinLength)
        ("TranslationArrowLengthMultiplier", translationArrowLengthMultiplier)
        ("RotationAxisArrowLength", rotationAxisArrowLength)
        ("SatelliteArrowLength", satelliteArrowLength)
        ("MinimalSatelliteArrowSector", minimalSatelliteArrowSector)
        ("RotationArrowColor", rotationArrowColor) )
};

const VelocityVectorsWidgetConfiguration& getVelocityVectorsWidgetConfiguration()
{
    return MLHelpers::getConfig<VelocityVectorsWidgetConfiguration, "technical.VelocityVectorsWidgetConfiguration">();
}

void VelocityVectorsWidget::enable()
{
    if ( dataConnection_.connected() )
    {
        disable();
    }

    makeArrowObjects_();

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            switch ( event.type() )
            {
            case Event::Type::TeethStagingChanged:
            case Event::Type::StageChanged:
                removeArrowObjects_();
                makeArrowObjects_();
                break;
            default:
                break;
            }
        } );
}

void VelocityVectorsWidget::disable()
{
    dataConnection_.disconnect();
    removeArrowObjects_();
}

void VelocityVectorsWidget::makeArrowObjects_()
{
    const auto activeJawPair = DataModel::getActiveJawPair();
    for ( const auto& toothIt : DataModel::getTeeth( activeJawPair ) )
    {
        const ToothID toothId = toothIt.id();
        MR::AffineXf3f toothXf;

        if ( auto widget = TeethMovementTableWidget::instance() )
        {
            switch ( widget->getMode() )
            {
            case TeethTransforms::ToothTransformDeltaMode::InitialToFinal:
                {
                    toothXf = DataModel::calcToothStageTransform(
                        activeJawPair, toothId, DataModel::StageController::instance().getFinal().index );
                    break;
                }
            case TeethTransforms::ToothTransformDeltaMode::PreviousToActive:
                {
                    auto toothActiveXf = DataModel::calcToothStageTransform(
                        activeJawPair, toothId, DataModel::StageController::instance().getActive().index );
                    int previousIndex = std::clamp(
                        DataModel::StageController::instance().getActive().index - 1, 0,
                        DataModel::StageController::instance().getFinal().index );
                    auto toothPreviousXf = DataModel::calcToothStageTransform( activeJawPair, toothId, previousIndex );
                    toothXf = XfUtils::getDeltaXf( toothActiveXf, toothPreviousXf );
                    break;
                }
            case TeethTransforms::ToothTransformDeltaMode::InitialToActive:
            default:
                {
                    toothXf = DataModel::calcToothStageTransform(
                        activeJawPair, toothId, DataModel::StageController::instance().getActive().index );
                }
            }
        }
        else
        {
            toothXf = DataModel::calcToothStageTransform(
                activeJawPair, toothId, DataModel::StageController::instance().getActive().index );
        }

        const auto& tooth = *toothIt;

        addTranslationArrow_( *tooth, toothXf );
        addRotationArrow_( *tooth, toothXf );
    }
}

void VelocityVectorsWidget::addTranslationArrow_( DataModel::Tooth& tooth, const MR::AffineXf3f& toothXf )
{
    MR::Vector3f toothOrigin = tooth.getOrigin();

    MR::Vector3f translation = toothXf( toothOrigin ) - toothOrigin;

    if ( translation.length() < 1.e-3 )
    {
        return;
    }

    MR::Vector3f arrowBase = toothOrigin;
    if ( auto crown = DataModel::getCrown( DataModel::getActiveJawPair(), tooth.getToothID() ) )
    {
        arrowBase = crown->meshPtr()->findCenterFromBBox();
    }

    MR::MeshIntersectionResult intersectionResult;
    int safetyCounter = 0;
    do
    {
        intersectionResult = MR::rayMeshIntersect( *tooth.meshPtr(), MR::Line3f{ arrowBase, translation }, 0.001f );
        if ( intersectionResult )
        {
            arrowBase = intersectionResult.proj.point;
        }

        safetyCounter++;
        if ( safetyCounter > 5 )
        {
            break;
        }
    }
    while ( intersectionResult );

    const auto& configuration = getVelocityVectorsWidgetConfiguration();
    const float extendCoeff = configuration.translationArrowLengthMultiplier;
    const float minLength = configuration.translationArrowMinLength;
    MR::Vector3f endPoint = arrowBase + extendCoeff * translation + translation.normalized() * minLength;

    std::shared_ptr<MR::ObjectMesh> translationArrow = makeTranslationArrow(
        MR::Color( configuration.translationArrowColor ), "TranslationVelocityVector", arrowBase, endPoint );
    tooth.addChild( translationArrow );
    translationArrows_[tooth.getToothID()] = translationArrow;
}

void VelocityVectorsWidget::addRotationArrow_( DataModel::Tooth& tooth, const MR::AffineXf3f& toothXf )
{
    MR::Vector3f toothOrigin = tooth.getOrigin();

    MR::Quaternionf quaternion = MR::Quaternionf( toothXf.A );
    MR::Vector3f axis = quaternion.axis();
    const MR::Vector3f occlusal = tooth.getOcclusalDirection();

    bool inverted = false;
    if ( MR::dot( axis, occlusal ) < 0.f )
    {
        axis = -axis;
        inverted = true;
    }

    MR::Vector3f arrowBase = toothOrigin;
    if ( auto crown = DataModel::getCrown( DataModel::getActiveJawPair(), tooth.getToothID() ) )
    {
        arrowBase = crown->meshPtr()->findCenterFromBBox();
    }

    MR::MeshIntersectionResult intersectionResult;
    int safetyCounter = 0;
    do
    {
        intersectionResult = MR::rayMeshIntersect( *tooth.meshPtr(), MR::Line3f{ arrowBase, axis }, 0.001f );
        if ( intersectionResult )
        {
            arrowBase = intersectionResult.proj.point;
        }

        safetyCounter++;
        if ( safetyCounter > 5 )
        {
            break;
        }
    }
    while ( intersectionResult );

    const auto& configuration = getVelocityVectorsWidgetConfiguration();
    constexpr float extendCoeff = 10.f; // defines length of a direct arrow
    constexpr float minimalAngleArrowSector = MR::PI_F / 8.f; // defines minimal length of a round arrow
    std::shared_ptr<MR::ObjectMesh> rotationArrow = makeRotationArrow(
        MR::Color( configuration.rotationArrowColor ), "RotationVelocityVector", arrowBase,
        arrowBase + axis * extendCoeff, minimalAngleArrowSector + quaternion.angle(), inverted );
    tooth.addChild( rotationArrow );
    rotationArrows_[tooth.getToothID()] = rotationArrow;
}

void VelocityVectorsWidget::removeArrowObjects_()
{
    for ( const auto& arrow : translationArrows_ )
    {
        arrow.value()->detachFromParent();
    }
    translationArrows_.clear();

    for ( const auto& arrow : rotationArrows_ )
    {
        arrow.value()->detachFromParent();
    }
    rotationArrows_.clear();
}
