#include "IPLabelsPlugin.h"

#include "DeveloperModePlugin.h"
#include "GuiViewPortLimitation.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "TeethContactsTacker.h"
#include "UIStyleGuards.h"

#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Threading.h"

#include "DentalGeometry/CreateArch.h"

#include "DataModel/Arch.h"
#include "DataModel/TeethContact.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Settings/Source.h"
#include "Utils/FloatUtils.h"
#include "Utils/Utf8Stuff.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshDistance.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

IPLabelsPlugin* sInstance{ nullptr };

static constexpr auto cDefaultColorMap = std::vector<std::pair<MR::FaceId, MR::Color>>();

void updateToothColor(
    const std::shared_ptr<DataModel::Tooth>& tooth,
    const std::vector<std::pair<MR::FaceId, MR::Color>>& faceColors = {} )
{
    auto colorMap = MR::FaceColors( tooth->meshPtr()->topology.faceSize(), Coloring::getColorToothDefault( tooth ) );
    for ( const auto& faceColor : faceColors )
    {
        colorMap[faceColor.first] = faceColor.second;
    }
    tooth->setFacesColorMap( std::move( colorMap ) );
}

MR::Vector3f sMakeFlyOut(
    const MR::Vector3f& initPoint, const float labialOffset, const float verticalOffset, const JawType jawType )
{
    const auto& jawPair = DataModel::getActiveJawPair();

    MR::Vector3f shiftedPoint = initPoint;
    if ( const auto arch = DataModel::getArch( jawPair, jawType ) )
    {
        const auto jaw = DataModel::getJaw( jawPair, jawType );
        const MR::AffineXf3f jawXf = jaw->worldXf();
        const MR::AffineXf3f jawXfInv = jawXf.inverse();

        const auto archForm = arch->getArchForm();
        // consider inverse xf, since the arch is always in local coordinates!!!
        const float archPosition = archForm->getClosestPoint( jawXfInv( initPoint ) );

        const MR::Vector3f verticalOffsetVec = archForm->getBasePlane().n.normalized() * verticalOffset;
        const MR::Vector3f labialOffsetVec = archForm->outerOrthoNorm( archPosition ) * labialOffset;
        shiftedPoint = jawXf( ( *archForm )( archPosition ) ) + jawXf.linearOnly( labialOffsetVec + verticalOffsetVec );
    }

    return shiftedPoint;
}

// The outward normal of the arch at the world point, world: which way that side of the arch faces. The arch is in
// the local coordinates of the teeth, so both ways go through the world xf of their parent, @p teethXf
MR::Vector3f sArchOutward( const MR::AffineXf3f& teethXf, const IArchForm& archForm, const MR::Vector3f& point )
{
    const float archPosition = archForm.getClosestPoint( teethXf.inverse()( point ) );
    return teethXf.linearOnly( archForm.outerOrthoNorm( archPosition ) ).normalized();
}

// A contact on the far side of the arch: the arch there faces away from the view, whether its label flies out or not.
// The rays are parallel: one direction to the camera for the whole viewport, so it holds for an orthographic camera too
bool sIsOnBackside( const MR::Vector3f& archOutward, const MR::Vector3f& toCamera )
{
    return MR::dot( archOutward, toCamera ) < -0.05f;
}

void sDrawIPContactLine( ImVec2 pos1, ImVec2 pos2 )
{
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    list->AddLine( pos1, pos2, MR::Color::gray().getUInt32() );
}

