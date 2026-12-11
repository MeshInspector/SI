#pragma once

#include "SmileInspectorCommonPlugins/exports.h"

// Controlls calculation of virtual bite jump and
// switches on/off virtual bite application to jaws.
// All the virtual bite data is stored in datamodel
class VirtualBiteController
{
    VirtualBiteController() = default;
public:
    VirtualBiteController( const VirtualBiteController& ) = delete;
    VirtualBiteController& operator=( const VirtualBiteController& ) = delete;
    VirtualBiteController( VirtualBiteController&& ) = delete;
    VirtualBiteController& operator=( VirtualBiteController&& ) = delete;

    COREPLUGINS_API static VirtualBiteController& instance();
    // Mode of present jump is kept unless given
    COREPLUGINS_API void calcVirtualBite( const std::optional<DataModel::VirtualBiteMode> mode = {} );
    // Present jump only; final is kept, missing stages are computed
    COREPLUGINS_API void setVirtualBiteMode( const DataModel::VirtualBiteMode mode );
    // Identity jump in mode, to be set by hand
    COREPLUGINS_API void initVirtualBite( const DataModel::VirtualBiteMode mode );
    COREPLUGINS_API void setVirtualBiteOn( bool on );
    // Show bite jump as user turns it: standing on final, shown jump of AfterFinal takes its stage after it
    COREPLUGINS_API void showVirtualBite( const bool on );
    // Show jump of opened case as technical.VirtualBiteJump.onCaseOpen says; repeated call changes nothing
    COREPLUGINS_API void applyOnCaseOpen();
    COREPLUGINS_API bool isVirtualBiteOn() const;
    COREPLUGINS_API bool isVirtualBiteComputed() const;
    COREPLUGINS_API void clearVirtualBite();

    // See DataModel::hasBiteJumpStage()
    COREPLUGINS_API bool hasBiteJumpStage() const;
    COREPLUGINS_API bool isOnBiteJumpStage() const;
    // See StageController::switchToFinal(); nothing without bite jump stage
    COREPLUGINS_API void enterBiteJumpStage();
    // Stays on final stage, jaws without jump
    COREPLUGINS_API void leaveBiteJumpStage();

    COREPLUGINS_API void toggleResetOnStagingChange( bool on );
    COREPLUGINS_API bool resetVirtualBiteIfNeeded();
private:
    bool doResetOnStagingChanges_ = true; // per-stage jump is reset on staging change only if true
};

// Undo of bite jump edit: whole jump of pair as it was, so restored map keeps its stage count and mode
class VirtualBiteChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API VirtualBiteChanged( const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair );

    virtual std::string name() const override { return name_; }
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;

    // Drops these actions from history, the others stay
    COREPLUGINS_API static void filterHistory();
private:
    std::string name_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    DataModel::VirtualBiteXfs xfs_;
};
