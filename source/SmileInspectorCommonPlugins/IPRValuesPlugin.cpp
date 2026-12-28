#include "IPRValuesPlugin.h"

#include "AnimationPlugin.h"
#include "Gui2D.h"
#include "GuiViewPortLimitation.h"
#include "HistoryActions.h"
#include "IPLabelsPlugin.h"
#include "PluginsManager.h"
#include "SharedTextures.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "TeethContactsTacker.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/TeethContacts.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/StageController.h"
#include "DataModel/TeethContact.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothPairId.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRImGuiVectorOperators.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

// a value between two teeth, drawn onto the scene: the style is read rather than pushed
constexpr char cValueWidgetStyle[] = "IPRValueWidget";

IPRValuesPlugin* sInstance{ nullptr };

struct IPRValuesPluginParams
{
    float incrementStep = FLT_MAX;
    float minIprValue = FLT_MAX;
    float maxIprValue = FLT_MAX;
    bool doEditSingleIPR = false;
    MLHELPERS_REFLECTED( ("incrementStep", incrementStep)("minIprValue", minIprValue)("maxIprValue", maxIprValue)("editSingleIPR", doEditSingleIPR ) )
};

// Read from the config at every call, not kept: kept, they were read on enable and when a case opened, and asked
// before either - whether the plugin may be turned on as a case opens - they were the defaults
IPRValuesPluginParams sConfigParams()
{
    auto params =
        MLHelpers::getConfig<IPRValuesPluginParams, "technical.Plugins.IPRValuesPlugin.IPRValuesPluginParams">();
    params.minIprValue = std::max( params.minIprValue, 0.1f ); // negative values are not supported
    return params;
}

// The stage whose IPR the tool shows, adds, edits and removes
int sEditedIPRStage( const IPRValuesPluginParams& params )
{
    if ( params.doEditSingleIPR )
        return 0;
    const int currentStage = AppUtils::getCurrentStage();
    // IPR on the final stage strips after the last movement: it goes on stage 0, as Auto IPR and a new plan put it
    return currentStage == DataModel::StageController::instance().getFinal().index ? 0 : currentStage;
}

bool checkPairCanHaveIPR(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId, const ToothID toothNextId )
{
    if ( toothId.isPontic() || toothNextId.isPontic() )
        return false;
    if ( DataModel::getToothExtractionStage( jawPair, toothId ) ||
         DataModel::getToothExtractionStage( jawPair, toothNextId ) )
        return false;
    return true;
}

std::vector<DataModel::ToothPairId> sGetIdsToDrawWidgets(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::ExactToothType toothType )
{
    const int currentStageIndex = AppUtils::getCurrentStage();

    // we want to draw widgets between teeth for each pair of neighbour presented teeth
    std::vector<DataModel::ToothPairId> widgetTeethPairIds;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeethPresented( jawPair, currentStageIndex, jawType, toothType ) )
    {
        const ToothID toothId = tooth->getToothID();
        const ToothID nextToothId =
            DataModel::getNextToothPresentedId( jawPair, toothId, currentStageIndex, toothType );

        const auto nextTooth = DataModel::getTooth( jawPair, nextToothId );
        if ( !nextTooth )
            continue;

        if ( checkPairCanHaveIPR( jawPair, toothId, nextToothId ) )
            widgetTeethPairIds.emplace_back( DataModel::ToothPairId{ toothId, nextToothId } );
    }

    return widgetTeethPairIds;
}

bool sCheckIprExists()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto toothType = DataModel::ExactToothType::Any;

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto ids = sGetIdsToDrawWidgets( jawPair, jawType, toothType );
        for ( const auto id : ids )
        {
            auto maybeTotalIpr = TeethContacts::totalStageIPR( *jawPair, id, {} );
            const float totalIPR = maybeTotalIpr.value_or( 0.f );
            if ( totalIPR > 0.f )
                return true;
        }
    }
    return false;
}

