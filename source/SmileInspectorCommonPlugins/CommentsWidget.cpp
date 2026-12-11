#include "CommentsWidget.h"

#include "DeveloperModePlugin.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIControls.h"
#include "UIStyle.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/CommentsService.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/CommentsApi.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"

namespace
{

constexpr const char* COMMENTS_ARE_LOADING = _t( "Loading comments..." );
constexpr const char* COMMENTS_NOT_LOADED_FMT = _t( "Comments could not be loaded: {}" );
constexpr const char* MESSAGE_NOT_SENT_FMT = _t( "The message was not sent: {}" );
constexpr const char* MESSAGE_IS_BEING_SENT = _t( "The message is being sent" );

} // namespace

// Every colour of the widget, read from the style at the moment of drawing: the theme can change while
// the application runs, and three of these go straight to the draw list where no style reaches.
constexpr char cCommentsStyle[] = "CommentsWidget";
constexpr char cCommentsInputStyle[] = "CommentsWidgetInput";
// lines above flow: loading note, and why comments or message did not go
constexpr char cCommentsStatusStyle[] = "CommentsWidgetStatus";

struct CommentWidgetStyle
{
    MR::Color flowBackgroundColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_WindowBg ); }
    MR::Color commentColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_FrameBg ); }
    // the bubble of a comment of one's own, against the general one
    MR::Color pointedCommentColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_FrameBgActive ); }
    MR::Color bottomPanelColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_PopupBg ); }
    MR::Color activeElementColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_Text ); }
    MR::Color delimeterColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_Border ); }
    MR::Color timeTextColor() const { return SI::UI::styleColor( cCommentsStyle, ImGuiCol_TextDisabled ); }

    float editMessageFieldHeightMultiline() const { return scaleScreenPoint( editMessageFieldHeightMultiline_ ); }
    float editMessageFieldHeight() const { return scaleScreenPoint( editMessageFieldHeight_ ); }
    float flowPadding() const { return scaleScreenPoint( flowPadding_ ); }
    float timeLabelFontSize() const { return timeLabelFontSize_; }

    float editMessageFieldHeightMultiline_ = 0.f;
    float editMessageFieldHeight_ = 0.f;
    float flowPadding_ = 0.f;
    float timeLabelFontSize_ = 1.f;

    bool separateDaily = true;
    bool showSender = false;
    bool showTags = false;
    bool showTime = true;
    bool showHidden = true;
    bool allowEdit = false;
    bool catchTags = true;
    bool colorOwnMessages = true;

    MLHELPERS_REFLECTED(("editMessageFieldHeightMultiline", editMessageFieldHeightMultiline_)
        ("editMessageFieldHeight", editMessageFieldHeight_ )("flowPadding", flowPadding_)("timeLabelFontSize", timeLabelFontSize_))
};

namespace
{

// When the widget shows its extended part - the settings section under the message flow. The dev mode
// for now.
bool sIsExtendedMode()
{
    return DeveloperModePlugin::isDeveloperModeEnabled();
}

// The sizes of the widget, read at every use: the toggles of the dev section live in the widget's own copy
const CommentWidgetStyle& sConfigStyle()
{
    return MLHelpers::getConfig<CommentWidgetStyle, "technical.CommentWidget.Style">();
}

} // namespace

struct TagRenderer
{
    ImVec2 offset;
    ImVec2 size;
    ImVec2 padding;
    std::string type;
    std::string value;
    bool hidden;

    void draw( bool drawHidden )
    {
        if ( !drawHidden && hidden )
            return;

        auto* window = ImGui::GetCurrentWindow();
        if ( !window )
            return;
        auto drawlist = window->DrawList;

        MR::Color color = MR::Color::blue();
        MR::Color background = MR::Color::white();
        float rounding = scaleScreenPoint( 8.f );
        if ( type == WebServices::CommonTags ::rejectTag )
        {
            color = MR::Color::red();
        }
        if ( hidden )
        {
            color.a = (uint8_t)( color.a * 0.3 );
            background.a = (uint8_t)( background.a * 0.3 );
        }

        ImVec2 pos = addVec( ImGui::GetCursorPos(), window->Pos );
        pos = addVec( pos, offset );
        pos = minusVec( pos, offset );
        ImVec2 boundRect = size;
        drawlist->AddRectFilled( pos, addVec( pos, boundRect ), background.getUInt32(), rounding );
        drawlist->AddRect( pos, addVec( pos, boundRect ), color.getUInt32(), rounding );
        drawlist->AddText( addVec( pos, padding ), color.getUInt32(), value.c_str() );
    }
};

