#include "TaskStatusPlugin.h"

#include "DeveloperModePlugin.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRRibbonFontHolder.h"

namespace
{

TaskStatusPlugin* sInstance_ = nullptr;

static constexpr float cTaskWidth = 320.0f;
static constexpr float cTaskHeight = 20.0f;
static constexpr float cWindowPadding = 8.0f;
static constexpr float cWindowRounding = 8.0f;
static constexpr float cWindowBorderWidth = 2.f;
static constexpr float cTaskWindowPaddingX = 8.0f;
static constexpr float cTaskWindowPaddingY = 4.0f;
static constexpr float cTaskGap = 2.0f;
static constexpr float cActivityButtonSizeX = 28.0f;
static constexpr float cActivityButtonSizeY = 28.0f;

bool sIsActive()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        return true;
    }
    return MLHelpers::getConfig<bool, "technical.Plugins.TaskStatusPlugin.Enable">();
}

bool sIsTaskWithStateExists( const std::vector<TaskManager::TaskInfo>& tasks, const TaskManager::TaskState state )
{
    for ( const auto& task : tasks )
    {
        if ( task.state == state )
            return true;
    }
    return false;
}

} // namespace

void TaskStatus::draw()
{
    auto tasks = TaskManager::instance().getTasksInfo();
    if ( tasks.empty() )
        return;

    TaskManager::TaskState state;
    if ( sIsTaskWithStateExists( tasks, TaskManager::TaskState::Running ) )
        state = TaskManager::TaskState::Running;
    else if ( sIsTaskWithStateExists( tasks, TaskManager::TaskState::Failed ) )
        state = TaskManager::TaskState::Failed;
    else if ( sIsTaskWithStateExists( tasks, TaskManager::TaskState::Finished ) )
        state = TaskManager::TaskState::Finished;
    else if ( sIsTaskWithStateExists( tasks, TaskManager::TaskState::Canceled ) )
        state = TaskManager::TaskState::Canceled;
    else if ( sIsTaskWithStateExists( tasks, TaskManager::TaskState::Canceling ) )
        state = TaskManager::TaskState::Canceling;
    else
        state = TaskManager::TaskState::Pending;

    drawActivityButton_( state );

    // std::reverse( tasks.begin(), tasks.end() );

    if ( drawTasks_ )
    {
        const auto availRect = getMenuProperties().availableRect;
        const float menuScaling = MR::UI::scale();

        const float padding = cWindowPadding * menuScaling;
        float taskHeight = cTaskHeight * menuScaling;
        float taskWidth = cTaskWidth * menuScaling;

        const float x = availRect.max.x - padding - taskWidth;
        const float y = availRect.max.y - padding - ( cActivityButtonSizeY + cTaskGap ) * menuScaling;
        ImVec2 currentPos( x, y );

        for ( int i = 0; i < (int)tasks.size(); ++i )
        {
            drawTask_( tasks[i], i, currentPos, taskWidth, taskHeight );
            currentPos.y -= cTaskGap * menuScaling;
        }
    }
}

