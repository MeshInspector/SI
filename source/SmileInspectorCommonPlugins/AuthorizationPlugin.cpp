#include "AuthorizationPlugin.h"

#include "AuthorizationUI.h"
#include "PluginsManager.h"
#include "ShortcutManager.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIShowModal.h"
#include "UIUtils.h"

#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRViewer/exports.h"
#include "MRViewer/MRRibbonRegisterItem.h"

#ifdef EMSCRIPTEN
#include <emscripten.h>
#else
#include "AuthorizationNativeWindow.h"
#endif

namespace
{

constexpr char AUTH_WINDOW[] = "Auth window";

AuthorizationPlugin* sInstance{ nullptr };
SignOutMenuItem* sInstanceSignOutMenuItem{ nullptr };

#ifndef EMSCRIPTEN
bool isNativeAuthorizationEnabled()
{
    // both keys are read on every platform, or the other's would count as an unused field of the config
    const bool useNativeAuthorizationInWindow =
        MLHelpers::getConfig<bool, "technical.WebServices.UseNativeAuthorizationInWindow">();
    const bool useNativeAuthorizationInWindowMac =
        MLHelpers::getConfig<bool, "technical.WebServices.UseNativeAuthorizationInWindowMac">();
    Logs::info(
        "Use native authorization: {}, on macOS: {}", useNativeAuthorizationInWindow,
        useNativeAuthorizationInWindowMac );

    if ( !WebServices::getWebAuthorizationParams().UseBrowserAuthorization )
        return true;

#if defined( _WIN32 )
    return useNativeAuthorizationInWindow;
#elif defined( __APPLE__ )
    // the browser's sign-in comes back as a deep link, which macOS hands over by Apple Event (ProcessDeepLinkMac)
    return useNativeAuthorizationInWindowMac;
#else
    return true;
#endif
}
#endif

} // namespace

AuthorizationPlugin::AuthorizationPlugin()
{
    sInstance = this;
}

AuthorizationPlugin::~AuthorizationPlugin()
{
    sInstance = nullptr;
}

AuthorizationPlugin* AuthorizationPlugin::instance()
{
    return sInstance;
}

void AuthorizationPlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    MR::MultiListener<MR::PreDrawListener>::connect( viewer, 100 );
#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
    if ( isNativeAuthorizationEnabled() )
        authWindowPtr_ = std::make_unique<AuthorizationNativeWindow>();
#endif
}

void AuthorizationPlugin::shutdown()
{
    MR::MultiListener<MR::PreDrawListener>::disconnect();
}

void AuthorizationPlugin::preDraw_()
{
    if ( !WebServices::isWebAuthorizationEnabled() )
        return;

    // nobody to answer it; and the sign-in form reopens its popup every frame, closing a progress bar's one, whose
    // post-processing then never runs
    if ( WebServices::WebAuthorization::instance().isUnattended() )
        return;

#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
    if ( authWindowPtr_ && authWindowPtr_->draw() )
        return;
#endif

    if ( WebServices::WebAuthorization::instance().checkPublicTokenValid() ||
         !CaseManagement::getOpenCaseRequest().publicToken.empty() )
        return;

    showSignInDialog_ = !WebServices::WebAuthorization::instance().checkRefreshTokenExists();
    if ( !showSignInDialog_ )
        showForceSignOutDialog_ = WebServices::WebAuthorization::instance().checkRefreshTokenExpired();

    if ( showSignInDialog_ || showForceSignOutDialog_ || showSignOutDialog_ )
    {
        if ( const auto scm = Shortcuts::getShortcutManager() )
        {
            if ( scm->isEnabled() )
                scm->enable( false );
        }
    }
    else
    {
        if ( const auto scm = Shortcuts::getShortcutManager() )
        {
            if ( !scm->isEnabled() )
                scm->enable( true );
        }
    }

    if ( showSignInDialog_ )
    {
#ifdef EMSCRIPTEN
        showSignInDialog_ = false;
#else
#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
        if ( authWindowPtr_ )
            authWindowPtr_->signIn();
        else
#endif
            drawWebAuth_();
#endif // EMSCRIPTEN
        /* showSignInDialog_ = HelpersUI::ImGuiDrawModalDialog(
        HelpersUI::ModalDialogType::YesNo, "Sign In Required",
        "You are not authorized. Do you want Sign In via browser?",
        []() { (void)WebServices::WebAuthorization::instance().authorize( true ); } );
        */
    }

    if ( showForceSignOutDialog_ )
    {
        static const std::string message = s_tr( "Session expired. Please sign in again." );
        showForceSignOutDialog_ = HelpersUI::ImGuiDrawModalDialog(
            HelpersUI::ModalDialogType::Ok, s_tr( "Relogin" ), message, [this]() { signOut_(); } );
    }

    if ( showSignOutDialog_ )
    {
        std::string message;
        if ( DataModel::isCaseOpened() )
            message = s_tr( "Case will be closed and you will be signed out. Continue?" );
        else
            message = s_tr( "You will be signed out. Continue?" );

        showSignOutDialog_ = HelpersUI::ImGuiDrawModalDialog(
            HelpersUI::ModalDialogType::YesNo, s_tr( "Sign Out" ), message,
            [this]() { PluginsManager::finalizeCaseAndDo( [this]() { signOut_(); } ); } );
    }
}