// @p color, the one the user picked, goes over the text colour of the style
void sDrawIPLabel(
    MR::ImGuiMeasurementIndicators::Text text, ImVec2 pos, const std::string& styleName,
    const std::optional<MR::Color>& color, bool outline = false )
{
    if ( text.isEmpty() )
        return;

    auto style = HelpersUI::WithStyle( styleName );

    ImVec2 spacing = { 6, 7 };
    text.update();
    ImVec2 textSize = text.computedSize;
    ImVec2 textPos = MR::ImGuiMath::round( pos );

    ImDrawList* list = ImGui::GetBackgroundDrawList();
    float frameRounding = ImGui::GetStyle().FrameRounding;
    float frameWidth = ImGui::GetStyle().FrameBorderSize;
    const ImU32 frameBackground = ImGui::GetColorU32( ImGuiCol_FrameBg );
    const ImU32 textBackground = color ? color->getUInt32() : ImGui::GetColorU32( ImGuiCol_Text );

    textPos = textPos - textSize / 2.f;
    list->AddRectFilled( textPos - spacing, textPos + textSize + spacing, frameBackground, frameRounding );
    list->AddRect( textPos - spacing, textPos + textSize + spacing, textBackground, frameRounding, 0, frameWidth );

    if ( outline )
    {
        const ImU32 textOutline = MR::Color::white().getUInt32();
        text.draw( *list, textPos + ImVec2( 1.f, 0.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( -1.f, 0.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( 0.f, 1.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( 0.f, -1.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( 1.f, 1.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( 1.f, -1.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( -1.f, 1.0 ), textOutline );
        text.draw( *list, textPos + ImVec2( -1.f, -1.0 ), textOutline );
    }
    text.draw( *list, textPos, textBackground );
}

} // namespace

struct IPLabelsDialogStyle : public BaseDialogStyle
{
    IPLabelsDialogStyle()
    {
        labialOffset_ = MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.labialOffset">();
        labialFlyoutOffset_ = MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.labialFlyoutOffset">();
        verticalOffset_ = MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.verticalOffset">();
        verticalFlyoutOffset_ =
            MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.verticalFlyoutOffset">();
    }

    float labialFlyoutOffset() const { return labialFlyoutOffset_; }
    float labialOffset() const { return scaleScreenPoint( labialOffset_ ); }

    float verticalFlyoutOffset() const { return verticalFlyoutOffset_; }
    float verticalOffset() const { return scaleScreenPoint( verticalOffset_ ); }
protected:
    float labialOffset_ = 0.f;
    float labialFlyoutOffset_ = 0.f;

    float verticalOffset_ = 0.f;
    float verticalFlyoutOffset_ = 0.f;
};

IPLabelsPlugin::IPLabelsPlugin() : PluginParent( "IP Contacts" )
{
    sInstance = this;
}

IPLabelsPlugin::~IPLabelsPlugin()
{
    sInstance = {};
}

IPLabelsPlugin* IPLabelsPlugin::instance()
{
    return sInstance;
}

std::string IPLabelsPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    return {};
}

void IPLabelsPlugin::createDialogStyle_()
{
    style_ = std::make_unique<IPLabelsDialogStyle>();
}

std::shared_ptr<IPLabelsDialogStyle> IPLabelsPlugin::style()
{
    return std::dynamic_pointer_cast<IPLabelsDialogStyle>( style_ );
}

DataModel::ExactToothType IPLabelsPlugin::getToothType() const
{
    return TeethContacts::CachedContactsCalculator::instanceRef().getToothType();
}

DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> IPLabelsPlugin::getContactLabelPositions()
{
    // This function is for IPR plugin to draw IPR relative to plugins.
    // Such interaction should be eliminated in the future
    // (combine 2 plugins into 1, making shared code or whatever).
    // Contacts are not always visible.
    // Thus we need to calculate for all and restore for current settings.
    // Fortunate this is not time consuming and happens rarely.
    const bool forceShowSmallContactsBackup = forceShowSmallContacts_;
    const bool showSevereCollisionsOnlyBackup = pluginParams_.showSevereCollisionsOnly;
    const bool showContactLabelsBelowThresholdBackup = pluginParams_.showContactLabelsBelowThreshold;

    // Force recalculating all.
    forceShowSmallContacts_ = true;
    pluginParams_.showSevereCollisionsOnly = false;
    pluginParams_.showContactLabelsBelowThreshold = true;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto stageIdx = AppUtils::getCurrentStage();
    updateContactLabels_( DataModel::getTeethIds( jawPair, JawType::Unknown, getToothType() ), stageIdx );

    DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> labelPositions;
    for ( const auto& labelData : contactLabelsData_ )
    {
        ToothID id = labelData.id();
        labelPositions[id].first = labelData->text.position;
        labelPositions[id].second = labelData->jointPoint;
    }

    // Restore actual settings.
    forceShowSmallContacts_ = forceShowSmallContactsBackup;
    pluginParams_.showSevereCollisionsOnly = showSevereCollisionsOnlyBackup;
    pluginParams_.showContactLabelsBelowThreshold = showContactLabelsBelowThresholdBackup;

    updateContactLabels_( DataModel::getTeethIds( jawPair, JawType::Unknown, getToothType() ), stageIdx );

    // Return with those which are not actually being drawn.
    return labelPositions;
}

void IPLabelsPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethIPContactsChanged || event.type() == Event::Type::IPR_Changed )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethContactChanged*>( event.data() ) )
                {
                    const DentalBitset& changedIds = eventData->toothIds;

                    if ( eventData->changedType == EventDataTeethContactChanged::ChangedType::Mesh )
                    {
                        for ( const auto tid : changedIds )
                        {
                            // reset cache
                            coloredFaces_[tid].reset();
                        }
                    }
                    updateContactsVisibility_( changedIds, AppUtils::getCurrentStage() );
                }
            }
            else if ( event.type() == Event::Type::TeethStatusChanged )
            {
                if ( !pluginParams_.colorizeContactsArea )
                    return;

                if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    for ( const auto tid : eventData->oldStatuses.index() )
                    {
                        if ( const auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), tid ) )
                            updateToothColor(
                                tooth, coloredFaces_[tid] ? coloredFaces_[tid]->faceColors : cDefaultColorMap );
                    }
                }
            }
            else if ( event.type() == Event::Type::AnimationDataChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataAnimation*>( event.data() ) )
                {
                    const auto contactsForUpdate = TeethContacts::CachedContactsCalculator::instanceRef().resetContacts(
                        eventData->changedTeethIds,
                        DataModel::getTeethIdsPresented(
                            DataModel::getActiveJawPair(), eventData->currentStage, JawType::Unknown,
                            getToothType() ) );

                    updateContactsVisibility_( contactsForUpdate, eventData->currentStage );
                }
            }
        } );
}

void IPLabelsPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void IPLabelsPlugin::initDataFromConfig_()
{
    pluginParams_ = MLHelpers::getConfig<IPLabelsPluginParams, "technical.IPLabelsPlugin.IPLabelsPluginParams">();

    labelParams_ = MLHelpers::getConfig<IPLabelParams, "technical.IPLabelsPlugin.IPLabelParams">();
    labelParams_.precision = std::max( 1, labelParams_.precision ); // extra check, to avoid 0

    strategy_ = std::make_shared<DataModel::TreatmentPlanStrategy>(
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">() );
}

void IPLabelsPlugin::applySettings_( const IPContacts::Settings& settings )
{
    const auto shown = shownContacts_( settings );
    pluginParams_.showSevereCollisionsOnly = shown == IPContacts::ShownContacts::SevereOnly;
    pluginParams_.showContactLabelsBelowThreshold = shown == IPContacts::ShownContacts::All;
    acceptableFrom_ = settings.acceptableFrom;
    acceptableTo_ = settings.acceptableTo;
    positiveColor_ = settings.positiveColor;
    inRangeColor_ = settings.inRangeColor;
    negativeColor_ = settings.negativeColor;
    transparentBackground_ = settings.transparentBackground;
    doFlyout_ = forIprValues_ ? settings.iprFlyout : settings.flyout;
    flyoutVertical_ = settings.flyoutHeightOffset;
    flyoutLabial_ = settings.flyoutArchOffset;
    showJoints_ = settings.showJointLine;
    outlineLabels_ = settings.outlineLabel;
    hideBacksideLabels_ = settings.hideBacksideLabels;

    // the contacts with pontics are those of another set of teeth: what was counted for the old one goes
    const auto toothType = settings.includePontics ? DataModel::ExactToothType::Any : DataModel::ExactToothType::Tooth;
    if ( getToothType() != toothType )
    {
        contactLabelsData_.clear();
        TeethContacts::CachedContactsCalculator::instanceRef().setToothType( toothType );
    }
}

void IPLabelsPlugin::applySettings()
{
    // off, the labels take the settings as they are turned on
    if ( !isEnabled() )
        return;
    applySettings_( IPContacts::settings() );
    updateContactsVisibility_();
}

void IPLabelsPlugin::setShownOverride( const std::optional<IPContacts::ShownContacts>& shown )
{
    shownOverride_ = shown;
    applySettings();
}

void IPLabelsPlugin::setForIprValues( const bool open )
{
    forIprValues_ = open;
    applySettings();
}

IPContacts::ShownContacts IPLabelsPlugin::shownContacts() const
{
    return shownContacts_( IPContacts::settings() );
}

IPContacts::ShownContacts IPLabelsPlugin::shownContacts_( const IPContacts::Settings& settings ) const
{
    return forIprValues_ ? IPContacts::ShownContacts::All : shownOverride_.value_or( settings.shown );
}

const char* IPLabelsPlugin::labelStyle_( const float distance ) const
{
    const bool inRange = distance >= acceptableFrom_ && distance <= acceptableTo_;
    if ( transparentBackground_ )
    {
        if ( inRange )
            return "IPLabel_Contact_Transparent";
        return distance > acceptableTo_ ? "IPLabel_Space_Transparent" : "IPLabel_IPR_Transparent";
    }
    if ( inRange )
        return "IPLabel_Contact";
    return distance > acceptableTo_ ? "IPLabel_Space" : "IPLabel_IPR";
}

std::optional<MR::Color> IPLabelsPlugin::labelColor_( const float distance ) const
{
    if ( distance > acceptableTo_ )
        return positiveColor_;
    if ( distance < acceptableFrom_ )
        return negativeColor_;
    return inRangeColor_;
}

bool IPLabelsPlugin::onSmilePluginEnable_()
{
    initDataFromConfig_();
    applySettings_( IPContacts::settings() );

    // backup color types
    if ( pluginParams_.colorizeContactsArea )
        backupOriginalColorTypes_();

    // reset all contacts
    const auto teethIds = DataModel::getTeethIds( DataModel::getActiveJawPair(), JawType::Unknown, getToothType() );
    TeethContacts::CachedContactsCalculator::instanceRef().resetContacts( teethIds, teethIds );

    updateContactsVisibility_();

    return true;
}

void IPLabelsPlugin::visibilityOnEnable_()
{}

void IPLabelsPlugin::resetColoring_()
{
    coloredFaces_.clear();

    if ( !teethOriginalColoring_.empty() )
    {
        // restore original teeth coloring
        const auto& activeJawPair = DataModel::getActiveJawPair();
        for ( const auto it :
              DataModel::getTeethIds( activeJawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
        {
            const auto tooth = DataModel::getTooth( activeJawPair, it );
            assert( tooth.operator bool() );
            // a pontic added after the labels were turned on has no backup
            if ( !teethOriginalColoring_[it] )
            {
                updateToothColor( tooth );
                continue;
            }
            tooth->setFacesColorMap( teethOriginalColoring_[it]->originalFaceColors );
            tooth->setColoringType( teethOriginalColoring_[it]->originalColoringType );
        }
        teethOriginalColoring_.clear();
    }
}

bool IPLabelsPlugin::onSmilePluginDisable_()
{
    // reset all contacts
    if ( getToothType() != DataModel::ExactToothType::Tooth )
    {
        contactLabelsData_.clear();
        TeethContacts::CachedContactsCalculator::instanceRef().setToothType( DataModel::ExactToothType::Tooth );
    }

    resetColoring_();

    return true;
}

void IPLabelsPlugin::preDraw_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( pluginParams_.colorizeContactsArea )
    {
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeeth( jawPair, JawType::Unknown, getToothType() ) )
        {
            if ( !tooth->isSelected() && tooth->getColoringType() != MR::ColoringType::FacesColorMap )
                tooth->setColoringType( MR::ColoringType::FacesColorMap );
        }
    }
    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        HelpersUI::LimitImGuiToViewport limit( viewport, { ImGui::GetBackgroundDrawList() } );
        const MR::Vector3f toCamera = viewport.getBackwardDirection();

        // 2D-label rendering
        std::map<float, ToothID> orderedIds;
        for ( const auto& label : contactLabelsData_ )
        {
            auto tagPositionInScreenSpace = viewport.projectToViewportSpace( label.value().text.position );
            // minus is used to reflect distances to avoid reverse map iteration
            orderedIds[-tagPositionInScreenSpace.z] = label.id();
        }

        for ( const auto& [_, toothId] : orderedIds )
        {
            const LabelData& label = contactLabelsData_[toothId];
            if ( label.visible && Visibility::isJawVisible( jawPair, toothId.jawType(), viewport.id ) &&
                 ( Visibility::isToothVisible( jawPair, label.tid1, viewport.id ) ||
                   Visibility::isToothVisible( jawPair, label.tid2, viewport.id ) ) )
            {
                const bool onBackside = hideBacksideLabels_ && sIsOnBackside( label.archOutward, toCamera );
                // the normal the backside is told by, 5 mm long, before a hidden label is skipped: red if hidden
                if ( DeveloperModePlugin::isDeveloperModeEnabled() && showContactLine_ &&
                     label.archOutward != MR::Vector3f() )
                {
                    ImGui::GetBackgroundDrawList()->AddLine(
                        ::transformToScreenCoords( viewport, label.jointPoint ),
                        ::transformToScreenCoords( viewport, label.jointPoint + label.archOutward * 5.f ),
                        ( onBackside ? MR::Color::red() : MR::Color::green() ).getUInt32(), 2.f );
                }
                if ( onBackside )
                    continue;

                auto labelScreenPos = ::transformToScreenCoords( viewport, label.text.position );
                // a label that does not fly out stands on its contact: there is no line to draw, only a speck of one
                if ( showJoints_ && doFlyout_ )
                {
                    sDrawIPContactLine( labelScreenPos, ::transformToScreenCoords( viewport, label.jointPoint ) );
                }
                MR::ImGuiMeasurementIndicators::Text text = label.text.text;
                text.defaultFont.first = ImGui::GetFont(); // Use font from current style
                sDrawIPLabel(
                    text, labelScreenPos, labelStyle_( label.distance ), labelColor_( label.distance ),
                    outlineLabels_ );

                if ( DeveloperModePlugin::isDeveloperModeEnabled() && showContactLine_ )
                {
                    ImDrawList* list = ImGui::GetBackgroundDrawList();
                    list->AddLine(
                        ::transformToScreenCoords( viewport, label.pointA ),
                        ::transformToScreenCoords( viewport, label.pointB ), MR::Color::blue().getUInt32() );
                    list->AddCircleFilled(
                        ::transformToScreenCoords( viewport, label.jointPoint ), 5.f, MR::Color::green().getUInt32() );
                }
            }
        }
    }
}

