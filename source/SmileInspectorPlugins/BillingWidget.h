#pragma once
#include "exports.h"

namespace SmileInspector
{

// Renders the billing strip in the application top header:
//   "[X] Credits | <Plan Name>"  +  green "Manage Account" button.
// For plans listed in technical.Billing.EnterprisePlanCodes, only the plan
// name is shown (no credits).
class BillingWidget
{
public:
    SMILEINSPECTORPLUGINS_API static BillingWidget& instance();

    // Draws the widget at the current ImGui cursor position. menuScaling matches
    // MR::UI::scale(). Returns true if anything was drawn.
    SMILEINSPECTORPLUGINS_API bool draw( float menuScaling );

    // Width reserved by the widget in unscaled pixels (returns 0 when nothing
    // to show, e.g. before the permissions response arrives).
    SMILEINSPECTORPLUGINS_API float getWidth( float menuScaling ) const;
private:
    BillingWidget() = default;
};

} // namespace SmileInspector
