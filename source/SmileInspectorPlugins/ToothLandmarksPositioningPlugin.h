#pragma once
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/Library.h"

#include "MRMesh/MRObjectPoints.h"

struct ToothLandmarksPositioningDialogStyle;

class ToothLandmarksPositioningPlugin : public SmileListenerPlugin<MR::MouseClickListener, MR::PreDrawListener>
{
public:
    ToothLandmarksPositioningPlugin();
    virtual ~ToothLandmarksPositioningPlugin();

    static ToothLandmarksPositioningPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool onMouseClick_( MR::MouseButton button, int modifiers ) override;
    virtual void preDraw_() override;

    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void setCameraOnEnable_() override;
    virtual void setCameraOnDisable_() override;
    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    void onSaveLibrary_();
    void onLoadLibrary_();

    std::shared_ptr<ToothLandmarksPositioningDialogStyle> style();

    std::shared_ptr<MR::ObjectPoints> createPointObject_(
        const DataModel::ToothLandmarkPoint lm, const MR::Vector3f& point, const MR::Color& color );

    void setCurrentToothColor_() const;
    void resetCurrentToothColor_() const;

    void resetPickedPoint_();
    void changeLandmarkLabelsVisibility_();
    void onSelectAnotherTooth_( bool next );
    void updateCurrentLandmarkOnAccept_();
    void updateCurrentLandmarkToTheFirstUnaccepted_();
    void onAcceptLandmark_();
    void setLandmarkAndCreatePointObject_( const ToothID& toothId, const MR::Vector3f& point );
    void resetTeethChildren_();

    void reset_();
    void onProcessPick_( const MR::PointOnFace& pof );

    std::shared_ptr<DataModel::Library> library_;

    void collectLandmarksToDefine_();

    // filled with all valid accepted points by default; false, if still not accepted
    std::map<ToothID, std::map<DataModel::ToothLandmarkPoint, bool>> landmarkPointsToDefine_;
    // filled with all valid accepted points by default; nullptr, if still not accepted
    std::map<ToothID, std::map<DataModel::ToothLandmarkPoint, std::shared_ptr<MR::ObjectPoints>>> landmarkPointObjs_;
    void resetLandmarkMaps_();
    void forEachLandmarkPointObject_( std::function<void( std::shared_ptr<MR::ObjectPoints> )> action );

    ToothID currentTid_; // always valid

    DataModel::ToothLandmarkPoint currentLm_ = DataModel::ToothLandmarkPoint::INVALID;
    void resetCurrentLandmark_();

    struct PickedPoint
    {
        MR::VertId v; // for easier reflection
        MR::Vector3f p;
    };
    std::optional<PickedPoint> pickedLmPoint_;
    std::shared_ptr<MR::ObjectPoints> pickedLmPointObj_;

    bool showLandmarkLabels_ = false;

    // for reminder while closing the plugin
    bool needSave_ = false;
    // only once after committed but unsaved changes
    bool showNeedSaveNotification_ = true;

    boost::signals2::scoped_connection dataConnection_;
};
