#pragma once

namespace MR
{
class PickPointManager;
}

class OcclusalMidPlaneGraphics;
extern const float InvalidCoord;

class OcclusalFacialSetupWidget : public MR::MultiListener<MR::PreDrawListener, MR::PreSetupViewListener>
{
public:
    OcclusalFacialSetupWidget(
        MR::Viewer* viewer, JawType jawType, const std::shared_ptr<MR::ObjectMesh>& object,
        const std::shared_ptr<MR::ObjectMesh>& oppositeObject );
    template <class T>
    OcclusalFacialSetupWidget(
        MR::Viewer* viewer, JawType jawType, const std::shared_ptr<T>& object,
        const std::shared_ptr<T>& oppositeObject )
      : OcclusalFacialSetupWidget(
            viewer, jawType, std::dynamic_pointer_cast<MR::ObjectMesh>( object ),
            std::dynamic_pointer_cast<MR::ObjectMesh>( oppositeObject ) )
    {}
    virtual ~OcclusalFacialSetupWidget();

    void setCameraTracking( const bool tracking );
    bool isCameraTracking() const;

    void setPreciseMode( const bool mode );
    bool getPreciseMode() const;

    static MR::Vector3f getFacialAxisMeshDirection();
    static MR::Vector3f getOcclusialAxisMeshDirection();
    static MR::Vector3f getLateralAxisMeshDirection();
    std::optional<MR::AffineXf3f> getLocalPlaneXf() const;
    bool isPlaneBuildFromPoints() const { return points_.size() == 3 && plane_; };
    bool hasPlane() const { return plane_ != nullptr; };
    const MR::Vector3f& getPlaneNormal() const { return planeNormal_; }
    const MR::Vector3f& getPlaneCenter() const { return planeCenter_; }
    const MR::Vector3f& getPlaneSide() const { return planeSide_; }
    MR::Vector3f getObservedPoint() const;
    size_t getPointsCount() const;

    void createPlane(
        const MR::Vector3f& planeCenter, const MR::Vector3f& planeNormal, const MR::Vector3f& forwardDirection );
    void createPlaneFromPoints( std::array<MR::MeshTriPoint, 3> );

    boost::signals2::signal<void()> signalPlaneDone;
protected:
    virtual void preDraw_() override;
    void preSetupView_() override;
private:
    MR::Viewer* viewer_;
    JawType activeJawType_ = JawType::Unknown;
    std::shared_ptr<MR::ObjectMesh> object_;
    std::shared_ptr<MR::ObjectMesh> oppositeObject_;
    std::shared_ptr<MR::PickPointManager> pickPointManager_;
    std::shared_ptr<OcclusalMidPlaneGraphics> plane_;
    std::shared_ptr<MR::ObjectMesh> occlusalArrow_;
    std::shared_ptr<MR::ObjectMesh> facialArrow_;

    void createPlane_();
    void clearPlane_();

    float getNormalCoefficient_() const;

    std::vector<MR::Vector3f> points_;
    MR::Vector3f planeCenter_;
    MR::Vector3f planeNormal_;
    MR::Vector3f planeSide_;
    MR::Vector3f surfaceMiddleNormal_;
    MR::Vector3f backwardCameraDirection_ = MR::Vector3f::minusY();
    MR::Vector3f cameraTranslation_{};
    bool cameraTracking_ = true;
    bool preciseMode_ = false;

    bool precisionModeInit_ = false;
    ImVec2 leftVpLinesCenterPoint_{ InvalidCoord, InvalidCoord };
    ImVec2 rightVpLinesCenterPoint_{ InvalidCoord, InvalidCoord };
    void initCenterPoint_();
    void drawPreciseLeftViewport2D_( ImDrawList* drawList );
    void drawPreciseRightViewport2D_( ImDrawList* drawList );
    void drawPreciseMode2D_();

    MR::Viewport::Parameters::RotationCenterMode vp1RotationMode =
        MR::Viewport::Parameters::RotationCenterMode::Dynamic;
    MR::Viewport::Parameters::RotationCenterMode vp2RotationMode =
        MR::Viewport::Parameters::RotationCenterMode::Dynamic;
    void updateLocalPlaneXf_( const bool pointsMoved = false );
    void createAndInitPPM_();
};