void sDrawIPContactLine( ImVec2 pos1, ImVec2 pos2 )
{
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    list->AddLine( pos1, pos2, MR::Color::gray().getUInt32() );
}

void sNotifyIPRAddedOnInitialStage( const int shownStage )
{
    Logs::info( "IPR added on stage 0 instead of the shown final stage {}", shownStage );
    MR::pushNotification(
        { .text = s_tr( "On the final stage, IPR is added on stage 0, after the last movement." ),
          .type = MR::NotificationType::Warning } );
}

} // namespace

struct IPRValuesPluginDialogStyle : public BaseDialogStyle
{
    struct StyleParams
    {
        ImVec2 deleteButtonOffset_;
        ImVec2 valueBoxHalfSize_;
        ImVec2 deleteButtonShiftForSelected_;
        ImVec2 textOffset_;

        MLHELPERS_REFLECTED (
            ("deleteButtonOffset", deleteButtonOffset_)
            ("valueBoxHalfSize", valueBoxHalfSize_)
            ("deleteButtonShiftForSelected", deleteButtonShiftForSelected_)
            ("textOffset", textOffset_))
    };

    IPRValuesPluginDialogStyle()
    {
        params = MLHelpers::getConfig<StyleParams, "technical.Plugins.IPRValuesPlugin.WidgetStyle">();
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.IPRValuesPlugin.DialogStyle.dialogWidth">();
    }

    // the wash a value takes under the cursor, and the brand it takes while the button is held
    MR::Color hoverColor() const { return SI::UI::styleColor( cValueWidgetStyle, ImGuiCol_FrameBgHovered ); }
    MR::Color holdColor() const { return SI::UI::styleColor( cValueWidgetStyle, ImGuiCol_FrameBgActive ); }
    ImVec2 deleteButtonOffset() const { return params.deleteButtonOffset_; }
    ImVec2 valueBoxHalfSize() const { return params.valueBoxHalfSize_; }
    ImVec2 deleteButtonShiftForSelected() const { return params.deleteButtonShiftForSelected_; }
    ImVec2 textOffset() const { return params.textOffset_; }

    StyleParams params;
};

IPRValuesPlugin::IPRValuesPlugin() : PluginParent( "IPR Values" )
{
    sInstance = this;
    DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                initDataFromConfig_();
            }
        } );
}

IPRValuesPlugin::~IPRValuesPlugin()
{
    sInstance = {};
}

IPRValuesPlugin* IPRValuesPlugin::instance()
{
    return sInstance;
}

void IPRValuesPlugin::createDialogStyle_()
{
    style_ = std::make_shared<IPRValuesPluginDialogStyle>();
}

std::shared_ptr<IPRValuesPluginDialogStyle> IPRValuesPlugin::style()
{
    return std::dynamic_pointer_cast<IPRValuesPluginDialogStyle>( style_ );
}

std::string IPRValuesPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    const bool isReadOnly = sConfigParams().doEditSingleIPR && jawPair->isRevisionLocked();
    if ( isReadOnly )
    {
        if ( !sCheckIprExists() )
            return s_tr( NO_IPR_IN_SETUP );
    }
    return {};
}

void IPRValuesPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethIPContactsChanged )
            {
                if ( reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
                    {
                        contactLabelPositions_ = ipPlugin->getContactLabelPositions();
                    }
                }
            }
            else if ( event.type() == Event::Type::JawXfChanged )
            {
                if ( const auto ipPlugin = IPLabelsPlugin::instance() )
                {
                    contactLabelPositions_ = ipPlugin->getContactLabelPositions();
                }
            }
            else if ( event.type() == Event::Type::RevisionLockChanged )
            {
                // The way of working - editing or read-only - is chosen as the plugin opens, so it opens anew.
                // Once whoever locked has done: the edit mode unlocks before it moves to the final stage
                const auto data = reinterpret_cast<const EventDataRevisionLockChanged*>( event.data() );
                if ( data && data->jawPair == DataModel::getActiveJawPair() )
                    MR::CommandLoop::appendCommand(
                        []
                        {
                            const auto plugin = IPRValuesPlugin::instance();
                            if ( !plugin || !plugin->isEnabled() )
                                return;
                            plugin->enable( false );
                            PluginsManager::activatePlugin( plugin );
                        } );
            }
        } );
}

void IPRValuesPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void IPRValuesPlugin::initDataFromConfig_()
{
    crowdingInfoParams_ =
        MLHelpers::getConfig<CrowdingInfoParams, "technical.Plugins.IPRValuesPlugin.CrowdingInfoStyle">();
}

bool IPRValuesPlugin::onSmilePluginEnable_()
{
    initDataFromConfig_();

    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
    {
        PluginsManager::activatePlugin( ipPlugin );

        // every contact while this dialog is open, over whatever else asks, the user's settings included; the flyout
        // the values are drawn by is the one Settings give for IPR Values
        ipPlugin->setForIprValues( true );

        contactLabelPositions_ = ipPlugin->getContactLabelPositions();

        // labels are not displayed in read-only mode in Viewer
#ifdef VIEWER_ONLY
        const auto& jawPair = DataModel::getActiveJawPair();
        if ( jawPair->isRevisionLocked() )
            ipPlugin->enable( false );
#endif
    }

    alveolarDiscrepancyCalculator_ = AlveolarDiscrepancyCalculator::getSharedCalculator();

    return true;
}

bool IPRValuesPlugin::onSmilePluginDisable_()
{
    stopEditing_();
    contactLabelPositions_.clear();

    alveolarDiscrepancyCalculator_.reset();
    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
    {
        ipPlugin->setForIprValues( false );
#ifdef VIEWER_ONLY
        ipPlugin->enable( false );
#endif
    }
    return true;
}

void IPRValuesPlugin::preDraw_()
{
    if ( isReadOnly_() && !editingCanceled_ )
        editingCanceled_ = true;

    drawCrowdingInfo_();
    drawIPRWidgets_();
    stopEditingIfNeeded_(); // if clicked outside spinbox area of selected tooth
}

void IPRValuesPlugin::stopEditingIfNeeded_()
{
    if ( editingCanceled_ )
    {
        stopEditing_();
    }
}

void IPRValuesPlugin::drawCrowdingInfo_()
{
    alveolarDiscrepancyCalculator_->processQueuedChanges();

    std::map<JawType, std::string> cachedCrowdingStatuses;
    for ( const auto& [jaw, data] : alveolarDiscrepancyCalculator_->getCalculatedData() )
    {
        if ( !data.measured )
            continue;
        // 2 digits as in alveolar discrepancy plugin
        std::string statusWithValueStr = fmt::format( "{} {:.2f}", data.diagnosis, data.delta );
        cachedCrowdingStatuses.emplace( jaw, std::move( statusWithValueStr ) );
    }

    const auto& jawPair = DataModel::getActiveJawPair();

    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        for ( const auto& [jawType, classification] : cachedCrowdingStatuses )
        {
            if ( !Visibility::isJawVisible( jawPair, jawType, viewport.id ) )
            {
                continue;
            }

            if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
            {
                const MR::Vector3f occlusal =
                    ( jawType == JawType::Lower ? 1.f : -1.f ) * DataModel::getGlobalOcclusalDirection();
                const MR::Vector3f facial = DataModel::getGlobalFacialDirection();

                const float occlusalOffset = crowdingInfoParams_.occlusalOffset;
                const float facialOffset = crowdingInfoParams_.facialOffset;

                const MR::AffineXf3f worldXf = jawScan->worldXf();
                const MR::Mesh& jawScanMesh = *jawScan->meshPtr();
                MR::Vector3f position = worldXf( jawScanMesh.getBoundingBox().center() );
                position += occlusalOffset * occlusal + facialOffset * facial;

                const ImVec2 pos2d = ::transformToScreenCoords( viewport, position );

                // Now make endpoint on gingiva. Usually it is visible.
                // If not - do not draw line.
                std::optional<ImVec2> mayBeEndPoint2d;
                if ( auto gingiva = getGingiva( jawPair, jawType ) )
                {
                    if ( gingiva->meshPtr() && gingiva->globalVisibility( MR::ViewportMask( viewport.id ) ) )
                    {
                        const MR::Mesh& fakeGingivaMesh = *gingiva->meshPtr();
                        const MR::AffineXf3f gingivaWorldXf = gingiva->worldXf();

                        MR::Vector3f endPoint = position;
                        endPoint = gingivaWorldXf.inverse()( endPoint );
                        endPoint = fakeGingivaMesh.projectPoint( endPoint ).proj.point;
                        endPoint = gingivaWorldXf( endPoint );

                        mayBeEndPoint2d = ::transformToScreenCoords( viewport, endPoint );
                    }
                }

                HelpersUI::LimitImGuiToViewport limit( viewport );
                drawCrowdingInfoLabel_( jawType, pos2d, mayBeEndPoint2d, classification );
            }
        }
    }
}