CommentsWidget::CommentsWidget()
{
    style_ = std::make_shared<CommentWidgetStyle>( sConfigStyle() );
    reset_();
    auto res = MR::deserializeJsonValue( MR::SystemPath::getResourcesDirectory() / AppConfig::Files::layout() );
}

void CommentsWidget::redrawForReceivedComments()
{
    MR::getViewerInstance().setSceneDirty();
    MR::getViewerInstance().incrementForceRedrawFrames( 2 );
}

void CommentsWidget::draw( const ImVec2& size )
{
    // answer to request of comments comes with no frame of its own: draw on until it is here
    if ( CommentsService::instance().isLoading() )
        MR::getViewerInstance().incrementForceRedrawFrames( 1 );
    const auto messages = CommentsService::instance().messages();
    const bool extendedMode = sIsExtendedMode();
    bool drawTagFilters = true;

    std::set<std::pair<std::string, std::string>> tagsVocabular;
    for ( const auto& message : messages )
    {
        for ( const auto& tag : message.tags )
        {
            tagsVocabular.insert( std::make_pair( tag.name, tag.value ) );
        }
    }
    std::vector<std::string> tagNames = { {} };
    std::vector<std::string> tagPresentedNames = { s_tr( "All" ) };

    int tagFilterIndex = 0;

    for ( const auto& tag : tagsVocabular )
    {
        tagNames.emplace_back( tag.second );

        if ( tag.first == WebServices::CommonTags::rejectTag )
        {
            auto jawPair = DataModel::getJawPairByUid( tag.second );
            if ( jawPair )
                tagPresentedNames.emplace_back( DataModel::getJawPairByUid( tag.second )->getRevisionName() );
            else
                tagPresentedNames.emplace_back( fmt::format( f_tr( "absent revision: {}" ), tag.second ) );
        }
        else
            tagPresentedNames.emplace_back( tag.second );

        if ( tagFilter_.has_value() && tagFilter_.value() == tag.second )
            tagFilterIndex = (int)tagNames.size() - 1;
    }

    drawTagFilters = !tagsVocabular.empty();

    // determine text mode single line or multiline
    // buffer is never empty itself: it is kept at its size, filled with zeros
    const bool textEmpty = buffer_.empty() || buffer_.front() == '\0';
    bool multiline = textEmpty ? false : ( std::count( buffer_.begin(), buffer_.end(), '\n' ) > 0 );

    auto cursorPos = ImGui::GetCursorPos();

    const float editMessageFieldHeight =
        multiline ? sConfigStyle().editMessageFieldHeightMultiline() : sConfigStyle().editMessageFieldHeight();
    const float editMessageFieldVertOffset = scaleScreenPoint( 8.f );
    const float editSpacingOffset = editMessageFieldVertOffset;
    const float sendButtonSize = scaleScreenPoint( 32.f );
    const float flowPadding = sConfigStyle().flowPadding();
    const float tagsFilterHeight = scaleScreenPoint( drawTagFilters ? 38.f : 0.f );
    // The dev-mode section: the collapsing header row plus its checkboxes when open. The dialog grows by
    // the body height, so expanding takes no room from the message flow.
    const float extendedModePanelHeight =
        extendedMode ? ImGui::GetFrameHeightWithSpacing() + extendedModeExtraHeight() + flowPadding : 0.f;

    const std::string placeholder = s_tr( "Add your comment here" );
    const std::string sendTooltip = s_tr( "Press to send message" );
    const std::string renewTooltip = s_tr( "Press to renew comments" );

    ImVec2 messageFlowRect = {
        size.x - 1.5f * flowPadding /*1.5 instead of 2 for scrollbar*/,
        size.y - flowPadding - editMessageFieldHeight - extendedModePanelHeight - tagsFilterHeight };
    if ( drawTagFilters )
    {
        ImGui::SetCursorPos( { flowPadding, flowPadding + cursorPos.y } );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { scaleScreenPoint( 10.f ), scaleScreenPoint( 5.f ) } );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, scaleScreenPoint( 6.f ) );
        ImGui::SetNextItemWidth( messageFlowRect.x );

        if ( SI::UI::combo(
                 fmt::format( "###CommentsSwitch{}", fmt::ptr( this ) ).c_str(), &tagFilterIndex, tagPresentedNames,
                 true ) )
        {
            if ( tagFilterIndex > 0 )
                tagFilter_ = tagNames[tagFilterIndex];
            else
                tagFilter_ = {};
        }
        ImGui::PopStyleVar( 2 );
    }

    ImGui::SetCursorPos( { flowPadding, flowPadding + cursorPos.y + tagsFilterHeight } );
    drawMessageFlow_( messages, messageFlowRect, *style_ );

    auto winPos = ImGui::GetWindowPos();

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImVec2 editFieldStart =
        addVec( winPos, { 0.f, size.y - editMessageFieldHeight - extendedModePanelHeight + cursorPos.y } );
    auto drawList = window->DrawList;

    // horizontal splitter
    drawList->AddLine(
        editFieldStart, addVec( editFieldStart, { size.x, 0.f } ), style_->delimeterColor().getUInt32(),
        scaleScreenPoint( 1.f ) );

    // input text field
    ImGui::SetCursorPos(
        { flowPadding,
          size.y - editMessageFieldHeight - extendedModePanelHeight + cursorPos.y + editMessageFieldVertOffset } );
    {
        auto withStyle = HelpersUI::WithStyle( "CommentsWidgetTextEdit" );
        // this widget can be visible twice at the same time, thus, need to make unique ID
        std::string inputID =
            fmt::format( "###CommentWidgetID{}", std::to_string( reinterpret_cast<uintptr_t>( this ) ) );

        ImVec2 inputSize = {
            size.x - 2 * flowPadding - editSpacingOffset - sendButtonSize, editMessageFieldHeight - 2 * flowPadding };

        // Multiline comes from imgui's private enum, so the cast keeps this from being a
        // bitwise or of two different enum types, which C++20 deprecates
        ImGuiInputTextFlags flags =
            static_cast<ImGuiInputTextFlags>( ImGuiInputTextFlags_Multiline ) | ImGuiInputTextFlags_CallbackResize;

        const HelpersUI::WithStyle inputStyle( cCommentsInputStyle );
        // off while message is on its way: text typed meanwhile would be wiped by its answer
        ImGui::BeginDisabled( sending_ );
        // keyboard leaves field with message sent - Ctrl+Enter, button, field disabled: back once it is answered
        if ( refocusInput_ && !sending_ )
        {
            ImGui::SetKeyboardFocusHere();
            refocusInput_ = false;
        }
        SI::UI::multilineInputWithMobileKeyboard(
            inputID.c_str(), placeholder.c_str(), buffer_, inputSize, flags, s_tr( "Add comment" ) );
        ImGui::EndDisabled();
    }
    // send button
    ImGui::SetCursorPos(
        { size.x - flowPadding - sendButtonSize,
          size.y - editMessageFieldVertOffset - extendedModePanelHeight - flowPadding - sendButtonSize +
              cursorPos.y } );
    {
        bool renewMode = false;

        if ( !CommentsService::instance().autoupdated() )
            renewMode = textEmpty;

        const auto& icon = renewMode ? iconRenew_ : iconSend_;
        auto& tooltip = renewMode ? renewTooltip : sendTooltip;
        std::string disableReason;
        if ( sending_ )
            disableReason = s_tr( MESSAGE_IS_BEING_SENT );
        else if ( ( !renewMode ) && textEmpty )
            disableReason = s_tr( "Message is empty" );

        // Own style, not a ButtonType: these icons are borderless and transparent, unlike dialog buttons.
        HelpersUI::WithStyle styleGuard( "CommentsWidgetSendButton" );
        if ( ImGuiHelpers::buttonIconicSvg(
                 icon, { sendButtonSize, sendButtonSize }, "##SendComment", { sendButtonSize, sendButtonSize },
                 tooltip.c_str(), disableReason.c_str() ) )
        {
            if ( renewMode )
            {
                CommentsService::instance().refresh();
            }
            else
            {
                trySend();
            }
        }
    }
    ImGui::SetCursorPos( { flowPadding, size.y - flowPadding + cursorPos.y - extendedModePanelHeight } );

    if ( extendedMode )
    {
        customizationOpen_ = SI::UI::collapsingHeader( _tr( "Customization" ) );
        if ( customizationOpen_ )
        {
            SI::UI::checkbox( _tr( "Allow edit" ), &style_->allowEdit );
            SI::UI::checkbox( _tr( "Show sender" ), &style_->showSender );
            SI::UI::checkbox( _tr( "Show time" ), &style_->showTime );
            SI::UI::checkbox( _tr( "Show tags" ), &style_->showTags );
            if ( style_->showTags )
                SI::UI::checkbox( _tr( "Show hidden" ), &style_->showHidden );
            SI::UI::checkbox( _tr( "Pick tags from text" ), &style_->catchTags );
            SI::UI::checkbox( _tr( "Highight own" ), &style_->colorOwnMessages );
        }
    }
    ImGui::Dummy( ImVec2( 0, 0 ) );
}

