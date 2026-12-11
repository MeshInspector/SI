#pragma once

#include "../exports.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector3.h"
#include "MRViewer/MRStatePlugin.h"
#include "MRViewer/MRViewer.h"
#include "MRVoxels/MRVoxelPath.h"

#include <array>
#include <optional>

namespace MR
{
class ObjectLines;
class MarkedVoxelSlice;
}

namespace CbctTools
{

using namespace MR;

// ribbon key: own while one of the same name may be registered too
inline constexpr const char* cVoxelsSliceItemName = "SI Voxels Slice";
class VoxlesSlicePlugin : public StateListenerPlugin<MouseDownListener>, public PluginCloseOnSelectedObjectRemove
{
public:
    VoxlesSlicePlugin();
    ~VoxlesSlicePlugin();

    SMILEINSPECTORPLUGINS_API virtual void drawDialog( ImGuiContext* ctx ) override;

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const Object>>& objs ) const override;
protected:
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;
private:
    virtual bool onMouseDown_( Viewer::MouseButton button, int modifiers ) override;

    SlicePlane plane_;

    std::shared_ptr<ObjectVoxels> obj_;
    std::shared_ptr<SphereObject> selectedVoxelObject_;

    Vector3i selectedVoxel_;
    bool showInactiveVoxels_ = true;
    bool highlightSelectedVoxel_ = true;
    // in number of voxels
    float highlightSelectedVoxelRaduis_ = 1.f;
    float min_{0.0f};
    float max_{0.0f};

    float currMin_{0.0f};
    float currMax_{0.0f};

    float pixelScale_{ 1.f };

    std::shared_ptr<ObjectMesh> planeObject_;

    std::unique_ptr<MarkedVoxelSlice> image_;

    // point-to-point distance measured in the Slice window: voxels of the two picks and the slice plane they were picked on
    std::optional<Vector3i> distA_, distB_;
    SlicePlane distPlane_ = SlicePlane::XY;
    void pickDistancePoint_( const Vector3i& voxel );
    void clearDistance_();

    void updatePlane_();
    // sets the radius of the 3d marker from highlightSelectedVoxelRaduis_ and the smallest voxel size
    void updateMarkerRadius_();
    static void resizeCallback_( ImGuiSizeCallbackData* data );

    // maps a Slice window image pixel to the voxel it shows (the image starts at the active box min);
    // the coordinate along plane_ is the current slice index
    Vector3i pixelToVoxel_( const Vector2i& pixel ) const;
    // returns the screen position of the given voxel's center on the Slice window image,
    // or nullopt if the voxel is outside of the image
    std::optional<ImVec2> voxelToScreen_( const Vector3i& voxel, const ImVec2& imagePos, const ImVec2& imageSize ) const;
};

} // namespace MR