void IPLabelsPlugin::drawDeveloperOptions()
{
    const auto showContactPointsId = s_tr( "Show contact points" ) + "##IPLabelsPlugin";
    if ( SI::UI::checkbox( showContactPointsId.c_str(), &pluginParams_.showContactPoints ) )
    {
        Logs::info( "changed contact points visibility" );
    }

    const auto colorizeContactsId = s_tr( "Colorize contacts area" ) + "##IPLabelsPlugin";
    if ( SI::UI::checkbox( colorizeContactsId.c_str(), &pluginParams_.colorizeContactsArea ) )
    {
        changeContactsAreaVisibility_();
    }

    const auto showContactLineId = s_tr( "Show contact line" ) + "##IPLabelsPlugin";
    SI::UI::checkbox( showContactLineId.c_str(), &showContactLine_ );
}

bool IPLabelsPlugin::isSignificantCollision_( const float contactDist ) const
{
    const float limit = strategy_->IPContactsColoringLevels[1].first;
    return contactDist < limit;
}

bool IPLabelsPlugin::isContactLabelShown_( const float contactDist ) const
{
    const bool hiddenAsNotSevere = pluginParams_.showSevereCollisionsOnly && !isSignificantCollision_( contactDist );
    const float shownDist = Utils::Float::roundWithPrecision( contactDist, labelParams_.precision );
    const bool hiddenAsNearZero = !forceShowSmallContacts_ && !pluginParams_.showContactLabelsBelowThreshold &&
        shownDist >= acceptableFrom_ && shownDist <= acceptableTo_;
    return !hiddenAsNotSevere && !hiddenAsNearZero;
}

