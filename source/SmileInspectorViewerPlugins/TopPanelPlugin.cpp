#include "TopPanelPlugin.h"

#include "EditModePlugin.h"
#include "RevisionStatus.h"

#include "SmileInspectorCommonPlugins/CaseInfoPlugin.h"
#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/CommentsPlugin.h"
#include "SmileInspectorCommonPlugins/IButtonsWidget.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RevisionsPlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"
#include "DataModelUtils/RevisionsUtils.h"

#include "Utils/GeneralMacros.h"

#include "MRMesh/MRSystem.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRStatePlugin.h"

namespace
{

TopPanelPlugin* sInstance{ nullptr };

// get plugin if it is registered as ribbon item
std::optional<MR::MenuItemInfo> sGetMenuItemInfo( const MR::RibbonMenuItem* plugin )
{
    if ( plugin )
    {
        const auto& items = MR::RibbonSchemaHolder::schema().items;
        auto it = items.find( plugin->name() );
        if ( it != items.end() )
            return it->second;
    }
    return {};
};

bool sIsEditWidgetAllowed()
{
    return EditModePlugin::instance() && !ImGuiHelpers::isMobileBrowser();
}

// The patient sees exactly what the doctor signed off, so only an approved setup can be shared.
std::string sShareSetupDisableReason()
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( const auto jawPair = DataModel::getActiveJawPair() )
    {
        if ( const auto check = DataModel::checkRevisonReadyToExportToViewer( jawPair ); !check )
            return check.error();

        if ( jawPair->getRevisionStatus() != DataModel::RevisionStatus::Approved )
            return s_tr( "Approve this setup to share with the patient" );
    }

    return {};
}

// The caption a ribbon item shows: its own caption when the schema sets one, the registration name
// otherwise. Needed outside the button too, to size it by the text.
std::string sMenuItemCaption( const std::optional<MR::MenuItemInfo>& info )
{
    if ( !info )
        return {};

    const std::string& caption = info->caption.empty() ? info->item->name() : info->caption;
    return s_tr( caption.c_str() );
}

// A caption translated into another language may not fit the width the config gives: grow the button to
// its content, never below the configured value. Takes a translated caption, unscaled px in and out.
float sButtonWidthForCaption( const float configWidth, const char* caption, const SI::UI::ButtonType type )
{
    // Measured under the style of the button itself: the panel style carries a smaller font, measuring
    // under it gives a width the caption does not fit into.
    HelpersUI::WithStyle styleGuard( SI::UI::getStyleButton( type ) );

    const float scale = MR::UI::scale();
    const float iconWithSpacing = 16.f + ImGui::GetStyle().ItemInnerSpacing.x / scale;
    constexpr float cSidePadding = 8.f;

    const float contentWidth = ImGui::CalcTextSize( caption ).x / scale + iconWithSpacing + 2.f * cSidePadding;
    return std::max( configWidth, contentWidth );
}

// What the panel passes to MR::DrawButtonParams::iconSize for its ribbon-type buttons
constexpr float cToolbarIconSize = 12.f;
// The cross of the buttons that turn something down: Reject of the revision, Undo changes of the edit
constexpr char cDenyIcon[] = "deny.svg";