void TaskStatus::drawActivityButton_( const TaskManager::TaskState state )
{
    const float menuScaling = MR::UI::scale();
    const auto windowSize = ImVec2( cActivityButtonSizeX, cActivityButtonSizeY ) * menuScaling;

    const auto availRect = getMenuProperties().availableRect;
    const float padding = cWindowPadding * menuScaling;
    const float x = availRect.max.x - padding - windowSize.x;
    const float y = availRect.max.y - padding - windowSize.y;

    MR::ImGuiMV::SetNextWindowPosMainViewport( { x, y }, ImGuiCond_Always );
    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    std::string name = "##ActivityButton";
    ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, cWindowRounding * menuScaling );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 0, 0 ) );
    auto windowBgColor = MR::ColorTheme::getViewportColor( MR::ColorTheme::ViewportColorsType::Borders );
    if ( MR::ColorTheme::getPreset() == MR::ColorTheme::Preset::Dark )
        windowBgColor = windowBgColor.scaledAlpha( 0.5f );
    ImGui::PushStyleColor( ImGuiCol_WindowBg, windowBgColor.scaledAlpha( 0.6f ).getUInt32() );

    ImGui::Begin( name.c_str(), nullptr, flags );

    auto window = ImGui::GetCurrentContext()->CurrentWindow;

    // status circle
    auto circlePos = ImGui::GetCursorScreenPos();
    const float radius = 10.f * menuScaling;

    circlePos.x += cActivityButtonSizeX * 0.5f * menuScaling;
    circlePos.y += cActivityButtonSizeY * 0.5f * menuScaling;

    const ImU32 stateColor = getTaskStateColor( state );
    auto drawList = window->DrawList;
    drawList->AddCircleFilled( circlePos, radius, stateColor );

    if ( ImGui::IsWindowHovered() )
    {
        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) )
        {
            drawTasks_ = !drawTasks_;
        }
        drawList->PushClipRectFullScreen();
        const ImU32 color = ImGui::GetColorU32( ImGuiCol_Text );
        drawList->AddRect(
            window->Rect().Min, window->Rect().Max, color, cWindowRounding * menuScaling, 0,
            cWindowBorderWidth * menuScaling );
        drawList->PopClipRect();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar( 3 );
}

void TaskStatus::drawTask_(
    const TaskManager::TaskInfo& task, const int index, ImVec2& currentPos, const float width, const float /*height*/ )
{
    MR::ImGuiMV::SetNextWindowPosMainViewport( currentPos, ImGuiCond_Always, ImVec2( 0.f, 1.0f ) );
    ImGui::SetNextWindowSize( ImVec2( width, 0.f ), ImGuiCond_Always );

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove;

    const std::string name = "##taskInfo" + std::to_string( index );
    const ImVec2 padding = { cTaskWindowPaddingX * MR::UI::scale(), cTaskWindowPaddingY * MR::UI::scale() };

    ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, cWindowRounding * MR::UI::scale() );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, padding );

    auto windowBgColor = MR::ColorTheme::getViewportColor( MR::ColorTheme::ViewportColorsType::Borders );
    if ( MR::ColorTheme::getPreset() == MR::ColorTheme::Preset::Dark )
        windowBgColor = windowBgColor.scaledAlpha( 0.6f );

    ImGui::PushStyleColor( ImGuiCol_WindowBg, windowBgColor.getUInt32() );

    ImGui::Begin( name.c_str(), nullptr, flags );

    auto window = ImGui::GetCurrentContext()->CurrentWindow;
    auto drawList = window->DrawList;

    // status circle
    auto circlePos = ImGui::GetCursorScreenPos();
    const float radius = 4 * MR::UI::scale();

    MR::RibbonFontHolder boldFont( MR::RibbonFontManager::FontType::SemiBold );
    const auto bigFontSize =
        MR::RibbonFontManager::getFontSizeByType( MR::RibbonFontManager::FontType::SemiBold ) * MR::UI::scale();

    circlePos.x += radius;
    circlePos.y += bigFontSize * 0.5f + radius;
    circlePos.y += window->Scroll.y;

    const ImU32 stateColor = getTaskStateColor( task.state );
    drawList->AddCircleFilled( circlePos, radius, stateColor );

    const ImVec2 contentShift = ImVec2( 26.0f * MR::UI::scale(), radius );

    // header = task name
    const auto backupCursorPos = ImGui::GetCursorPos();
    ImGui::SetCursorPosX( contentShift.x );
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + contentShift.y );

    const bool needDrawButton = task.state == TaskManager::TaskState::Running ||
        task.state == TaskManager::TaskState::Canceling || TaskManager::instance().isRestartTaskAvailable( task.id );

    const float btnWidth = needDrawButton ? 70.0f * MR::UI::scale() : 0.0f;

    const auto backupWorkRect = window->WorkRect.Max;
    if ( needDrawButton )
        window->WorkRect.Max.x -= btnWidth + 12.0f * MR::UI::scale();

    ImGui::TextWrapped( "%s", task.name.c_str() );
    window->WorkRect.Max = backupWorkRect;

    boldFont.popFont();

    // draw button
    bool drawStateTooltip = true;
    if ( needDrawButton )
    {
        ImGui::SetCursorPos( { width - btnWidth - padding.x, backupCursorPos.y } );
        if ( task.state == TaskManager::TaskState::Running )
        {
            if ( SI::UI::button( SI::UI::ButtonType::Cancel, _tr( "Cancel" ), { btnWidth, 0.f } ) )
            {
                TaskManager::instance().stopTask( task.id );
            }
        }
        else if ( task.state == TaskManager::TaskState::Canceling )
        {
            ImGui::BeginDisabled();
            if ( SI::UI::button( SI::UI::ButtonType::Cancel, _tr( "Canceling..." ), { btnWidth, 0.f } ) )
            {
            }
            ImGui::EndDisabled();
        }
        else
        {
            if ( SI::UI::button( SI::UI::ButtonType::Main, _tr( "Restart" ), { btnWidth, 0.f } ) )
            {
                TaskManager::instance().restartTask( task.id );
            }
        }

        if ( ImGui::IsItemHovered() )
            drawStateTooltip = false;
    }

    // hover outline
    const bool isHovered = ImGui::IsWindowHovered();
    if ( isHovered )
    {
        auto windRect = window->Rect();
        drawList->PushClipRectFullScreen();
        drawList->AddRect(
            windRect.Min, windRect.Max, ImGui::GetColorU32( ImGuiCol_Text ), 4.0f * MR::UI::scale(), 0,
            2.0f * MR::UI::scale() );
        drawList->PopClipRect();

        if ( drawStateTooltip )
        {
            HelpersUI::WithStyle styleGuard( "InfoTooltip" );
            ImGui::BeginTooltip();

            ImGui::Text( "%s", getTaskStateText( task.state ).c_str() );

            ImGui::EndTooltip();
        }
    }

    currentPos.y -= window->Size.y;

    ImGui::End();

    ImGui::PopStyleColor();
    ImGui::PopStyleVar( 3 );
}

