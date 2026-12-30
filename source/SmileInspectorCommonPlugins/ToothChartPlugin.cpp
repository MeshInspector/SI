#include "ToothChartPlugin.h"

#include "AppStatePlugin.h"
#include "AtlasButton.h"
#include "DeveloperModePlugin.h"
#include "Gui2D.h"
#include "HistoryActions.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "TeethContactsTacker.h"
#include "ToothStatusLabels.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/ColorTeeth.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/TeethContacts.h"

#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonSchema.h"

// the chart is drawn onto the draw list, so its style is read rather than pushed

struct ToothChartStyle
{
    // color style

    // style and sizes
    float fontSize() const { return fontSize_ /*relative to the application screensize*/; };
    float buttonsLeftOffset() const { return scaleScreenPoint( buttonsLeftOffset_ ); };
    float buttonsTopOffset() const { return scaleScreenPoint( buttonsTopOffset_ ); };
    float buttonsRowOffset() const { return scaleScreenPoint( buttonsRowOffset_ ); };
    float bottomControlsOffset() const { return scaleScreenPoint( bottomControlsOffset_ ); };
    float partialVisibilityControlOffset() const { return scaleScreenPoint( partialVisibilityControlOffset_ ); };
    float textBottomOffset() const { return scaleScreenPoint( textBottomOffset_ ); };
    float rangeMarkSize() const { return scaleScreenPoint( rangeMarkSize_ ); };

    std::shared_ptr<MR::ImGuiImage> veneerMarkTexture;
    void loadTextures()
    {
        veneerMarkTexture =
            ImGuiHelpers::loadImGuiImage( ImGuiHelpers::getPngFileByNameFromResource( "toothchart/veneer_mark.png" ) );
    }

    // style and sizes. Every one of them is read from the config below, and a key the config does not
    // carry is an error rather than a default - so what stands here is a placeholder, not a value
    float fontSize_ = 0.f;
    float buttonsLeftOffset_ = 0.f;
    float buttonsTopOffset_ = 0.f;
    float buttonsRowOffset_ = 0.f;
    float bottomControlsOffset_ = 0.f;
    float partialVisibilityControlOffset_ = 0.f;
    float textBottomOffset_ = 0.f;
    float rangeMarkSize_ = 0.f;

    float iprHexagonRadius = 0.f;
    // horizontal stretch of the IPR hexagon, so that values of 1 mm and more fit inside
    float iprHexagonWidthQuotient = 0.f;
    float iprFontSize = 0.f;
    MR::Color iprHexagonColor;

    // The look of the chart is the business of the styles json, under "ToothChart"; what is left here is
    // what a colour says rather than how it looks - the mark of an interproximal reduction
    MLHELPERS_REFLECTED ( ("fontSize", fontSize_) ("buttonsLeftOffset", buttonsLeftOffset_) ("buttonsTopOffset", buttonsTopOffset_)
        ("buttonsRowOffset",buttonsRowOffset_) ("bottomControlsOffset",bottomControlsOffset_)
        ("partialVisibilityControlOffset",partialVisibilityControlOffset_) ("textBottomOffset",textBottomOffset_)
        ("rangeMarkSize", rangeMarkSize_)
        ("IPRHexagonRadius", iprHexagonRadius) ("IPRHexagonWidthQuotient", iprHexagonWidthQuotient)
        ("IPRFontSize", iprFontSize) ("IPRHexagonColor", iprHexagonColor))
};

struct AtlasPanel
{
    AtlasPanel( JawType jawType ) { jaw = jawType; }

    bool loadAtlas( const std::filesystem::path& file )
    {
        // The white atlas: it gives the size of the sheet, and it is what the outline of a tooth is
        // stamped from - white, so that the colour the outline is tinted with comes out as it is
        auto image = ImGuiHelpers::composeSolidImageFromMask( file, MR::Color::white() );
        if ( !image )
            return false;

        textureAtlasNormal = image;

        // tooth Status color
        for ( auto status : {
                  ToothChartStatus::Exist,
                  ToothChartStatus::NotExist,
                  ToothChartStatus::Extracted,
                  ToothChartStatus::Locked,
                  ToothChartStatus::LockedFinPos,
              } )
        {
            const MR::Color color = Coloring::colorStatus( status );
            auto coloredImage = ImGuiHelpers::composeSolidImageFromMask( file, color );
            if ( coloredImage )
                textureColorStatus[status] = coloredImage;
            else
            {
                Logs::error( "ToothChart couldnt load texture for {} color status", magic_enum::enum_name( status ) );
            }
        }

        loadFromSettings();

        return true;
    }