std::shared_ptr<DataModel::TeethContact> IPLabelsPlugin::findShownContact_(
    const ToothID toothId, const DentalBitset& teethPresentedIds, const int stageIdx ) const
{
    std::shared_ptr<DataModel::TeethContact> shownContact;
    if ( DataModel::isToothPresented( DataModel::getActiveJawPair(), toothId, stageIdx ) )
    {
        const auto& contact =
            TeethContacts::CachedContactsCalculator::instanceRef().getContact( toothId, teethPresentedIds );
        if ( contact && isContactLabelShown_( contact->distance ) )
            shownContact = contact;
    }
    return shownContact;
}

std::string IPLabelsPlugin::contactDistanceText_( const DataModel::TeethContact& contact ) const
{
    std::string distanceText = contact.getDistance( labelParams_.precision );
    // substitute ordinary 'minus' symbols to a 'long dash' for better prominent
    if ( distanceText.find( '-' ) != std::string::npos )
    {
        std::erase( distanceText, '-' );
        distanceText = std::string( cEmDashStr ) + distanceText;
    }
    return distanceText;
}

MR::Color IPLabelsPlugin::contactColor_( const float contactDist ) const
{
    const auto& coloringLevels = strategy_->IPContactsColoringLevels;
    const auto levelIt = std::ranges::find_if(
        coloringLevels, [contactDist]( const auto& level ) { return contactDist < level.first; } );
    return MR::Color( levelIt != coloringLevels.end() ? levelIt->second : coloringLevels.front().second );
}

