#include "ShortcutManager.h"

#include "PluginsManager.h"
#include "ShortcutsPlugin.h"
#include "SIUIElements.h"

#include "DataModelUtils/i18n.h"

#include "Utils/FatalErrors.h"

#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

// #pragma optimize( "", off )

namespace
{

std::shared_ptr<Shortcuts::ShortcutManager> sShortcutManager;

bool isRibbonPluginActive( const std::optional<std::string>& pluginName )
{
    if ( !pluginName )
        return false;

    auto plugin = PluginsManager::getPluginByName( *pluginName );
    if ( plugin )
    {
        return plugin->isActive();
    }
    else
    {
        Logs::warn( "Unable to find plugin '{}' in Ribbon Schema. Some error in hotkey`s configuration.", *pluginName );
        assert( false );
    }
    return false;
}

auto sGetItemCaption( const std::string& name ) -> const std::string&
{
    auto it = MR::RibbonSchemaHolder::schema().items.find( name );
    if ( it == MR::RibbonSchemaHolder::schema().items.end() )
        return name;
    return it->second.caption.empty() ? name : it->second.caption;
}

// The heading a category is listed under. A switch and not an array indexed by the enum: the array it
// replaces still carried MeshLib's names, where the sixth category is Selection, so Sculpting was
// headed "Selection " - with the trailing space and all. _t only marks the strings for the catalog,
// the caller translates them
const char* sCategoryName( const Shortcuts::ShortcutCategory category )
{
    switch ( category )
    {
    case Shortcuts::ShortcutCategory::Info:
        return _t( "Info" );
    case Shortcuts::ShortcutCategory::Case:
        return _t( "Case" );
    case Shortcuts::ShortcutCategory::Edit:
        return _t( "Edit" );
    case Shortcuts::ShortcutCategory::View:
        return _t( "View" );
    case Shortcuts::ShortcutCategory::Visibility:
        return _t( "Visibility" );
    case Shortcuts::ShortcutCategory::Measurement:
        return _t( "Measurement" );
    case Shortcuts::ShortcutCategory::StagePlayer:
        return _t( "Stage Player" );
    case Shortcuts::ShortcutCategory::Movements:
        return _t( "Movements" );
    case Shortcuts::ShortcutCategory::Sculpting:
        return _t( "Sculpting" );
    case Shortcuts::ShortcutCategory::Count:
        break;
    }

    MLHelpers::fatalError( fmt::format( "Shortcut category {} has no name", int( category ) ) );
}

} // namespace