    void loadFromSettings()
    {
        std::vector<AtlasButton> cfgButtons =
            MLHelpers::getConfig<std::vector<AtlasButton>, "technical.ToothChartLayout.buttons">();
        for ( auto& cfgButton : cfgButtons )
        {
            auto toothId = ToothID::fromFdi( cfgButton.fdi );
            if ( toothId.jawType() != jaw )
                continue;
            cfgButton.fitToTexture( textureAtlasNormal->getImageWidth(), textureAtlasNormal->getImageHeight() );
            buttons[toothId] = cfgButton;
        }
    }

    bool texturesReady() const { return textureAtlasNormal != nullptr; }

    std::shared_ptr<MR::ImGuiImage> textureAtlasNormal;

    std::map<ToothChartStatus, std::shared_ptr<MR::ImGuiImage>> textureColorStatus;

    std::map<ToothID, AtlasButton> buttons;

    JawType jaw;
};

namespace
{
ToothChartPlugin* sInstance{ nullptr };

} // namespace

ToothChartPlugin::ToothChartPlugin() : SmileBasePlugin( "Tooth Chart" )
{
    sInstance = this;
    viewport_ = { { 0, 0 }, { 0, 0 } };
}

ToothChartPlugin::~ToothChartPlugin()
{
    sInstance = nullptr;
}

ToothChartPlugin* ToothChartPlugin::instance()
{
    return sInstance;
}

std::string ToothChartPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( ImGuiHelpers::isCompactMode() )
        return s_tr( NOT_AVAILABLE_IN_COMPACT_MODE );

    return {};
}

void ToothChartPlugin::connectDataOnEnable_()
{}

void ToothChartPlugin::disconnectDataOnDisable_()
{}

bool ToothChartPlugin::onSmilePluginEnable_()
{
    if ( segmentationMode_ || !DataModel::hasTeeth( DataModel::getActiveJawPair() ) )
    {
        toothChart_ = &( DataModel::getActiveJawPair()->getToothChartRef() );
    }
    initStyle();
    return true;
}

bool ToothChartPlugin::onSmilePluginDisable_()
{
    toothChart_ = nullptr;
    return true;
}

float ToothChartPlugin::desiredHeight() const
{
    return 180.0f * MR::UI::scale();
}

float ToothChartPlugin::desiredWidth() const
{
    return 595 * MR::UI::scale();
}

void ToothChartPlugin::setViewport( const MR::Box2f& viewport )
{
    viewport_ = viewport;
}

void ToothChartPlugin::initStyle()
{
    if ( !toothChartStyle_ )
    {
        toothChartStyle_ =
            std::make_shared<ToothChartStyle>( MLHelpers::getConfig<ToothChartStyle, "technical.ToothChartStyle">() );
        toothChartStyle_->loadTextures();
    }
    if ( !buttonsUpperPanel_ )
    {
        buttonsUpperPanel_ = std::make_shared<AtlasPanel>( JawType::Upper );
        buttonsUpperPanel_->loadAtlas( ImGuiHelpers::getPngFileByNameFromResource( "toothchart/upper.png" ) );
    }
    if ( !buttonsLowerPanel_ )
    {
        buttonsLowerPanel_ = std::make_shared<AtlasPanel>( JawType::Lower );
        buttonsLowerPanel_->loadAtlas( ImGuiHelpers::getPngFileByNameFromResource( "toothchart/lower.png" ) );
    }
}

void ToothChartPlugin::drawDialog( ImGuiContext* )
{
    if ( viewport_.size().x * viewport_.size().y < 1.f )
        return; // do not draw on the collapsed view

    auto menuWidth = desiredWidth();

    ImVec2 startPos = convertToIm( viewport_.min );
    ImVec2 finPos = convertToIm( viewport_.max );
    MR::ImGuiMV::SetNextWindowPosMainViewport( startPos, ImGuiCond_Always );
    ImGui::SetNextWindowSize( { finPos.x - startPos.x, finPos.y - startPos.y } );
    ImGui::Begin(
        "ToothChar##WidgetPlugin", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove );

    const auto pos = ImGui::GetCursorPos();

    const float menuScaling = MR::UI::scale();
    drawChart( menuWidth - pos.x * 2.f, 50.f * menuScaling, pos );

    ImGui::End();
}