void CommentsWidget::drawMessageBody(
    const WebServices::CommentRecord& message, const float& width, const bool active, const CommentWidgetStyle& style )
{
    // calc text size
    const float xPadding = scaleScreenPoint( 10.f );
    const float topPadding = scaleScreenPoint( 16.f );
    const float textsIndent = scaleScreenPoint( 10.f );
    const float bottomPadding = scaleScreenPoint( 14.f );
    const float bubbleRounding = scaleScreenPoint( 8.f );
    auto bubbleColor = active ? style.pointedCommentColor() : style.commentColor();

    const auto dateHeight = scaleScreenPoint( 26.f );
    const auto timeHeight = scaleScreenPoint( 16.f );
    const auto spaceBetweenBubbles = scaleScreenPoint( 16.f );
    const auto editButtonSize = scaleScreenPoint( 16.f );
    const auto editModeMinimumInputHeight = scaleScreenPoint( 60.f );

    const auto spaceBetweenTags = scaleScreenPoint( 20.f );
    const auto spaceBetweenTagsRows = scaleScreenPoint( 15.f );
    const ImVec2 paddingInTags = { scaleScreenPoint( 4.f ), scaleScreenPoint( 2.f ) };

    const auto tagsFontSize = scaleScreenPoint( 10.f );

    const auto messageDate = message.getCreationTime();
    auto editMode = editedCommentId_.has_value() && editedCommentId_.value() == message.messageUID;

    auto textWidgetSize = ImGui::CalcTextSize( message.content.c_str(), nullptr, false, width - 4 * xPadding );
    {
        // ImGui::CalcTextSize uses raw text height as vertical indent between lines,
        // but drawPseudoHTMLText repects Style.ItemSpacing.y additionally
        // thus, have to adujst size, calculated by CalcTextSize by Style.ItemSpacing.y * lines_count
        textWidgetSize.y += ( ( textWidgetSize.y - 1.f ) / ImGui::GetFontSize() ) * ImGui::GetStyle().ItemSpacing.y;
    }
    if ( editMode )
        textWidgetSize.y = std::max( textWidgetSize.y, editModeMinimumInputHeight );

    const auto senderTextHeight =
        ImGui::CalcTextSize( message.authorName.c_str(), nullptr, false, width - 2 * xPadding ).y;

    float tagsAreaHeight = 0.f;
    float tagsAreaWidth = width - 3 * xPadding;
    std::vector<TagRenderer> tagsRenderers;

    if ( style_->showTags && !message.tags.empty() )
    {
        tagsAreaHeight = tagsFontSize;

        ImVec2 currentTagOffset = { 0.f, 0.f };
        for ( const auto& tag : message.tags )
        {
            ImVec2 tagLabelSize = ImGui::CalcTextSize( tag.value.c_str(), nullptr, false, width - 2 * xPadding );
            tagLabelSize = addVec( tagLabelSize, paddingInTags * 2 );

            auto nextTagOffset = currentTagOffset;

            if ( nextTagOffset.x > 1.f )
            {
                nextTagOffset.x += tagLabelSize.x + spaceBetweenTags;
            }
            if ( nextTagOffset.x > tagsAreaWidth )
            {
                nextTagOffset.x = 0.f;
                nextTagOffset.y += spaceBetweenTagsRows + tagLabelSize.y;
                tagsAreaHeight += spaceBetweenTagsRows + tagLabelSize.y;
            }
            TagRenderer renderer = { currentTagOffset, tagLabelSize, paddingInTags, tag.name, tag.value, tag.isHidden };
            tagsRenderers.emplace_back( renderer );

            currentTagOffset = nextTagOffset;
        }
    }

    ImVec2 controlRect;
    controlRect.x = width;
    controlRect.y = textWidgetSize.y + topPadding + bottomPadding;
    if ( style_->showSender )
    {
        controlRect.y += senderTextHeight + textsIndent;
    }
    if ( style_->showTags && tagsAreaHeight > 1.f )
    {
        controlRect.y += senderTextHeight + tagsAreaHeight;
    }
    if ( style_->showTime )
    {
        controlRect.y += timeHeight + textsIndent;
    }

    bool drawDayLabel = false;

    if ( style.separateDaily && messageDate.has_value() )
    {
        if ( !lastMessageDate_.has_value() )
            drawDayLabel = true; // first record
        else
        {
            // check day from last message
            auto lastDate = lastMessageDate_.value();
            auto thisDate = messageDate.value();
            if ( lastDate.tm_year != thisDate.tm_year || lastDate.tm_yday != thisDate.tm_yday )
                drawDayLabel = true;
        }
    }
    if ( drawDayLabel )
    {
        std::ostringstream oss; // rely on default local
        oss << std::put_time( &( messageDate.value() ), "%A, %d %b" ); // "Friday, 29 Oct"

        const auto currentTextAlign = ImGui::GetStyle().SeparatorTextAlign;
        const auto currentTextBorderSize = ImGui::GetStyle().SeparatorTextBorderSize;
        const auto currentTextPadding = ImGui::GetStyle().SeparatorTextPadding;
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( dateHeight + ImGui::GetFontSize() ) / 2 );
        ImGui::GetStyle().SeparatorTextAlign = { 0.5f, 0.5f };
        ImGui::GetStyle().SeparatorTextPadding = { 0.f, 0.0f };

        ImGui::GetStyle().SeparatorTextBorderSize = 1;
        ImGui::SeparatorText( oss.str().c_str() );
        ImGui::GetStyle().SeparatorTextAlign = currentTextAlign;
        ImGui::GetStyle().SeparatorTextBorderSize = currentTextBorderSize;
        ImGui::GetStyle().SeparatorTextPadding = currentTextPadding;

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + dateHeight );
    }
    else
    {
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + spaceBetweenBubbles );
    }

    float scrollPos = ImGui::GetScrollY();
    float controlPosY = ImGui::GetCursorPosY() + topPadding;
    ImGuiWindow* parentWindow = ImGui::GetCurrentWindow();

    bool isVisible = ( controlPosY <= ( scrollPos + parentWindow->Rect().GetHeight() ) ) &&
        ( ( controlPosY + controlRect.y ) >= scrollPos );
    if ( isVisible )
    {
        const float textWrapWidth = controlRect.x - 2 * xPadding;
        ImGui::SetNextWindowSize( controlRect );
        ImGui::SetNextWindowSizeConstraints( controlRect, ImVec2( -1, -1 ) );
        ImGui::SetNextWindowBgAlpha( 0.f );
        ImGui::SetNextWindowContentSize( ImVec2( textWrapWidth, 0.f ) );
        std::string subwinID = fmt::format( "###MessageBody##{}", message.messageUID );
        ImGui::BeginChild( subwinID.c_str(), controlRect, false, ImGuiWindowFlags_NoScrollbar );

        auto winPos = ImGui::GetWindowPos();
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect controlAbsPos( winPos, addVec( winPos, controlRect ) );
        auto drawList = window->DrawList;

        ImVec2 bubbleRectPos = winPos;
        ImVec2 bubbleRect = { controlRect.x - xPadding, controlRect.y };

        drawList->AddRectFilled(
            bubbleRectPos, addVec( bubbleRectPos, bubbleRect ), bubbleColor.getUInt32(), bubbleRounding,
            ImDrawFlags_RoundCornersAll );

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + topPadding );
        if ( style_->showSender )
        {
            ImGui::PushTextWrapPos( textWrapWidth );

            // draw sender
            ImGui::SetCursorPos(
                { xPadding,
                  ImGui::GetCursorPosY() + ( textsIndent - ImGui::GetFontSize() ) / 2 /*~ vert text offset */ } );
            auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
            if ( font )
                ImGui::PushFont( font, 0.f /*keep current size*/ );
            std::string author = message.getAuthor();
            ImGui::TextWrapped( "%s", author.c_str() );
            if ( font )
                ImGui::PopFont();

            ImGui::SetCursorPosY( topPadding + textsIndent + senderTextHeight );

            ImGui::PopTextWrapPos();
        }

        // draw message text
        ImGui::SetCursorPosX( xPadding );
        std::optional<std::string> modifiedContent;

        if ( editMode )
        {
            // NOTE: This edit-mode input is kept on MR::UI::inputTextMultiline
            // (not migrated to SI::UI::multilineInputWithMobileKeyboard) because
            // `txt` is a per-frame local variable. The mobile helper delivers
            // its result asynchronously via a callback that writes through a
            // captured pointer — by then `txt` is destroyed and the write is
            // UB. Migrating this site requires promoting the edit buffer to a
            // widget member keyed by `editedCommentId_`. Out of P1 scope.
            std::string txt = message.content;
            ImVec2 inputRect = { bubbleRect.x - 3 * xPadding, textWidgetSize.y };
            const HelpersUI::WithStyle inputStyle( cCommentsInputStyle );
            if ( MR::UI::inputTextMultiline( "###TMPEDT", txt, inputRect ) )
                modifiedContent = txt;
        }
        else
        {
            std::string renderedText = message.content.c_str();
            for ( const auto& tag : message.tags )
            {
                renderedText = MLHelpers::Strings::replace(
                    renderedText, std::string( "@" ) + tag.value,
                    fmt::format(
                        "<style color=rgb({},{},{})>@{}</style>", style_->activeElementColor().r,
                        style_->activeElementColor().g, style_->activeElementColor().b, tag.value ) );
            }
            ImGuiHelpers::drawPseudoHTMLText( renderedText.c_str(), textWrapWidth, true );
        }

        if ( style_->showTime && messageDate.has_value() )
        {
            float senderBlockVerticalPos = ImGui::GetCursorPosY() + textsIndent;
            ImGui::SetCursorPos( { xPadding, senderBlockVerticalPos } );

            std::ostringstream oss; // rely on default local
            oss << std::put_time( &( messageDate.value() ), "%H:%M" ); // "06:43"
            auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
            if ( font )
                ImGui::PushFont( font, sConfigStyle().timeLabelFontSize() );
            ImGui::TextColored( style_->timeTextColor(), "%s", oss.str().c_str() );
            if ( font )
                ImGui::PopFont();

            if ( style_->allowEdit )
            {
                ImGui::PushStyleColor( ImGuiCol_Text, convertToIm( style_->activeElementColor() ) );
                ImGui::PushStyleColor( ImGuiCol_FrameBg, convertToIm( MR::Color::transparent() ) );
                ImGui::PushStyleColor( ImGuiCol_ButtonHovered, convertToIm( style_->activeElementColor() * 0.1f ) );
                ImGui::PushStyleColor( ImGuiCol_Button, convertToIm( MR::Color::transparent() ) );
                ImGui::PushStyleColor( ImGuiCol_ButtonActive, convertToIm( MR::Color::green() ) );
                ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 1.f, 1.f } );
                ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );

                ImVec2 editButtonRect = { editButtonSize, editButtonSize };
                ImGui::SameLine();
                if ( !editMode )
                {
                    // show button wich allows to go to the edit mode
                    ImGui::SetCursorPosX( bubbleRect.x - xPadding - editButtonSize );
                    ImGui::SetCursorPosY( senderBlockVerticalPos - ( editButtonRect.y - ImGui::GetFontSize() ) / 2.f );

                    if ( ImGuiHelpers::buttonIconicSvg(
                             SI::UI::cRenameIcon, editButtonRect, "##EditComment", editButtonRect,
                             _tr( "Edit this message" ) ) )
                    {
                        editedCommentId_ = message.messageUID;
                    }
                }
                else
                {
                    ImGui::SetCursorPosX(
                        bubbleRect.x - xPadding - 2 * editButtonSize - xPadding / 2.f /*space between buttons*/ );
                    ImGui::SetCursorPosY( senderBlockVerticalPos - ( editButtonRect.y - ImGui::GetFontSize() ) / 2.f );
                    std::string editDisableReason =
                        modifiedContent.has_value() ? "" : s_tr( "There are no changes in text" );
                    if ( ImGuiHelpers::buttonIconicSvg(
                             iconSend_, editButtonRect, "##SaveComment", editButtonRect, _tr( "Save this message" ),
                             editDisableReason.c_str() ) )
                    {
                        if ( modifiedContent.has_value() )
                        {
                            if ( modifiedContent.value().empty() )
                            {
                                Logs::info( "Trying to delete comment {}", message.messageUID );
                            }
                        }
                    }

                    ImGui::SetCursorPosX( bubbleRect.x - xPadding - editButtonSize );
                    ImGui::SetCursorPosY( senderBlockVerticalPos - ( editButtonRect.y - ImGui::GetFontSize() ) / 2.f );
                    if ( ImGuiHelpers::buttonIconicSvg(
                             SI::UI::cDeleteIcon, editButtonRect, "##CancelCommentEditing", editButtonRect,
                             _tr( "Cancel editing" ) ) )
                    {
                        editedCommentId_ = {};
                    }
                }

                ImGui::PopStyleVar( 2 );
                ImGui::PopStyleColor( 5 );
            }
        }

        if ( style_->showTags )
        {
            float cursorY = ImGui::GetCursorPosY();
            for ( auto& tag : tagsRenderers )
            {
                ImGui::SetCursorPosX( xPadding + tag.offset.x );
                ImGui::SetCursorPosY( cursorY + tag.offset.y );
                tag.draw( style_->showHidden );
            }
        }
        ImGui::Dummy( {} );

        ImGui::EndChild();
    }
    else
    {
        ImGui::Dummy( controlRect );
    }
    lastMessageDate_ = message.getCreationTime();
}

