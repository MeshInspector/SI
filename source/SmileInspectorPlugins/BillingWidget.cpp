#include "BillingWidget.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MRSystem.h"

namespace SmileInspector
{

namespace
{

constexpr char cManageAccountIcon[] = "billing.svg";

// the name of the plan: text on a pill drawn by hand, so the style is read rather than pushed
constexpr char cPlanNameStyle[] = "BillingPlanName";

struct BillingStyle
{
    float internalSpacing = 6.0f;
    float textToButtonSpacing = 12.0f;
    float buttonHorizontalPadding = 14.0f;
    float buttonHeight = 24.0f;
    float buttonIconSize = 14.0f;
    float planNameHorizontalPadding = 8.0f;
    float planNameVerticalPadding = 2.0f;
    float planNameRounding = 4.0f;
    float rightGap = 12.0f;
    MLHELPERS_REFLECTED( (internalSpacing)(textToButtonSpacing)(buttonHorizontalPadding)(buttonHeight)(buttonIconSize)(planNameHorizontalPadding)(planNameVerticalPadding)(planNameRounding)(rightGap) )
};

struct BillingConfig
{
    std::vector<std::string> enterprisePlanCodes;
    MR::Color positiveCreditColor;
    MR::Color negativeCreditColor;
    BillingStyle style;
    MLHELPERS_REFLECTED( ("EnterprisePlanCodes", enterprisePlanCodes)("PositiveCreditColor", positiveCreditColor)("NegativeCreditColor", negativeCreditColor)("Style", style) )
};

const BillingConfig& config()
{
    return MLHelpers::getConfig<BillingConfig, "technical.Billing">();
}

WebServices::WebAuthorization::BillingState getBillingState()
{
    return WebServices::WebAuthorization::instance().getCredentials().permissions.billingState;
}

bool isEnterprisePlan( const BillingConfig& cfg, const std::string& planCode )
{
    return std::find( cfg.enterprisePlanCodes.begin(), cfg.enterprisePlanCodes.end(), planCode ) !=
        cfg.enterprisePlanCodes.end();
}

std::string formatCreditsText( int credits )
{
    // Format string keeps the msgid distinct from AboutPlugin's "Credits"
    // (acknowledgments section) so the Russian catalog can translate them differently.
    return fmt::format( f_tr( "{} Credits" ), credits );
}

float calcWidth( const WebServices::WebAuthorization::BillingState& billing, float menuScaling )
{
    if ( billing.planName.empty() && billing.planCode.empty() )
        return 0.f;

    const auto& cfg = config();
    const bool enterprise = isEnterprisePlan( cfg, billing.planCode );
    float w = 0.f;
    if ( !enterprise )
    {
        const auto credits = formatCreditsText( billing.balanceSnapshot );
        w += ImGui::CalcTextSize( credits.c_str() ).x;
        w += cfg.style.internalSpacing * menuScaling;
        w += ImGui::CalcTextSize( "|" ).x;
        w += cfg.style.internalSpacing * menuScaling;
    }
    // Plan name lives inside a pill — reserve the 2x horizontal padding too.
    w += ImGui::CalcTextSize( billing.planName.c_str() ).x + 2.f * cfg.style.planNameHorizontalPadding * menuScaling;
    w += cfg.style.textToButtonSpacing * menuScaling;

    const auto buttonLabel = s_tr( "Manage Account" );
    // buttonIconicSvg adds icon + ItemInnerSpacing + text; reserve a bit of side padding too
    w += ImGui::CalcTextSize( buttonLabel.c_str() ).x +
        ( cfg.style.buttonIconSize + 2.f * cfg.style.buttonHorizontalPadding ) * menuScaling +
        ImGui::GetStyle().ItemInnerSpacing.x;

    // Trailing gap so the widget doesn't sit flush against the neighboring header icon.
    w += cfg.style.rightGap * menuScaling;

    return w;
}

} // namespace

BillingWidget& BillingWidget::instance()
{
    static BillingWidget inst;
    return inst;
}

float BillingWidget::getWidth( float menuScaling ) const
{
    const auto billing = getBillingState();
    // returned in unscaled pixels (caller multiplies by menuScaling)
    return calcWidth( billing, menuScaling ) / std::max( menuScaling, 0.001f );
}

bool BillingWidget::draw( float menuScaling )
{
    const auto billing = getBillingState();
    if ( billing.planName.empty() && billing.planCode.empty() )
        return false;

    const auto& cfg = config();
    const bool enterprise = isEnterprisePlan( cfg, billing.planCode );
    const float buttonHeight = cfg.style.buttonHeight * menuScaling;
    // Center text vertically inside the button-height row. Using fontSize directly
    // (not CalcTextSize.y, which is the same value but reads less obviously) keeps
    // every text segment and the pill in a single coordinate system — no
    // AlignTextToFramePadding / CurrLineTextBaseOffset to reconcile against.
    const float fontSize = ImGui::GetFontSize();
    const float textYOffset = std::max( 0.f, ( buttonHeight - fontSize ) * 0.5f );

    const ImVec2 rowStart = ImGui::GetCursorPos();
    ImGui::SetCursorPos( { rowStart.x, rowStart.y + textYOffset } );

    if ( !enterprise )
    {
        const ImVec4 creditsColor = billing.balanceSnapshot >= 0 ? cfg.positiveCreditColor : cfg.negativeCreditColor;
        const auto creditsText = formatCreditsText( billing.balanceSnapshot );
        ImGui::PushStyleColor( ImGuiCol_Text, creditsColor );
        ImGui::TextUnformatted( creditsText.c_str() );
        ImGui::PopStyleColor();

        ImGui::SameLine( 0.f, cfg.style.internalSpacing * menuScaling );
        ImGui::TextUnformatted( "|" );
        ImGui::SameLine( 0.f, cfg.style.internalSpacing * menuScaling );
    }

    SI::UI::textOnBackground(
        billing.planName.c_str(), SI::UI::styleColor( cPlanNameStyle, ImGuiCol_Text ),
        { cfg.style.planNameHorizontalPadding, cfg.style.planNameVerticalPadding }, cfg.style.planNameRounding );
    ImGui::SameLine( 0.f, cfg.style.textToButtonSpacing * menuScaling );

    // The button frame is buttonHeight tall and should start at the row top, so reset
    // cursor.y from the text-centred row to the row top before drawing it.
    {
        const float curX = ImGui::GetCursorPosX();
        ImGui::SetCursorPos( { curX, rowStart.y } );
    }

    const auto buttonLabel = s_tr( "Manage Account" );
    const float textWidth = ImGui::CalcTextSize( buttonLabel.c_str() ).x;
    const float buttonWidth = textWidth +
        ( cfg.style.buttonIconSize + 2.f * cfg.style.buttonHorizontalPadding ) * menuScaling +
        ImGui::GetStyle().ItemInnerSpacing.x;

    // svg is rasterized at size it gets, so size is scaled here
    const float iconSize = cfg.style.buttonIconSize * menuScaling;
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Main, cManageAccountIcon, { iconSize, iconSize }, buttonLabel.c_str(),
             { buttonWidth, buttonHeight } ) )
    {
        MR::OpenLink( WebServices::getEnvironment().webBillingPortalUrl );
    }

    return true;
}

} // namespace SmileInspector