void ToothChartPlugin::drawTeethRow(
    const JawType jawType, const float chartWidth, const ImVec2& pos, const ToothChartBehavior& behavior,
    const std::string groupId /* = "" */ )
{
    if ( !toothChartStyle_ )
        initStyle();

    float posX = pos.x;
    float posY = pos.y;

    AtlasPanel& panel = ( jawType == JawType::Upper ) ? *buttonsUpperPanel_ : *buttonsLowerPanel_;

    DentalBitset teethSet =
        ( jawType == JawType::Upper ) ? DentalBitset::Presets::upperTeeth() : DentalBitset::Presets::lowerTeeth();
    if ( behavior.showPontics )
    {
        if ( const auto jawPair = DataModel::getActiveJawPair() )
            teethSet = teethSet | DataModel::getPontics( jawPair, jawType ).index();
    }
    auto range = ( jawType == JawType::Upper ) ? teethSet.range() : teethSet.rangeReversed();

    // pontics have no own atlas slot: reuse the icon of the real tooth at the same position
    auto buttonForId = [&panel]( const ToothID toothId ) -> AtlasButton&
    {
        const ToothID iconId =
            toothId.isPontic() ? ToothID::fromToothIndexAndBitIndex( toothId.toothIndex(), 0 ) : toothId;
        return panel.buttons[iconId];
    };

    // caclulate scaling multipliers
    float totalOriginalWidth = 0.f;
    // float totalOriginalHeight = 0.f;

    for ( const auto& toothId : range )
    {
        AtlasButton& button = buttonForId( toothId );
        totalOriginalWidth += scaleScreenPoint( (float)button.width );
        // totalOriginalHeight = std::max( totalOriginalHeight, scaleScreenPoint( (float)button.height ) );
    }
    const float buttonWidthScale = chartWidth / totalOriginalWidth;
    const float buttonHeightScale = buttonWidthScale;

    // A style naming its own size keeps it; otherwise by width row was given, as teeth themselves are:
    // without it a chart drawn narrow keeps numbers of a wide one, larger than teeth they stand on
    const float fontSize = SI::UI::styleFontSize( behavior.styleName )
                               .value_or( ImGui::GetFontSize() * toothChartStyle_->fontSize() * buttonWidthScale );

    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* imWin = g.CurrentWindow;
    const ImVec2 startPos = imWin->Pos;
    float rangeOffsetY = scaleScreenPoint( 3.f );
    float rangeOffsetX = scaleScreenPoint( 1.5f );

    // Calculate layout
    DentalContainer<ToothButtonInfo> buttonsLayout;
    for ( const auto& toothId : range )
    {
        AtlasButton& button = buttonForId( toothId );

        auto buttonWidth = buttonWidthScale * scaleScreenPoint( (float)button.width );
        auto buttonHeight = buttonHeightScale * scaleScreenPoint( (float)button.height );

        ImVec2 position = { posX, posY };
        ImVec2 size = { buttonWidth, buttonHeight };
        posX += buttonWidth;

        buttonsLayout[toothId] = { position, size };
    }

    // process ranges
    struct TeethRange
    {
        ToothID start;
        ToothID end;
    };
    std::vector<TeethRange> regions;
    if ( behavior.highlightRange.has_value() )
    {
        auto& highlightedRange = behavior.highlightRange.value();
        std::optional<TeethRange> region;
        for ( const auto& tooth : range )
        {
            if ( highlightedRange[tooth] )
            {
                if ( !region.has_value() )
                {
                    region = TeethRange();
                    region.value().start = tooth;
                }
                region.value().end = tooth;
            }
            else
            {
                if ( region.has_value() )
                {
                    regions.push_back( region.value() );
                    region.reset();
                }
            }
        }
        if ( region.has_value() )
            regions.push_back( region.value() );
    }

    if ( DataModel::getActiveJawPair() && behavior.drawIpr )
    {
        drawIPRs_( startPos, jawType, buttonsLayout, *imWin->DrawList );
    }

    // draw highlights
    for ( const auto& region : regions )
    {
        auto& startButton = buttonsLayout[region.start];
        auto& endButton = buttonsLayout[region.end];

        ImVec2 regionPos = startButton.pos;
        ImVec2 regionSize = addVec( endButton.pos, endButton.size );

        regionPos = minusVec( regionPos, imWin->Scroll );
        regionSize = minusVec( regionSize, imWin->Scroll );

        regionPos = addVec( regionPos, startPos );
        regionSize = addVec( regionSize, startPos );

        regionPos = minusVec( regionPos, { rangeOffsetX, rangeOffsetY } );
        regionSize = addVec( regionSize, { rangeOffsetX, rangeOffsetY } );
        imWin->DrawList->AddRectFilled(
            regionPos, regionSize, SI::UI::styleColor( behavior.styleName, "RangeHighlightColor" ).getUInt32(),
            SI::UI::styleFloat( behavior.styleName, "FrameRounding" ) );
    }

    // pontics are editable only where the Pontic Setup plugin exists (SmileInspector, not Doctor Viewer)
    const bool hasPonticSetup =
        MR::RibbonSchemaHolder::schema().items.find( "Pontic Setup" ) != MR::RibbonSchemaHolder::schema().items.end();

    // draw
    for ( const auto& toothId : range )
    {
        const bool isPontic = toothId.isPontic();
        const bool enabled = !isPontic && ( behavior.enabled ? behavior.enabled( toothId ) : true );

        if ( !enabled )
            ImGui::BeginDisabled( true );
        auto& layout = buttonsLayout[toothId];

        ImGui::SetCursorPos( layout.pos );

        AtlasButton& button = buttonForId( toothId );

        const std::string label = toString( toothId );
        // the id is built from the FDI alone: every pontic draws as the same bare label
        const std::string controlId = fmt::format( "##{}_{}", groupId, toothId.fdi() );

        const auto imId = imWin->GetID( controlId.c_str() );

        const ImRect bb( imWin->DC.CursorPos, addVec( imWin->DC.CursorPos, layout.size ) );
        ImGui::ItemSize( bb );
        ImGui::ItemAdd( bb, imId );
        bool hovered, held;
        bool pressed = ImGui::ButtonBehavior( bb, imId, &hovered, &held );

        // The ground a tooth is drawn on: the plain one, unless its status colours it or the caller hands
        // over one of its own. A pontic takes the plain texture and the colour it has in the scene
        const auto& plainTexture = panel.textureColorStatus[ToothChartStatus::Exist];
        auto texture = plainTexture;
        ImU32 mainColor = MR::Color::white().getUInt32();
        if ( isPontic )
        {
            mainColor = Coloring::colorPontic().getUInt32();
        }
        else
        {
            if ( behavior.useStatusColors )
            {
                if ( const auto& colored = panel.textureColorStatus[getToothStatus_( toothId )] )
                    texture = colored;
            }
            if ( behavior.textureSelector )
                texture = behavior.textureSelector( toothId, texture );
        }
        // A tooth on a ground of its own - a status, a pontic - wears no outline and ignores the cursor;
        // its number takes the colour that reads on that ground
        const bool ownGround = isPontic || texture != plainTexture;
        const auto textColor = ownGround ? SI::UI::styleColor( behavior.styleName, "StatusTextColor" )
                                         : SI::UI::styleColor( behavior.styleName, ImGuiCol_Text );

        // Number never changes: mark, cursor and press show on outline alone
        const bool stated = !ownGround && hovered;
        const bool marked = !ownGround && behavior.marked && behavior.marked( toothId );
        const auto outlineColor = [&]
        {
            if ( marked )
                return SI::UI::styleColor(
                    behavior.styleName,
                    stated ? ( held ? "SelectedPressedBorderColor" : "SelectedHoveredBorderColor" )
                           : "SelectedBorderColor" );
            if ( stated )
                return SI::UI::styleColor( behavior.styleName, held ? "PressedBorderColor" : "HoveredBorderColor" );
            return SI::UI::styleColor( behavior.styleName, ImGuiCol_Border );
        }();

        // Faded tooth: its ground tinted by style, outline and number as they are, so it still reads
        if ( !isPontic && behavior.faded && behavior.faded( toothId ) )
            mainColor = SI::UI::styleColor( behavior.styleName, "FadedToothColor" ).getUInt32();

        // Render
        if ( panel.texturesReady() )
        {
            if ( !ownGround )
            {
                const ImU32 outlineCol = outlineColor.getUInt32();
                // Stamped from the white atlas and not from the tooth: the texture of a tooth carries the
                // colour of its status, and a tint laid over that one comes out darker than it was asked for
                const float offset = 1.5f;
                for ( int dx = -1; dx <= 1; dx++ )
                {
                    for ( int dy = -1; dy <= 1; dy++ )
                    {
                        if ( dx == 0 && dy == 0 )
                            continue; // skip center
                        const ImVec2 o( dx * offset, dy * offset );
                        imWin->DrawList->AddImage(
                            panel.textureAtlasNormal->getImTextureId(), bb.Min + o, bb.Max + o, button.uv1, button.uv2,
                            outlineCol );
                    }
                }
            }
            imWin->DrawList->AddImage( texture->getImTextureId(), bb.Min, bb.Max, button.uv1, button.uv2, mainColor );
        }

        ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.f, label.c_str() );

        ImVec2 textPos = bb.Min;
        textPos.x += ( layout.size.x - textSize.x ) / 2;
        // Lower number stands offset from crown's top edge; upper one mirrors it by ink of digit, not by line
        // box, whose room below digits would lift it away from line between jaws
        const float edgeOffset = toothChartStyle_->textBottomOffset() * buttonHeightScale;
        const ImFontGlyph* digit = ImGui::GetFont()->GetFontBaked( fontSize )->FindGlyphNoFallback( '0' );
        const float inkTop = digit ? digit->Y0 : 0.f;
        const float inkBottom = digit ? digit->Y1 : textSize.y;
        textPos.y += toothId.isUpper() ? ( layout.size.y - edgeOffset - inkTop - inkBottom ) : edgeOffset;

        imWin->DrawList->AddText( ImGui::GetFont(), fontSize, textPos, textColor.getUInt32(), label.c_str() );

        if ( !isPontic && behavior.pressed && pressed )
        {
            behavior.pressed( toothId );
        }
        if ( !enabled )
            ImGui::EndDisabled();

        if ( isPontic )
        {
            if ( hasPonticSetup )
                ImGuiHelpers::setDisabledTooltipIfHovered(
                    s_tr( "To edit pontics, use the Pontic Setup plugin" ).c_str() );
        }
        else if ( behavior.afterToothDrawn )
        {
            behavior.afterToothDrawn( toothId );
        }
    }

    // draw highlights
    if ( behavior.drawRangeMark )
    {
        for ( const auto& region : regions )
        {
            auto& startButton = buttonsLayout[region.start];
            auto& endButton = buttonsLayout[region.end];

            ImVec2 regionPos = addVec( startButton.pos, startPos );
            regionPos = minusVec( regionPos, { rangeOffsetX, rangeOffsetY } );

            // draw mark
            ImVec2 markPosition = regionPos;
            if ( jawType == JawType::Upper )
            {
                markPosition = addVec(
                    markPosition, { -toothChartStyle_->rangeMarkSize() / 2, -toothChartStyle_->rangeMarkSize() / 2 } );
            }
            else
            {
                markPosition =
                    addVec( markPosition, { -toothChartStyle_->rangeMarkSize() / 2, endButton.size.y - rangeOffsetY } );
            }
            ImVec2 markMax =
                addVec( markPosition, { toothChartStyle_->rangeMarkSize(), toothChartStyle_->rangeMarkSize() } );
            imWin->DrawList->AddImage( toothChartStyle_->veneerMarkTexture->getImTextureId(), markPosition, markMax );
        }
    }
}