struct TopPanelParams
{
    float spacing = 9.f;
    ImVec2 pos = { 12.f, 20.f };
    float height = 32.f;
    float buttonWidthWithoutText = 40.f;
    float revisionButtonWidth = 185.f;
    float approveButtonWidth = 95.f;
    float rejectButtonWidth = 81.f;
    float editButtonWidth = 68.f;
    float undoChangesButtonWidth = 127.f;
    float indentBetweenGroupButtons = 24.f;
    // the mark: whether it is drawn, how wide it is, and the column of the left menu it is centred in
    bool drawLogo = true;
    float logoWidth = 32.f;
    float logoColumnWidth = 52.f;
    // what is drawn: the whole panel but the mark, and each button; undo and redo go as a pair
    bool drawPanel = true;
    bool drawRevisionButton = true;
    bool drawApproveButton = true;
    bool drawRejectButton = true;
    bool drawEditButton = true;
    bool drawUndoRedo = true;
    bool drawUndoAllChanges = true;
    bool drawCommentsButton = true;
    bool drawCaseInfoButton = true;
    bool drawOpenCasePortalButton = true;
    bool drawShareSetupButton = true;
    bool drawEditPanelRight = true;
    bool singleLineInCompactMode = true;
    MLHELPERS_REFLECTED( (spacing) (pos) (height) (buttonWidthWithoutText) (revisionButtonWidth) (approveButtonWidth) (rejectButtonWidth) (editButtonWidth) (undoChangesButtonWidth) (indentBetweenGroupButtons) (drawLogo) (logoWidth) (logoColumnWidth) (drawPanel) (drawRevisionButton) (drawApproveButton) (drawRejectButton) (drawEditButton) (drawUndoRedo) (drawUndoAllChanges) (drawCommentsButton) (drawCaseInfoButton) (drawOpenCasePortalButton) (drawShareSetupButton) (drawEditPanelRight) (singleLineInCompactMode))
};

const TopPanelParams& getParams()
{
    return MLHelpers::getConfig<TopPanelParams, "technical.Plugins.TopPanel">();
}

// How wide the mark is drawn, or nothing when there is none: an account may leave it out, and it is
// never wider than the column it is centred in, whatever the config asks for.
float sMarkWidth( const TopPanelParams& params )
{
    if ( !params.drawLogo || !SI::UI::hasLogo() )
        return 0.f;
    return std::min( params.logoWidth, params.logoColumnWidth );
}

// The offset of the left menu itself: the mark stands in its column and moves with it
float sLeftMenuMargin()
{
    return MLHelpers::getConfig<ButtonsWidgetParams, "technical.ViewsWidgetParams">().positionOffset.x;
}

// Where the column of the mark stands, with the mark centred in it
float sMarkLeft( const TopPanelParams& params )
{
    return sLeftMenuMargin() + ( params.logoColumnWidth - sMarkWidth( params ) ) * 0.5f;
}

// The left edge the groups start from, unscaled as everything here: the column of the mark and its
// margin twice, unless the config already begins the panel further out - a client's does, at a hundred.
float sPanelLeft( const TopPanelParams& params )
{
    if ( sMarkWidth( params ) <= 0.f )
        return params.pos.x;
    const float margin = sLeftMenuMargin();
    return std::max( params.pos.x, margin + params.logoColumnWidth + margin );
}

// In a window of its own: the mark is no button, and the groups beside it are tables of buttons. The
// style of the panel is pushed by the caller, so this window is transparent as they are.
void sDrawLogoWindow( const TopPanelParams& params )
{
    const float width = sMarkWidth( params );
    if ( width <= 0.f )
        return;

    const float scale = MR::UI::scale();
    const ImVec2 box{ std::round( width * scale ), std::round( params.height * scale ) };
    MR::ImGuiMV::SetNextWindowPosMainViewport(
        { std::round( sMarkLeft( params ) * scale ), std::round( params.pos.y * scale ) }, ImGuiCond_Always );
    ImGui::SetNextWindowSize( box );

    ImGui::Begin(
        "##TopPanelLogo", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoInputs );
    SI::UI::logoImage( box );
    ImGui::End();
}

class IButton
{
public:
    IButton(
        const std::string& name, const ImVec2& size, const std::string& permissionName, std::function<void()> callback )
      : name_( name ), size_( size ), permissionName_( permissionName ), callback_( callback )
    {}
    virtual ~IButton() = default;

    virtual void draw() const = 0;
    virtual const ImVec2 getSize() const { return size_; };
    void setCompact( bool compact ) { compact_ = compact; }
    void setCollapsed( bool collapsed ) { collapsed_ = collapsed; }
    bool isCollapsed() const { return collapsed_; }
protected:
    std::string name_;
    const ImVec2 size_;
    const std::string permissionName_;
    std::function<void()> callback_ = nullptr;
    bool compact_ = false;
    bool collapsed_ = false;
};

