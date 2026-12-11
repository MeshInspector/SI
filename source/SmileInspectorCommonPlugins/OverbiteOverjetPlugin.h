#pragma once

#include "exports.h"

#include "SmileBasePlugin.h"

struct OverbiteOverjetDialogStyle;

class OverbiteTrailModelInterface;

class OverbiteOverjetPlugin
  : public SmileListenerPlugin<MR::MouseDownListener, MR::PostDrawListener, MR::PreDrawListener>
{
public:
    struct AnalysisResult
    {
        ToothID upperTooth;
        ToothID lowerTooth;
        float overbiteValue() const { return ( overbiteLine.first - overbiteLine.second ).length(); };
        float overjetValue() const { return ( overjetLine.first - overjetLine.second ).length(); };
        std::pair<MR::Vector3f, MR::Vector3f> overjetLine;
        std::pair<MR::Vector3f, MR::Vector3f> overbiteLine;
    };

    struct AnalysisVisualizationData
    {
        std::list<std::vector<MR::Vector3f>> goodContours;
        std::list<std::vector<MR::Vector3f>> badContours;
    };

    OverbiteOverjetPlugin();
    virtual ~OverbiteOverjetPlugin() noexcept override;
    virtual bool blocking() const override { return false; }
    COREPLUGINS_API static OverbiteOverjetPlugin* instance();

    void measure(
        std::vector<AnalysisResult>& result, const MR::Plane3f& planeOfMeasurement, size_t measuresLimit = 1,
        AnalysisVisualizationData* visualization = nullptr );
private:
    // own short title: the translated ribbon caption does not fit the dialog header
    virtual std::string uiNameSource_() const override;
    virtual bool ignoresRectAllocator_() const override { return true; }

    virtual std::string disableReason_() const override;
    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual bool onSmilePluginEnable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void connectDataOnEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void setCameraOnEnable_() override;
    virtual void viewportOnEnable_() override {};

    virtual void visibilityOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual void preDraw_() override;
    virtual void postDraw_() override;

    bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    float planePosition_ = 0.f; // relative for a path [-1.,+1.]
    bool cuttingPlaneViewSide = true;
    bool showCuttingPlane = true;
    bool autoFollowing = false;

    float getDefaultPosition() const;
    void createPlane();
    void removePlane();
    void setTrailMode( bool archMode );
    MR::Vector3f sliceViewDirection() const;
    void trackCamera();
    // turns the camera towards the slice without reframing the model, so the user keeps their zoom
    void aimCameraAtSlice();
    void updatePlanePosition( const float position, bool force = true );
    void setClippingPlaneProperty( bool enableClipping );

    void updateMeasurement();
    void updateVisualization2D();
    void updateContoursVisualization();

    std::shared_ptr<OverbiteOverjetDialogStyle> style() const;

    std::shared_ptr<OverbiteTrailModelInterface> trailModel_;
    std::shared_ptr<MR::ObjectMesh> cuttingPlane_;
    std::vector<AnalysisResult> results_;
    AnalysisVisualizationData visualization_;

    std::shared_ptr<MR::ObjectMesh> measurementVisualization_;
    bool needUpdate_ = false;
    boost::signals2::scoped_connection dataConnection_;
    MR::ViewportId viewport_;
};
