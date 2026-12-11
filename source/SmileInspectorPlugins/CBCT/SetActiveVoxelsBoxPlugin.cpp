#include "SetActiveVoxelsBoxPlugin.h"

#include "CbctToolAccess.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/DataModelUtils.h"

#include "MRMesh/MRChangeSceneAction.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSphereObject.h"
#include "MRMesh/MRVector3.h"
#include "MRPch/MRJson.h"
#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"
#include "MRVoxels/MRChangeVoxelsAction.h"
#include "MRVoxels/MRObjectVoxels.h"

#include <fstream>

namespace CbctTools
{

using namespace MR;

SetActiveVoxelsBoxPlugin::SetActiveVoxelsBoxPlugin() :
    StateBasePlugin( cSetActiveVoxelsBoxItemName, StatePluginTabs::Voxels )
{}

void SetActiveVoxelsBoxPlugin::drawDialog( ImGuiContext* )
{
    auto menuWidth = 350.0f * UI::scale();
    if ( !ImGuiBeginWindow_( { .width = menuWidth } ) )
        return;

    ImGui::Text( "%s", _tr("Min corner:") );

    const auto& box = newBoxWidget_->getBox();

    Vector3i minCornerI( box.min );
    Vector3i newDimsI( box.size() );
    bool updated = false;
    bool needHistoryUpdate = false;
    bool changed = false;

    const auto& dims = obj_->dimensions();
    float w = ImGui::GetContentRegionAvail().x;
    float p = ImGui::GetStyle().FramePadding.x;

    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##MinX", minCornerI.x, 1, 0, dims.x - 1 );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );

    ImGui::SameLine( 0, p );
    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##MinY", minCornerI.y, 1, 0, dims.y - 1 );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );

    ImGui::SameLine( 0, p );
    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##MinZ", minCornerI.z, 1, 0, dims.z - 1 );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );


    ImGui::Text( "%s", _tr("Dims:") );
    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##NewDimX", newDimsI.x, 1, 1, std::max( dims.x - minCornerI.x, 1 ) );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );

    ImGui::SameLine( 0, p );
    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##NewDimY", newDimsI.y, 1, 1, std::max( dims.y - minCornerI.y, 1 ) );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );

    ImGui::SameLine( 0, p );
    ImGui::SetNextItemWidth( ( w - p ) / 3.f );
    changed = UI::drag<NoUnit>( "##NewDimZ", newDimsI.z, 1, 1, std::max( dims.z - minCornerI.z, 1 ) );
    updated = changed || updated;
    needHistoryUpdate = needHistoryUpdate || ImGui::IsItemDeactivatedAfterEdit() || ( changed && !ImGui::IsItemActive() );

    const Box3i newBoxI{ minCornerI, minCornerI + newDimsI };
    if ( updated )
    {
        if ( !uiAction_ )
            uiAction_ = std::make_shared<SceneBoxWidget::ChangeBoxUIAction>( *newBoxWidget_ );
        newBoxWidget_->setBox( newBoxI );
    }

    if ( needHistoryUpdate && uiAction_ )
    {
        AppendHistory( uiAction_ );
        uiAction_.reset();
    }

    UI::checkbox( _tr("Create New Object"), &createNew_ );

    if ( viewer->experimentalFeatures && UI::button( _tr("Save to .json"), Vector2f( -1, 0 ) ) )
    {
        saveFileDialogAsync( [newBoxI] ( const std::filesystem::path& path )
        {
            Json::Value json;
            serializeToJson( newBoxI, json["box"] );
            std::ofstream fout( path );
            if ( fout )
                fout << json;
        }, {
            .fileName = obj_->name() + ".json",
            .filters = { { "JSON (.json)", "*.json" } }
        } );
    }

    if ( UI::button( _tr("Apply"), Vector2f( -1, 0 ) ) )
    {
        ProgressBar::orderWithMainThreadPostProcessing( "Update Active Voxels bBx",
            [obj = obj_, newBoxI, createNew = createNew_] () -> std::function<void()>
        {
            if ( !createNew )
            {
                ProgressBar::nextTask( "Update active box" );
                ProgressBar::simpleCallBackSetProgress( 0.0f );
                std::shared_ptr<ChangeActiveBoxAction> changeActiveeBoxAction =
                    std::make_shared<ChangeActiveBoxAction>( "box", obj );
                obj->setActiveBounds( newBoxI, ProgressBar::simpleCallBackSetProgress, false );
                ProgressBar::nextTask( "Update ISO surface" );
                auto meshRes = obj->recalculateIsoSurface( obj->getIsoValue(), ProgressBar::simpleCallBackSetProgress );
                if ( !meshRes.has_value() )
                    return [error = meshRes.error()] () { showError( error ); };
                else
                    return[obj, mesh = *meshRes, changeActiveeBoxAction]()
                {
                    SCOPED_HISTORY( _t( "Update active voxels box" ) );
                    AppendHistory( changeActiveeBoxAction );
                    obj->invalidateActiveBoundsCaches();
                    AppendHistory<ChangeSurfaceAction>( "surface", obj );
                    obj->updateIsoSurface( mesh );
                };
            }
            else
            {
                ProgressBar::nextTask( "Crop volume" );
                ProgressBar::callBackSetProgress( 0.0f );
                const auto newGrid = cropped( obj->grid(), newBoxI, ProgressBar::callBackSetProgress );
                if ( ProgressBar::isCanceled() || !ProgressBar::setProgress( 1.0f ) )
                    return [] () { showError( stringOperationCanceled() ); };

                ProgressBar::nextTask( "Construct new volume" );
                auto newObj = std::make_shared<ObjectVoxels>();
                newObj->setName( obj->name() + " Cropped" );
                newObj->setXf( obj->xf() * AffineXf3f::translation( mult( obj->voxelSize(), Vector3f( newBoxI.min ) ) ) );
                newObj->construct( newGrid, obj->voxelSize() );
                if ( ProgressBar::isCanceled() || !ProgressBar::setProgress( 1.0f ) )
                    return [] () { showError( stringOperationCanceled() ); };

                ProgressBar::nextTask( "Create ISO surface" );
                if ( auto e = newObj->setIsoValue( obj->getIsoValue(), ProgressBar::callBackSetProgress ); !e )
                    return [error = std::move( e.error() )] { showError( error ); };
                if ( ProgressBar::isCanceled() || !ProgressBar::setProgress( 1.0f ) )
                    return [] () { showError( stringOperationCanceled() ); };

                return [newObj, obj] ()
                {
                    AppendHistory<ChangeSceneAction>( _t( "Add cropped volume" ), newObj, ChangeSceneAction::Type::AddObject );
                    obj->parent()->addChild( newObj );
                };
            }
        }, createNew_ ? 3 : 2 );
        dialogIsOpen_ = false;
    }


    ImGui::EndCustomStatePlugin();
}

std::string SetActiveVoxelsBoxPlugin::isAvailable( const std::vector<std::shared_ptr<const Object>>& ) const
{
    return unavailableReason();
}

bool SetActiveVoxelsBoxPlugin::onEnable_()
{
    // tool takes selected volume: select it for the time of enabling
    DataModel::ResetSelectedObjectsGuard selectionGuard;
    selectFirstVolume();

    obj_ = getDepthFirstObject<ObjectVoxels>( &SceneRoot::get(), ObjectSelectivityType::Selected );

    auto getSphereRadius = [this]{
        const auto diagonal = mult( Vector3f( obj_->dimensions() ), obj_->voxelSize() ).length();
        return diagonal * 0.025f;
    };

    const auto& dims = obj_->dimensions();
    auto voxelSize = obj_->voxelSize();
    const auto& activeDims = obj_->getActiveBounds();

    auto maxBox = Box3i( Vector3i(), dims );
    oldBoxWidget_ = std::make_unique<SceneBoxWidget>( *obj_, SceneBoxWidget::Params{
        .maxBox = maxBox,
        .voxelSize = voxelSize,
        .drawControls = false,
    } );
    oldBoxWidget_->setBox( maxBox );
    // only update voxel size since other transforms are handled by the fact that the box is child of the object
    oldBoxWidgetConn_ = obj_->voxelsChangedSignal.connect( [this]
    {
        oldBoxWidget_->setMaxBox( Box3i{ {}, obj_->dimensions() } );
        oldBoxWidget_->setBox( Box3i{ {}, obj_->dimensions() } );
        oldBoxWidget_->setVoxelSize( obj_->voxelSize() );
    } );

    newBoxWidget_ = std::make_unique<SceneBoxWidget>( *obj_, SceneBoxWidget::Params{
        .maxBox = maxBox,
        .voxelSize = voxelSize,
        .drawControls = true,
        .sphereRadius = getSphereRadius()
    } );
    newBoxWidget_->setBox( activeDims );
    newBoxWidget_->connect( &getViewerInstance(), 10, boost::signals2::connect_position::at_front );
    newBoxWidgetConn_ = obj_->voxelsChangedSignal.connect( [this, getSphereRadius]
    {
        newBoxWidget_->setMaxBox( Box3i{ {}, obj_->dimensions() } );
        newBoxWidget_->setBox( Box3i{ {}, obj_->dimensions() } );
        newBoxWidget_->setVoxelSize( obj_->voxelSize() );
        newBoxWidget_->setSphereRadius( getSphereRadius() );
    } );

    return true;
}

bool SetActiveVoxelsBoxPlugin::onDisable_()
{
    oldBoxWidgetConn_.disconnect();
    newBoxWidgetConn_.disconnect();

    oldBoxWidget_.reset();
    newBoxWidget_.reset();

    obj_ = nullptr;

    return true;
}

MR_REGISTER_RIBBON_ITEM( SetActiveVoxelsBoxPlugin )

}