class ButtonRevision : public IButton
{
public:
    ButtonRevision( const ImVec2& size ) : IButton( {}, size, {}, nullptr )
    {
        callback_ = []()
        {
            if ( const auto plugin = RevisionsPlugin::instance() )
            {
                if ( !plugin->isActive() )
                {
                    PluginsManager::activatePlugin( plugin );
                }
                else
                    plugin->enable( false );
            }
        };
    }
    virtual ~ButtonRevision() = default;

    virtual void draw() const override
    {
        const auto scale = MR::UI::scale();
        const ImVec2 itemSize = { std::round( size_.x * scale ), std::round( size_.y * scale ) };

        // The child is what paints the plate here, and the plate of this one is white
        ImGui::PushStyleColor( ImGuiCol_FrameBg, MR::Color::white().getUInt32() );
        ImGui::BeginChild(
            "##childGroup1_revision1", itemSize, ImGuiChildFlags_FrameStyle, ImGuiWindowFlags_NoDecoration );
        ImGui::PopStyleColor();

        const auto pos = ImGui::GetCursorScreenPos();
        if ( RevisionsPlugin::instance()->drawActiveRevisionButton( size_ ) )
        {
            if ( callback_ )
                callback_();
        }
        RevisionsPlugin::instance()->setDialogWindowPos(
            ImVec2{ pos.x, pos.y + ( size_.y + getParams().spacing ) * scale } );

        ImGui::EndChild();
    }
};

class IWidget
{
public:
    IWidget( const std::string& name, const ImVec2& initPos, const float spacing )
      : name_( name ), initPos_( initPos ), spacing_( spacing )
    {}
    void setPos( const ImVec2& pos ) { initPos_ = pos; }
    const ImVec2& getPos() const { return initPos_; }
    float getHeight() const;
    float getWidth() const;
    void addButton( std::shared_ptr<IButton> button ) { buttons_.push_back( button ); }

    void draw();
protected:
    const std::string name_;
    ImVec2 initPos_;
    const float spacing_;
    std::vector<std::shared_ptr<IButton>> buttons_;
private:
    int getCountNotCollapsedButtons_();
};

float IWidget::getHeight() const
{
    if ( buttons_.empty() )
        return 0.f;
    return buttons_[0]->getSize().y;
}

float IWidget::getWidth() const
{
    if ( buttons_.empty() )
        return 0.f;

    float width = 0.f;
    int countButtons = 0;
    for ( const auto& button : buttons_ )
    {
        if ( !button->isCollapsed() )
        {
            width += button->getSize().x;
            ++countButtons;
        }
    }
    if ( countButtons > 1 )
        width += ( countButtons - 1 ) * spacing_;
    return width;
}

int IWidget::getCountNotCollapsedButtons_()
{
    int countButtons = 0;
    for ( const auto& button : buttons_ )
    {
        if ( !button->isCollapsed() )
            ++countButtons;
    }
    return countButtons;
}

void IWidget::draw()
{
    const auto scale = MR::UI::scale();

    // Everything here is snapped to whole pixels and the window is measured exactly as the table below
    // lays the row out: on a fractional edge the 1px border of the last button falls outside and is
    // clipped away, and a window rounded on its own would be short of that very pixel.
    const float cellPadding = std::round( 0.5f * spacing_ * scale );
    float rowWidth = 0.f;
    int countButtons = 0;
    for ( const auto& button : buttons_ )
    {
        if ( button->isCollapsed() )
            continue;

        rowWidth += std::round( button->getSize().x * scale );
        ++countButtons;
    }
    // Every button switched off by the config, or collapsed: a table of no columns is an ImGui assert
    if ( countButtons == 0 )
        return;
    if ( countButtons > 1 )
        rowWidth += ( countButtons - 1 ) * 2.f * cellPadding;

    // unscaled size
    const auto mainWidth = ImGui::GetMainViewport()->Size.x / scale;

    const auto posX = initPos_.x < 0.f ? mainWidth + initPos_.x - rowWidth / scale : initPos_.x;

    MR::ImGuiMV::SetNextWindowPosMainViewport(
        { std::round( posX * scale ), std::round( initPos_.y * scale ) }, ImGuiCond_Always );
    ImGui::SetNextWindowSize( { rowWidth, std::round( getHeight() * scale ) } );

    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { cellPadding, 0.f } );

    ImGui::Begin(
        name_.c_str(), nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse );

    MR::UI::TestEngine::pushTree( "TopPanelPlugin" + name_ );

    const std::string tableName = name_ + "_table";

    // NoPadOuterX: the cell padding above is the gap between the buttons, and getWidth counts it only
    // between them. Kept on the outer edges too, the row would not fit the window and clip the last one.
    if ( ImGui::BeginTable(
             tableName.c_str(), getCountNotCollapsedButtons_(),
             ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) )
    {
        for ( const auto& button : buttons_ )
        {
            if ( button->isCollapsed() )
                continue;

            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, std::round( button->getSize().x * scale ) );
        }
        ImGui::TableNextRow();
        for ( const auto& button : buttons_ )
        {
            if ( button->isCollapsed() )
                continue;

            ImGui::TableNextColumn();
            button->draw();
        }
        ImGui::EndTable();
    }

    MR::UI::TestEngine::popTree();

    ImGui::End();

    ImGui::PopStyleVar();
}

} // namespace

