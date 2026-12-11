#pragma once

#include "../exports.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRObject.h"
#include "MRViewer/MRStatePlugin.h"
#include "MRVoxels/MRVoxelsFwd.h"

#include <optional>

namespace CbctTools
{

using namespace MR;

// ribbon key: own while one of the same name may be registered too
inline constexpr const char* cChangeIsoItemName = "SI Change ISO";

class ChangeIsoPlugin :
    public StatePlugin,
    public PluginCloseOnSelectedObjectRemove
{
public:
    SMILEINSPECTORPLUGINS_API ChangeIsoPlugin();

    SMILEINSPECTORPLUGINS_API virtual void drawDialog( ImGuiContext* ) override;

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const Object>>& objs ) const override;

    virtual bool blocking() const override { return false; }
protected:

    virtual bool onEnable_() override;
    virtual bool onDisable_() override;

private:
    // contains a value during ongoing editing of Iso-value
    std::optional<float> editedIso_;

    bool ratioScale_ = true; // Scale not depending on total voxels count

    void update_( float iso, bool dual );
    std::shared_ptr<ObjectVoxels> object_;
};

}
