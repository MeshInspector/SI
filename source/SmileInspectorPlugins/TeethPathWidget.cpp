#include "TeethPathWidget.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"

namespace
{

struct TeethPathWidgetConfiguration
{
    float pathWidth;
    MR::Vector4i pathColor;
    float positionSize;
    MR::Vector4i positionColor;
    MLHELPERS_REFLECTED (  ("PathWidth", pathWidth) ("PathColor", pathColor) ("PositionSize", positionSize) ("PositionColor", positionColor))
};

const TeethPathWidgetConfiguration& sGetTeethPathWidgetConfiguration()
{
    return MLHelpers::getConfig<TeethPathWidgetConfiguration, "technical.TeethPathWidgetConfiguration">();
}

std::shared_ptr<MR::ObjectLines> sMakeToothPath( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    const auto jaw = DataModel::getJaw( jawPair, tid.jawType() );
    const auto& configuration = sGetTeethPathWidgetConfiguration();

    const auto tooth = DataModel::getTooth( jawPair, tid );
    const MR::Vector3f& toothOrigin = tooth->getOrigin();

    std::shared_ptr<MR::ObjectLines> toothPathObject = std::make_shared<MR::ObjectLines>();

    std::shared_ptr<MR::Polyline3> toothPath = std::make_shared<MR::Polyline3>();
    std::vector<MR::Vector3f> toothPositions;

    for ( int stage = 0; stage < DataModel::StageController::instance().count(); ++stage )
    {
        const MR::AffineXf3f toothXf = DataModel::calcToothStageTransform( jawPair, tid, stage );
        toothPositions.push_back( toothXf( toothOrigin ) );
    }
    toothPath->addFromPoints( toothPositions.data(), toothPositions.size(), false );
    toothPathObject->setPolyline( toothPath );
    toothPathObject->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    toothPathObject->setFrontColor( MR::Color( configuration.pathColor ), false );
    toothPathObject->setLineWidth( configuration.pathWidth );
    toothPathObject->setAncillary( true );
    jaw->addChild( toothPathObject );

    return toothPathObject;
}

std::shared_ptr<MR::ObjectPoints> sMakeToothPosition(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    const auto& configuration = sGetTeethPathWidgetConfiguration();

    const auto tooth = DataModel::getTooth( jawPair, tid );
    const MR::Vector3f& toothOrigin = tooth->getOrigin();

    std::shared_ptr<MR::PointCloud> point = std::make_shared<MR::PointCloud>();
    point->addPoint( toothOrigin );

    std::shared_ptr<MR::ObjectPoints> pointObject = std::make_shared<MR::ObjectPoints>();
    pointObject->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    pointObject->setFrontColor( MR::Color( configuration.positionColor ), false );
    pointObject->setPointSize( configuration.positionSize );
    pointObject->setPointCloud( point );
    pointObject->setAncillary( true );
    tooth->addChild( pointObject );

    return pointObject;
}

} // namespace

void TeethPathWidget::enable()
{
    if ( dataConnection_.connected() || !teethPath_.empty() || !teethPositions_.empty() )
    {
        disable();
    }
    makePath_();
    makePositions_();
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            switch ( event.type() )
            {
            case Event::Type::TeethStagingChanged:
                removePath_();
                removePositions_();
                makePath_();
                makePositions_();
                break;
            default:
                break;
            }
        } );
}

void TeethPathWidget::disable()
{
    removePath_();
    removePositions_();
    dataConnection_.disconnect();
}

void TeethPathWidget::removePath_()
{
    for ( auto it : teethPath_ )
    {
        ( *it )->detachFromParent();
    }
    teethPath_.clear();
}

void TeethPathWidget::removePositions_()
{
    for ( auto it : teethPositions_ )
    {
        ( *it )->detachFromParent();
    }
    teethPositions_.clear();
}

void TeethPathWidget::makePath_()
{
    const auto activeJawPair = DataModel::getActiveJawPair();
    for ( const auto& toothIt : DataModel::getTeeth( activeJawPair ) )
    {
        teethPath_[toothIt.id()] = sMakeToothPath( activeJawPair, toothIt.id() );
    }
}

void TeethPathWidget::makePositions_()
{
    const auto activeJawPair = DataModel::getActiveJawPair();
    for ( const auto& toothIt : DataModel::getTeeth( activeJawPair ) )
    {
        teethPositions_[toothIt.id()] = sMakeToothPosition( activeJawPair, toothIt.id() );
    }
}
