#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

#include "MRMesh/MRObjectPoints.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRViewerPlugin.h"

class BiteClassificationPlugin final : public SmileListenerPlugin<MR::PostDrawListener, MR::PreDrawListener>
{
public:
    BiteClassificationPlugin();
    virtual ~BiteClassificationPlugin() noexcept override;

    virtual bool blocking() const override { return false; }

    COREPLUGINS_API static BiteClassificationPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;
    virtual void postDraw_() override;

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void setCameraOnEnable_() override;
    virtual void visibilityOnDisable_() override;

    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    static MR::ImGuiMeasurementIndicators::Params getMeasurementParams_();
    void updateVisualization2D_();
    void reclassify_();
    bool initDataToClassify_();
    bool initToothIdsToClassify_();

    // returns std::nullopt if ok
    std::optional<std::string> checkToothIdsInvalidToClassify_() const;

    struct BiteClassificationPluginParams
    {
        float biteClassCoef = 0.f;
        float normalBite = 0.f;

        MLHELPERS_REFLECTED((biteClassCoef)(normalBite))
    } pluginParams_;

    // pairs used for calculations, in FDI format
    static constexpr std::array<std::pair<int, int>, 2> toothPairs_{ std::pair{ 16, 46 }, { 26, 36 } };

    bool showLandmarks_ = false;
    bool showLines_ = true;

    void readConfig_();

    enum class BiteClass
    {
        Undefined = 0,
        I = 1, // normal
        II = 2, // mesial
        III = 3 // distal
    };
    BiteClass resultClass_ = BiteClass::Undefined;
    float resultDistance_ = FLT_MAX;

    inline static const std::map<BiteClass, std::string> biteClassCommentMap_{
        { BiteClass::Undefined, _t( "INVALID" ) },
        { BiteClass::I, _t( "NORMAL" ) },
        { BiteClass::II, _t( "MESIAL" ) },
        { BiteClass::III, _t( "DISTAL" ) } };

    struct ToothData
    {
        std::shared_ptr<DataModel::Tooth> tooth;

        MR::Vector3f lmMBC;
        MR::Vector3f lmMIP;
        MR::Vector3f lmDIP;
        MR::Vector3f lmCMP;

        std::shared_ptr<MR::ObjectPoints> landmarksObject;

        MR::Vector3f pointToClassify;

        void reset()
        {
            if ( landmarksObject )
            {
                landmarksObject->detachFromParent(); // from the tooth
                landmarksObject.reset();
            }

            tooth.reset();
        }
    };

    ToothID upperTid_, lowerTid_;
    ToothData upperData_, lowerData_;
    bool updateToothData_( const ToothID& tid );

    void changeLandmarksVisibility_();
    void reset_();

    void classify_();
    void calculateDistance_();
    void calculateClass_();

    DentalBitset changedIds_;
    // Bite jump moves the jaw alone: landmarks stay as they are, only the class is read anew
    bool needClassify_ = false;
    boost::signals2::scoped_connection dataConnection_;

    bool doShowGingivaOnDisable_ = false;
};
