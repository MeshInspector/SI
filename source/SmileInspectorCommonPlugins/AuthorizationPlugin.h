#pragma once
#include "exports.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRViewerPlugin.h"

#ifndef EMSCRIPTEN
class AuthorizationNativeWindow;
#endif

class AuthorizationPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    AuthorizationPlugin();
    virtual ~AuthorizationPlugin();

    COREPLUGINS_API static AuthorizationPlugin* instance();

    COREPLUGINS_API void signOut( std::function<void()> postSignOut = {} );
private:
    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    virtual void preDraw_() override;

    void drawWebAuth_();
    void drawWebAuthSignInForm_();

    void signOut_();

    bool showSignInDialog_ = false;
    bool showSignOutDialog_ = false;
    bool showForceSignOutDialog_ = false;
    std::function<void()> postSignOut_;

#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
    std::unique_ptr<AuthorizationNativeWindow> authWindowPtr_;
#endif
};

class SignOutMenuItem : public MR::RibbonMenuItem
{
public:
    SignOutMenuItem();
    virtual ~SignOutMenuItem();

    COREPLUGINS_API static SignOutMenuItem* instance();

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;

    // returns true if state of item changed
    virtual bool action() override;
};