void IPRValuesPlugin::drawCrowdingInfoLabel_(
    const JawType jawType, const ImVec2& pos2d, const std::optional<ImVec2>& matBeEndPoint2d,
    const std::string& classificationInfo )
{
    ImDrawList* list = ImGui::GetBackgroundDrawList();

    std::string s = jawType == JawType::Upper ? "Upper Jaw" : "Lower Jaw";
    s += ": ";
    s += classificationInfo;

    auto textSize = ImGui::CalcTextSize( s.c_str() );
    // const float menuScaling = MR::UI::scale();

    const float frameRounding = ImGui::GetStyle().FrameRounding;

    const ImVec2 rectMin = pos2d - ImVec2( frameRounding, frameRounding ) - 0.5f * textSize;
    const ImVec2 rectMax = pos2d + ImVec2( frameRounding, frameRounding ) + 0.5f * textSize;

    if ( matBeEndPoint2d.has_value() )
        list->AddLine( pos2d, matBeEndPoint2d.value(), MR::Color::gray().getUInt32() );

    const ImU32 frameBackground = ImGui::GetColorU32( ImGuiCol_FrameBg );
    list->AddRectFilled( rectMin, rectMax, frameBackground, frameRounding );

    ImVec2 textLeftTop = pos2d - 0.5f * textSize;

    list->AddText( textLeftTop, MR::Color::black().getUInt32(), s.c_str() );
}

bool IPRValuesPlugin::onMouseClick_( MR::MouseButton, int )
{
    // Stop IPR editing by clicking outside the spinbox area
    if ( selectedRect_.has_value() )
    {
        const ImVec2 rectMin = selectedRect_.value().first;
        const ImVec2 rectMax = selectedRect_.value().second;
        if ( !ImGui::IsMouseHoveringRect( rectMin, rectMax, false ) )
        {
            editingCanceled_ = true;
        }
    }

    return false;
}

bool IPRValuesPlugin::isReadOnly_() const
{
    if ( const auto animation = AnimationPlugin::instance(); animation->isAnimatingActive() )
    {
        return true;
    }
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( sConfigParams().doEditSingleIPR && jawPair->isRevisionLocked() )
    {
        return true;
    }
    return false;
}

void IPRValuesPlugin::drawIPRWidgets_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto toothType = DataModel::ExactToothType::Any;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto ids = sGetIdsToDrawWidgets( jawPair, jawType, toothType );
        for ( const auto id : ids )
        {
            drawIPRWidget_( id );
        }
    }
}

