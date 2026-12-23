#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )

#include "AuthorizationNativeWindow.h"

#include "AuthorizationUI.h"
#include "UIShowModal.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/AuthTokenFile.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRMesh/MRString.h"
#include "MRViewer/MRWebRequest.h"

#include <regex>

namespace
{

namespace Auth = SI::UI::Auth;

constexpr char AUTH_WINDOW[] = "Auth window";

// Sign up asks for full name once /auth/signup takes it; hidden till backend says which key
constexpr bool cAskFullName = false;

float sScaled( float value )
{
    return value * MR::UI::scale();
}

float sContentWidth()
{
    return sScaled( Auth::cContentWidth );
}

// A field is drawn as wrong while it has an error to show beside it
Auth::FieldState sFieldState( const std::string& error )
{
    return error.empty() ? Auth::FieldState::Normal : Auth::FieldState::Error;
}

bool sValidateEmail( const std::string& email )
{
    const std::regex pattern( R"([^ @\\/]+@[^ @\\/]+\.\w+)" );
    return std::regex_match( email, pattern );
}

void sSaveEmail( const std::string& email )
{
    WebServices::saveAuthToken( { .login = email } );
}

} // namespace

bool AuthorizationNativeWindow::draw()
{
    if ( status_ == Status::Authed )
        return false;

    if ( !error_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 HelpersUI::ModalDialogType::Error, s_tr( "Authorization Failed" ), error_ ) )
            error_.clear();
        return true;
    }

    if ( !info_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog( HelpersUI::ModalDialogType::Info, s_tr( "Check your email" ), info_ ) )
            info_.clear();
        return true;
    }

    Auth::drawBackground();

    if ( Auth::beginCard( AUTH_WINDOW ) )
    {
        if ( processing_ )
        {
            std::this_thread::sleep_for( std::chrono::milliseconds( 25 ) );
            drawSpinner_();
        }
        else if ( status_ == Status::SignIn )
            drawSignInForm_();
        else if ( status_ == Status::SignUp )
            drawSignUpForm_();
        else if ( status_ == Status::Forgot )
            drawForgotForm_();
        else if ( status_ == Status::ConfirmSignUp )
            drawConfirmSignUpForm_();
        else if ( status_ == Status::ConfirmForgot )
            drawConfirmForgotForm_();

        Auth::endCard();
    }

    return true;
}

void AuthorizationNativeWindow::signIn()
{
    status_ = Status::SignIn;
}

