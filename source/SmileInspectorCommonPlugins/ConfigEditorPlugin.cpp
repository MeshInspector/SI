#include "ConfigEditorPlugin.h"

#include "DeveloperModePlugin.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/Event.h"

#include "Settings/AppConfig.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRUIStyle.h"

#include "imgui_internal.h" // ImGui::ActivateItemByID
#include <json/reader.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <iomanip>
#include <locale>
#include <sstream>

namespace
{
ConfigEditorPlugin* sInstance{ nullptr };

constexpr const char* cErrorStyle = "ConfigEditorError";
constexpr const char* cOkStyle = "ConfigEditorOk";
constexpr const char* cMatchStyle = "ConfigEditorMatch";
constexpr const char* cUnappliedStyle = "ConfigEditorUnapplied";

// AutosavePlugin reads these once, in init(), and an Apply does not reach it
constexpr std::string_view cNotLivePath = "/technical/Plugins/Autosave";

bool isNotLivePath( const std::string& path )
{
    return path.starts_with( cNotLivePath ) &&
        ( path.size() == cNotLivePath.size() || path[cNotLivePath.size()] == '/' );
}

std::string notLiveTooltip()
{
    return s_tr(
        "Read once at startup: an edit here has no effect in this session, and the edits of this editor are "
        "gone after a restart." );
}

void drawNotLiveMark()
{
    ImGui::SameLine();
    ImGui::TextDisabled( "%s", _tr( "(not applied live)" ) );
    ImGuiHelpers::setTooltipIfHovered( notLiveTooltip().c_str() );
}

bool containsCI( const std::string& hay, const std::string& needle )
{
    if ( needle.empty() )
        return false;
    const auto it = std::search(
        hay.begin(), hay.end(), needle.begin(), needle.end(),
        []( char a, char b ) { return std::tolower( (unsigned char)a ) == std::tolower( (unsigned char)b ); } );
    return it != hay.end();
}

char classify( const Json::Value& v )
{
    if ( v.isBool() )
        return 'b';
    if ( v.isString() )
        return 's';
    if ( v.isNull() )
        return 'n';
    if ( v.isDouble() )
        return 'd';
    return 'i'; // integer / other numeric
}

std::string scalarToString( const Json::Value& v )
{
    switch ( classify( v ) )
    {
    case 'b':
        return v.asBool() ? "true" : "false";
    case 's':
        return v.asString();
    case 'n':
        return "null";
    case 'd':
        {
            std::ostringstream o;
            o << std::setprecision( 12 ) << v.asDouble();
            return o.str();
        }
    default:
        return std::to_string( v.asInt64() );
    }
}

bool parseDouble( const std::string& s, double& out )
{
    // libc++ (macOS) has no floating-point std::from_chars, so parse via a classic-locale stream.
    std::istringstream ss( s );
    ss.imbue( std::locale::classic() );
    double v{};
    if ( ( ss >> v ) && ( ss >> std::ws ).eof() )
    {
        out = v;
        return true;
    }
    return false;
}

bool parseInt64( const std::string& s, long long& out )
{
    const char* b = s.c_str();
    const char* e = b + s.size();
    auto [ptr, ec] = std::from_chars( b, e, out );
    return ec == std::errc() && ptr == e;
}

// Writes the edited text back into the JSON value, preserving the original type when possible.
// On an unparseable number the raw text is stored as a string so the error surfaces on validation.
void writeBackLeaf( Json::Value& v, char type, const std::string& buf )
{
    switch ( type )
    {
    case 's':
    case 'n':
        v = buf;
        break;
    case 'd':
        {
            double d;
            if ( parseDouble( buf, d ) )
                v = d;
            else
                v = buf;
            break;
        }
    default:
        {
            long long n;
            double d;
            if ( parseInt64( buf, n ) )
                v = (Json::Int64)n;
            else if ( parseDouble( buf, d ) )
                v = d;
            else
                v = buf;
            break;
        }
    }
}

} // namespace