void IPRValuesPlugin::drawIPRWidget_( const DataModel::ToothPairId& toothPairId )
{
    const float menuScaling = MR::UI::scale();

    const auto jawPair = DataModel::getActiveJawPair();
    const auto currentStageIndex = AppUtils::getCurrentStage();
    const auto teethPresentedIds = DataModel::getTeethIdsPresented( jawPair, currentStageIndex );

    const ToothID nextToothId = toothPairId.nextToothId;
    const ToothID toothId = toothPairId.toothId;

    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        if ( !Visibility::isJawVisible( jawPair, toothPairId.toothId.jawType(), viewport.id ) )
        {
            continue;
        }

        if ( const auto& contact =
                 TeethContacts::CachedContactsCalculator::instanceRef().getContact( toothId, teethPresentedIds ) )
        {
            if ( !Visibility::isToothVisible( jawPair, toothId, viewport.id ) &&
                 !Visibility::isToothVisible( jawPair, nextToothId, viewport.id ) )
            {
                continue; // show only when at least one tooth from two neighbours is visible
            }

            std::pair<MR::Vector3f, MR::Vector3f> position;
            if ( contactLabelPositions_.index()[toothId] )
            {
                position = contactLabelPositions_[toothId];
            }

            const auto pos2d = ::transformToScreenCoords( viewport, position.first );
            const auto posContact = ::transformToScreenCoords( viewport, position.second );

            bool drawLeaderLine = false;
#ifdef VIEWER_ONLY
            // labels are not displayed in read-only mode in Viewer => place ipr contact on ip labels positions
            const float offset = jawPair->isRevisionLocked() ? 0.f : 40.f;
            // draw contact lines in read-only
            if ( jawPair->isRevisionLocked() )
                drawLeaderLine = true;
#else
            const float offset = 40.f; // above labels
#endif
            drawIPRValueInput_(
                jawPair, toothPairId, pos2d - menuScaling * ImVec2( 0.f, offset ), posContact, drawLeaderLine );
            drawDeleteButton_( jawPair, toothPairId, pos2d - menuScaling * ImVec2( style()->deleteButtonOffset() ) );
        }
    }
}

void IPRValuesPlugin::drawDeleteButton_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ToothPairId& toothPairId,
    const ImVec2& position )
{
    if ( isReadOnly_() )
    {
        return;
    }

    const float menuScaling = MR::UI::scale();

    // Where one value stands for the whole plan, the question is whether the pair has IPR at all - the
    // plate beside this button asks the same of totalStageIPR. A case made on the desktop keeps its IPR
    // on the stages it happens at, and nothing brings it to the first one until the value is edited, so
    // asking that stage alone left the button away from an IPR that is plainly there
    const bool singleIpr = sConfigParams().doEditSingleIPR;
    const bool hasIpr = singleIpr
        ? TeethIPRUtils::getFirstIPRValue( *jawPair, toothPairId ).has_value()
        : TeethIPRUtils::getIPRForStage(
              *jawPair, toothPairId, stageForContact_( toothPairId, sEditedIPRStage( sConfigParams() ) ) )
              .has_value();

    if ( hasIpr )
    {
        // the shared cross, kept rasterized by its size instead of read from its file on every frame
        const float h = std::round( 24 * menuScaling );
        const auto image = HelpersUI::getCrossTexture( { h, h } );
        if ( !image )
            return;
        ImVec2 imageSize( (float)image->getImageWidth(), (float)image->getImageHeight() );

        ImVec2 positionShift; // move delete button when tooth is selected and spinbox is drawn,
                              // since it is a little bit wider
        if ( selectedToothPairId_.has_value() && selectedToothPairId_.value() == toothPairId )
        {
            positionShift = menuScaling * ImVec2( style()->deleteButtonShiftForSelected() );
        }

        HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
        imageButtonParams.textureId = image->getImTextureId();
        imageButtonParams.imageSize = imageSize;
        imageButtonParams.hoverColor = style()->hoverColor().getUInt32();
        imageButtonParams.holdColor = style()->holdColor().getUInt32();
        if ( HelpersUI::Gui2D::drawImageButton( position + positionShift, imageButtonParams ) )
        {
            MR::AppendHistory<SI::HistoryActions::IPRChanged>();
            // and it takes away the one value it stands for, wherever the stages keep it
            if ( singleIpr )
                TeethIPRUtils::removeAllTeethIPR( *jawPair, toothPairId );
            else
                TeethIPRUtils::removeTeethIPR(
                    *jawPair, toothPairId, stageForContact_( toothPairId, sEditedIPRStage( sConfigParams() ) ) );
            stopEditing_();

            Logs::info(
                "IPR is removed between teeth {} and {}", toothPairId.toothId.fdi(), toothPairId.nextToothId.fdi() );
        }
    }
}