void AuthorizationPlugin::signOut( std::function<void()> postSignOut )
{
    showSignOutDialog_ = true;
    postSignOut_ = std::move( postSignOut );
}

void AuthorizationPlugin::signOut_()
{
    WebServices::WebAuthorization::instance().signOut();
    if ( postSignOut_ )
        postSignOut_();

#ifdef EMSCRIPTEN
    // Only the Cognito distributions serve /signout - it is a Lambda@Edge behaviour, not a file,
    // so elsewhere it 404s into the bootstrap page and hangs there.
    EM_ASM( {
        var auth = window.SmileInspectorAuth;
        if ( auth && auth.signOut )
            auth.signOut();
        else
            window.location.replace( '/signout' );
    } );
#else
    showSignInDialog_ = true;
#endif
}

void AuthorizationPlugin::drawWebAuth_()
{
    SI::UI::Auth::drawBackground();
    if ( SI::UI::Auth::beginCard( AUTH_WINDOW ) )
    {
        drawWebAuthSignInForm_();
        SI::UI::Auth::endCard();
    }
}

void AuthorizationPlugin::drawWebAuthSignInForm_()
{
    namespace Auth = SI::UI::Auth;

    Auth::logo();
    Auth::gap( 40.0f );
    Auth::title( s_tr( "Sign In" ) );
    Auth::gap( 32.0f );

#ifdef EMSCRIPTEN
    const std::string text = s_tr( "Sign In" );
#else
    const std::string text = s_tr( "Sign In via browser" );
#endif
    if ( Auth::mainButton( text.c_str() ) )
    {
        (void)WebServices::WebAuthorization::instance().authorize( true );
    }
    Auth::gap( 8.0f );
}

#ifndef PATIENT_VIEWER
MRVIEWER_PLUGIN_REGISTRATION( AuthorizationPlugin )
#endif

SignOutMenuItem::SignOutMenuItem() : MR::RibbonMenuItem( "SignOut" )
{
    sInstanceSignOutMenuItem = this;
}

SignOutMenuItem::~SignOutMenuItem()
{
    sInstanceSignOutMenuItem = nullptr;
}

SignOutMenuItem* SignOutMenuItem::instance()
{
    return sInstanceSignOutMenuItem;
}

std::string SignOutMenuItem::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( !WebServices::isWebAuthorizationEnabled() )
    {
        return s_tr( "Authorization is disabled." );
    }
    if ( !WebServices::WebAuthorization::instance().checkRefreshTokenExists() )
    {
        return s_tr( "Authorization is not completed." );
    }
    return {};
}

bool SignOutMenuItem::action()
{
    if ( const auto authorizationPlugin = AuthorizationPlugin::instance() )
    {
        authorizationPlugin->signOut();
        return true;
    }
    return false;
}

MR_REGISTER_RIBBON_ITEM( SignOutMenuItem )