void ToothChartPlugin::drawChart( float /*chartWidth*/, float chartHeight, ImVec2 pos )
{
    if ( !toothChartStyle_ )
        return;

    auto drawList = ImGui::GetCurrentWindow()->DrawList;

    const auto backgroundColor = SI::UI::styleColor( cToothChartStyle, ImGuiCol_FrameBg );
    const auto headerColor = SI::UI::styleColor( cToothChartStyle, ImGuiCol_TitleBg );
    float headerHeight = scaleScreenPoint( 36.f );

    ImVec2 startPos = addVec( MR::ImGuiMV::GetMainViewportShift(), convertToIm( viewport_.min ) );
    ImVec2 finPos = addVec( MR::ImGuiMV::GetMainViewportShift(), convertToIm( viewport_.max ) );
    const float cornerRadius = scaleScreenPoint( 17 );
    float fontSize = ImGui::GetFontSize();

    // background
    drawList->AddRectFilled(
        startPos, finPos, backgroundColor.getUInt32(), cornerRadius, ImDrawFlags_RoundCornersTopRight );

    // header background
    drawList->AddRectFilled(
        startPos, { finPos.x, startPos.y + headerHeight }, headerColor.getUInt32(), cornerRadius,
        ImDrawFlags_RoundCornersTopRight );

    // header controls
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::BeginDisabled( true );
        ImGui::PushStyleColor( ImGuiCol_Text, MR::Color::white().getUInt32() );

        std::string partialVisibilityLabel = s_tr( "Partial visibility" );
        std::string toggleVisibilityLabel = s_tr( "Toggle visibility" );

        ImVec2 controlTextSize = ImGui::CalcTextSize( partialVisibilityLabel.c_str() );

        ImGui::SetCursorPosX(
            desiredWidth() - 2 * controlTextSize.x - toothChartStyle_->buttonsLeftOffset() -
            toothChartStyle_->partialVisibilityControlOffset() );
        ImGui::SetCursorPosY( ( headerHeight - controlTextSize.y - ImGui::GetStyle().FramePadding.y * 2 ) / 2 );

        bool visibilityState = true;
        SI::UI::checkbox( toggleVisibilityLabel.c_str(), &visibilityState );

        ImGui::SetCursorPosX(
            desiredWidth() - controlTextSize.x - toothChartStyle_->buttonsLeftOffset() -
            toothChartStyle_->partialVisibilityControlOffset() );
        ImGui::SameLine();
        bool partialVisibilityState = true;
        SI::UI::checkbox( partialVisibilityLabel.c_str(), &partialVisibilityState );
        ImGui::EndDisabled();
        ImGui::PopStyleColor();
    }

    // chart
    std::string locked;
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
    {
        locked = checkCaseEditable.error();
    }

    if ( const auto checkRevisionEditable = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() );
         !checkRevisionEditable )
    {
        locked = checkRevisionEditable.error();
    }

    const auto stages = !toothChart_;

    float posX = pos.x + toothChartStyle_->buttonsLeftOffset();
    float posY = pos.y + headerHeight + toothChartStyle_->buttonsTopOffset();
    auto buttonHeight = chartHeight * 0.5f;

    bool lockSegmentedUpper = false;
    bool lockSegmentedLower = false;
    if ( !stages )
    {
        if ( const auto jawPair = DataModel::getActiveJawPair() )
        {
            lockSegmentedUpper = hasCrowns( jawPair, JawType::Upper );
            lockSegmentedLower = hasCrowns( jawPair, JawType::Lower );
        }
    }

    const auto& availableJaws = DataModel::getActiveJawTypes();

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        std::optional<bool> isJawAvailable;
        {
            isJawAvailable.emplace();
            if ( availableJaws.size() > 1 )
                *isJawAvailable = true;
            else if ( ( availableJaws.size() == 1 ) && ( availableJaws[0] == jawType ) )
                *isJawAvailable = true;
            else
                *isJawAvailable = false;
        }

        const bool lockSegmented =
            ( lockSegmentedUpper && jawType == JawType::Upper ) || ( lockSegmentedLower && jawType == JawType::Lower );

        if ( *isJawAvailable == false )
        {
            std::string absentJawMessage = fmt::format( f_tr( "{} jaw is absent here" ), toString( jawType ) );

            const float textFontSize = fontSize * 1.2f;
            ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA( textFontSize, FLT_MAX, 0.f, absentJawMessage.c_str() );

            ImVec2 jawRectStart = { posX, posY };
            if ( jawType == JawType::Lower )
                jawRectStart.y += toothChartStyle_->buttonsRowOffset() / 2;
            jawRectStart = addVec( jawRectStart, startPos );

            ImVec2 jawRectSize = { finPos.x - startPos.x - 2 * toothChartStyle_->buttonsLeftOffset(), buttonHeight };

            ImVec2 textPos = { ( jawRectSize.x - textSize.x ) / 2, ( jawRectSize.y - textSize.y ) / 2 };
            textPos = addVec( jawRectStart, textPos );
            // drawList->AddRect( jawRectStart, addVec( jawRectStart, jawRectSize ), MR::Color::red().getUInt32() );
            drawList->AddText(
                ImGui::GetFont(), textFontSize, textPos,
                SI::UI::styleColor( cToothChartStyle, ImGuiCol_Text ).getUInt32(), absentJawMessage.c_str() );
        }
        else
        {
            ToothChartBehavior behavior;
            behavior.styleName = segmentationMode_ ? cToothChartSegmentationStyle : cToothChartStyle;
            behavior.showPontics = MLHelpers::getConfig<bool, "technical.ToothChartLayout.showPontics">();
            if ( DataModel::getActiveJawPair()->getCaseType() == Utils::CaseType::Veneer )
            {
                auto range = DataModel::getActiveJawPair()->product().veneersRange( jawType );
                behavior.highlightRange = range;
                behavior.drawRangeMark = true;
            }
            else
            {
                behavior.drawIpr = true;
            }
            behavior.enabled = [&locked, &lockSegmented]( const ToothID )
            {
                return !( !locked.empty() || lockSegmented );
            };
            behavior.textureSelector = [this]( const ToothID toothID, std::shared_ptr<MR::ImGuiImage> texture )
            {
                const auto status = getToothStatus_( toothID );
                AtlasPanel& panel = ( toothID.jawType() == JawType::Upper ) ? *buttonsUpperPanel_ : *buttonsLowerPanel_;
                auto resultTexture = texture;

                // overtake texture for a tooth status
                auto& coloredTexture = panel.textureColorStatus[status];
                if ( coloredTexture )
                    resultTexture = coloredTexture;

                return resultTexture;
            };
            behavior.pressed = [this, &stages]( const ToothID toothID )
            {
                if ( !stages )
                {
                    const auto status = getToothStatus_( toothID );
                    if ( status == ToothChartStatus::NotExist )
                    {
                        setToothStatus_( toothID, ToothChartStatus::Exist, {} );
                    }
                    else if ( status == ToothChartStatus::Exist )
                    {
                        setToothStatus_( toothID, ToothChartStatus::NotExist, {} );
                    }
                }
            };
            behavior.afterToothDrawn = [this, &stages, &locked, &lockSegmented]( const ToothID& toothID )
            {
                const auto status = getToothStatus_( toothID );
                const auto statusData = getToothStatusData_( toothID );
                std::optional<int> extractedOnStage;
                if ( statusData )
                    extractedOnStage = statusData->extractedOnStage;
                const std::string statusStrCurrent = ToothStatusLabels::name( status, extractedOnStage );

                if ( stages && status != ToothChartStatus::NotExist && locked.empty() )
                {
                    std::string toothMenuName = "Tooth menu " + toString( toothID );
                    if ( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) &&
                         ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) )
                    {
                        if ( !ImGui::IsPopupOpen( toothMenuName.c_str() ) )
                        {
                            ImGui::OpenPopup( toothMenuName.c_str() );
                        }
                    }

                    if ( ImGui::IsPopupOpen( toothMenuName.c_str() ) )
                    {
                        if ( ImGui::BeginPopup( toothMenuName.c_str() ) )
                        {
                            MLHELPERS_FINALLY( ImGui::EndPopup(););

                            const int currentStage = DataModel::getActiveStageIndex();

                            struct StatusItem
                            {
                                ToothChartStatus status;
                                std::string text;
                                std::optional<int> extractedOnStage;
                            };

                            std::vector<StatusItem> values;
                            values.push_back(
                                { ToothChartStatus::Exist, ToothStatusLabels::name( ToothChartStatus::Exist ), {} } );
                            values.push_back(
                                { ToothChartStatus::Extracted,
                                  ToothStatusLabels::name( ToothChartStatus::Extracted ),
                                  {} } );
                            if ( AppState::getWorkflowMode() != AppState::WorkflowMode::FinalPosition )
                            {
                                // do not extract tooth on final stage in final pos plugin in SI and in Edit mode in
                                // Doctor Viewer
                                if ( currentStage > 0 )
                                {
                                    values.push_back(
                                        { ToothChartStatus::Extracted,
                                          ToothStatusLabels::name( ToothChartStatus::Extracted, currentStage ),
                                          currentStage } );
                                }
                            }
                            values.push_back(
                                { ToothChartStatus::Locked, ToothStatusLabels::name( ToothChartStatus::Locked ), {} } );
                            values.push_back(
                                { ToothChartStatus::LockedFinPos,
                                  ToothStatusLabels::name( ToothChartStatus::LockedFinPos ),
                                  {} } );

                            for ( const auto& item : values )
                            {
                                if ( item.text != statusStrCurrent )
                                {
                                    if ( ImGuiHelpers::selectable( item.text.c_str() ) )
                                    {
                                        setToothStatus_( toothID, item.status, item.extractedOnStage );
                                        ImGui::CloseCurrentPopup();
                                    }
                                }
                            }
                        }
                    }
                }

                if ( lockSegmented )
                {
                    const auto disableReason = fmt::format(
                        f_tr( "{} jaw scan is segmented. Resegment it if needed." ), toString( toothID.jawType() ) );
                    ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
                }
                else if ( stages )
                {
                    ImGuiHelpers::setEnabledTooltipIfHovered( statusStrCurrent.c_str() );
                }
            };
            ImVec2 jawRectSize = { finPos.x - startPos.x - 2 * toothChartStyle_->buttonsLeftOffset(), buttonHeight };

            drawTeethRow( jawType, jawRectSize.x, { posX, posY }, behavior );
        }

        posX = pos.x + toothChartStyle_->buttonsLeftOffset();
        posY += toothChartStyle_->buttonsRowOffset();
    }

    ImGui::PushStyleColor( ImGuiCol_Text, SI::UI::styleColor( cToothChartStyle, ImGuiCol_Text ).getUInt32() );
    MLHELPERS_FINALLY( ImGui::PopStyleColor(););

    if ( onAdditionalInfoCallback_ )
    {
        ImGui::SetCursorPosY( finPos.y - startPos.y - toothChartStyle_->bottomControlsOffset() );
        std::string informationLabel = onAdditionalInfoCallback_().c_str();
        std::string_view informationLabelView = informationLabel;
        float yPos = ImGui::GetCursorPosY();
        // scaled with the text beside it, and asked for as it is drawn: loadIconSVG keeps it by size
        const float iconSide = std::round( scaleScreenPoint( 16.f ) );
        const ImVec2 iconSize = { iconSide, iconSide };
        ImGui::SetCursorPosX( toothChartStyle_->buttonsLeftOffset() );
        if ( const auto infoTexture = ImGuiHelpers::loadIconSVG( SI::UI::cInfoIcon, iconSize ) )
            ImGui::Image( *infoTexture, iconSize );
        else
            ImGui::Dummy( iconSize );
        ImVec2 textSize = ImGui::CalcTextSize( informationLabelView.data() );
        ImGui::SameLine();
        ImGui::SetCursorPosY( yPos + ( iconSize.y - textSize.y ) / 2 );
        ImGui::TextColored( convertToIm( MR::Color::gray() ), "%s", informationLabelView.data() );
    }
}

