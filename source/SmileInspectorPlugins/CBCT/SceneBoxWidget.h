#pragma once

#include "MRMesh/MRBox.h"
#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRViewer/MRViewerEventsListener.h"

namespace CbctTools
{

using namespace MR;

/// This class allows to draw a box in the scene.
/// If it is also connected to mouse signals and ``drawControls`` is true, then user can drag the box by corners
/// to adjust its size.
class SceneBoxWidget : public MultiListener<MouseDownListener, MouseMoveListener, MouseUpListener>
{
public:

    struct Params
    {
        /// Maximum box. The box on scene will not exceed it.
        Box3i maxBox {};

        /// Minimum step in each dimension. The box on scene will not be smaller.
        Vector3f voxelSize {};

        /// Draw control spheres, that allow user to change size of the box (if mouse signals are connected)
        bool drawControls = true;

        /// Radius of control spheres
        float sphereRadius = 0.001f;
    };


    /// Initialize widget
    SceneBoxWidget( Object& parent, const Params& params  );

    /// Destructor detaches all the objects from their parent and destroys them
    /// Also removes all `ChangeBoxUIAction` from the history.
    ~SceneBoxWidget();

    /// Get current box
    const Box3i& getBox() const;

    /// Set current box
    void setBox( const Box3i& box );

    /// Set widget visibility
    /// true by default
    void setVisible( bool visible );

    void setVoxelSize( const Vector3f& newVoxelSize );

    void setMaxBox( const Box3i& maxBox );

    void setSphereRadius( float r );

    /// This history action is used internally (but exported to be used in the parent plugin, for instance with UI controls).
    /// Internally, in remembers the position before control sphere is picked and saves history action when it is dropped.
    class ChangeBoxUIAction : public HistoryAction
    {
    public:
        explicit ChangeBoxUIAction( SceneBoxWidget& self ) :
            self_{ self },
            box_{ self_.getBox() }
        {}
        virtual std::string name() const override { return _t( "Change Active Box UI" ); }
        virtual size_t heapBytes() const override { return 0; }
        virtual void action( HistoryAction::Type ) override
        {
            Box3i t = self_.getBox();
            std::swap( t, box_ );
            self_.setBox( t );
            self_.hoveredSphere_ = -1;
            self_.moveSphereMode_ = false;
        }
    private:
        SceneBoxWidget& self_;
        Box3i box_;
    };

private:

    virtual bool onMouseDown_( MouseButton btn, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MouseButton btn, int modifiers ) override;


    Box3i maxBox_;
    Vector3f voxelSize_;

    std::shared_ptr<ObjectLines> boxObj_;
    std::array<std::shared_ptr<SphereObject>, 8> controlSpheres_;

    Box3i startMoveBox_;
    Vector3f startMoveWorldControlPos_;

    Box3i storedBox_;

    int hoveredSphere_{ -1 };
    bool moveSphereMode_{ false };


    std::shared_ptr<ChangeBoxUIAction> deferredHistory_;
};

}