MR::Vector3f IPLabelsPlugin::labelPosition_( const MR::Vector3f& jointPoint, const JawType jawType ) const
{
    return doFlyout_
        ? sMakeFlyOut( jointPoint, scaleScreenPoint( flyoutLabial_ ), scaleScreenPoint( flyoutVertical_ ), jawType )
        : jointPoint;
}

IPLabelsPlugin::LabelData IPLabelsPlugin::makeContactLabel_( const DataModel::TeethContact& contact ) const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const ToothID toothId = contact.toothPair.toothId;
    const ToothID nextToothId = contact.toothPair.nextToothId;
    const MR::Vector3f contactPoint = DataModel::getTooth( jawPair, toothId )->worldXf()( contact.a.point );
    const MR::Vector3f nextContactPoint = DataModel::getTooth( jawPair, nextToothId )->worldXf()( contact.b.point );
    const MR::Vector3f jointPoint = ( contactPoint + nextContactPoint ) * 0.5f;

    return LabelData{
        .text = MR::PositionedText( contactDistanceText_( contact ), labelPosition_( jointPoint, toothId.jawType() ) ),
        .color = contactColor_( contact.distance ),
        .pointA = contactPoint,
        .pointB = nextContactPoint,
        .distance = Utils::Float::roundWithPrecision( contact.distance, labelParams_.precision ),
        .visible = true,
        .jointPoint = jointPoint,
        .tid1 = toothId,
        .tid2 = nextToothId };
}

void IPLabelsPlugin::removeLabelsOfAbsentTeeth_()
{
    // labels outlive the plugin's disable and the case, and an update rewrites only the teeth it is given
    const DentalBitset jawPairTeethIds =
        DataModel::getTeethIds( DataModel::getActiveJawPair(), JawType::Unknown, getToothType() );
    contactLabelsData_.remove( contactLabelsData_.index() - jawPairTeethIds );
}

void IPLabelsPlugin::updateContactLabels_( const DentalBitset& changedIds, const int stageIdx )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto teethPresentedIds =
        DataModel::getTeethIdsPresented( jawPair, stageIdx, JawType::Unknown, getToothType() );

    for ( const auto toothId : changedIds )
    {
        const auto shownContact = findShownContact_( toothId, teethPresentedIds, stageIdx );
        contactLabelsData_[toothId] = shownContact ? makeContactLabel_( *shownContact ) : LabelData{};
    }

    removeLabelsOfAbsentTeeth_();
    updateArchOutwards_( changedIds, teethPresentedIds, stageIdx );
}

void IPLabelsPlugin::updateArchOutwards_(
    const DentalBitset& changedIds, const DentalBitset& teethPresentedIds, const int stageIdx )
{
    // only to hide the backside labels: turning that on in Settings updates every label
    if ( !hideBacksideLabels_ )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    const DentalBitset labelIds = contactLabelsData_.index();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        bool jawChanged = false;
        for ( const ToothID toothId : changedIds )
            jawChanged |= toothId.jawType() == jawType;
        if ( !jawChanged )
            continue;

        // refitted through the teeth of the stage, the arch moves under every label of the jaw, not the changed only
        auto teeth = DataModel::getTeeth( jawPair, jawType );
        teeth.remove( teeth.index() - teethPresentedIds );
        const auto arch = TeethArch::getArchForm( jawPair, jawType, teeth, stageIdx );
        for ( const ToothID toothId : labelIds )
        {
            if ( toothId.jawType() != jawType )
                continue;
            LabelData& label = contactLabelsData_[toothId];
            const auto tooth = label.visible ? DataModel::getTooth( jawPair, label.tid1 ) : nullptr;
            const MR::Object* const teethParent = tooth ? tooth->parent() : nullptr;
            label.archOutward =
                arch && teethParent ? sArchOutward( teethParent->worldXf(), *arch, label.jointPoint ) : MR::Vector3f();
        }
    }
}