ToothChartStatus ToothChartPlugin::getToothStatus_( const ToothID tid ) const
{
    if ( toothChart_ )
        return toothChart_->getStatus( tid );
    return getToothStatus( DataModel::getActiveJawPair(), tid );
}

std::optional<DataModel::ToothChart::StatusData> ToothChartPlugin::getToothStatusData_( const ToothID tid ) const
{
    if ( toothChart_ )
        return toothChart_->getStatusData( tid );
    return getToothStatusData( DataModel::getActiveJawPair(), tid );
}

void ToothChartPlugin::setToothStatus_(
    const ToothID tid, const ToothChartStatus newStatus, const std::optional<int> extractedOnStage )
{
    Logs::info(
        "Tooth chart: set tooth {} status to {}, extracted on stage {}", tid.fdi(), magic_enum::enum_name( newStatus ),
        extractedOnStage.value_or( -1 ) );

    std::optional<DataModel::ToothChart::StatusData> data;
    if ( newStatus == ToothChartStatus::Extracted && extractedOnStage )
    {
        data = DataModel::ToothChart::StatusData{};
        data->extractedOnStage = extractedOnStage.value();
    }
    if ( toothChart_ )
    {
        const auto status = toothChart_->getStatus( tid );
        toothChart_->setStatus( tid, newStatus, data );
        if ( onStatusChangeCallback_ )
            onStatusChangeCallback_( tid, newStatus, status );
        return;
    }

    SI::HistoryActions::changeToothStatusWithHistory(
        DataModel::getActiveJawPair(), tid, newStatus, data, onStatusChangeCallback_ );
}