void AuthorizationNativeWindow::switchTo_( Status status )
{
    status_ = status;
    error_.clear();
    fullName_.clear();
    fullNameError_.clear();
    emailError_.clear();
    passwordError_.clear();
    confirmPasswordError_.clear();
    codeError_.clear();
    showPasswordRequirements_ = false;
    confirm_.clear();
    password_.clear();
    confirmPassword_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::drawSignInForm_()
{
    if ( status_ != Status::SignIn )
        return; // needed here, because of sign in waiting

    const float width = sContentWidth();

    Auth::logo();
    Auth::gap( 40.0f );
    Auth::title( s_tr( "Sign In" ) );
    Auth::gap( 32.0f );

    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto emailField = Auth::field( "Email", _tr( "Email" ), email_, width, sFieldState( emailError_ ) );
    if ( emailField.changed )
        emailError_.clear();

    Auth::gap( 12.0f );
    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto passwordField =
        Auth::field( "Password", _tr( "Password" ), password_, width, sFieldState( passwordError_ ), &showPassword_ );
    if ( passwordField.changed )
        passwordError_.clear();

    Auth::gap( 32.0f );
    if ( Auth::mainButton( _tr( "Sign In with Email" ) ) )
    {
        sSaveEmail( email_ );
        emailError_ = sValidateEmail( email_ ) ? "" : s_tr( "Email is incorrect" );
        passwordError_ = password_.empty() ? s_tr( "Password is required" ) : "";
        if ( emailError_.empty() && passwordError_.empty() )
            requestSignIn_();
    }

    Auth::errorPlaque( emailField.min, emailField.max, emailError_ );
    Auth::errorPlaque( passwordField.min, passwordField.max, passwordError_ );

    const auto& authParams = WebServices::getWebAuthorizationParams();
    if ( !authParams.AllowSignUp && !authParams.AllowPasswordRecovery )
        return;

    Auth::gap( 36.0f );
    const float rowY = ImGui::GetCursorPosY();
    if ( authParams.AllowSignUp )
    {
        ImGui::SetCursorPosX( Auth::contentLeft() );
        Auth::footerText( _tr( "No account?" ) );
        ImGui::SameLine( 0, sScaled( 10.0f ) );
        if ( Auth::link( _tr( "Sign Up" ) ) )
            switchTo_( Status::SignUp );
    }
    if ( authParams.AllowPasswordRecovery )
    {
        const std::string label = s_tr( "Forgot password?" );
        ImGui::SetCursorPos( { Auth::contentLeft() + width - Auth::linkWidth( label.c_str() ), rowY } );
        if ( Auth::link( label.c_str() ) )
            switchTo_( Status::Forgot );
    }
}

void AuthorizationNativeWindow::drawSignUpForm_()
{
    if ( status_ != Status::SignUp )
        return;

    const float width = sContentWidth();
    const float columnGap = sScaled( 12.0f );
    const float halfWidth = ( width - columnGap ) * 0.5f;

    Auth::logo();
    Auth::gap( 36.0f );
    Auth::title( s_tr( "Create Account for Free" ), s_tr( "No credit card required" ) );
    Auth::gap( 32.0f );

    ImGuiHelpers::TextFieldResult nameField;
    if constexpr ( cAskFullName )
    {
        ImGui::SetCursorPosX( Auth::contentLeft() );
        nameField = Auth::field( "FullName", _tr( "Full Name" ), fullName_, width, sFieldState( fullNameError_ ) );
        if ( nameField.changed )
            fullNameError_.clear();
        Auth::gap( 12.0f );
    }

    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto emailField = Auth::field( "Email", _tr( "Email" ), email_, width, sFieldState( emailError_ ) );
    if ( emailField.changed )
        emailError_.clear();

    Auth::gap( 12.0f );
    const float rowY = ImGui::GetCursorPosY();
    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto passwordState = showPasswordRequirements_ ? Auth::FieldState::Error : Auth::FieldState::Normal;
    const auto passwordField =
        Auth::field( "Password", _tr( "Password" ), password_, halfWidth, passwordState, &showPassword_ );
    if ( passwordField.changed )
    {
        validatePassword_();
        if ( cachePasswordValidation_ == PasswordChecks::OK )
            showPasswordRequirements_ = false;
        confirmPasswordError_.clear();
    }

    ImGui::SetCursorPos( { Auth::contentLeft() + halfWidth + columnGap, rowY } );
    const auto confirmField = Auth::field(
        "ConfirmPassword", _tr( "Confirm Password" ), confirmPassword_, halfWidth, sFieldState( confirmPasswordError_ ),
        &showConfirmPassword_ );
    if ( confirmField.changed )
        confirmPasswordError_.clear();

    Auth::gap( 32.0f );
    if ( Auth::mainButton( _tr( "Sign Up with Email" ) ) )
    {
        validatePassword_();
        if constexpr ( cAskFullName )
            fullNameError_ = fullName_.empty() ? s_tr( "Full name is required" ) : "";
        emailError_ = sValidateEmail( email_ ) ? "" : s_tr( "Email is incorrect" );
        showPasswordRequirements_ = cachePasswordValidation_ != PasswordChecks::OK;
        confirmPasswordError_ = confirmPassword_ == password_ ? "" : s_tr( "Passwords do not match" );
        if ( fullNameError_.empty() && emailError_.empty() && !showPasswordRequirements_ &&
             confirmPasswordError_.empty() )
            requestSignUp_();
    }

    Auth::errorPlaque( nameField.min, nameField.max, fullNameError_ );
    Auth::errorPlaque( emailField.min, emailField.max, emailError_ );
    // the requirements and the mismatch take the same place, beside the pair of fields; the requirements come first
    if ( passwordField.active || showPasswordRequirements_ )
        drawPasswordRequirements_( { passwordField.min.x, confirmField.min.y }, confirmField.max );
    else
        Auth::errorPlaque( confirmField.min, confirmField.max, confirmPasswordError_ );

    Auth::gap( 36.0f );
    const float footerY = ImGui::GetCursorPosY();
    ImGui::SetCursorPosX( Auth::contentLeft() );
    Auth::footerText( _tr( "Already have an account?" ) );
    const std::string label = s_tr( "Sign In" );
    ImGui::SetCursorPos( { Auth::contentLeft() + width - Auth::linkWidth( label.c_str() ), footerY } );
    if ( Auth::link( label.c_str() ) )
        switchTo_( Status::SignIn );
}

void AuthorizationNativeWindow::drawForgotForm_()
{
    if ( status_ != Status::Forgot )
        return;

    const float width = sContentWidth();

    Auth::logo();
    Auth::gap( 40.0f );
    Auth::title( s_tr( "Reset Password" ) );
    Auth::gap( 32.0f );

    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto emailField = Auth::field( "Email", _tr( "Email" ), email_, width, sFieldState( emailError_ ) );
    if ( emailField.changed )
        emailError_.clear();

    Auth::gap( 32.0f );
    if ( Auth::mainButton( _tr( "Reset My Password" ) ) )
    {
        emailError_ = sValidateEmail( email_ ) ? "" : s_tr( "Email is incorrect" );
        if ( emailError_.empty() )
            requestForgot_();
    }

    Auth::errorPlaque( emailField.min, emailField.max, emailError_ );

    Auth::gap( 36.0f );
    ImGui::SetCursorPosX( Auth::contentLeft() );
    Auth::footerText( _tr( "Back to" ) );
    ImGui::SameLine( 0, sScaled( 10.0f ) );
    if ( Auth::link( _tr( "Sign In" ) ) )
        switchTo_( Status::SignIn );
}

void AuthorizationNativeWindow::drawConfirmSignUpForm_()
{
    if ( status_ != Status::ConfirmSignUp )
        return;

    const float width = sContentWidth();

    Auth::logo();
    Auth::gap( 40.0f );
    Auth::title( s_tr( "Confirm Sign Up" ) );
    Auth::gap( 16.0f );
    Auth::note( fmt::format( f_tr( "We have sent a code by email to {}." ), verificationDest_ ) );
    Auth::note( s_tr( "Enter it below to confirm your account." ) );
    Auth::gap( 24.0f );

    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto codeField = Auth::field( "Code", _tr( "Code" ), confirm_, width, sFieldState( codeError_ ) );
    if ( codeField.changed )
        codeError_.clear();

    Auth::gap( 32.0f );
    if ( Auth::mainButton( _tr( "Confirm Account" ) ) )
    {
        sSaveEmail( email_ );
        codeError_ = confirm_.empty() ? s_tr( "Please enter verification code" ) : "";
        if ( codeError_.empty() )
            requestConfirmSignUp_();
    }

    Auth::errorPlaque( codeField.min, codeField.max, codeError_ );

    Auth::gap( 36.0f );
    const float rowY = ImGui::GetCursorPosY();
    ImGui::SetCursorPosX( Auth::contentLeft() );
    Auth::footerText( _tr( "Didn't receive a code?" ) );
    ImGui::SameLine( 0, sScaled( 10.0f ) );
    if ( Auth::link( _tr( "Resend it" ) ) )
    {
        error_.clear();
        codeError_.clear();
        confirm_.clear();
        password_.clear();
        validatePassword_();
        requestResendConfirm_();
    }

    const std::string backLabel = s_tr( "Back to" );
    const std::string signUpLabel = s_tr( "Sign Up" );
    const float rightWidth =
        Auth::footerTextWidth( backLabel.c_str() ) + sScaled( 10.0f ) + Auth::linkWidth( signUpLabel.c_str() );
    ImGui::SetCursorPos( { Auth::contentLeft() + width - rightWidth, rowY } );
    Auth::footerText( backLabel.c_str() );
    ImGui::SameLine( 0, sScaled( 10.0f ) );
    if ( Auth::link( signUpLabel.c_str() ) )
        switchTo_( Status::SignUp );
}

void AuthorizationNativeWindow::drawConfirmForgotForm_()
{
    if ( status_ != Status::ConfirmForgot )
        return;

    const float width = sContentWidth();

    Auth::logo();
    Auth::gap( 40.0f );
    Auth::title( s_tr( "Confirm Reset Password" ) );
    Auth::gap( 16.0f );
    Auth::note( fmt::format( f_tr( "We have sent a password reset code by email to {}." ), verificationDest_ ) );
    Auth::note( s_tr( "Enter it below to reset your password." ) );
    Auth::gap( 24.0f );

    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto codeField = Auth::field( "Code", _tr( "Code" ), confirm_, width, sFieldState( codeError_ ) );
    if ( codeField.changed )
        codeError_.clear();

    Auth::gap( 12.0f );
    ImGui::SetCursorPosX( Auth::contentLeft() );
    const auto passwordState = showPasswordRequirements_ ? Auth::FieldState::Error : Auth::FieldState::Normal;
    const auto passwordField =
        Auth::field( "NewPassword", _tr( "New Password" ), password_, width, passwordState, &showPassword_ );
    if ( passwordField.changed )
    {
        validatePassword_();
        if ( cachePasswordValidation_ == PasswordChecks::OK )
            showPasswordRequirements_ = false;
    }

    Auth::gap( 32.0f );
    if ( Auth::mainButton( _tr( "Change Password" ) ) )
    {
        validatePassword_();
        codeError_ = confirm_.empty() ? s_tr( "Please enter verification code" ) : "";
        showPasswordRequirements_ = cachePasswordValidation_ != PasswordChecks::OK;
        if ( codeError_.empty() && !showPasswordRequirements_ )
            requestConfirmForgot_();
    }

    Auth::errorPlaque( codeField.min, codeField.max, codeError_ );
    if ( passwordField.active || showPasswordRequirements_ )
        drawPasswordRequirements_( passwordField.min, passwordField.max );

    Auth::gap( 36.0f );
    ImGui::SetCursorPosX( Auth::contentLeft() );
    Auth::footerText( _tr( "Back to" ) );
    ImGui::SameLine( 0, sScaled( 10.0f ) );
    if ( Auth::link( _tr( "Sign In" ) ) )
        switchTo_( Status::SignIn );
}

void AuthorizationNativeWindow::drawSpinner_()
{
    Auth::logo();
    Auth::gap( 72.0f );
    const float radius = sScaled( 20.0f );
    ImGui::SetCursorPosX( ImGui::GetWindowWidth() * 0.5f );
    ImGui::Spinner( radius );
    Auth::gap( 72.0f );
}

void AuthorizationNativeWindow::requestSignIn_()
{
    processing_ = true;
    auto setAuthed = [this]()
    {
        error_.clear();
        status_ = Status::Authed;
        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };

    WebServices::ResponseCallback callback = [this, setAuthed]( const WebServices::Response& response )
    {
        processing_ = false;
        const auto tokens = WebServices::parseSignInResponse( response );
        if ( !tokens.has_value() )
        {
            error_ = tokens.error();
            const bool tokenExpired = WebServices::isSessionExpiredError( error_ );
            status_ = Status::SignIn;
            Logs::warn( "Sign in error: \"{}\"", error_ );
            if ( tokenExpired )
                error_ = s_tr( " Session expired. Please log in again." );
            return;
        }

        // A sign in is always remembered, as the checkbox that asked defaulted to: the design has none
        const auto& newToken = tokens->refreshToken;
        if ( !newToken.empty() )
            WebServices::saveAuthToken( { .login = email_, .token = newToken } );
        else
        {
            WebServices::saveAuthToken( {} );
        }

        WebServices::WebAuthorization::instance().authorizeWithEmail( email_, newToken );

        setAuthed();
    };
    error_.clear();

    Logs::info( "Trying to Sign In with email {}...", email_ );
    WebServices::signInEmail( email_, password_, callback, true );

    confirm_.clear();
    password_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::requestSignUp_()
{
    processing_ = true;
    WebServices::ResponseCallback callback = [&]( const WebServices::Response& response )
    {
        processing_ = false;
        auto parseRes = WebServices::parseResponse( response );
        if ( !parseRes.has_value() )
        {
            error_ = parseRes.error();
            Logs::warn( "Auth error: \"{}\"", error_ );
            if ( error_.starts_with( "PreSignUp failed with error" ) )
                error_ = MR::trimLeft( std::string_view( error_.data() + 28 ) ); // 28 is prefix length
            return;
        }
        auto root = parseRes.value();

        if ( root["confirmation"].asString() == "link" )
        {
            info_ = s_tr( "We have sent you an email. Follow the link in it, then sign in." );
            status_ = Status::SignIn;
        }
        else
        {
            verificationDest_ = root["destination"].asString();
            status_ = Status::ConfirmSignUp;
        }
        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };
    error_.clear();
    WebServices::signUp( email_, password_, callback, true );

    confirm_.clear();
    password_.clear();
    confirmPassword_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::requestConfirmSignUp_()
{
    processing_ = true;
    WebServices::ResponseCallback callback = [&]( const WebServices::Response& response )
    {
        processing_ = false;
        auto parseRes = WebServices::parseResponse( response );
        if ( !parseRes.has_value() )
        {
            error_ = parseRes.error();
            Logs::warn( "Auth error: \"{}\"", error_ );
            return;
        }
        auto root = parseRes.value();

        verificationDest_.clear();
        status_ = Status::SignIn;
        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };
    error_.clear();
    WebServices::confirmSignUp( email_, confirm_, callback, true );

    confirm_.clear();
    password_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::requestResendConfirm_()
{
    processing_ = true;
    WebServices::ResponseCallback callback = [&]( const WebServices::Response& response )
    {
        processing_ = false;
        auto parseRes = WebServices::parseResponse( response );
        if ( !parseRes.has_value() )
        {
            error_ = parseRes.error();
            spdlog::warn( "Auth error: \"{}\"", error_ );
            return;
        }
        auto root = parseRes.value();

        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };
    error_.clear();
    WebServices::resendConfirmationCode( email_, callback, true );

    confirm_.clear();
    password_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::requestForgot_()
{
    processing_ = true;
    WebServices::ResponseCallback callback = [&]( const WebServices::Response& response )
    {
        processing_ = false;
        auto parseRes = WebServices::parseResponse( response );
        if ( !parseRes.has_value() )
        {
            error_ = parseRes.error();
            spdlog::warn( "Auth error: \"{}\"", error_ );
            return;
        }
        auto root = parseRes.value();

        if ( root["confirmation"].asString() == "link" )
        {
            info_ = s_tr( "We have sent you an email. Follow the link in it to set a new password, then sign in." );
            status_ = Status::SignIn;
        }
        else
        {
            verificationDest_ = root["destination"].asString();
            status_ = Status::ConfirmForgot;
        }
        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };
    error_.clear();
    WebServices::forget( email_, callback, true );

    confirm_.clear();
    password_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::requestConfirmForgot_()
{
    processing_ = true;
    WebServices::ResponseCallback callback = [&]( const WebServices::Response& response )
    {
        processing_ = false;
        auto parseRes = WebServices::parseResponse( response );
        if ( !parseRes.has_value() )
        {
            error_ = parseRes.error();
            spdlog::warn( "Auth error: \"{}\"", error_ );
            return;
        }
        auto root = parseRes.value();

        verificationDest_.clear();
        status_ = Status::SignIn;
        MR::getViewerInstance().incrementForceRedrawFrames( 4, true );
    };
    error_.clear();
    WebServices::confirmForget( email_, password_, confirm_, callback, true );

    confirm_.clear();
    password_.clear();
    validatePassword_();
}

void AuthorizationNativeWindow::validatePassword_() const
{
    cachePasswordValidation_ = PasswordChecks::OK;
    // list of special chars from
    // https://stackoverflow.com/questions/58767980/aws-cognito-password-regex-specific-to-aws-cognito const std::regex
    // pattern(
    // R"(^(?=.*[a-z])(?=.*\d)(?=.*[\^$*.\[\]{}\(\)?\-"!@#%&\/,><\':;|_~`])[A-Za-z\d\^$*.\[\]{}\(\)?\-"!@#%&\/,><\':;|_~`]{8,99}$)"
    // );
    const std::regex patternLength( R"(^.{8,99}$)" );
    const std::regex patternLower( R"(^(?=.*[a-z]).{1,}$)" );
    const std::regex patternNumber( R"(^(?=.*\d).{1,}$)" );
    const std::regex patternSpecial( R"(^(?=.*[\^$*.\[\]{}\(\)?\-"!@#%&\/,><\':;|_~`]).{1,}$)" );

    if ( !std::regex_match( password_, patternLength ) )
        cachePasswordValidation_ |= PasswordChecks::Length;
    if ( !std::regex_match( password_, patternLower ) )
        cachePasswordValidation_ |= PasswordChecks::LowerCase;
    if ( !std::regex_match( password_, patternNumber ) )
        cachePasswordValidation_ |= PasswordChecks::Number;
    if ( !std::regex_match( password_, patternSpecial ) )
        cachePasswordValidation_ |= PasswordChecks::SpecialChar;
}

void AuthorizationNativeWindow::drawPasswordRequirements_( const ImVec2& fieldMin, const ImVec2& fieldMax ) const
{
    auto met = [this]( PasswordChecks mask )
    {
        return !bool( cachePasswordValidation_ & mask );
    };
    Auth::requirementsPlaque(
        fieldMin, fieldMax, s_tr( "Password should contain" ),
        {
            { s_tr( "Lowercase letter" ), met( PasswordChecks::LowerCase ) },
            { s_tr( "Special character" ), met( PasswordChecks::SpecialChar ) },
            { s_tr( "Number" ), met( PasswordChecks::Number ) },
            { s_tr( "At least 8 characters" ), met( PasswordChecks::Length ) },
        } );
}

#endif