void CommentsWidget::trySend()
{
    // the message sent is on its way: the button is off meanwhile, Ctrl+Enter is not
    if ( sending_ )
        return;
    auto messageText = std::string( buffer_.data() );
    messageText.erase( messageText.find_last_not_of( " \t\n\r\f\v" ) + 1 );
    if ( !messageText.empty() )
    {
        sending_ = true;
        // not in mobile browser: field there is filled by form of page, keyboard of ImGui is not its
        refocusInput_ = !ImGuiHelpers::isMobileBrowser();
        sendError_.clear();
        // without waiting: the callbacks come on the main thread once it is sent, or not. They are those of the
        // moment of sending: owner may set others before the answer
        CommentsService::instance().sendComment(
            DataModel::Case::instance().getCloudCMSId(), messageText, style_->catchTags,
            [this, alive = std::weak_ptr<bool>( alive_ ), messageText, onSuccess = callbackSuccess_,
             onError = callbackError_]( const MR::Expected<std::string>& commentId )
            {
                // frame of response is skipped as nobody's: ask for one, or result waits for next event
                redrawForReceivedComments();
                // plugin makes new widget each time it is enabled: this one may be gone by now
                if ( alive.expired() )
                    return;
                sending_ = false;
                if ( commentId )
                {
                    clearText_();
                    if ( onSuccess )
                        onSuccess( *commentId, messageText );
                    return;
                }
                // the text stays in the field, to be sent again
                sendError_ = translateError( commentId.error() );
                if ( onError )
                    onError( sendError_ );
            } );
        return;
    }

    if ( callbackError_ )
        callbackError_( s_tr( "Message is empty" ) );
}