class ButtonStandard : public IButton
{
public:
    ButtonStandard(
        const std::string& name, const SI::UI::ButtonType type, const std::string& iconName, const ImVec2& size,
        const std::string& permissionName, std::function<void()> callback,
        std::function<std::string()> callbackDisableReason = nullptr, const std::string& tooltip = {} )
      : IButton( name, size, permissionName, callback ), type_( type ), iconName_( iconName ),
        callbackDisableReason_( callbackDisableReason )
    {
        name_ = s_tr( name_.c_str() );
        // Not s_tr on an empty string: gettext answers an empty msgid with the catalog header.
        if ( !tooltip.empty() )
            tooltip_ = s_tr( tooltip.c_str() );
    }
    virtual ~ButtonStandard() = default;

    virtual void draw() const override
    {
        const auto disableReason = callbackDisableReason_ ? callbackDisableReason_() : std::string{};
        drawImpl_( disableReason );
    }
    virtual const ImVec2 getSize() const override
    {
        if ( compact_ )
            return { size_.y, size_.y };

        // Measured here and not at construction: the widgets are built from init() as well, outside an
        // ImGui frame, where there is no font yet and any caption measures as nothing
        if ( hideCaption_ || name_.empty() || name_.starts_with( "##" ) )
            return size_;

        return { sButtonWidthForCaption( size_.x, name_.c_str(), type_ ), size_.y };
    }
protected:
    // @p selected is a button that is on - a plugin already open - as opposed to one held by the mouse
    void drawImpl_( const std::string& disableReason, const bool selected = false ) const
    {
        const auto scale = MR::UI::scale();

        const ImVec2 itemSize = { std::round( getSize().x * scale ), std::round( getSize().y * scale ) };

        auto guiName = name_;
        if ( compact_ || hideCaption_ )
            guiName = "##" + name_;
        if ( !permissionName_.empty() )
            guiName += fmt::format( "[permission_{}]", permissionName_ );

        const char* tooltip = tooltip_.empty() ? nullptr : tooltip_.c_str();

        bool pressed = false;
        if ( iconName_.empty() )
        {
            pressed =
                SI::UI::button( type_, guiName.c_str(), { itemSize.x, itemSize.y }, tooltip, disableReason.c_str() );
        }
        else
        {
            assert( iconName_.ends_with( ".svg" ) );
            // A ribbon button keeps the icon size the ribbon itself would give it: the drawer
            // rasterizes round( 32 * iconSize / cBigIconSize * scale ) out of cToolbarIconSize.
            const float iconSide = type_ == SI::UI::ButtonType::Ribbon
                ? std::round( 32.f * cToolbarIconSize / MR::cBigIconSize * scale )
                : 16.f * scale;
            // svg takes icon size already scaled
            pressed = SI::UI::buttonIconicSvg(
                type_, iconName_, { iconSide, iconSide }, guiName.c_str(), { itemSize.x, itemSize.y }, tooltip,
                disableReason.c_str(), ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, selected );
        }

        if ( pressed && callback_ )
            callback_();
    }
protected:
    const SI::UI::ButtonType type_;
    const std::string iconName_;
    std::string tooltip_;
    bool hideCaption_ = false; // icon-only button: the name stays as the id and the test-engine label
    std::function<std::string()> callbackDisableReason_ = nullptr;
};