namespace Shortcuts
{

void ShortcutManager::setShortcut( const ShortcutKey& key, const ShortcutCommand& command )
{
    auto newMapKey = mapKeyFromKeyAndMod( key, false );

    // keep unique mapping "action name -> key"
    auto [backMapIt, insertedToBackMap] = backMap_.insert( { command.name, newMapKey } );
    if ( !insertedToBackMap )
    {
        // remove previous occurrence of this action from the old key's vector
        auto oldMapKey = backMapIt->second;
        if ( auto itOld = map_.find( oldMapKey ); itOld != map_.end() )
        {
            auto& vecOld = itOld->second;
            vecOld.erase(
                std::remove_if(
                    vecOld.begin(), vecOld.end(), [&]( const ShortcutCommand& c ) { return c.name == command.name; } ),
                vecOld.end() );
            if ( vecOld.empty() )
                map_.erase( itOld );
        }
        backMapIt->second = newMapKey;
    }

    // add to the new key's vector
    auto& vec = map_[newMapKey];

    // if there is already any command on this key, warn about duplicate hotkey
    if ( !vec.empty() )
        Logs::warn( "Duplicate hotkey for {}", getKeyFullString( key, /*respectKey=*/true ) );

    // if there is a command with the same category, replace it (minimal conflict resolution)
    for ( auto& existing : vec )
    {
        if ( existing.category == command.category )
        {
            Logs::warn(
                "Overriding hotkey in the same category for {} ", getKeyFullString( key, /*respectKey=*/true ) );
            existing = command;
            listCache_ = {};
            return;
        }
    }

    vec.push_back( command );
    listCache_ = {};
}

const ShortcutManager::ShortcutList& ShortcutManager::getShortcutList() const
{
    if ( listCache_ )
        return *listCache_;

    listCache_ = ShortcutList();
    auto& listRes = *listCache_;

    // reserve approximate size
    size_t total = 0;
    for ( const auto& kv : map_ )
        total += kv.second.size();
    listRes.reserve( total );

    // Sorted with the order beside each row rather than inside it: the order decides the place but
    // is not shown, and ShortcutList is what the window reads
    struct Row
    {
        ShortcutKey key;
        Category category;
        std::string name;
        int order;
    };
    std::vector<Row> rows;
    rows.reserve( total );

    for ( const auto& [key, commands] : map_ )
        for ( const auto& command : commands )
            rows.push_back( { kayAndModFromMapKey( key ), command.category, command.name, command.order } );

    std::sort(
        rows.begin(), rows.end(),
        []( const Row& a, const Row& b )
        {
            if ( a.category != b.category )
                return a.category < b.category;

            // Left at 0 everywhere it does not matter, and then the key code decides as it always did
            if ( a.order != b.order )
                return a.order < b.order;

            return a.key < b.key;
        } );

    for ( auto& row : rows )
        listRes.emplace_back( row.key, row.category, std::move( row.name ) );

    return *listCache_;
}

bool ShortcutManager::processShortcut( const ShortcutKey& key, Reason reason ) const
{
    if ( !enabled_ || suspensionCount_ > 0 )
        return false;

    auto it = map_.find( mapKeyFromKeyAndMod( key, true ) );
    if ( it == map_.end() )
        return false;

    const auto& vec = it->second;

    // select commands by plugin activity
    auto isHotkeyUsageAllowedByAppState = [&]( const ShortcutCommand& cmd ) -> bool
    {
        if ( !cmd.activePluginName )
            return true; // generic command

        return isRibbonPluginActive( cmd.activePluginName );
    };

    // collect plugin-bound active commands and generic commands
    std::vector<const ShortcutCommand*> activePluginCommands;
    std::vector<const ShortcutCommand*> genericCommands;
    for ( const auto& cmd : vec )
    {
        if ( isHotkeyUsageAllowedByAppState( cmd ) )
            activePluginCommands.push_back( &cmd );
        else
            genericCommands.push_back( &cmd );
    }

    const ShortcutCommand* chosen = nullptr;

    if ( !activePluginCommands.empty() )
    {
        // execute only the first, error for the rest
        chosen = activePluginCommands.front();
        for ( size_t i = 1; i < activePluginCommands.size(); ++i )
        {
            Logs::error(
                "Multiple active plugin-bound commands for {} -> skipping {}",
                getKeyFullString( key, /*respectKey=*/true ), activePluginCommands[i]->name );
        }
    }
    else if ( !genericCommands.empty() )
    {
        // no active plugin-bound; fall back to generic
        if ( genericCommands.size() > 1 )
        {
            Logs::warn(
                "Ambiguous generic hotkey for {} -> taking the first ", getKeyFullString( key, /*respectKey=*/true ) );
        }
        chosen = genericCommands.front();
    }
    else
    {
        // nothing applicable
        return false;
    }

    if ( chosen && ( reason == Reason::KeyDown || chosen->repeatable ) )
    {
        Logs::info(
            "Shortcut {} process ( key {}, modifier {} )", chosen->name, getKeyString( key.key ),
            getModifierString( key.mod ) );
        chosen->action();
        return true;
    }
    return false;
}

bool ShortcutManager::onKeyDown_( int key, int modifier )
{
    return processShortcut( { key, modifier }, Reason::KeyDown );
}

bool ShortcutManager::onKeyRepeat_( int key, int modifier )
{
    return processShortcut( { key, modifier }, Reason::KeyRepeat );
}

std::string ShortcutManager::getModifierString( int mod )
{
    switch ( mod )
    {
    case GLFW_MOD_CONTROL:
        return "Ctrl";
    case GLFW_MOD_ALT:
        return "Alt";
    case GLFW_MOD_SHIFT:
        return "Shift";
    case GLFW_MOD_SUPER:
        return "Command";
    default:
        return "";
    }
}

std::string ShortcutManager::getKeyString( int key )
{
    if ( key == GLFW_KEY_DELETE )
    {
        return s_tr( "Delete" );
    }
    else if ( key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25 )
    {
        return std::string( "F" ) + std::to_string( key - GLFW_KEY_F1 + 1 );
    }
    else if ( key >= GLFW_KEY_APOSTROPHE && key <= GLFW_KEY_GRAVE_ACCENT )
    {
        return { char( key ) };
    }
    else if ( key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9 )
    {
        return s_tr( "Num " ) + std::to_string( key - GLFW_KEY_KP_0 );
    }
    else if ( key == GLFW_KEY_TAB )
    {
        return s_tr( "Tab" );
    }
    else if ( key == GLFW_KEY_HOME )
    {
        return s_tr( "Home" );
    }
    else if ( key == GLFW_KEY_END )
    {
        return s_tr( "End" );
    }
    else if ( key == GLFW_KEY_PAGE_UP )
    {
        return s_tr( "Page Up" );
    }
    else if ( key == GLFW_KEY_PAGE_DOWN )
    {
        return s_tr( "Page Down" );
    }
    else if ( key == GLFW_KEY_PAUSE )
    {
        return s_tr( "Pause" );
    }
    else if ( key == GLFW_KEY_CAPS_LOCK )
    {
        return s_tr( "Caps Lock" );
    }
    else if ( key == GLFW_KEY_BACKSPACE )
    {
        return s_tr( "Backspace" );
    }
    else if ( key == GLFW_KEY_ENTER )
    {
        return s_tr( "Enter" );
    }
    else if ( key == GLFW_KEY_SPACE )
    {
        return "Space";
    }
    else
    {
        switch ( key )
        {
        case GLFW_KEY_UP:
            return "\xef\x81\xa2";
        case GLFW_KEY_DOWN:
            return "\xef\x81\xa3";
        case GLFW_KEY_LEFT:
            return "\xef\x81\xa0";
        case GLFW_KEY_RIGHT:
            return "\xef\x81\xa1";
        default:
            assert( false );
            return "ERROR";
        }
    }
}

std::string ShortcutManager::getKeyFullString( const ShortcutKey& key, bool respectKey )
{
    std::string res;
    if ( key.mod & GLFW_MOD_ALT )
        res += getModifierString( GLFW_MOD_ALT ) + "+";
    if ( key.mod & GLFW_MOD_CONTROL )
        res += getModifierString( GLFW_MOD_CONTROL ) + "+";
    if ( key.mod & GLFW_MOD_SHIFT )
        res += getModifierString( GLFW_MOD_SHIFT ) + "+";
    if ( key.mod & GLFW_MOD_SUPER )
        res += getModifierString( GLFW_MOD_SUPER ) + "+";
    if ( respectKey )
        res += getKeyString( key.key );
    return res;
}

std::optional<ShortcutManager::ShortcutKey> ShortcutManager::findShortcutByName( const std::string& name ) const
{
    auto it = backMap_.find( name );
    if ( it == backMap_.end() )
        return {};
    return kayAndModFromMapKey( it->second );
}

bool ShortcutManager::isOwnShortcutPressed_() const
{
    const auto plugin = ShortcutsPlugin::instance();
    if ( !plugin )
        return false;

    // Whatever the config made it - the window is opened by a ribbon item, and the item name is what
    // the shortcut was registered under
    const auto shortcut = findShortcutByName( plugin->name() );
    if ( !shortcut )
        return false;

    const auto imGuiKey = ImGuiKey( GlfwToImGuiKey_Duplicate( shortcut->key ) );
    if ( imGuiKey == ImGuiKey_None )
        return false;

    // Held modifiers have to match the shortcut exactly, or Shift+F1 would close it along with F1
    int heldModifiers = 0;
    if ( ImGui::GetIO().KeyCtrl )
        heldModifiers |= GLFW_MOD_CONTROL;
    if ( ImGui::GetIO().KeyShift )
        heldModifiers |= GLFW_MOD_SHIFT;
    if ( ImGui::GetIO().KeyAlt )
        heldModifiers |= GLFW_MOD_ALT;
    if ( ImGui::GetIO().KeySuper )
        heldModifiers |= GLFW_MOD_SUPER;

    return heldModifiers == shortcut->mod && ImGui::IsKeyPressed( imGuiKey );
}

void ShortcutManager::drawWindow()
{
    const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>();
    if ( !ribbonMenu )
        return;

    // Drawn only while the window is shown, so a gap in the frames means it has just opened
    const int frame = ImGui::GetFrameCount();
    const bool openedThisFrame = lastDrawnFrame_ != frame - 1;
    lastDrawnFrame_ = frame;

    const auto& ribbonFontManager = ribbonMenu->getFontManager();

    const auto& style = ImGui::GetStyle();
    const auto menuScaling = MR::UI::scale();
    float windowWidth = 1000.0f * menuScaling;

    const auto& shortcutList = getShortcutList();
    // header size
    float windowHeight = ( 6 * MR::cDefaultItemSpacing +
                           ribbonFontManager.getFontSizeByType( MR::RibbonFontManager::FontType::Headline ) +
                           style.CellPadding.y + MR::StyleConsts::Modal::bigTitlePadding ) *
        menuScaling;
    // find max column size
    int leftNumCategories = 0;
    int rightNumCategories = 0;
    int leftNumKeys = 0;
    int rightNumKeys = 0;
    auto lastCategory = Shortcuts::ShortcutManager::Category::Count; // invalid for first one
    for ( int i = 0; i < shortcutList.size(); ++i )
    {
        const auto& [key, category, text] = shortcutList[i];
        bool right = category >= Shortcuts::cFirstRightColumnCategory;
        auto& catCounter = right ? rightNumCategories : leftNumCategories;
        auto& keyCounter = right ? rightNumKeys : leftNumKeys;
        if ( category != lastCategory )
        {
            ++catCounter;
            lastCategory = category;
        }
        ++keyCounter;
    }
    auto leftSize = ( leftNumCategories *
                          ( ribbonFontManager.getFontSizeByType( MR::RibbonFontManager::FontType::BigSemiBold ) +
                            MR::cSeparateBlocksSpacing + 2 * style.CellPadding.y ) +
                      leftNumKeys *
                          ( ribbonFontManager.getFontSizeByType( MR::RibbonFontManager::FontType::Default ) +
                            MR::cButtonPadding + 2 * MR::cDefaultItemSpacing ) ) *
        menuScaling;
    auto rightSize = ( rightNumCategories *
                           ( ribbonFontManager.getFontSizeByType( MR::RibbonFontManager::FontType::BigSemiBold ) +
                             MR::cSeparateBlocksSpacing + 2 * style.CellPadding.y ) +
                       rightNumKeys *
                           ( ribbonFontManager.getFontSizeByType( MR::RibbonFontManager::FontType::Default ) +
                             MR::cButtonPadding + 2 * MR::cDefaultItemSpacing ) ) *
        menuScaling;
    // calc window size for better positioning
    windowHeight += std::max( leftSize, rightSize );
    windowHeight += 40.0f * menuScaling; // Reserve a bit more space

    const float minHeight = 200.0f * menuScaling;

    const auto mainWindowSize = ImGui::GetMainViewport()->Size;

    windowHeight = std::clamp( windowHeight, minHeight, float( mainWindowSize.y ) - 100.0f * menuScaling );

    ImVec2 windowPos;
    windowPos.x = ( mainWindowSize.x - windowWidth ) * 0.5f;
    windowPos.y = ( mainWindowSize.y - windowHeight ) * 0.5f;

    MR::ImGuiMV::SetNextWindowPosMainViewport( windowPos, ImGuiCond_Appearing );
    ImGui::SetNextWindowSize( ImVec2( windowWidth, windowHeight ), ImGuiCond_Always );

    if ( !ImGui::IsPopupOpen( "HotKeys" ) )
        ImGui::OpenPopup( "HotKeys" );

    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding, ImVec2( MR::StyleConsts::Modal::bigTitlePadding * menuScaling, 0.0f ) );
    if ( !ImGui::BeginModalNoAnimation( "HotKeys", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar ) )
    {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::PopStyleVar();

    ImGui::SetCursorPosY( MR::StyleConsts::Modal::bigTitlePadding * menuScaling );
    // The key that opened this window closes it as well. It has to be answered here: a modal keeps
    // the keyboard to itself, so the key never reaches the manager that would toggle the window
    if ( ImGui::ModalBigTitle( _tr( "Hotkeys" ) ) || ( !openedThisFrame && isOwnShortcutPressed_() ) )
    {
        ribbonMenu->setShowShortcuts( false );

        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    // The rows are spaced by the cell padding of their tables now, so ItemSpacing is left at the usual
    // step. It is what the separator of a category measures itself against: above cSeparateBlocksSpacing
    // it adds nothing of its own, and the headings stood further apart here than in any plugin dialog
    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing, { MR::cDefaultItemSpacing * menuScaling, MR::cDefaultItemSpacing * menuScaling } );

    int lineIndexer = 0;
    auto addReadOnlyLine = [menuScaling, &style, &lineIndexer]( const std::string& line )
    {
        const auto textWidth = ImGui::CalcTextSize( line.c_str() ).x;
        // read only so const_sast should be ok
        auto itemWidth = std::max( textWidth + 2 * style.FramePadding.x, 30.0f * menuScaling );
        ImGui::PushItemWidth( itemWidth );

        auto framePaddingX = std::max( style.FramePadding.x, ( itemWidth - textWidth ) / 2.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { framePaddingX, MR::cButtonPadding * menuScaling } );
        MR::UI::inputText(
            ( "##" + line + std::to_string( ++lineIndexer ) ).c_str(), const_cast<std::string&>( line ),
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
        ImGui::PopItemWidth();
        ImGui::PopStyleVar();
    };

    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + MR::cDefaultItemSpacing * menuScaling );

    // The keys line up only when the caption column is as wide as the widest caption of that half.
    // It used to be a fixed 260 px, and a caption longer than that ran into the keys beside it
    const auto captionColumnWidth = []( const ShortcutList& list, const bool rightHalf )
    {
        float width = 0.f;
        for ( const auto& [key, category, name] : list )
        {
            if ( ( category >= Shortcuts::cFirstRightColumnCategory ) != rightHalf )
                continue;
            width = std::max( width, ImGui::CalcTextSize( sGetItemCaption( name ).c_str() ).x );
        }
        return width;
    };
    const float captionWidths[2] = {
        captionColumnWidth( shortcutList, false ), captionColumnWidth( shortcutList, true ) };

    ImGui::BeginChild( "##Hotkeys_table_chalid" );
    if ( ImGui::BeginTable( "HotKeysTable", 2, ImGuiTableFlags_SizingStretchSame ) )
    {
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { MR::cButtonPadding * menuScaling, style.FramePadding.y } );
        // A table ignores ItemSpacing between its rows, so the gap that used to separate the lines is
        // set as cell padding instead: the same 2 * cDefaultItemSpacing, half of it above and half below.
        // Horizontally it keeps the keys off the longest caption; NoPadOuterX below spends it between
        // the columns only, so it does not pile up at the left and right edges of the window
        ImGui::PushStyleVar(
            ImGuiStyleVar_CellPadding,
            { MR::cDefaultItemSpacing * menuScaling, MR::cDefaultItemSpacing * menuScaling } );
        ImGui::TableNextColumn();
        bool secondColumnStarted = false;
        lastCategory = Shortcuts::ShortcutManager::Category::Count; // invalid for first one

        // A table of its own per category, so the caption and the keys stand in columns of their own.
        // The line of a category is drawn outside it, hence the opening and closing by hand
        bool rowsTableOpen = false;
        const auto closeRowsTable = [&rowsTableOpen]()
        {
            if ( !rowsTableOpen )
                return;
            ImGui::EndTable();
            rowsTableOpen = false;
        };

        for ( int i = 0; i < shortcutList.size(); ++i )
        {
            const auto& [key, category, name] = shortcutList[i];
            const auto& caption = sGetItemCaption( name );

            if ( !secondColumnStarted && category >= Shortcuts::cFirstRightColumnCategory )
            {
                // start second column
                closeRowsTable();
                ImGui::TableNextColumn();
                ImGui::Indent();
                secondColumnStarted = true;
            }

            if ( category != lastCategory )
            {
                // The heading of a category is a section header of a dialog and looks like one: font
                // and colours come from the Separator style. Compact, because the window spaces its
                // own blocks and needs no block spacing of the ribbon on top of that
                closeRowsTable();
                SI::UI::sectionHeaderInline( _tr( sCategoryName( category ) ), true );
                lastCategory = category;
            }

            if ( !rowsTableOpen )
            {
                const std::string tableId = "##HotKeysRows" + std::to_string( int( category ) );
                if ( !ImGui::BeginTable(
                         tableId.c_str(), 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX ) )
                    continue;
                ImGui::TableSetupColumn(
                    "##caption", ImGuiTableColumnFlags_WidthFixed, captionWidths[secondColumnStarted ? 1 : 0] );
                ImGui::TableSetupColumn( "##keys", ImGuiTableColumnFlags_WidthStretch );
                rowsTableOpen = true;
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            // draw hotkey
            auto transparentColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );
            transparentColor.w *= 0.5f;
            ImGui::PushStyleColor( ImGuiCol_Text, transparentColor );
            ImGui::Text( "%s", caption.c_str() );
            ImGui::PopStyleColor();

            ImGui::TableNextColumn();

            // One height for the whole row, set from where the cell starts. Taking it from the current
            // position each time stacked the lifts: SameLine brings back the Y of the element before,
            // already lifted, so every key after a "+" sat higher than the one before it
            const float keysPosY = ImGui::GetCursorPosY() - MR::cButtonPadding * menuScaling;
            const auto drawModifier = [&]( const int modifier )
            {
                if ( !( key.mod & modifier ) )
                    return;

                ImGui::SetCursorPosY( keysPosY );
                addReadOnlyLine( Shortcuts::ShortcutManager::getModifierString( modifier ) );
                ImGui::SameLine( 0, style.ItemInnerSpacing.x );
                ImGui::SetCursorPosY( keysPosY );
                ImGui::Text( "+" );
                ImGui::SameLine( 0, style.ItemInnerSpacing.x );
            };

            drawModifier( GLFW_MOD_CONTROL );
            drawModifier( GLFW_MOD_ALT );
            drawModifier( GLFW_MOD_SHIFT );
            drawModifier( GLFW_MOD_SUPER );

            std::string keyStr = Shortcuts::ShortcutManager::getKeyString( key.key );
            bool isArrow = key.key == GLFW_KEY_UP || key.key == GLFW_KEY_DOWN || key.key == GLFW_KEY_LEFT ||
                key.key == GLFW_KEY_RIGHT;
            ImFont* font = nullptr;
            if ( isArrow )
            {
                font = ribbonFontManager.getFontByType( MR::RibbonFontManager::FontType::Icons );
                ImGui::PushFont( font, MR::cDefaultFontSize );
            }

            ImGui::SetCursorPosY( keysPosY );
            addReadOnlyLine( keyStr );

            if ( isArrow )
            {
                ImGui::PopFont();
            }
        }
        closeRowsTable();

        ImGui::PopStyleVar( 2 );
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndPopup();
}

void ShortcutManager::clear()
{
    map_.clear();
    backMap_.clear();
    listCache_ = {};
}

int ShortcutManager::mapKeyFromKeyAndMod( const ShortcutKey& key, [[maybe_unused]] bool respectKeyboard )
{
    int upperKey = key.key;
#ifndef __EMSCRIPTEN__
    if ( respectKeyboard )
    {
        std::string namedKey;
        // map key to char using system keyboard settings
        auto chars = glfwGetKeyName( key.key, glfwGetKeyScancode( key.key ) );
        if ( chars ) // null chars means that mapping failed
            namedKey = std::string( chars );
        // if mapped to latin symbol update `upperKey`
        if ( namedKey.size() == 1 && namedKey[0] >= 'a' && namedKey[0] <= 'z' )
            upperKey = int( namedKey[0] );
    }
#endif

    if ( upperKey >= 'a' && upperKey <= 'z' ) // lower
        upperKey = std::toupper( upperKey );
    return int( upperKey << 6 ) + key.mod;
}

void setShortcutManager( const std::shared_ptr<ShortcutManager>& shortcutManager )
{
    sShortcutManager = shortcutManager;
}

const std::shared_ptr<ShortcutManager>& getShortcutManager()
{
    return sShortcutManager;
}

} // namespace Shortcuts