struct ConfigEditorStyle : public BaseDialogStyle
{
    ConfigEditorStyle()
    {
        dialogWidth_ = 780.f;
        isResizable_ = true;
    }
    float dialogHeight() const { return scaleScreenPoint( dialogHeight_ ); }
    float applyButtonWidth() const { return scaleScreenPoint( applyButtonWidth_ ); }
private:
    float dialogHeight_ = 640.f;
    float applyButtonWidth_ = 140.f;
};

ConfigEditorPlugin::ConfigEditorPlugin() : SmileBasePlugin( "Config Editor" )
{
    sInstance = this;
}

ConfigEditorPlugin::~ConfigEditorPlugin()
{
    sInstance = nullptr;
}

ConfigEditorPlugin* ConfigEditorPlugin::instance()
{
    return sInstance;
}

std::string ConfigEditorPlugin::disableReason_() const
{
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return s_tr( "Developer mode is not enabled." );
    return {};
}

bool ConfigEditorPlugin::onSmilePluginEnable_()
{
    reloadFromConfig_();
    return true;
}

void ConfigEditorPlugin::createDialogStyle_()
{
    style_ = std::make_unique<ConfigEditorStyle>();
}

void ConfigEditorPlugin::clearCaches_()
{
    leafBuffers_.clear();
    typeCache_.clear();
    matchPaths_.clear();
    forceOpenPaths_.clear();
    scrollToPath_.clear();
    matchIndex_ = -1;
    lastSearch_.clear();
    lastFoundPos_ = -1;
    pendingJumpPos_ = -1;
}

void ConfigEditorPlugin::reloadFromConfig_()
{
    text_ = AppConfig::currentJson();
    root_ = Json::Value( Json::objectValue );
    Json::CharReaderBuilder builder;
    builder["allowComments"] = true;
    builder["allowTrailingCommas"] = true;
    std::istringstream ss( text_ );
    std::string errors;
    const bool ok = !text_.empty() && Json::parseFromStream( builder, ss, &root_, &errors );
    clearCaches_();
    hasUnappliedEdits_ = false;
    statusIsError_ = !ok;
    status_ = ok ? s_tr( "Loaded current config." ) : s_tr( "Failed to read the current config." );
}

std::string ConfigEditorPlugin::editedText_() const
{
    return rawMode_ ? text_ : root_.toStyledString();
}

bool ConfigEditorPlugin::syncTextToTree_()
{
    Json::CharReaderBuilder builder;
    builder["allowComments"] = true;
    builder["allowTrailingCommas"] = true;
    std::istringstream ss( text_ );
    std::string errors;
    Json::Value parsed;
    if ( !Json::parseFromStream( builder, ss, &parsed, &errors ) )
    {
        statusIsError_ = true;
        status_ = s_tr( "JSON parse error: " ) + errors;
        return false;
    }
    root_ = std::move( parsed );
    clearCaches_();
    return true;
}

void ConfigEditorPlugin::setRawMode_( bool raw )
{
    if ( raw == rawMode_ )
        return;
    if ( raw )
    {
        text_ = root_.toStyledString();
        lastFoundPos_ = -1;
        pendingJumpPos_ = -1;
    }
    else if ( !syncTextToTree_() )
    {
        return; // keep raw mode; parse error already reported
    }
    rawMode_ = raw;
}

void ConfigEditorPlugin::applyEdits_()
{
    // between frames, as the preload lands: nothing then draws against a config newer than what it cached
    MR::CommandLoop::appendCommand( [this, editedText = editedText_()]() { applyEditsNow_( editedText ); } );
}

void ConfigEditorPlugin::applyEditsNow_( const std::string& editedText )
{
    const auto error = AppConfig::applyJson( editedText );
    if ( error.empty() )
    {
        DataModel::signal()( Event::Type::ConfigParamsChanged );
        reloadFromConfig_();
        statusIsError_ = false;
        status_ = s_tr( "Config applied and reloaded." );
    }
    else
    {
        statusIsError_ = true;
        status_ = error;
    }
}