class ButtonRibbon : public ButtonStandard
{
public:
    ButtonRibbon(
        const MR::RibbonMenuItem* plugin, const SI::UI::ButtonType type, const std::string& iconName,
        const ImVec2& size, const std::string& permissionName, std::function<void()> callbackBeforeActivate = nullptr,
        const bool hideCaption = false )
      : ButtonStandard( {}, type, iconName, size, permissionName, nullptr )
    {
        hideCaption_ = hideCaption;
        menuItemInfo_ = sGetMenuItemInfo( plugin );
        if ( menuItemInfo_ )
        {
            name_ = sMenuItemCaption( menuItemInfo_ );
            // Same tooltip as in the ribbon: it comes from items.json, hence its own locale domain.
            tooltip_ = MR::Locale::translate( menuItemInfo_->tooltip.c_str(), menuItemInfo_->localeDomainId );
            callback_ = [callbackBeforeActivate, item = menuItemInfo_->item]()
            {
                // An item that is no plugin (Undo, Redo) has no state to enter: it acts, as in the ribbon
                if ( item->isActive() || !dynamic_cast<const MR::StateBasePlugin*>( item.get() ) )
                    item->action();
                else
                {
                    if ( callbackBeforeActivate )
                        callbackBeforeActivate();

                    PluginsManager::activatePlugin( item.get() );
                }
            };
        }
    }
    virtual ~ButtonRibbon() = default;

    virtual void draw() const override
    {
        if ( collapsed_ )
            return;
        // The ribbon shows the reason as the item returns it, in English: translate it here instead.
        std::string disableReason = menuItemInfo_ ? menuItemInfo_->item->isAvailable( {} ) : "No plugin found";
        if ( !disableReason.empty() )
            disableReason = s_tr( disableReason.c_str() );
        const bool selected = menuItemInfo_ && menuItemInfo_->item->isActive();
        ButtonStandard::drawImpl_( disableReason, selected );
    }
private:
    std::optional<MR::MenuItemInfo> menuItemInfo_;
};

class TopPanelWidget : public IWidget
{
public:
    TopPanelWidget( const std::string& name, const ImVec2& initPos, const float spacing )
      : IWidget( name, initPos, spacing )
    {}
    void setCompact( bool compact )
    {
        for ( auto& b : buttons_ )
        {
            b->setCompact( compact );
        }
    }
};

TopPanelPlugin::TopPanelPlugin()
{
    sInstance = this;
}

TopPanelPlugin::~TopPanelPlugin() noexcept
{
    sInstance = nullptr;
}

TopPanelPlugin* TopPanelPlugin::instance()
{
    return sInstance;
}