void CommentsWidget::refresh()
{
    // dialog shown again: error of message sent from it before is not of this one
    sendError_.clear();
    CommentsService::instance().refresh();
}

void CommentsWidget::reset_()
{
    clearText_();
    CommentsService::instance().refresh();
}

void CommentsWidget::clearText_()
{
    buffer_.resize( 1024 );
    std::fill( buffer_.begin(), buffer_.end(), '\0' );
}

void CommentsWidget::setCallbacksAfterSendComment(
    std::function<void( const std::string& commentId, const std::string& commentText )> callbackSuccess,
    std::function<void( const std::string& error )> callbackError )
{
    callbackSuccess_ = callbackSuccess;
    callbackError_ = callbackError;
}

float CommentsWidget::extendedModeExtraHeight() const
{
    if ( !customizationOpen_ || !sIsExtendedMode() )
        return 0.f;

    // "Show hidden" appears only with the tags on
    const int checkboxes = style_->showTags ? 7 : 6;
    return checkboxes * ImGui::GetFrameHeightWithSpacing();
}

void CommentsWidget::drawMessageFlow_(
    const std::vector<WebServices::CommentRecord>& messages, const ImVec2& winSize, const CommentWidgetStyle& style )
{
    const auto& currentUsertUid = WebServices::WebAuthorization::instance().getCredentials().permissions.userUid;

    // what the requests without waiting say - the comments on their way, or why they or the message did not go -
    // above the flow, which takes the rest: scrolled to its last message, the flow would hide them
    const auto& service = CommentsService::instance();
    const float startX = ImGui::GetCursorPosX();
    const float startY = ImGui::GetCursorPosY();
    ImGui::PushTextWrapPos( startX + winSize.x );
    if ( messages.empty() && service.isLoading() )
    {
        const HelpersUI::WithStyle statusStyle( cCommentsStatusStyle );
        ImGui::SetCursorPosX( startX );
        ImGui::TextDisabled( "%s", s_tr( COMMENTS_ARE_LOADING ).c_str() );
    }
    if ( !service.lastError().empty() )
    {
        const HelpersUI::WithStyle errorStyle( SI::UI::cErrorLineStyle );
        ImGui::SetCursorPosX( startX );
        ImGui::TextWrapped(
            "%s", fmt::format( f_tr( COMMENTS_NOT_LOADED_FMT ), translateError( service.lastError() ) ).c_str() );
    }
    if ( !sendError_.empty() )
    {
        const HelpersUI::WithStyle errorStyle( SI::UI::cErrorLineStyle );
        ImGui::SetCursorPosX( startX );
        ImGui::TextWrapped( "%s", fmt::format( f_tr( MESSAGE_NOT_SENT_FMT ), sendError_ ).c_str() );
    }
    ImGui::PopTextWrapPos();
    const ImVec2 flowSize = { winSize.x, std::max( 0.f, winSize.y - ( ImGui::GetCursorPosY() - startY ) ) };
    ImGui::SetCursorPosX( startX );

    ImGui::SetNextWindowSize( flowSize );
    ImGui::SetNextWindowSizeConstraints( flowSize, ImVec2( -1, -1 ) );
    ImGui::SetNextWindowBgAlpha( 0.0f );
    ImGui::PushStyleColor( ImGuiCol_WindowBg, style.flowBackgroundColor().getUInt32() );

    ImGui::BeginChild( "###MessageFlowScrollWindow", flowSize, ImGuiChildFlags_NavFlattened );

    lastMessageDate_ = {};
    for ( const auto& comment : messages )
    {
        bool showThisComment = true;
        if ( tagFilter_.has_value() )
        {
            showThisComment = false;

            if ( comment.hasTags() )
            {
                for ( const auto& tag : comment.tags )
                {
                    if ( tag.value == tagFilter_.value() )
                    {
                        showThisComment = true;
                        break;
                    }
                }
            }
        }

        if ( showThisComment )
        {
            bool isCommentPointed = false;
            if ( style.colorOwnMessages )
                isCommentPointed = currentUsertUid == comment.authorUID;
            drawMessageBody( comment, winSize.x, isCommentPointed, style );
        }
    }
    // autoscroll
    if ( !messages.empty() )
    {
        if ( messages.back().messageUID != lastMessageUid_ )
            ImGui::SetScrollHereY( 0.999f /*there was bug in ImGui with scroll exactly to 1.f*/ );
        lastMessageUid_ = messages.back().messageUID;
    }

    ImGui::Dummy( ImVec2( 0, 0 ) );
    ImGui::EndChild();
    ImGui::PopStyleColor( 1 );
}