void ConfigEditorPlugin::drawApplyButton_()
{
    const float applyButtonWidth = dynamic_cast<ConfigEditorStyle&>( *style_ ).applyButtonWidth();
    ImGui::SameLine();
    ImGui::SetCursorPosX(
        ImGui::GetCursorPosX() + std::max( 0.f, ImGui::GetContentRegionAvail().x - applyButtonWidth ) );
    const std::string disableReason = hasUnappliedEdits_ ? std::string{} : s_tr( "There are no edits to apply." );
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, _tr( "Apply" ), { applyButtonWidth, 0.f },
             _tr( "Makes the edited config the live one. Edits have no effect until it is pressed." ),
             disableReason.c_str() ) )
        applyEdits_();
}

void ConfigEditorPlugin::drawActionsRow_()
{
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Reload from current config" ), {} ) )
        reloadFromConfig_();
    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Validate" ), {} ) )
    {
        const auto error = AppConfig::validateJson( editedText_() );
        statusIsError_ = !error.empty();
        status_ = error.empty() ? s_tr( "Config is valid." ) : error;
    }
    ImGui::SameLine();
    bool raw = rawMode_;
    if ( SI::UI::checkbox( _tr( "Raw JSON" ), &raw ) )
        setRawMode_( raw );
    drawApplyButton_();
}

void ConfigEditorPlugin::drawSearchRow_()
{
    ImGui::SetNextItemWidth( 240.f * MR::UI::scale() );
    if ( MR::UI::inputText( "##configSearch", search_, ImGuiInputTextFlags_EnterReturnsTrue ) )
        doFind_( true );
    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Find next" ), {} ) )
        doFind_( true );
    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Find prev" ), {} ) )
        doFind_( false );
}

void ConfigEditorPlugin::drawStatus_()
{
    if ( hasUnappliedEdits_ )
    {
        HelpersUI::WithStyle unappliedStyle( cUnappliedStyle );
        ImGui::TextWrapped( "%s", _tr( "Edits are not in effect yet: press Apply to make them live." ) );
    }
    if ( !status_.empty() )
    {
        HelpersUI::WithStyle statusStyle( statusIsError_ ? cErrorStyle : cOkStyle );
        ImGui::TextWrapped( "%s", status_.c_str() );
    }
}

void ConfigEditorPlugin::drawToolbar_()
{
    drawActionsRow_();
    drawSearchRow_();
    drawStatus_();
}

void ConfigEditorPlugin::drawLeaf_( const char* label, Json::Value& value, const std::string& path )
{
    const std::string currentMatch =
        ( matchIndex_ >= 0 && matchIndex_ < (int)matchPaths_.size() ) ? matchPaths_[matchIndex_] : std::string{};
    const bool isMatch = ( path == currentMatch );

    {
        std::optional<HelpersUI::WithStyle> matchStyle;
        if ( isMatch )
            matchStyle.emplace( cMatchStyle );
        ImGui::TextUnformatted( label );
    }
    if ( isNotLivePath( path ) )
        drawNotLiveMark();

    ImGui::SameLine();

    char& type = typeCache_.try_emplace( path, classify( value ) ).first->second;
    const std::string id = "##v" + path;
    ImGui::SetNextItemWidth( -FLT_MIN );
    if ( type == 'b' )
    {
        bool b = value.asBool();
        if ( SI::UI::checkbox( id.c_str(), &b ) )
        {
            value = b;
            hasUnappliedEdits_ = true;
        }
    }
    else
    {
        auto& buf = leafBuffers_.try_emplace( path, scalarToString( value ) ).first->second;
        if ( MR::UI::inputText( id.c_str(), buf ) )
        {
            writeBackLeaf( value, type, buf );
            hasUnappliedEdits_ = true;
        }
    }

    if ( isMatch && !scrollToPath_.empty() && path == scrollToPath_ )
    {
        ImGui::SetScrollHereY();
        scrollToPath_.clear();
    }
}

