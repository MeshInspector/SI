#pragma once
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector4.h"
#include "MRViewer/MRPlaneWidget.h"
#include "MRViewer/MRSceneStateCheck.h"
#include "MRViewer/MRSelectScreenLasso.h"
#include "MRViewer/MRStatePluginUpdate.h"
#include "MRVoxels/MRObjectVoxels.h"

class CustomMRVolumeRenderingPlugin
  : public SmileListenerPlugin<
        MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener, MR::PreDrawListener, MR::PostDrawListener>,
    // TODO: if need this checkers
    //    uncomment it and override isAvailable()
    //    public MR::AccessCheckMixin<MR::SceneStateExactCheck<1, MR::ObjectVoxels>>,
    public MR::PluginCloseOnSelectedObjectRemove
{
public:
    CustomMRVolumeRenderingPlugin();
    virtual ~CustomMRVolumeRenderingPlugin();
    static CustomMRVolumeRenderingPlugin* instance();

    virtual void drawDialogContent_( ImGuiContext* ) override;

    // Custom blocking() enables openning over other plugins that use Voxels
    virtual bool blocking() const override;

    void setDoAutoSelectOnStart( bool doAutoSelectOnStart );
protected:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
private:
    virtual void createDialogStyle_() override;
    virtual void clearHistoryOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}

    std::shared_ptr<MR::ObjectVoxels> obj_;
    std::shared_ptr<MR::ObjectMesh> isoPreview_;
    MR::ObjectVoxels::VolumeRenderingParams params_;
    std::unique_ptr<MR::ImGuiImage> rainbowTexture_;
    std::unique_ptr<MR::ImGuiImage> grayShadesTexture_;

    MR::Vector2f minMax_;
    MR::PlaneWidget planeWidget_;
    std::shared_ptr<MR::ObjectLines> targetCross_;
    boost::signals2::connection xfChangedCon_;
    bool doAutoSelectOnStart_ = true;
    bool isWidgetConnected_ = false;
    bool prevHeaderState_ = false;
    bool clipObjects_{ true };
    enum class ViewMode
    {
        Volume,
        Iso
    } mode_{ ViewMode::Volume };

    MR::Contour2f screenLasso_;
    bool loopLMB_ = false;

    enum class VoxelsCutMode
    {
        None,
        ClipPlane,
        ActiveVoxels
    } voxelsCutMode_{ VoxelsCutMode::None };

    void setMode_( ViewMode mode );

    ImTextureID getTexture_();

    void updateBox_();
    void connectWidget_( bool on );

    bool canPickIso_() const;

    void pickAndDrawIsoValue_( bool changeIso );

    virtual bool onMouseDown_( MR::MouseButton button, int modifier ) override;
    virtual bool onMouseUp_( MR::MouseButton button, int modifier ) override;
    virtual bool onMouseMove_( int mouse_x, int mouse_y ) override;
    virtual void preDraw_() override;
    virtual void postDraw_() override;

    static float getter_( void* data, int ind );

    void drawScreenLoop_();
    void selectScreenLoop_( bool ctrl = false, bool shift = false );
};