void ToothChartPlugin::drawIPRs_(
    const ImVec2& startPos, const JawType jawType, const DentalContainer<ToothButtonInfo>& buttonsLayout,
    ImDrawList& drawList )
{
    const float menuScaling = MR::UI::scale();

    const bool upper = jawType == JawType::Upper;
    auto range = upper ? DentalBitset::Presets::upperTeeth().range() : DentalBitset::Presets::lowerTeeth().range();

    const auto jawPair = DataModel::getActiveJawPair();
    const int currentStageIndex = DataModel::getActiveStageIndex();

    const float hexagonRadius = menuScaling * toothChartStyle_->iprHexagonRadius;
    const ImVec2 hexagonRadius2d( toothChartStyle_->iprHexagonWidthQuotient * hexagonRadius, hexagonRadius );
    const float hexagonRadiusWithOffset = menuScaling * ( toothChartStyle_->iprHexagonRadius + 1 );
    const auto hexagonColor = MR::Color( toothChartStyle_->iprHexagonColor ).getUInt32();
    const float hexagonLineWidth = 1.f * menuScaling;

    const float lineWidth = 1.f * menuScaling;
    const auto lineColor = hexagonColor;
    for ( const auto& toothId : range )
    {
        const auto toothNextId = DataModel::getNextToothPresentedId( jawPair, toothId, currentStageIndex );
        const DataModel::ToothPairId toothPairId{ toothId, toothNextId };

        if ( auto mayBeTotalIpr = TeethContacts::totalStageIPR( *jawPair, toothPairId, currentStageIndex );
             mayBeTotalIpr.has_value() && mayBeTotalIpr.value() > 0.f )
        {
            const auto& layout = buttonsLayout[upper ? toothNextId : toothId];
            constexpr float lineOffsetQuotient = 5.f / 12.f; // between 1/2 and 1/3
            const ImVec2 p0 = startPos + layout.pos +
                ImVec2( 0.f, ( upper ? lineOffsetQuotient : ( 1.f - lineOffsetQuotient ) ) * layout.size.y );

            constexpr float markOffsetQuotient = 0.5f;
            ImVec2 pMark = p0 + ImVec2( 0.f, markOffsetQuotient * ( upper ? -layout.size.y : layout.size.y ) );
            ImVec2 pLineEnd = pMark - ImVec2( 0.f, ( upper ? -hexagonRadiusWithOffset : hexagonRadiusWithOffset ) );

            drawList.AddLine( p0, pLineEnd, lineColor, lineWidth );
            HelpersUI::Gui2D::drawHexagon( &drawList, pMark, hexagonRadius2d, hexagonColor, hexagonLineWidth );

            // draw value
            const float& iprValue = mayBeTotalIpr.value();
            std::string textValue = std::format( "{:.1f}", iprValue ); // ipr value is always positive
            if ( iprValue < 1.f )
                textValue = textValue.substr( 1 ); // remove leading 0

            ImGui::PushFont( NULL, toothChartStyle_->iprFontSize );
            HelpersUI::Gui2D::drawCenteredText( &drawList, pMark, textValue.c_str(), MR::Color::black().getUInt32() );

            ImGui::PopFont();
        }
    }
}

#ifndef PATIENT_VIEWER
MR_REGISTER_RIBBON_ITEM( ToothChartPlugin )
#endif