void ConfigEditorPlugin::drawNode_( const char* label, Json::Value& value, const std::string& path )
{
    const bool isContainer = value.isObject() || value.isArray();
    if ( !isContainer )
    {
        drawLeaf_( label, value, path );
        return;
    }

    const std::string currentMatch =
        ( matchIndex_ >= 0 && matchIndex_ < (int)matchPaths_.size() ) ? matchPaths_[matchIndex_] : std::string{};
    const bool isMatch = ( path == currentMatch );

    if ( applyForceOpen_ && forceOpenPaths_.count( path ) )
        ImGui::SetNextItemOpen( true );

    const bool notLive = isNotLivePath( path );
    const std::string header = std::string( label ) + ( value.isArray() ? "  []" : "  {}" ) +
        ( notLive ? "  " + s_tr( "(not applied live)" ) : std::string{} );
    bool open = false;
    {
        std::optional<HelpersUI::WithStyle> matchStyle;
        if ( isMatch )
            matchStyle.emplace( cMatchStyle );
        open = ImGui::TreeNodeEx( path.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth, "%s", header.c_str() );
    }
    if ( notLive )
        ImGuiHelpers::setTooltipIfHovered( notLiveTooltip().c_str() );

    if ( path == scrollToPath_ )
    {
        ImGui::SetScrollHereY();
        scrollToPath_.clear();
    }

    if ( !open )
        return;

    if ( value.isObject() )
    {
        for ( const auto& key : value.getMemberNames() )
            drawNode_( key.c_str(), value[key], path + "/" + key );
    }
    else
    {
        for ( Json::ArrayIndex i = 0; i < value.size(); ++i )
        {
            const std::string idx = "[" + std::to_string( i ) + "]";
            drawNode_( idx.c_str(), value[i], path + "/" + idx );
        }
    }
    ImGui::TreePop();
}

void ConfigEditorPlugin::drawTree_( const ImVec2& size )
{
    ImGui::BeginChild( "##configTree", size, ImGuiChildFlags_Borders );
    if ( root_.isObject() && !root_.getMemberNames().empty() )
    {
        for ( const auto& key : root_.getMemberNames() )
            drawNode_( key.c_str(), root_[key], "/" + key );
    }
    else
    {
        ImGui::TextUnformatted( "(empty or invalid config)" );
    }
    ImGui::EndChild();
    applyForceOpen_ = false;
}

void ConfigEditorPlugin::drawRaw_( const ImVec2& size )
{
    const char* id = "##configText";
    // SetKeyboardFocusHere() is unreliable for a multiline input (internal child window),
    // so activate the item explicitly: it enters edit mode next frame, which lets the
    // CallbackAlways handler place the caret and scroll to the pending match.
    if ( focusEditor_ )
    {
        ImGui::ActivateItemByID( ImGui::GetID( id ) );
        focusEditor_ = false;
    }
    if ( MR::UI::inputTextMultiline(
             id, text_, size, ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_AllowTabInput,
             &ConfigEditorPlugin::searchJumpCallback_, this ) )
        hasUnappliedEdits_ = true;
}

void ConfigEditorPlugin::drawDialogContent_( ImGuiContext* )
{
    auto& style = dynamic_cast<ConfigEditorStyle&>( *style_ );
    minimumSize_ = { style.dialogWidth(), style.dialogHeight() };

    drawToolbar_();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if ( rawMode_ )
        drawRaw_( avail );
    else
        drawTree_( avail );
}

