#pragma once

#include "SmileBasePlugin.h"

#include <json/value.h>

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

struct ImGuiInputTextCallbackData;

// Developer tool: view/edit the current effective application config, validate it and reload it live.
// The config is shown as a collapsible JSON tree (top-level keys are foldable chapters); a raw-text mode
// is available for free-form edits. A search box expands and jumps to matches.
class ConfigEditorPlugin : public SmileBasePlugin
{
public:
    ConfigEditorPlugin();
    virtual ~ConfigEditorPlugin();

    static ConfigEditorPlugin* instance();

    virtual bool blocking() const override { return false; }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void createDialogStyle_() override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void reloadFromConfig_();
    std::string editedText_() const;
    void clearCaches_();
    bool syncTextToTree_();
    void setRawMode_( bool raw );

    void applyEdits_();
    void applyEditsNow_( const std::string& editedText );

    void drawToolbar_();
    void drawActionsRow_();
    void drawApplyButton_();
    void drawSearchRow_();
    void drawStatus_();
    void drawTree_( const ImVec2& size );
    void drawNode_( const char* label, Json::Value& value, const std::string& path );
    void drawLeaf_( const char* label, Json::Value& value, const std::string& path );
    void drawRaw_( const ImVec2& size );

    void doFind_( bool forward );
    void buildMatches_();
    void collectMatches_( const char* key, const Json::Value& value, const std::string& path );
    void jumpToMatch_( int index );
    static int searchJumpCallback_( ImGuiInputTextCallbackData* data );

    Json::Value root_;
    bool rawMode_ = false;
    std::string text_;

    std::string search_;
    std::string lastSearch_;
    std::string status_;
    bool statusIsError_ = false;
    bool hasUnappliedEdits_ = false;

    // Tree editing caches, keyed by node path.
    std::unordered_map<std::string, std::string> leafBuffers_;
    std::unordered_map<std::string, char> typeCache_;

    // Tree search navigation.
    std::vector<std::string> matchPaths_;
    int matchIndex_ = -1;
    std::string scrollToPath_;
    std::set<std::string> forceOpenPaths_;
    bool applyForceOpen_ = false;

    // Raw-mode search jump (consumed by the input callback).
    int pendingJumpPos_ = -1;
    int pendingJumpLen_ = 0;
    int lastFoundPos_ = -1;
    bool focusEditor_ = false;
};
