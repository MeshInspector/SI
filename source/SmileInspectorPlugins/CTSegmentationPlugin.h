#pragma once

#include "CBCT/AICBCTSegmentationManager.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRVoxels/MRFloatGrid.h"

/*
 * Plugin extracts teeth roots from a CT scan and replace the teeth with them
 */

namespace MR
{

class ObjectMesh;
class ObjectPoints;

} // namespace MR

class SeedsBrushWidget;

class CTSegmentationPlugin : public SmileListenerPlugin<
                                 MR::MouseDownListener, MR::MouseUpListener, MR::PreDrawListener, MR::KeyDownListener,
                                 MR::KeyUpListener, MR::KeyRepeatListener, MR::MouseScrollListener>
{
public:
    CTSegmentationPlugin();

    struct ContrastLevels
    {
        float minLevel = FLT_MAX;
        float maxLevel = FLT_MAX;
        MLHELPERS_REFLECTED( ("minLevel", minLevel) ("maxLevel", maxLevel) )
    };
    struct DensityTextureParams
    {
        ContrastLevels contrastLevels;
        MLHELPERS_REFLECTED( ("ContrastLevels", contrastLevels) )
    };

    struct GradientMagnitudeTextureParams
    {
        ContrastLevels contrastLevels;
        MLHELPERS_REFLECTED( ("ContrastLevels", contrastLevels) )
    };

    struct LaplaceTextureParams
    {
        ContrastLevels contrastLevels;
        MLHELPERS_REFLECTED( ("ContrastLevels", contrastLevels) )
    };
    struct SectionTextureParams
    {
        DensityTextureParams densityTextureParams;
        GradientMagnitudeTextureParams gradientMagnitudeTextureParams;
        LaplaceTextureParams laplaceTextureParams;
        MLHELPERS_REFLECTED( ("DensityTextureParams", densityTextureParams) ("GradientMagnitudeTextureParams", gradientMagnitudeTextureParams ) ("LaplaceTextureParams", laplaceTextureParams))
    };

    struct DentalMeshAIParams
    {
        AICBCTSegmentationManager::Api api = AICBCTSegmentationManager::Api::workflowService;
        std::string resultsCacheFolder;
        int downloadTimeoutSeconds = 1800;
        int downloadNoResponseTimeoutSeconds = 60;
        int pollStatusTimeGapSeconds = 10;
        int requestTimeoutSeconds = 60;
        int statusRequestTimeoutSeconds = 15;
        int requestAttemptCount = 3;
        int retryGapSeconds = 5;
        // DentalMesh AI environment switch: "Prod" (api.dentalmesh.ai) or "Test" (test-api.dentalmesh.ai)
        std::string environment = "Prod";
        // optional (null in config): override the environment's endpoint when set
        std::optional<std::string> apiBaseUrl;

        MLHELPERS_REFLECTED( ("api", api) ("resultsCacheFolder", resultsCacheFolder )("downloadTimeoutSeconds", downloadTimeoutSeconds) ("downloadNoResponseTimeoutSeconds", downloadNoResponseTimeoutSeconds) ("pollStatusTimeGapSeconds", pollStatusTimeGapSeconds) ("requestTimeoutSeconds", requestTimeoutSeconds) ("statusRequestTimeoutSeconds", statusRequestTimeoutSeconds) ("requestAttemptCount", requestAttemptCount) ("retryGapSeconds", retryGapSeconds) ("environment", environment) ("apiBaseUrl", apiBaseUrl) )
    };
    struct CTSegmentaionPluginParameters
    {
        SectionTextureParams sectionTextureParams;
        int clipPlaneAlpha = INT_MAX;
        DentalMeshAIParams dentalMeshAIParams;

        MLHELPERS_REFLECTED( ("clipPlaneAlpha", clipPlaneAlpha) ("SectionTextureParams", sectionTextureParams) ("DentalMeshAIParams", dentalMeshAIParams) )
    };
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    virtual void createDialogStyle_() override;

    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;
    virtual void preDraw_() override;
    virtual bool onKeyDown_( int key, int modifier ) override;
    virtual bool onKeyUp_( int key, int modifier ) override;

    virtual bool onKeyRepeat_( int key, int modifier ) override;
    virtual bool onMouseScroll_( float delta ) override;

    std::map<ToothID, std::shared_ptr<MR::Mesh>> segmentRootsFromCBCT_( MR::ProgressCallback& cb ) const;

    // Returns true if any manual seeds (seeds, anti-seeds, seed lines or anti-seed lines) have been placed
    // on any tooth.
    bool anyManualSeedsExist_() const;

    // Launches the extract roots workflow (segmentation + apply results).
    void extractRoots_();

    bool confirmExtractRoots_ = false;
    void prepareMeshPointsForSeeds_(
        const MR::Mesh& crownMesh, std::vector<MR::Vector3f>& points, const bool fillHole,
        std::optional<float> mayBeOffset = std::nullopt );
    std::shared_ptr<MR::Mesh> extractRoot_( ToothID tId ) const;

    // With check inside that mesh is not nullptr
    void applyExtractedRoot_( std::shared_ptr<MR::Mesh> extractedMesh, ToothID tId ) const;

    void prepareSegmentationObjects_();
    void createSeeds_( const ToothID& c, const MR::Mesh& crownMesh, const MR::AffineXf3f& xfToCBCT );
    void createAntiSeeds_( const ToothID& tId, const MR::Mesh& crownMesh, const MR::AffineXf3f& xfToCBCT );
    void createFakeRootsSeeds_( const ToothID&, const MR::AffineXf3f& xfToCBCT );
    void prepareSegmentationObjectsForToothWithoutCrown_( const DataModel::CTTooth& ctTooth );
    void createAntiSeedsFromNeighborCTTeeth_( const DataModel::CTTooth& ctTooth, const MR::AffineXf3f& xfToCBCT );

    void createManualSeeds_( const ToothID& tId );
    void createManualAntiSeeds_( const ToothID& tId );

    void clearSegmentationObjects_();

    // TODO: make these MR Objects visibility switchable for manual segmentation tools, for now
    // they serve just as seeds containers
    DentalContainer<std::shared_ptr<MR::ObjectPoints>> seeds_; // seeds inside the crown to mark volume inside a root
    DentalContainer<std::shared_ptr<MR::ObjectPoints>>
        antiSeeds_; // seeds outside the crown to mark volume outside a root
    DentalContainer<std::shared_ptr<MR::ObjectPoints>> fakeRootsSeeds_; // fake pseudo roots seeds to mark
                                                                        // more volume inside a root

    DentalContainer<std::shared_ptr<MR::ObjectPoints>> manualSeeds_;
    DentalContainer<std::shared_ptr<MR::ObjectPoints>> manualAntiSeeds_;

    DentalContainer<std::shared_ptr<MR::ObjectLines>> manualSeedsLines_;
    DentalContainer<std::shared_ptr<MR::ObjectLines>> manualAntiSeedsLines_;

    std::optional<MR::Vector3f> firstPointForSeedLine_;

    CTSegmentaionPluginParameters params_;

    bool showSeedsClouds_ = false;
    bool showFakeRootSeedsClouds_ = false;
    bool showAntiSeedsClouds_ = false;
    bool showManualSeedsClouds_ = false;
    bool showManualAntiSeedsClouds_ = false;
    void drawSeedsVisibilityOptions_();

    enum Behaviour
    {
        PICK_SEEDS,
        BRUSH_SEEDS,
        SELECT_CLIP_PLANE,
        TOOTH_SELECT
    } behaviour_ = TOOTH_SELECT;

    std::shared_ptr<DataModel::CTTooth> selectedCTTooth_;

    bool crownsAlignmentWarningPending_ = false;

    std::optional<ImVec2> mousePressPoint_;

    MR::FloatGrid gradientMagnitudeGrid_;
    float gradientMax_ = FLT_MAX;

    MR::FloatGrid laplaceGrid_;
    float laplaceMin_ = FLT_MAX;
    float laplaceMax_ = FLT_MAX;

    std::shared_ptr<MR::ObjectMesh> clipPlaneGfx_;
    bool clipPlaneOn_ = false;
    bool clipPlaneGfxOutdated_ = true;
    bool clipPlaneUVOutdated_ = true;
    bool autoFlipClipPlaneNormal_ = false;
    MR::Vector3f clipCentralPoint_;
    MR::Vector3f clipPlaneNormal_;
    uint8_t clipPlaneGlobalAlpha_ = 222;

    enum TextureMode
    {
        DENSITY,
        GRADIENT_MAGNITUDE,
        LAPLACE
    } textureMode_ = DENSITY;

    void setClipPlanePosition_( const MR::Vector3f& centralPoint, const MR::Vector3f& planeNormal );
    void setClipPlaneStatus_( bool on );
    void applyCurrentClippingToObjects_();

    void dropToothSelection_();
    // showMessage warns about misaligned crowns; the warning waits in preDraw_ until no progress bar is ordered
    void setAllTeethAsActiveArea_( bool showMessage = false );
    void setFullSkullAsActiveArea_();
    void setSingleToothAsActiveArea_( const DataModel::CTTooth& ctTooth );
    void selectTooth_( std::shared_ptr<DataModel::CTTooth> toothObj );
    void addSeed_( MR::ObjectPoints& cloudObj, const ToothID id, const MR::Vector3f& p );
    void addSeedLine_( const ToothID id, const MR::Vector3f& p0, const MR::Vector3f& p1, bool isSeed );
    void clearClipPlaneGfx_();
    void updateClipPlaneGfx_();
    void drawIncludeExcludeControl_();
    void drawPerToothProcessingPart_();
    void onNextPressed_();
    void onPrevPressed_();

    void onBrushApply_( const MR::VertBitSet& region );
    void onBrushOnPlaneApply_( const MR::VertBitSet& region );
    void makeBrush_();
    void makeBrushOnPlane_();
    void makeBrushes_();
    void clearBrushes_();
    std::shared_ptr<SeedsBrushWidget> brush_;
    std::shared_ptr<SeedsBrushWidget> brushPlane_;
    void drawClipPlaneOptions_();
    void updateClipPlaneUVs_(
        const MR::FloatGrid& grid, const MR::Vector3f& voxelSize,
        const CTSegmentationPlugin::ContrastLevels& contrastLevels );

    void forceTextureContrastLimits_();

    void makeGradientMagnutudeGrid_();
    void makeLaplaceGrid_();
    bool drawDensityControls_();
    bool drawGradientControls_();
    bool drawLaplaceControls_();
    void updateClipPlaneUVsAnyType_();
    void drawToothByToothProgress_();

    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
};
