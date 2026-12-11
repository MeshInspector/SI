#pragma once

#include "IPContactsSettings.h"
#include "SmileBasePlugin.h"

#include "MRMesh/MRPositionedText.h"

namespace DataModel
{
struct TeethContact;
struct TreatmentPlanStrategy;
} // namespace DataModel
struct IPLabelsDialogStyle;

class IPLabelsPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    IPLabelsPlugin();
    virtual ~IPLabelsPlugin();

    COREPLUGINS_API static IPLabelsPlugin* instance();

    COREPLUGINS_API DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> getContactLabelPositions();
    DataModel::ExactToothType getToothType() const;

    // IPContacts::settings() changed - in the IP Contact tab of Settings: the labels follow at once if they are on
    COREPLUGINS_API void applySettings();
    // Which contacts are shown while a workflow mode or a dialog asks for it, over the user's settings and through
    // turning the labels off and on; none gives the settings back. The user choosing in Settings drops it
    COREPLUGINS_API void setShownOverride( const std::optional<IPContacts::ShownContacts>& shown );
    // The labels drawn for IPR Values while it is open: every contact, over all of the above and the user's
    // choice of contacts in Settings too, with the flyout Settings give for IPR Values
    COREPLUGINS_API void setForIprValues( const bool open );
    bool isForIprValues() const { return forIprValues_; }
    // Which contacts are shown, by all of the above: what the Settings tab shows as chosen, so as not to tell
    // the user one thing and draw another
    COREPLUGINS_API IPContacts::ShownContacts shownContacts() const;
    // What only a developer sees in that tab: the state of this plugin, not kept anywhere
    COREPLUGINS_API void drawDeveloperOptions();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
    virtual void preDraw_() override;

    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
    virtual void createDialogStyle_() override;

    // no window: the labels are turned on and off from the ribbon, their settings are in Settings
    virtual void drawDialog( ImGuiContext* ) override {}

    std::shared_ptr<IPLabelsDialogStyle> style();

    // which contacts are shown and the acceptable gap come from IPContacts::settings(), not from the threshold
    // and the two flags here, which only stay the account's defaults behind those settings
    struct IPLabelsPluginParams
    {
        float contactColoringBasicDilation = 0.f;
        float contactDistanceThreshold = 0.f; // has to be >= 0
        bool showContactLabelsBelowThreshold = false;
        bool colorizeContactsArea = false;
        bool showContactPoints = false;
        bool showSevereCollisionsOnly = false;
        MLHELPERS_REFLECTED((contactColoringBasicDilation)(contactDistanceThreshold)(showContactLabelsBelowThreshold)(colorizeContactsArea)(showContactPoints)(showSevereCollisionsOnly))
    } pluginParams_;

    struct LabelData
    {
        MR::PositionedText text;
        MR::Color color;
        MR::Vector3f pointA;
        MR::Vector3f pointB;
        float distance = FLT_MAX; // rounded according policies
        bool visible = false;
        MR::Vector3f jointPoint; // contact or medium point between space/intersection
        // the outward normal of the stage's Bezier arch at the contact, world; zero without an arch
        MR::Vector3f archOutward;

        // Info to be used in visualization code
        ToothID tid1;
        ToothID tid2;
    };

    struct IPLabelParams
    {
        MR::Vector3i textColor;
        int precision = 0;
        float fontHeightScale = 1.f;
        float backgroundPadding = 0.f;
        std::string fontFile{};
        float pointSize = 0.f;
        MR::Vector3i pointColor;
        MLHELPERS_REFLECTED((textColor)(precision)(fontHeightScale)(backgroundPadding)(fontFile)(pointSize)(pointColor))
    } labelParams_;

    void connectDataOnEnable_() override;
    void disconnectDataOnDisable_() override;
    void initDataFromConfig_();
    // what the user keeps in Settings, applied to what the labels show now
    void applySettings_( const IPContacts::Settings& settings );
    // which contacts are shown, with these settings under what overrides them
    IPContacts::ShownContacts shownContacts_( const IPContacts::Settings& settings ) const;
    // the style a label of this signed gap is drawn in, and the colour the user picked for it if any
    const char* labelStyle_( const float distance ) const;
    std::optional<MR::Color> labelColor_( const float distance ) const;
    void resetColoring_();

    bool isSignificantCollision_( const float contactDist ) const;
    // flush updated data in main thread, these methods should call only in the main thread!!!
    void flushContactsData_( const DentalContainer<std::vector<std::pair<MR::FaceId, MR::Color>>>& data );

    void updateContactLabels_( const DentalBitset& changedIds, const int stageIdx );
    bool isContactLabelShown_( const float contactDist ) const;
    std::shared_ptr<DataModel::TeethContact> findShownContact_(
        const ToothID toothId, const DentalBitset& teethPresentedIds, const int stageIdx ) const;
    std::string contactDistanceText_( const DataModel::TeethContact& contact ) const;
    MR::Color contactColor_( const float contactDist ) const;
    MR::Vector3f labelPosition_( const MR::Vector3f& jointPoint, const JawType jawType ) const;
    LabelData makeContactLabel_( const DataModel::TeethContact& contact ) const;
    void removeLabelsOfAbsentTeeth_();
    void updateArchOutwards_(
        const DentalBitset& changedIds, const DentalBitset& teethPresentedIds, const int stageIdx );
    void updateContactsColoring_( const DentalBitset& changedIds, const int stageIdx );
    void backupOriginalColorTypes_();
    void updateContactsVisibility_( DentalBitset changedIds = {}, int stageIdx = -1 );

    void changeContactsAreaVisibility_();

    // show small contacts (this property has more priority than config settings)
    bool forceShowSmallContacts_ = false;
    DentalContainer<LabelData> contactLabelsData_;

    struct ContactColoringData
    {
        // Faces, obtained during contact calculation (PointOnFace's a and b).
        // Strictly and unambiguously define tooth coloring
        std::vector<MR::FaceBitSet> facesOnDistanceRange;

        // Caching: if facesOnDistanceRange == cachedFacesOnDistanceRange,
        // previously calculated coloring for a tooth is still relevant and should not be updated
        std::vector<MR::FaceBitSet> cachedFacesOnDistanceRange;

        // Tooth color map
        std::vector<std::pair<MR::FaceId, MR::Color>> faceColors;
    };
    DentalContainer<std::shared_ptr<ContactColoringData>> coloredFaces_;

    // Backup to restore coloring on plugin disable
    struct ToothColoringBackup
    {
        const MR::ColoringType originalColoringType;
        const MR::FaceColors originalFaceColors;
    };

    // a gap within these, mm, is a contact in range
    float acceptableFrom_ = 0.f;
    float acceptableTo_ = 0.f;
    std::optional<MR::Color> positiveColor_;
    std::optional<MR::Color> inRangeColor_;
    std::optional<MR::Color> negativeColor_;
    std::optional<IPContacts::ShownContacts> shownOverride_;
    bool forIprValues_ = false;

    bool transparentBackground_ = false;
    bool doFlyout_ = false;
    bool showJoints_ = false;
    bool outlineLabels_ = false;
    bool hideBacksideLabels_ = false;
    float flyoutLabial_ = 0.f;
    float flyoutVertical_ = 0.f;

    // For Dev
    bool showContactLine_ = false;

    DentalContainer<std::shared_ptr<ToothColoringBackup>> teethOriginalColoring_;

    std::shared_ptr<DataModel::TreatmentPlanStrategy> strategy_;

    boost::signals2::scoped_connection dataConnection_;
};
