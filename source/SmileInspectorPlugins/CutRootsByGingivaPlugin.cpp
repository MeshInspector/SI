#include "CutRootsByGingivaPlugin.h"

#include "DentalGeometry/CutRootsByGingiva.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{
constexpr const char* CUT_ROOTS_BY_GINGIVA_PLUGIN_NAME = "Cut Roots By Gingiva";

CaseExport::CutRootsByGingivaParams getCutRootsByGingivaParams()
{
    return MLHelpers::getConfig<CaseExport::CutRootsByGingivaParams, "technical.Export.CutTeethRootsByGingiva">();
}

void applyCorrectedPoints(
    const std::shared_ptr<DataModel::JawPair>& jawPair, CaseExport::CutRootsByGingivaResult& newPoints )
{
    if ( newPoints.empty() )
    {
        Logs::info( "Cut roots by gingiva: no root sticks out of the gingiva, nothing to reshape" );
        return;
    }

    EventDataTeethChanged eventData;
    {
        SCOPED_HISTORY( _t( "Cut Roots By Gingiva" ) );
        for ( auto toothPoints : newPoints )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothPoints.id() );
            if ( !tooth )
                continue;

            // the action itself moves the points into the mesh and keeps the previous ones for undo
            MR::AppendHistory<MR::ChangeMeshPointsAction>(
                _t( "Cut Roots By Gingiva" ), tooth, std::move( toothPoints.value() ) );
            eventData.toothIds.insert( toothPoints.id() );
        }
    }

    // the gingiva follows the teeth geometry, so it has to be regenerated for the reshaped roots
    DataModel::signal()( { Event::Type::TeethMeshChanged, &eventData } );
}

MR::Expected<void> onJobFinished(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::Expected<CaseExport::CutRootsByGingivaResult>& result )
{
    if ( result )
    {
        applyCorrectedPoints( jawPair, *result );
        return {};
    }

    Logs::error( "Cut roots by gingiva failed: {}", result.error() );
    if ( result.error() != MR::stringOperationCanceled() )
    {
        MR::pushNotification(
            { .text = s_tr( "Failed to cut roots by gingiva: " ) + result.error(),
              .type = MR::NotificationType::Error } );
    }
    return MR::unexpected( result.error() );
}
} // namespace

CutRootsByGingivaPlugin::CutRootsByGingivaPlugin() : RibbonMenuItem( CUT_ROOTS_BY_GINGIVA_PLUGIN_NAME )
{}

bool CutRootsByGingivaPlugin::action()
{
    order();
    return false;
}

std::string CutRootsByGingivaPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair || DataModel::getTeeth( jawPair ).empty() )
        return _tr( "No teeth in the case" );

    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( CaseExport::hasGingivaToCutRootsUnder( jawPair, jawType ) )
            return {};
    }
    return _tr( "Gingiva is not generated" );
}

void CutRootsByGingivaPlugin::order( std::function<void( const MR::Expected<void>& )> onFinished )
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
    {
        Logs::warn( "Cut roots by gingiva: no active case" );
        if ( onFinished )
            onFinished( MR::unexpected( std::string( "No active case" ) ) );
        return;
    }

    const auto params = getCutRootsByGingivaParams();
    const auto fakeGingivaParams = CaseExport::collectFakeGingivaParamsToCutRootsBy( jawPair );
    const std::string progressBarMessage = s_tr( "Cutting roots by gingiva" );
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        progressBarMessage.c_str(),
        [jawPair, params, fakeGingivaParams, onFinished]() -> std::function<void()>
        {
            auto result = CaseExport::computeTeethRootsCutByGingiva(
                jawPair, params, fakeGingivaParams, MR::ProgressBar::callBackSetProgress );
            return [jawPair, result = std::move( result ), onFinished]() mutable
            {
                const auto finished = onJobFinished( jawPair, result );
                if ( onFinished )
                    onFinished( finished );
            };
        } );
}

MR_REGISTER_RIBBON_ITEM( CutRootsByGingivaPlugin )