void IPRValuesPlugin::drawIPRValueInput_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ToothPairId& toothPairId,
    const ImVec2& position, const ImVec2& positionContact, const bool drawLeaderLine )
{
    const float menuScaling = MR::UI::scale();
    const auto params = sConfigParams(); // once: this is drawn for every contact on every frame

    const int iprStage = stageForContact_( toothPairId, sEditedIPRStage( params ) );
    const auto mayBeIPR = TeethIPRUtils::getIPRForStage( *jawPair, toothPairId, iprStage );

    const bool hasIpr = mayBeIPR.has_value();

    std::optional<int> totalIPRStage;
    if ( !params.doEditSingleIPR )
    {
        totalIPRStage = stageForContact_( toothPairId, AppUtils::getCurrentStage() );
    }

    auto maybeTotalIpr = TeethContacts::totalStageIPR( *jawPair, toothPairId, totalIPRStage );
    const float totalIPR = maybeTotalIpr.value_or( 0.f );

    ImDrawList* list = ImGui::GetBackgroundDrawList();
    if ( hasIpr && selectedToothPairId_ == toothPairId )
    {
        if ( drawLeaderLine )
            sDrawIPContactLine( position, positionContact );

        const DataModel::TeethIPR& teethIPR = mayBeIPR.value();
        // draw spin box
        // draw rectangle
        float frameRounding = ImGui::GetStyle().FrameRounding;
        const ImU32 frameBackground = ImGui::GetColorU32( ImGuiCol_FrameBg );

        // and change style
        HelpersUI::WithStyle localStyle( "IPLabel_IPR_Transparent" );

        if ( !params.doEditSingleIPR )
        {
            // Total IPR up to this stage
            ImVec2 iprTotalSize;
            ImVec2 iprTotalOffset;
            std::string iprTotalStr;

            std::string iprTotalNumStr = std::format( "{:.1f}", totalIPR ); // ipr value is always positive
            if ( totalIPR < 1.f )
            {
                iprTotalNumStr = iprTotalNumStr.substr( 1 ); // remove leading 0 if sum is less than 1
            }
            iprTotalStr = std::format( " | {} ", iprTotalNumStr );

            iprTotalSize = ImGui::CalcTextSize( iprTotalStr.c_str() );
            iprTotalOffset = { iprTotalSize.x, 0.f };

            const ImVec2 rectMin = position - ImVec2( style()->valueBoxHalfSize() * menuScaling );
            const ImVec2 rectMax = position + ImVec2( style()->valueBoxHalfSize() * menuScaling ) + iprTotalOffset;

            selectedRect_ = std::make_pair( rectMin, rectMax ); // remember rectangle area to manage mouse clicks
            list->AddRectFilled( rectMin, rectMax, frameBackground, frameRounding );

            list->AddText(
                ImVec2{
                    rectMax.x - iprTotalSize.x - 1,
                    position.y - 0.5f * iprTotalSize.y + menuScaling * style()->textOffset().y },
                MR::Color::black().getUInt32(), iprTotalStr.c_str() );
        }
        else
        {
            const ImVec2 rectMin = position - ImVec2( style()->valueBoxHalfSize() * menuScaling );
            const ImVec2 rectMax = position + ImVec2( style()->valueBoxHalfSize() * menuScaling );

            selectedRect_ = std::make_pair( rectMin, rectMax ); // remember rectangle area to manage mouse clicks
            list->AddRectFilled( rectMin, rectMax, frameBackground, frameRounding );
        }

        // draw "-"
        {
            const std::filesystem::path path = ImGuiHelpers::getSvgFileByNameFromResource( "IPR_decrement.svg" );

            size_t h = (size_t)std::round( 24 * menuScaling );
            auto image = ImGuiHelpers::loadSVG( path, h, h );
            ImVec2 imageSize( (float)image->getImageWidth(), (float)image->getImageHeight() );
            std::string uniqueSuffix = "##_IPR_value_input_decrement" + std::to_string( toothPairId.toothId.fdi() ) +
                std::to_string( toothPairId.nextToothId.fdi() );

            HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
            imageButtonParams.textureId = image->getImTextureId();
            imageButtonParams.imageSize = imageSize;
            imageButtonParams.alignment = ImVec2( 1.5f, 0.5f );
            imageButtonParams.hoverColor = style()->hoverColor().getUInt32();
            imageButtonParams.holdColor = style()->holdColor().getUInt32();
            if ( HelpersUI::Gui2D::drawImageButton( position, imageButtonParams ) )
            {
                const float newValue = teethIPR.iprValue - params.incrementStep;
                if ( newValue >= params.minIprValue - 0.001f )
                {
                    MR::AppendHistory<SI::HistoryActions::IPRChanged>();
                    TeethIPRUtils::setTeethIPR( newValue, *jawPair, toothPairId, teethIPR.stageNumber );

                    Logs::info(
                        "IPR value between teeth {} and {} is set to {}", toothPairId.toothId.fdi(),
                        toothPairId.nextToothId.fdi(), newValue );
                }
            }
        }

        // draw edited value
        {
            drawIPRValueText_( *list, position, teethIPR.iprValue, MR::Color::black() );
        }

        // draw "+"
        {
            const std::filesystem::path path = ImGuiHelpers::getSvgFileByNameFromResource( "IPR_increment.svg" );

            size_t h = (size_t)std::round( 24 * menuScaling );
            auto image = ImGuiHelpers::loadSVG( path, h, h );
            ImVec2 imageSize( (float)image->getImageWidth(), (float)image->getImageHeight() );
            std::string uniqueSuffix = "##_IPR_value_input_increment" + std::to_string( toothPairId.toothId.fdi() ) +
                std::to_string( toothPairId.nextToothId.fdi() );

            HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
            imageButtonParams.textureId = image->getImTextureId();
            imageButtonParams.imageSize = imageSize;
            imageButtonParams.alignment = ImVec2( -0.5f, 0.5f );
            imageButtonParams.hoverColor = style()->hoverColor().getUInt32();
            imageButtonParams.holdColor = style()->holdColor().getUInt32();
            if ( HelpersUI::Gui2D::drawImageButton( position, imageButtonParams ) )
            {
                const float newValue = teethIPR.iprValue + params.incrementStep;
                if ( newValue <= params.maxIprValue + 0.001f )
                {
                    MR::AppendHistory<SI::HistoryActions::IPRChanged>();
                    TeethIPRUtils::setTeethIPR( newValue, *jawPair, toothPairId, teethIPR.stageNumber );

                    Logs::info(
                        "IPR value between teeth {} and {} is set to {}", toothPairId.toothId.fdi(),
                        toothPairId.nextToothId.fdi(), newValue );
                }
            }
        }
    }
    else
    {
        const bool isEditable = !isReadOnly_();
        const bool iprExists = totalIPR > 0.f;

        if ( isEditable || iprExists )
        {
            if ( drawLeaderLine )
                sDrawIPContactLine( position, positionContact );

            // draw IPR icon and value if it exists
            const std::filesystem::path file =
                ImGuiHelpers::getSvgFileByNameFromResource( iprExists ? "IPR_change.svg" : "IPR_add.svg" );

            size_t h = (size_t)std::round( 36 * menuScaling );
            auto image = ImGuiHelpers::loadSVG( file, h, h );
            ImVec2 imageSize( (float)image->getImageWidth(), (float)image->getImageHeight() );
            std::string uniqueSuffix = "##_IPR_value_input_" + std::to_string( toothPairId.toothId.fdi() ) +
                std::to_string( toothPairId.nextToothId.fdi() );

            HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
            imageButtonParams.textureId = image->getImTextureId();
            imageButtonParams.imageSize = imageSize;
            const unsigned int noColor = MR::Color::white().getUInt32();
            imageButtonParams.hoverColor = isEditable ? style()->hoverColor().getUInt32() : noColor;
            imageButtonParams.holdColor = isEditable ? style()->holdColor().getUInt32() : noColor;

            if ( HelpersUI::Gui2D::drawImageButton( position, imageButtonParams ) )
            {
                if ( isEditable )
                {
                    MR::AppendHistory<SI::HistoryActions::IPRChanged>();

                    const int currentStage = AppUtils::getCurrentStage();
                    const bool isFinalStage =
                        currentStage != 0 && currentStage == DataModel::StageController::instance().getFinal().index;
                    const int stageToApply = stageForContact_( toothPairId, sEditedIPRStage( params ) );
                    if ( params.doEditSingleIPR )
                        TeethIPRUtils::mergeTeethIPR( *jawPair, toothPairId, params.maxIprValue );

                    const auto mayBeIPRForStage = TeethIPRUtils::getIPRForStage( *jawPair, toothPairId, stageToApply );

                    if ( !mayBeIPRForStage.has_value() ||
                         ( mayBeIPRForStage.has_value() && mayBeIPRForStage.value().iprValue < 0.05f ) )
                    {
                        // No IPR on given stage or before - add minimal
                        TeethIPRUtils::setTeethIPR( 0.1f, *jawPair, toothPairId, stageToApply );
                        Logs::info(
                            "IPR value 0.1 is assigned between teeth {} and {}", toothPairId.toothId.fdi(),
                            toothPairId.nextToothId.fdi() );
                        if ( !params.doEditSingleIPR && isFinalStage )
                            sNotifyIPRAddedOnInitialStage( currentStage );
                    }

                    selectedToothPairId_ = toothPairId;
                    editingCanceled_ = false; // no need to cancel when we select another IPR to edit
                }
            }

            if ( iprExists )
            {
                drawIPRValueText_( *ImGui::GetBackgroundDrawList(), position, totalIPR, MR::Color::black() );
            }
        }
    }
}

