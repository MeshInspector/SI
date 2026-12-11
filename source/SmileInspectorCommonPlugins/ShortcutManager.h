#pragma once
#include "exports.h"

#include "MRMesh/MRphmap.h"
#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerFwd.h"

#include <functional>
#include <optional>

namespace Shortcuts
{
struct ShortcutKey
{
    int key{ 0 };
    int mod{ 0 };

    bool operator<( const ShortcutKey& other ) const
    {
        if ( key < other.key )
            return true;
        if ( key == other.key )
            return mod < other.mod;
        return false;
    }
};

// The order is what the shortcuts window lists the categories in, and cFirstRightColumnCategory below
// is where it breaks them into two columns
enum class ShortcutCategory : char
{
    Info,
    Case,
    Edit,
    View,
    Visibility,
    Measurement,
    StagePlayer,
    Movements,
    Sculpting,
    Count
};

// The first category of the right column: everything before it goes to the left one. Named rather than
// counted - half of the categories is not half of the rows, and Movements alone is a third of them.
// What matters most is listed first, so that it is on screen without scrolling
inline constexpr ShortcutCategory cFirstRightColumnCategory = ShortcutCategory::StagePlayer;

class ShortcutManager : public MR::MultiListener<MR::KeyDownListener, MR::KeyRepeatListener>
{
public:
    virtual ~ShortcutManager() = default;

    using ShortcutKey = Shortcuts::ShortcutKey;
    using Category = Shortcuts::ShortcutCategory;

    struct ShortcutCommand
    {
        Category category;
        std::string name; // name of action
        std::function<void()> action;
        // NEW: command is active only if the plugin with this name is active
        std::optional<std::string> activePluginName = std::nullopt; // empty -> always eligible
        bool repeatable = true; // shortcut shall be applied many times while the user holds the keys down
        int order = 0; // where it stands inside its category in the shortcuts window; ties fall back to the key
    };

    COREPLUGINS_API virtual void setShortcut( const ShortcutKey& key, const ShortcutCommand& command );

    using ShortcutList = std::vector<std::tuple<ShortcutKey, Category, std::string>>;
    COREPLUGINS_API const ShortcutList& getShortcutList() const;

    enum class Reason
    {
        KeyDown,
        KeyRepeat
    };

    bool isEnabled() const { return enabled_; }
    void enable( bool on ) { enabled_ = on; }

    // Shortcuts are off while any of these lives; kept apart from enable(), which the authorization dialog sets every frame
    class Suspension
    {
    public:
        explicit Suspension( std::shared_ptr<ShortcutManager> manager ) : manager_( std::move( manager ) )
        {
            if ( manager_ )
                ++manager_->suspensionCount_;
        }
        ~Suspension()
        {
            if ( manager_ )
                --manager_->suspensionCount_;
        }
        Suspension( const Suspension& ) = delete;
        Suspension& operator=( const Suspension& ) = delete;
    private:
        std::shared_ptr<ShortcutManager> manager_;
    };

    COREPLUGINS_API virtual bool processShortcut( const ShortcutKey& key, Reason = Reason::KeyDown ) const;

    COREPLUGINS_API bool onKeyDown_( int key, int modifier ) override;
    COREPLUGINS_API bool onKeyRepeat_( int key, int modifier ) override;

    COREPLUGINS_API static std::string getModifierString( int mod );
    COREPLUGINS_API static std::string getKeyString( int key );
    COREPLUGINS_API static std::string getKeyFullString( const ShortcutKey& key, bool respectKey = true );

    COREPLUGINS_API std::optional<ShortcutKey> findShortcutByName( const std::string& name ) const;

    COREPLUGINS_API void drawWindow();

    COREPLUGINS_API void clear();
protected:
    // Whether the key the shortcuts window is opened by is pressed right now. Asked from inside the
    // window: its modal swallows the key before the manager gets a chance to toggle it off
    bool isOwnShortcutPressed_() const;

    COREPLUGINS_API static int mapKeyFromKeyAndMod( const ShortcutKey& key, bool respectKeyboard );
    static ShortcutKey kayAndModFromMapKey( int mapKey ) { return { mapKey >> 6, mapKey % ( 1 << 6 ) }; }

    // CHANGED: one key can map to multiple commands (duplicates allowed)
    using ShourtcutsMap = MR::HashMap<int, std::vector<ShortcutCommand>>;
    using ShourtcutsBackMap = MR::HashMap<std::string, int>;

    bool enabled_{ true };
    int suspensionCount_{ 0 };

    ShourtcutsMap map_;
    ShourtcutsBackMap backMap_;

    mutable std::optional<ShortcutList> listCache_;

    // The frame the window was last drawn in. It tells the frame the window opens in from the rest:
    // the key that opened it is pressed in that very frame, and the window would close at once
    int lastDrawnFrame_ = -1;
};

COREPLUGINS_API void setShortcutManager( const std::shared_ptr<ShortcutManager>& shortcutManager );
COREPLUGINS_API const std::shared_ptr<ShortcutManager>& getShortcutManager();

} // namespace Shortcuts