void ConfigEditorPlugin::collectMatches_( const char* key, const Json::Value& value, const std::string& path )
{
    const bool isContainer = value.isObject() || value.isArray();
    bool matched = containsCI( key, search_ );
    if ( !matched && !isContainer )
        matched = containsCI( scalarToString( value ), search_ );
    if ( matched )
        matchPaths_.push_back( path );

    if ( value.isObject() )
    {
        for ( const auto& k : value.getMemberNames() )
            collectMatches_( k.c_str(), value[k], path + "/" + k );
    }
    else if ( value.isArray() )
    {
        for ( Json::ArrayIndex i = 0; i < value.size(); ++i )
        {
            const std::string idx = "[" + std::to_string( i ) + "]";
            collectMatches_( idx.c_str(), value[i], path + "/" + idx );
        }
    }
}

void ConfigEditorPlugin::buildMatches_()
{
    matchPaths_.clear();
    matchIndex_ = -1;
    if ( root_.isObject() )
    {
        for ( const auto& key : root_.getMemberNames() )
            collectMatches_( key.c_str(), root_[key], "/" + key );
    }
}

void ConfigEditorPlugin::jumpToMatch_( int index )
{
    if ( matchPaths_.empty() )
        return;
    matchIndex_ = ( index % (int)matchPaths_.size() + (int)matchPaths_.size() ) % (int)matchPaths_.size();
    scrollToPath_ = matchPaths_[matchIndex_];

    forceOpenPaths_.clear();
    std::string prefix;
    std::stringstream ss( scrollToPath_ );
    std::string seg;
    while ( std::getline( ss, seg, '/' ) )
    {
        if ( seg.empty() )
            continue;
        prefix += "/" + seg;
        forceOpenPaths_.insert( prefix );
    }
    applyForceOpen_ = true;

    statusIsError_ = false;
    status_ = fmt::format( "{} / {}", matchIndex_ + 1, matchPaths_.size() );
}

void ConfigEditorPlugin::doFind_( bool forward )
{
    if ( search_.empty() )
        return;

    if ( rawMode_ )
    {
        size_t pos = std::string::npos;
        if ( forward )
        {
            const size_t from = ( lastFoundPos_ < 0 ) ? 0 : size_t( lastFoundPos_ ) + 1;
            pos = text_.find( search_, from );
            if ( pos == std::string::npos )
                pos = text_.find( search_ );
        }
        else if ( lastFoundPos_ <= 0 )
            pos = text_.rfind( search_ );
        else
        {
            pos = text_.rfind( search_, size_t( lastFoundPos_ ) - 1 );
            if ( pos == std::string::npos )
                pos = text_.rfind( search_ );
        }

        if ( pos == std::string::npos )
        {
            statusIsError_ = true;
            status_ = s_tr( "Not found: " ) + search_;
            return;
        }
        lastFoundPos_ = int( pos );
        pendingJumpPos_ = int( pos );
        pendingJumpLen_ = int( search_.size() );
        focusEditor_ = true;
        statusIsError_ = false;
        status_ = {};
        return;
    }

    if ( search_ != lastSearch_ )
    {
        buildMatches_();
        lastSearch_ = search_;
    }
    if ( matchPaths_.empty() )
    {
        statusIsError_ = true;
        status_ = s_tr( "Not found: " ) + search_;
        return;
    }
    jumpToMatch_( matchIndex_ + ( forward ? 1 : -1 ) );
}

int ConfigEditorPlugin::searchJumpCallback_( ImGuiInputTextCallbackData* data )
{
    auto* self = static_cast<ConfigEditorPlugin*>( data->UserData );
    if ( self && self->pendingJumpPos_ >= 0 && self->pendingJumpPos_ <= data->BufTextLen )
    {
        const int start = self->pendingJumpPos_;
        const int end = std::min( start + self->pendingJumpLen_, data->BufTextLen );
        data->CursorPos = end;
        data->SelectionStart = start;
        data->SelectionEnd = end;
        self->pendingJumpPos_ = -1;
    }
    return 0;
}

MR_REGISTER_RIBBON_ITEM( ConfigEditorPlugin )