void IPLabelsPlugin::backupOriginalColorTypes_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    // backup color type
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        // backup tooth coloring
        teethOriginalColoring_[tooth->getToothID()] = std::make_shared<ToothColoringBackup>(
            ToothColoringBackup{ tooth->getColoringType(), tooth->getFacesColorMap() } );
        tooth->setColoringType( MR::ColoringType::FacesColorMap );
    }
}

void IPLabelsPlugin::changeContactsAreaVisibility_()
{
    if ( pluginParams_.colorizeContactsArea )
    {
        backupOriginalColorTypes_();
        updateContactsColoring_(
            DataModel::getTeethIds( DataModel::getActiveJawPair(), JawType::Unknown, getToothType() ),
            AppUtils::getCurrentStage() );
    }
    else
    {
        resetColoring_();
    }
}

void IPLabelsPlugin::updateContactsColoring_( const DentalBitset& teethIds, const int stageIdx )
{
    assert( strategy_ );

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto teethPresentedIds =
        DataModel::getTeethIdsPresented( jawPair, stageIdx, JawType::Unknown, getToothType() );

    DentalContainer<std::vector<std::pair<MR::FaceId, MR::Color>>> updatedData;

    DentalBitset changedIds;
    // 0 - drop colored basis faces
    for ( const auto toothId : teethIds )
    {
        if ( !DataModel::isToothPresented( jawPair, toothId, stageIdx ) )
        {
            const auto tooth = DataModel::getTooth( jawPair, toothId );
            if ( Threading::isMainThread() )
                updateToothColor( tooth );
            else
                updatedData[toothId] = {};
            continue;
        }

        const auto& contactPtr =
            TeethContacts::CachedContactsCalculator::instanceRef().getContact( toothId, teethPresentedIds );
        if ( !contactPtr )
            continue;

        const auto& contact = *contactPtr;
        const auto tid = contact.toothPair.toothId;
        const auto tooth = DataModel::getTooth( jawPair, tid );
        if ( coloredFaces_[tid] )
        {
            coloredFaces_[tid]->facesOnDistanceRange = std::vector<MR::FaceBitSet>(
                strategy_->IPContactsColoringLevels.size() - 1,
                MR::FaceBitSet( tooth->meshPtr()->topology.faceSize() ) );
        }
        else
        {
            coloredFaces_[tid] = std::make_shared<ContactColoringData>( ContactColoringData{
                std::vector<MR::FaceBitSet>(
                    strategy_->IPContactsColoringLevels.size() - 1,
                    MR::FaceBitSet( tooth->meshPtr()->topology.faceSize() ) ),
                std::vector<MR::FaceBitSet>( strategy_->IPContactsColoringLevels.size() - 1, MR::FaceBitSet{} ) } );
        }
        const auto nextId = contact.toothPair.nextToothId;
        const auto nextTooth = DataModel::getTooth( jawPair, nextId );
        if ( coloredFaces_[nextId] )
        {
            coloredFaces_[nextId]->facesOnDistanceRange = std::vector<MR::FaceBitSet>(
                strategy_->IPContactsColoringLevels.size() - 1,
                MR::FaceBitSet( nextTooth->meshPtr()->topology.faceSize() ) );
        }
        else
        {
            coloredFaces_[nextId] = std::make_shared<ContactColoringData>( ContactColoringData{
                std::vector<MR::FaceBitSet>(
                    strategy_->IPContactsColoringLevels.size() - 1,
                    MR::FaceBitSet( nextTooth->meshPtr()->topology.faceSize() ) ),
                std::vector<MR::FaceBitSet>( strategy_->IPContactsColoringLevels.size() - 1, MR::FaceBitSet{} ) } );
        }
        changedIds.insert( tid );
        changedIds.insert( nextId );
    }

    // 1 - update basis faces for teeth
    for ( const auto toothId : teethIds )
    {
        const auto processColoringByContact = [this]( const DataModel::TeethContact& contact ) -> void
        {
            const auto tid = contact.toothPair.toothId;
            const auto nextId = contact.toothPair.nextToothId;
            assert( coloredFaces_[tid] );
            assert( coloredFaces_[nextId] );

            if ( contact.distance < strategy_->IPContactsColoringLevels.begin()->first )
                return;

            for ( int idx = 1; idx < strategy_->IPContactsColoringLevels.size(); ++idx )
            {
                if ( pluginParams_.showSevereCollisionsOnly && !isSignificantCollision_( contact.distance ) )
                    continue;

                if ( contact.distance < strategy_->IPContactsColoringLevels[idx].first )
                {
                    coloredFaces_[tid]->facesOnDistanceRange[idx - 1].set( contact.a.face );
                    coloredFaces_[nextId]->facesOnDistanceRange[idx - 1].set( contact.b.face );
                    return;
                }
            }
        };

        // Each tooth may have up to 2 contacts, so it may have up to 2 color spots (i.e. up to 2 basis faces)
        if ( const auto& contactPtr =
                 TeethContacts::CachedContactsCalculator::instanceRef().getContact( toothId, teethPresentedIds ) )
            processColoringByContact( *( contactPtr.get() ) );
    }

    // 2 - update teeth coloring for teeth with updated basis faces
    for ( const auto toothId : changedIds )
    {
        const auto& coloredFaces = coloredFaces_[toothId];
        // const auto toothId = it.id();
        // const auto& coloredFaces = *it;
        if ( coloredFaces->cachedFacesOnDistanceRange != coloredFaces->facesOnDistanceRange )
        {
            coloredFaces->cachedFacesOnDistanceRange = coloredFaces->facesOnDistanceRange;

            const auto tooth = DataModel::getTooth( jawPair, toothId );
            const float toothDilationCorrectedByFdi =
                pluginParams_.contactColoringBasicDilation * ( 1.f + float( toothId.fdi() % 10 ) * 0.1f );
            coloredFaces->faceColors.clear();
            for ( int idx = 0; idx < coloredFaces->facesOnDistanceRange.size(); ++idx )
            {
                const MR::Color color( strategy_->IPContactsColoringLevels[idx + 1].second );
                MR::FaceBitSet faces = coloredFaces->facesOnDistanceRange[idx];
                MR::dilateRegion( *tooth->meshPtr(), faces, toothDilationCorrectedByFdi );
                for ( const MR::FaceId faceId : faces )
                {
                    coloredFaces->faceColors.push_back( { faceId, color } );
                }
            }

            if ( Threading::isMainThread() )
                updateToothColor(
                    tooth, pluginParams_.colorizeContactsArea ? coloredFaces->faceColors : cDefaultColorMap );
            else
                updatedData[toothId] = coloredFaces->faceColors;
        }
    }
    if ( !updatedData.empty() )
    {
        if ( Threading::isMainThread() )
            flushContactsData_( updatedData );
        else
            MR::CommandLoop::appendCommand(
                [this, updatedData]()
                {
                    if ( isActive() )
                        flushContactsData_( updatedData );
                } );
    }
}

void IPLabelsPlugin::updateContactsVisibility_( DentalBitset changedIds, int stageIdx )
{
    if ( stageIdx < 0 )
        stageIdx = AppUtils::getCurrentStage();
    if ( changedIds.empty() )
        changedIds = DataModel::getTeethIds( DataModel::getActiveJawPair(), JawType::Unknown, getToothType() );

    updateContactLabels_( changedIds, stageIdx );
    if ( pluginParams_.colorizeContactsArea )
        updateContactsColoring_( changedIds, stageIdx );
}

void IPLabelsPlugin::flushContactsData_( const DentalContainer<std::vector<std::pair<MR::FaceId, MR::Color>>>& datas )
{
    for ( const auto& data : datas.range() )
    {
        if ( const std::shared_ptr<DataModel::Tooth>& tooth =
                 DataModel::getTooth( DataModel::getActiveJawPair(), data.id() ) )
            updateToothColor( tooth, *data );
    }
}

MR_REGISTER_RIBBON_ITEM( IPLabelsPlugin )
