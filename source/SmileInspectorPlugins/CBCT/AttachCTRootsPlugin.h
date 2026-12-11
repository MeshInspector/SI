#pragma once
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "Geometry/ReplaceRoot.h"

class AttachCTRootsPlugin : public SmileBasePlugin
{
public:
    AttachCTRootsPlugin();
    virtual ~AttachCTRootsPlugin();
    static AttachCTRootsPlugin* instance();
private:
    bool improveConnectionSurfacePart_ = false;
    virtual IWorkflowState::Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void visibilityOnEnable_() override;
    bool run_();
    void resetToLibraryRoots_();

    void drawMismatchedRoots_();
    void applyMismatchedRoot_();
    // Rebuilds only the picked crown's tooth with its library root, for a crown the CT has no root for.
    void resetMismatchedCrownToLibraryRoot_();
    void setMismatchedMode_( bool on );
    void updateMismatchedVisibility_() const;

    std::atomic<size_t> currentStep_ = 0;
    std::atomic<size_t> stepsCount_ = 0;
    std::function<void()> autoFixIntersectionAction_( std::function<void()> mainThreadPostProcessing );
    bool autoFixIntersection_();

    CBCT::ReplaceRootsParam params_;

    bool mismatchedMode_ = false;
    // The crown to keep and the CT root to graft onto it, named apart because the two FDIs differ when
    // AI CBCT and the tooth chart disagree, which is what the automatic pass cannot resolve on its own.
    ToothID mismatchedCrownId_;
    ToothID mismatchedRootId_;
    bool mismatchedLibraryRootPicked_ = false; // "Library root" picked in place of a CT root

    // What showed before the mode took the viewport over. It leaves one crown and one root on screen,
    // so it has to put back the teeth the stage had hidden rather than show the whole arch.
    bool visibilitySaved_ = false;
    bool ctTeethTreesVisibleBeforeMismatched_ = false;
    DentalBitset visibleTeethBeforeMismatched_;
    DentalBitset visibleCtTeethBeforeMismatched_;
};
