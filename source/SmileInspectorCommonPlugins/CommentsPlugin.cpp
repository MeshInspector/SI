#include "CommentsPlugin.h"

#include "CommentsWidget.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "DataModelUtils/CommentsService.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRConfig.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

#include <chrono>

namespace
{

CommentsPlugin* sInstance{ nullptr };

} // namespace

struct CommentsDialogStyle : public BaseDialogStyle
{
    CommentsDialogStyle()
    {
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Add comments.<br>"
                "You are able to see and leave own comments about this case.<br>"
                "<b>How:</b><br>"
                "<tab>Just enter the message and press <b>Ctrl+Enter</b>" );
        dialogHeight_ = MLHelpers::getConfig<float, "technical.Plugins.CommentsPlugin.DialogStyle.dialogHeight">();
        isResizable_ = true;
    }
    float dialogHeight() const { return scaleScreenPoint( dialogHeight_ ); };
private:
    float dialogHeight_ = 0.f;
};

CommentsPlugin::CommentsPlugin() : PluginParent( "Case Comments" )
{
    sInstance = this;
}

CommentsPlugin::~CommentsPlugin()
{
    sInstance = nullptr;
}

CommentsPlugin* CommentsPlugin::instance()
{
    return sInstance;
}

std::string CommentsPlugin::disableReason_() const
{
    if ( const auto caseOriginatedFromCMS = DataModel::checkCMSAvailable(); !caseOriginatedFromCMS )
        return caseOriginatedFromCMS.error();

    return {};
}

void CommentsPlugin::drawDialogContent_( ImGuiContext* )
{
    minimumSize_ = { getStyle().dialogWidth(), getStyle().dialogHeight() };

    // The dialog is resizable, so it does not follow its content the way the auto-sized ones do: grow it
    // by the dev-mode section itself, otherwise the section would eat the message flow.
    if ( const float extraHeight = widget_->extendedModeExtraHeight(); extraHeight != lastExtendedModeHeight_ )
    {
        dialogChangedSize_.y += extraHeight - lastExtendedModeHeight_;
        lastExtendedModeHeight_ = extraHeight;
    }

    widget_->draw(
        { ( ImGui::GetWindowWidth() - ImGui::GetCursorPosX() ),
          ( ImGui::GetWindowHeight() - ImGui::GetCursorPosY() ) } );
}

const CommentsDialogStyle& CommentsPlugin::getStyle() const
{
    return *( dynamic_cast<const CommentsDialogStyle*>( style_.get() ) );
}

bool CommentsPlugin::onSmilePluginEnable_()
{
    Logs::info( "CommentsPlugin enabled" );
    CommentsService::instance().addListener( name(), &CommentsWidget::redrawForReceivedComments );

    return true;
}

void CommentsPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CommentsDialogStyle>();
    widget_ = std::make_unique<CommentsWidget>();
}

void CommentsPlugin::drawDialog( ImGuiContext* ctx )
{
    style_->setFullScreen( ImGuiHelpers::isCompactMode() );
    SmileBasePlugin::drawDialog( ctx );
}

bool CommentsPlugin::onSmilePluginDisable_()
{
    Logs::info( "CommentsPlugin disabled" );
    CommentsService::instance().removeListener( name() );

    return true;
}

bool CommentsPlugin::onKeyUp_( int key, int modifier )
{
    if ( key == GLFW_KEY_ENTER && ( modifier & GLFW_MOD_CONTROL ) )
    {
        widget_->trySend();
        return true;
    }

    return false;
}

MR_REGISTER_RIBBON_ITEM( CommentsPlugin )
