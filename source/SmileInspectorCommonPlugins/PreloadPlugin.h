#pragma once

#include "exports.h"

#include "MRViewer/MRViewerPlugin.h"

// The face of the start: a fullscreen overlay with the splash while the application is not initialized, and the
// dialogs of a start that fails. What the account's look is made of - the theme, the icons, the styles, the marks - it
// registers with ConfigServiceSync, which fetches them with the account's config and initializes the application
class COREPLUGINS_CLASS PreloadPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    COREPLUGINS_API PreloadPlugin();
    virtual ~PreloadPlugin() override;

    COREPLUGINS_API static PreloadPlugin* instance();
    // Registers the files of the look with ConfigServiceSync and listens for the start. By the setup, before it starts
    // the sync; not at all where nothing is drawn (a console run), which then fetches the account's config alone
    COREPLUGINS_API void start();
private:
    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer ) override;
    virtual void shutdown() override;

    // MR::PreDrawListener override
    virtual void preDraw_() override;

    void drawOverlay_();
    // the icons are settled, the archive applied or not sent: the logos that waited go over it now
    void completeIcons_();
    // A logo goes over IconsDiff, which may carry a file of the same name: it waits until the archive is on disk.
    void applyLogoAfterIcons_( std::function<void()> apply );

    static void showErrorAndExit_( const std::string& error );
    void drawConfigErrorDialog_();
#ifndef __EMSCRIPTEN__
    void drawNoInternetDialog_();
#endif

    bool iconsArchiveApplied_ = false; // the service sent an IconsDiff, not only answered
    bool iconsSettled_ = false; // main thread only
    std::vector<std::function<void()>> logosAfterIcons_; // arrived before IconsDiff was applied, main thread only

    boost::signals2::scoped_connection dataConnection_;

    std::shared_ptr<MR::ImGuiImage> splashImage_;
    ImVec2 splashImageSize_;

    bool shortcutsEnabled_ = false; // given back once the application is initialized
    bool showConfigErrorDialog_ = false;
#ifndef __EMSCRIPTEN__
    bool showNoInternetDialog_ = false; // main thread only
#endif
};
