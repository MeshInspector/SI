#include "DrawLabelsByMeasrements.h"

#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRRingIterator.h"

namespace HelpersUI
{
bool drawUnderMouseMeasurement(
    MR::Viewer* viewer, const std::unordered_map<const MR::ObjectMesh*, MR::VertScalars>& objectDistances,
    std::string measurementName )
{
    if ( auto distanceForDraw = getMeasurementForDraw( objectDistances ) )
    {
        auto position2D = transformToScreenCoords( viewer->viewport(), distanceForDraw->pick.point );
        ImVec2 alignment( 1.2f, 1.2f );
        if ( measurementName.size() > 0 )
            measurementName += " ";

        HelpersUI::Gui2D::drawTextButton(
            position2D, measurementName + Utils::Strings::roundToString( distanceForDraw->distance, "mm", 2 ),
            alignment );
        return true;
    }
    return false;
}

std::optional<MeasurementForDraw> getMeasurementForDraw(
    const std::unordered_map<const MR::ObjectMesh*, MR::VertScalars>& objectDistances )
{
    MeasurementForDraw res;

    MR::Viewer& viewerInstance = MR::getViewerInstance();
    MR::Viewport& viewport = viewerInstance.viewport();
    auto [obj, pick] = viewport.pickRenderObject();
    if ( !obj )
    {
        // Logs::warn( "VeneerColorizeWidget::getDistanceForDraw no hovered obj viewport" );
        return std::nullopt;
    }

    auto dist = 0.0f;
    if ( const auto jawPair = DataModel::getActiveJawPair() )
    {
        const MR::ObjectMesh* oMesh = dynamic_cast<MR::ObjectMesh*>( obj.get() );
        if ( objectDistances.contains( oMesh ) )
        {
            auto& perVertDist = objectDistances.at( oMesh );
            for ( auto e : MR::leftRing( oMesh->meshPtr()->topology, pick.face ) )
            {
                dist = dist + perVertDist[oMesh->meshPtr()->topology.org( e )];
            }
            dist = dist / 3.0f; // 3 vetrs per face;
            res.obj = obj;
            res.pick = pick;
            res.distance = dist;
            return res;
        }
    }
    else
    {
        Logs::warn( "VeneerColorizeWidget::getDistanceForDraw no active JP" );
    }
    return std::nullopt;
}
} // namespace HelpersUI
