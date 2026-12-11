#include "FitToScreenWidget.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{
FitToScreenWidget* sInstance{ nullptr };
}

FitToScreenWidget::FitToScreenWidget() : MR::RibbonMenuItem( "Fit To Screen" )
{
    sInstance = this;
}

FitToScreenWidget::~FitToScreenWidget()
{
    sInstance = nullptr;
}

FitToScreenWidget* FitToScreenWidget::instance()
{
    return sInstance;
}

std::string FitToScreenWidget::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    auto allObjs = MR::getAllObjectsInTree<MR::VisualObject>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Any );
    for ( const auto& obj : allObjs )
        if ( obj->globalVisibility() )
            return "";

    return "There are no visible objects.";
}

bool FitToScreenWidget::action()
{
    MR::Viewer::instanceRef().viewport().preciseFitDataToScreenBorder(
        { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::SelectableObjects } );
    return false;
}

MR_REGISTER_RIBBON_ITEM( FitToScreenWidget )