ImU32 TaskStatus::getTaskStateColor( const TaskManager::TaskState state )
{
    switch ( state )
    {
    case TaskManager::TaskState::Running:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Running">().getUInt32();
    case TaskManager::TaskState::Finished:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Finished">()
            .getUInt32();
    case TaskManager::TaskState::Canceled:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Canceled">()
            .getUInt32();
    case TaskManager::TaskState::Canceling:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Canceling">()
            .getUInt32();
    case TaskManager::TaskState::Failed:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Failed">().getUInt32();
    case TaskManager::TaskState::Pending:
    default:
        return MLHelpers::getConfig<MR::Color, "technical.Plugins.TaskStatusPlugin.StatusColors.Pending">().getUInt32();
    }
}

std::string TaskStatus::getTaskStateText( const TaskManager::TaskState state )
{
    switch ( state )
    {
    case TaskManager::TaskState::Running:
        return s_tr( "Running..." );
    case TaskManager::TaskState::Finished:
        return s_tr( "Finished" );
    case TaskManager::TaskState::Failed:
        return s_tr( "Failed" );
    case TaskManager::TaskState::Canceled:
        return s_tr( "Canceled" );
    case TaskManager::TaskState::Canceling:
        return s_tr( "Canceling..." );
    case TaskManager::TaskState::Pending:
    default:
        return s_tr( "Pending" );
    }
}

TaskStatusPlugin::TaskStatusPlugin()
{
    sInstance_ = this;
}

TaskStatusPlugin::~TaskStatusPlugin()
{
    sInstance_ = nullptr;
}

void TaskStatusPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );
}

void TaskStatusPlugin::shutdown()
{
    disconnect();
}

void TaskStatusPlugin::preDraw_()
{
    if ( !sIsActive() )
        return;

    taskStatus_.draw();
}

MRVIEWER_PLUGIN_REGISTRATION( TaskStatusPlugin )
