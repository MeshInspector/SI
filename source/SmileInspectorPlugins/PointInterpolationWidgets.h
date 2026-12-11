#pragma once
#include "exports.h"

#include "PointsWidgetConfiguration.h"

#include "DentalGeometry/TrimlineDentalUtils.h"

#include "MRMesh/MRPointCloud.h"
#include "MRViewer/MRPickPointManager.h"

class IPointInterpolationWidget : public MR::MouseDownListener
{
public:
    SMILEINSPECTORPLUGINS_API IPointInterpolationWidget();
    SMILEINSPECTORPLUGINS_API ~IPointInterpolationWidget();
    SMILEINSPECTORPLUGINS_API void drawHelper( ImGuiContext* );
    SMILEINSPECTORPLUGINS_API bool start(
        std::shared_ptr<MR::ObjectMesh> object, const std::vector<MR::MeshTriPoint>* path = nullptr,
        bool checkGoodForMeshCutWhenClosed = false, std::function<void( bool )> onContourChangedCustomCallback = {},
        std::function<bool( const std::shared_ptr<MR::VisualObject>& )> onPointsUpdateCallback = {} );
    SMILEINSPECTORPLUGINS_API std::vector<MR::MeshTriPoint> stop();
    SMILEINSPECTORPLUGINS_API std::string isGoodForMeshCutWhenClosed() const;
    SMILEINSPECTORPLUGINS_API void clear();
    // Close the contour (appends the closing point equal to the first one) and refresh the visualization
    SMILEINSPECTORPLUGINS_API void close();
    SMILEINSPECTORPLUGINS_API void update( const std::vector<MR::MeshTriPoint>* path );
    SMILEINSPECTORPLUGINS_API std::vector<MR::MeshTriPoint> get() const;
    SMILEINSPECTORPLUGINS_API const std::shared_ptr<MR::ObjectMesh>& getObject() const { return object_; }
    SMILEINSPECTORPLUGINS_API void setVisibilityMask( const MR::ViewportMask& m );
    SMILEINSPECTORPLUGINS_API MR::ViewportMask getVisibilityMask() const { return visibilityMask_; }
protected:
    SMILEINSPECTORPLUGINS_API bool onMouseDown_( MR::MouseButton button, int modifier ) override;
    SMILEINSPECTORPLUGINS_API MR::ObjAndPick pick_() const;
    virtual bool needUpdateContourOnPointMove() const { return true; }
    enum Mode
    {
        None,
        Setup,
        FineTune
    } mode_ = None;

    bool skipVisualUpdates_ = false;
    SMILEINSPECTORPLUGINS_API void updateContourVisual_();
    // Re-apply visibilityMask_ to the (possibly rebuilt) contour visual and pick spheres.
    SMILEINSPECTORPLUGINS_API void applyVisibility_();
    // Hidden in every viewport. Pick spheres stay pickable even when invisible, so every editing entry
    // point has to reject the pick explicitly. The Ctrl + click "close contour" branch of
    // PickPointManager has no such hook and stays reachable, which is harmless only because trimline
    // contours are already closed by the time the widget is shown.
    bool isHidden_() const { return visibilityMask_.empty(); }
    SMILEINSPECTORPLUGINS_API virtual std::shared_ptr<MR::Polyline3> createInterpolation_() = 0;
    // Rebuilds the contour visual, then restores visibilityMask_. Implementations recreate pathVis_
    // from scratch with a default (visible) mask, so the restore must not be theirs to forget.
    SMILEINSPECTORPLUGINS_API void visualizeInterpolation_( const std::shared_ptr<MR::Polyline3>& interpolation );
    SMILEINSPECTORPLUGINS_API virtual void visualizeInterpolationImpl_(
        const std::shared_ptr<MR::Polyline3>& interpolation ) = 0;

    SMILEINSPECTORPLUGINS_API void clean_();
    SMILEINSPECTORPLUGINS_API std::vector<MR::MeshTriPoint> get_() const;
    SMILEINSPECTORPLUGINS_API bool start_(
        const std::vector<MR::MeshTriPoint>* path = nullptr, bool checkGoodForMeshCutWhenClosed = false,
        std::function<void( bool )> onContourChangedCustomCallback = {},
        std::function<bool( const std::shared_ptr<MR::VisualObject>& )> onPointsUpdateCallback = {} );
    std::shared_ptr<MR::ObjectMesh> object_;
    std::shared_ptr<MR::PickPointManager> pickPointManager_;
    std::shared_ptr<MR::Object> pathVis_;
    ContourInterpolationVisualsConfiguration visualsConfig_;

    // UI
    MR::ViewportMask visibilityMask_ = MR::ViewportMask::all();
    boost::signals2::connection historyConnection_;
};

class ContourWidget : public IPointInterpolationWidget
{
private:
    SMILEINSPECTORPLUGINS_API virtual std::shared_ptr<MR::Polyline3> createInterpolation_() override;
    SMILEINSPECTORPLUGINS_API virtual void visualizeInterpolationImpl_(
        const std::shared_ptr<MR::Polyline3>& interpolation ) override;
};

