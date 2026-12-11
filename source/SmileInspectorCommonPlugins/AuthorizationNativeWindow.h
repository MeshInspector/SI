#pragma once
#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )

class AuthorizationNativeWindow
{
public:
    bool draw();
    void signIn();
private:
    void drawSignInForm_();
    void drawSignUpForm_();
    void drawForgotForm_();
    void drawConfirmSignUpForm_();
    void drawConfirmForgotForm_();
    void drawSpinner_();

    void requestSignIn_();
    void requestSignUp_();
    void requestConfirmSignUp_();
    void requestResendConfirm_();
    void requestForgot_();
    void requestConfirmForgot_();

    enum class PasswordChecks
    {
        OK = 0,
        Length = 0x1,
        LowerCase = 0x2,
        Number = 0x4,
        SpecialChar = 0x8
    };
    MR_MAKE_FLAG_OPERATORS_IN_CLASS( PasswordChecks )

    void validatePassword_() const;
    mutable PasswordChecks cachePasswordValidation_{};
    // The plaque of what a password still lacks, beside the field [fieldMin, fieldMax]
    void drawPasswordRequirements_( const ImVec2& fieldMin, const ImVec2& fieldMax ) const;

    enum class Status
    {
        SignIn,
        SignUp,
        ConfirmSignUp,
        Forgot,
        ConfirmForgot,
        Authed
    } status_{ Status::Authed };

    // Moves to another form, with nothing typed into the last one carried over but the email
    void switchTo_( Status status );

    std::string fullName_;
    std::string email_;
    std::string password_;
    std::string confirm_;
    std::string verificationDest_;
    std::string confirmPassword_;
    std::string error_;
    std::string info_;

    // What is wrong with a field, shown on a plaque beside it until the field is edited
    std::string fullNameError_;
    std::string emailError_;
    std::string passwordError_;
    std::string confirmPasswordError_;
    std::string codeError_;
    // The requirements of a password stay beside it after a submit they failed, not only while it is typed
    bool showPasswordRequirements_{ false };

    bool showPassword_{ false };
    bool showConfirmPassword_{ false };

    bool processing_{ false };
};
#endif