void TopPanelPlugin::reinitRevisionWidget_()
{
    const auto& params = getParams();
    const float spacing = params.spacing;
    const ImVec2 pos = params.pos;
    const float height = params.height;

    revisionsWidget_ =
        std::make_unique<TopPanelWidget>( "##RevisionsWidget", ImVec2{ sPanelLeft( params ), pos.y }, spacing );
    if ( params.drawRevisionButton )
        revisionsWidget_->addButton( std::make_shared<ButtonRevision>( ImVec2{ params.revisionButtonWidth, height } ) );

    if ( params.drawApproveButton )
    {
        const auto approvePressed = []()
        {
            Logs::info( "Pressed {}", "Approve" );
            RevisionStatus::approve( DataModel::getActiveJawPair() );
        };
        const auto approveDisableReason = []() -> std::string
        {
            if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
                return checkCaseOpened.error();

            if ( DataModel::isRevisionCanBeUnlocked( DataModel::getActiveJawPair() ) )
                return s_tr( "Unable to approve editable setup" );

            if ( DataModel::getActiveJawPair()->getRevisionStatus() == DataModel::RevisionStatus::Approved )
                return s_tr( "Setup was already approved" );

            return {};
        };

        revisionsWidget_->addButton(
            std::make_shared<ButtonStandard>(
                _t( "Approve" ), SI::UI::ButtonType::Main, "approve.svg", ImVec2{ params.approveButtonWidth, height },
                "viewer_allow_approve", approvePressed, approveDisableReason ) );
    }

    if ( params.drawRejectButton )
    {
        const auto rejectPressed = []()
        {
            Logs::info( "Pressed {}", "Reject" );
            RevisionStatus::reject( DataModel::getActiveJawPair() );
        };
        const auto rejectDisableReason = []() -> std::string
        {
            if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
                return checkCaseOpened.error();

            //                if ( DataModel::isRevisionCanBeUnlocked( DataModel::getActiveJawPair() ) )
            //                    return "Unable to approve editable setup";

            if ( DataModel::getActiveJawPair()->getRevisionStatus() == DataModel::RevisionStatus::Rejected )
                return s_tr( "Setup was already rejected" );

            return {};
        };

        revisionsWidget_->addButton(
            std::make_shared<ButtonStandard>(
                _t( "Reject" ), SI::UI::ButtonType::Destructive, cDenyIcon, ImVec2{ params.rejectButtonWidth, height },
                "viewer_allow_reject", rejectPressed, rejectDisableReason ) );
    }

    if ( params.drawEditButton && sIsEditWidgetAllowed() )
    {
        const auto callbackBeforeActivate = []()
        {
            const auto& jawPair = DataModel::getActiveJawPair();
            if ( !jawPair )
                return;

            // make copy and switch to cloned revision
            if ( !DataModel::isRevisionCanBeUnlocked( jawPair ) )
            {
                const auto cloned = DataModel::cloneRevisionByParentUid( jawPair->getUid() );
                if ( !cloned )
                    Logs::error( "Edit: cloning the revision failed: {}", cloned.error() );
                else
                    PluginsManager::openSetup( DataModel::getJawPairIndex( *cloned ) );
            }
        };

        revisionsWidget_->addButton(
            std::make_shared<ButtonRibbon>(
                EditModePlugin::instance(), SI::UI::ButtonType::Option, "edit.svg",
                ImVec2{ params.editButtonWidth, height }, "viewer_allow_edit", callbackBeforeActivate ) );
    }
}

void TopPanelPlugin::reinitInfoWidget_()
{
    const auto& params = getParams();
    const float spacing = params.spacing;
    const ImVec2 pos = params.pos;
    const float height = params.height;
    const float width = params.buttonWidthWithoutText;
    const float indent = params.indentBetweenGroupButtons;

    infoWidget_ = std::make_unique<TopPanelWidget>(
        "##InfoWidget", ImVec2{ sPanelLeft( params ) + revisionsWidget_->getWidth() + indent, pos.y }, spacing );
    // Kept apart to be collapsed in the compact mode; one the config switched off is not there to collapse
    portalButton_.reset();

    // Icon-only: the caption of the ribbon item would not fit a button this narrow
    if ( params.drawCommentsButton )
        infoWidget_->addButton(
            std::make_shared<ButtonRibbon>(
                CommentsPlugin::instance(), SI::UI::ButtonType::Ribbon, "comment.svg", ImVec2{ width, height },
                std::string{}, nullptr, true ) );
    if ( params.drawCaseInfoButton )
        infoWidget_->addButton(
            std::make_shared<ButtonRibbon>(
                CaseInfoPlugin::instance(), SI::UI::ButtonType::Ribbon, "assignment.svg", ImVec2{ width, height },
                std::string{}, nullptr, true ) );
    if ( params.drawOpenCasePortalButton )
    {
        portalButton_ = std::make_shared<ButtonStandard>(
            "##link", SI::UI::ButtonType::Secondary, "open_portal.svg", ImVec2{ width, height }, std::string{},
            []() { MR::OpenLink( CaseManagement::casePortalUrl().c_str() ); }, nullptr,
            CaseManagement::casePortalTooltip() );
        infoWidget_->addButton( portalButton_ );
    }

    if ( params.drawShareSetupButton )
        infoWidget_->addButton(
            std::make_shared<ButtonStandard>(
                "##share_setup", SI::UI::ButtonType::Secondary, "share.svg", ImVec2{ width, height }, std::string{},
                [this]() { createLinkToPatientViewer_(); }, sShareSetupDisableReason,
                _t( "Share current setup with the patient" ) ) );
}