class SplineTrimlineWidget : public IPointInterpolationWidget
{
public:
    SMILEINSPECTORPLUGINS_API SplineTrimlineWidget();

    float getSplineSamplingStep() const { return splineSamplingStep_; }
    void setSplineSamplingStep( const float value )
    {
        splineSamplingStep_ = value;
        updateContourVisual_();
    }
    float getPointSize() const { return pointSize_; }
    void setPointSize( const float value )
    {
        pointSize_ = value;
        visualizeInterpolation_( interpolation_ );
    }
    float getLineWidth() const { return lineWidth_; }
    void setLineWidth( const float value )
    {
        lineWidth_ = value;
        visualizeInterpolation_( interpolation_ );
    }
    bool getDepthTest() const { return depthTest_; }
    void setDepthTest( const bool value )
    {
        depthTest_ = value;
        visualizeInterpolation_( interpolation_ );
    }
    bool getProjectInterpolationOntoMeshFlag() const { return projectInterpolationOntoMesh_; }
    void setProjectInterpolationOntoMeshFlag( const bool value )
    {
        projectInterpolationOntoMesh_ = value;
        updateContourVisual_();
    }

    bool getInterpolateNormalsFromKeyPointsFlag() const { return interpolateNormalsFromKeyPoints_; }
    void setInterpolateNormalsFromKeyPointsFlag( const bool value )
    {
        interpolateNormalsFromKeyPoints_ = value;
        updateNormals_();
    }

    float getSplineControlStability() const { return splineControlStability_; }
    void setSplineControlStability( const float value )
    {
        splineControlStability_ = value;
        updateContourVisual_();
    }
    bool getNormalsShown() const { return normalsShown_; }
    void setNormalsShown( const bool value )
    {
        normalsShown_ = value;
        visualizeInterpolation_( interpolation_ );
    }

    bool getForceUpdateWithProjection() const { return forceUpdateWithProjection_; }
    void setForceUpdateWithProjection( const bool value ) { forceUpdateWithProjection_ = value; }

    int getNormalAveragingHops() const { return normalAveragingHops_; }
    void setNormalAveragingHops( const int value )
    {
        normalAveragingHops_ = value;
        updateNormals_();
    }
    int getNormalSmoothingWindow() const { return normalSmoothingWindow_; }
    void setNormalSmoothingWindow( const int value )
    {
        normalSmoothingWindow_ = value;
        updateNormals_();
    }
    const MR::Vector3f getUpDirection() const { return upDirection_; }
    void setUpDirection( const MR::Vector3f& value )
    {
        upDirection_ = value;
        updateNormals_();
    }
    const TrimlineExportUtils::TrimlineNormalAngleLimits& getTrimlineNormalLimits() const
    {
        return trimlineNormalLimits_;
    }
    void setTrimlineNormalLimits( const TrimlineExportUtils::TrimlineNormalAngleLimits& value )
    {
        trimlineNormalLimits_ = value;
        updateNormals_();
    }
    float getNormalLength() const { return normalLength_; }
    void setNormalLength( const float value )
    {
        normalLength_ = value;
        visualizeInterpolation_( interpolation_ );
    }
    const MR::FaceBitSet& getAllowedRegion() const { return allowedRegion_; }
    void setAllowedRegion( const MR::FaceBitSet& value )
    {
        allowedRegion_ = value;
        updateContourVisual_();
    }
private:
    SMILEINSPECTORPLUGINS_API virtual std::shared_ptr<MR::Polyline3> createInterpolation_() override;
    SMILEINSPECTORPLUGINS_API virtual void visualizeInterpolationImpl_(
        const std::shared_ptr<MR::Polyline3>& interpolation ) override;
    SMILEINSPECTORPLUGINS_API void updateNormals_();
    bool needUpdateContourOnPointMove() const override
    {
        return ( !projectInterpolationOntoMesh_ ) || ( forceUpdateWithProjection_ );
    }
    float splineSamplingStep_ = 0.25f;
    float splineControlStability_ = 0.2f;
    float pointSize_; // from the config, then live-tunable by the developer-mode slider
    float lineWidth_;
    bool forceUpdateWithProjection_ = false;
    bool projectInterpolationOntoMesh_ = false;
    bool interpolateNormalsFromKeyPoints_ = false;
    bool depthTest_ = true;
    bool normalsShown_ = false;
    int normalAveragingHops_ = 5;
    int normalSmoothingWindow_ = 5;
    float normalLength_ = 5.f;
    float normalWidth_;
    MR::Vector3f upDirection_ = MR::Vector3f::plusZ();
    TrimlineExportUtils::TrimlineNormalAngleLimits trimlineNormalLimits_;

    MR::FaceBitSet allowedRegion_;
    MR::MarkedContour3f splineContour_;
    std::shared_ptr<MR::Polyline3> interpolation_;
    MR::PointCloud trimlineWithNormals_;
};