void IPRValuesPlugin::drawIPRValueText_(
    ImDrawList& drawlist, const ImVec2& position, const float iprValue, const MR::Color& textColor )
{
    const float menuScaling = MR::UI::scale();

    std::string textValue = std::format( "{:.1f}", iprValue ); // ipr value is always positive
    if ( iprValue < 1.f )
    {
        textValue = textValue.substr( 1 ); // remove leading 0
    }

    // the style pushes the font the text is drawn with, so it has to be applied before measuring
    HelpersUI::WithStyle localStyle( "IPLabel_IPR_Transparent" );

    // ImGuiMeasurementIndicators::Text measures in its own (monospace) font, not in the one AddText draws with
    const ImVec2 textSize = ImGui::CalcTextSize( textValue.c_str() );
    const ImVec2 textPos = MR::ImGuiMath::round( position - textSize / 2.f + menuScaling * style()->textOffset() );

    drawlist.AddText( textPos, textColor.getUInt32(), textValue.c_str() );
}

int IPRValuesPlugin::stageForContact_( const DataModel::ToothPairId& toothPairId, int currentStage ) const
{
    return std::min( currentStage, DataModel::lastStageOf( toothPairId.toothId.jawType() ) );
}

void IPRValuesPlugin::stopEditing_()
{
    selectedToothPairId_ = std::nullopt;
    selectedRect_ = std::nullopt;
    editingCanceled_ = false;
}

MR_REGISTER_RIBBON_ITEM( IPRValuesPlugin )