void TopPanelPlugin::createLinkToPatientViewer_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    uploadedPreview_ = {};
    showLinkToViewerDialog_ = false;

    const auto callbackSuccess = [this]( const WebServices::PatientService::UploadedPreview& uploaded )
    {
        uploadedPreview_ = uploaded;
        showLinkToViewerDialog_ = true;
    };

    const auto callbackError = [this]( const std::string& error )
    {
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Error,
            .name = s_tr( "Export Setup Error!" ),
            .texts = { translateError( error ) },
        } );

        showLinkToViewerDialog_ = false;
    };

    CaseManagement::savePreviewPatientWithProgress( jawPair->getUid(), callbackSuccess, callbackError );
}

void TopPanelPlugin::reinitEditWidget_()
{
    if ( !sIsEditWidgetAllowed() )
        return;

    const auto& params = getParams();
    const float spacing = params.spacing;
    const ImVec2 pos = params.pos;
    const float height = params.height;
    const float width = params.buttonWidthWithoutText;

    auto redo = MR::RibbonSchemaHolder::schema().items.find( "Redo" );
    auto undo = MR::RibbonSchemaHolder::schema().items.find( "Undo" );
    const auto posX = -pos.x; // render on right side
    editWidget_ = std::make_unique<TopPanelWidget>( "##EditWidget", ImVec2{ posX, pos.y }, spacing );
    if ( params.drawUndoRedo )
    {
        editWidget_->addButton(
            std::make_shared<ButtonRibbon>(
                undo->second.item.get(), SI::UI::ButtonType::Ribbon, "undo.svg", ImVec2{ width, height }, std::string{},
                nullptr, true ) );
        editWidget_->addButton(
            std::make_shared<ButtonRibbon>(
                redo->second.item.get(), SI::UI::ButtonType::Ribbon, "redo.svg", ImVec2{ width, height }, std::string{},
                nullptr, true ) );
    }
    if ( params.drawUndoAllChanges )
        editWidget_->addButton(
            std::make_shared<ButtonStandard>(
                _t( "Undo changes" ), SI::UI::ButtonType::Destructive, cDenyIcon,
                ImVec2{ params.undoChangesButtonWidth, height }, std::string{},
                []()
                {
                    while ( MR::HistoryStore::getViewerInstance()->undo() )
                        ;
                } ) );
}

void TopPanelPlugin::reinitWidgets_()
{
    const auto lang = MLHelpers::getConfig<std::string, "technical.personal.Language">();
    Logs::info( "TopPanelPlugin::reinitWidgets: Apply {} language", lang );
    i18n::pushLang( lang.c_str() );
    reinitRevisionWidget_();
    reinitInfoWidget_();
    reinitEditWidget_();
    i18n::popLang();
    updateMode_();
}

void TopPanelPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    // draw before preload plugin 99, and authorization plugin 100
    MR::MultiListener<MR::PreDrawListener, MR::PostResizeListener>::connect( viewer_, 98 );

    reinitWidgets_();
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                reinitWidgets_();
            }
        } );
}

void TopPanelPlugin::updateMode_()
{
    const auto& params = getParams();
    const float spacing = params.spacing;
    const ImVec2 pos = params.pos;
    const float indent = params.indentBetweenGroupButtons;

    if ( revisionsWidget_ )
    {
        revisionsWidget_->setCompact( compact_ );
        revisionsWidget_->setPos( { sPanelLeft( params ), pos.y } );
    }

    if ( portalButton_ )
        portalButton_->setCollapsed( compact_ );

    if ( infoWidget_ && revisionsWidget_ )
    {
        // A revisions group the config emptied takes neither a row nor an indent
        const float revisionsWidth = revisionsWidget_->getWidth();
        if ( compact_ && !params.singleLineInCompactMode && revisionsWidth > 0.f )
            infoWidget_->setPos( { sPanelLeft( params ), pos.y + revisionsWidget_->getHeight() + spacing } );
        else
            infoWidget_->setPos(
                { sPanelLeft( params ) + ( revisionsWidth > 0.f ? revisionsWidth + indent : 0.f ), pos.y } );
    }
}

