#pragma once

#include "../exports.h"

#include "SceneBoxWidget.h"

#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"
#include "MRViewer/MRStatePlugin.h"

namespace MR
{
class ObjectVoxels;
}

namespace CbctTools
{

using namespace MR;

// ribbon key: own while one of the same name may be registered too
inline constexpr const char* cSetActiveVoxelsBoxItemName = "SI Set Active Voxel Box";
class SetActiveVoxelsBoxPlugin :
    public StateBasePlugin,
    public PluginCloseOnSelectedObjectRemove
{
public:
    SMILEINSPECTORPLUGINS_API SetActiveVoxelsBoxPlugin();

    SMILEINSPECTORPLUGINS_API void drawDialog( ImGuiContext* ctx ) override;

    std::string isAvailable( const std::vector<std::shared_ptr<const Object>>& objs ) const override;

protected:
    bool onEnable_() override;
    bool onDisable_() override;
private:
    // Needed for box adjustment from UI (by UI::drag).
    // Remembers the position of the box before we had started dragging the control
    //      in order to save it to history the moment we stopped dragging it.
    std::shared_ptr<SceneBoxWidget::ChangeBoxUIAction> uiAction_;

    bool createNew_{ false };
    std::shared_ptr<ObjectVoxels> obj_;
    std::unique_ptr<SceneBoxWidget> oldBoxWidget_, newBoxWidget_;
    boost::signals2::scoped_connection oldBoxWidgetConn_, newBoxWidgetConn_;
};

}