void TopPanelPlugin::postResize_( int, int )
{}

void TopPanelPlugin::shutdown()
{
    dataConnection_.disconnect();
    MR::MultiListener<MR::PreDrawListener, MR::PostResizeListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void TopPanelPlugin::preDraw_()
{
    // The mark can arrive after the panel was built - an account's icons come on their own, and nothing
    // announces them - and the groups start after its column, so the width is watched rather than read.
    if ( const float width = sMarkWidth( getParams() ); markWidth_ != width )
    {
        markWidth_ = width;
        updateMode_();
    }

    if ( compact_ != ImGuiHelpers::isCompactMode() )
    {
        compact_ = ImGuiHelpers::isCompactMode();
        updateMode_();

        const auto viewportW = ImGui::GetMainViewport()->Size.x;
        const auto uiScale = MR::UI::scale();
        const auto threshold = MLHelpers::getConfig<float, "technical.UI.minWidthFullMode">();
        Logs::info(
            "[compact-probe] viewport.x={} scale={} effWidth={:.1f} threshold={:.0f} compact={}", viewportW, uiScale,
            viewportW / uiScale, threshold, compact_ );
    }

    // Scoped: the panel style zeroes FramePadding and WindowPadding, which would flatten the dialog below.
    {
        HelpersUI::WithStyle styleGuard( "TopPanel" );

        // The mark has a switch of its own, the panel's one leaves it alone
        sDrawLogoWindow( getParams() );

        const bool drawPanel = getParams().drawPanel;
        if ( drawPanel && revisionsWidget_ )
            revisionsWidget_->draw();
        if ( drawPanel && infoWidget_ )
            infoWidget_->draw();
        if ( drawPanel && !DataModel::isRevisionLocked( DataModel::getActiveJawPair() ) && editWidget_ && !compact_ )
        {
            const auto& params = getParams();

            std::optional<float> posX;
            float widthTopPanel = getWidthTopPanel_();

            // unscaled size
            const auto scale = MR::UI::scale();
            const ImVec2 winMainSize = ImGui::GetMainViewport()->Size / scale;

            const auto posEndTopPanelInMainWindow =
                sPanelLeft( params ) + widthTopPanel + params.indentBetweenGroupButtons;

            // try draw on righ side of window if need
            if ( params.drawEditPanelRight )
            {
                if ( winMainSize.x - params.pos.x - editWidget_->getWidth() > posEndTopPanelInMainWindow )
                    posX = -params.pos.x;
            }
            if ( !posX )
                posX = posEndTopPanelInMainWindow;

            editWidget_->setPos( { *posX, params.pos.y } );
            editWidget_->draw();
        }
    }

    if ( showLinkToViewerDialog_ )
        showLinkToViewerDialog_ =
            HelpersUI::ImGuiDrawLinkToViewerDialog( HelpersUI::ViewerLinkKind::Patient, uploadedPreview_ );
}

float TopPanelPlugin::getWidthTopPanel_()
{
    // A group the config emptied is not in the row at all, nor is the indent after it
    std::vector<TopPanelWidget*> widgets;
    if ( revisionsWidget_ && revisionsWidget_->getWidth() > 0.f )
        widgets.push_back( revisionsWidget_.get() );

    // The info widget shares the row with the revisions one everywhere except the compact mode that
    // moves it below, see updateMode_. Leaving it out made the panel look narrower than it is and the
    // edit widget, placed by that width, landed on top of it.
    const auto& params = getParams();
    if ( infoWidget_ && infoWidget_->getWidth() > 0.f && ( !compact_ || params.singleLineInCompactMode ) )
        widgets.push_back( infoWidget_.get() );

    if ( widgets.empty() )
        return 0.f;

    float width = 0.f;
    for ( const auto& widget : widgets )
        width += widget->getWidth();

    width += ( widgets.size() - 1 ) * getParams().indentBetweenGroupButtons;

    return width;
}

MRVIEWER_PLUGIN_REGISTRATION( TopPanelPlugin );
