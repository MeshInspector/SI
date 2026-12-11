#include "SIUIElements.h"
#include "UIUtils.h"

namespace
{

// Passed as user_data to ImGui::InputTextEx via `sChainedInputCallback`. Owns
// the buffer resize side-effect and forwards non-resize events to the
// caller-provided callback with their own user_data.
struct ChainedInputContext
{
    std::vector<char>* buffer = nullptr;
    ImGuiInputTextCallback userCallback = nullptr;
    void* userData = nullptr;
};

// User-data plumbing for the string-based helpers. Follows ImGui's own
// misc/cpp/imgui_stdlib.h pattern for CallbackResize on std::string.
struct StringChainedInputContext
{
    std::string* text = nullptr;
    ImGuiInputTextCallback userCallback = nullptr;
    void* userData = nullptr;
};

int sChainedInputCallback( ImGuiInputTextCallbackData* data )
{
    auto* ctx = static_cast<ChainedInputContext*>( data->UserData );
    if ( !ctx )
        return 0;

    // Handle buffer resize internally — do not forward to user callback; the
    // caller does not know or care about our std::vector<char>.
    if ( data->EventFlag == ImGuiInputTextFlags_CallbackResize )
    {
        if ( ctx->buffer )
        {
            ctx->buffer->resize( data->BufSize );
            data->Buf = ctx->buffer->data();
        }
        return 0;
    }

    // Forward any other event (filter, history, always, edit, completion) to
    // the caller's callback, swapping user_data so the callback sees its own.
    if ( ctx->userCallback )
    {
        void* saved = data->UserData;
        data->UserData = ctx->userData;
        const int result = ctx->userCallback( data );
        data->UserData = saved;
        return result;
    }
    return 0;
}

int sStringChainedInputCallback( ImGuiInputTextCallbackData* data )
{
    auto* ctx = static_cast<StringChainedInputContext*>( data->UserData );
    if ( !ctx )
        return 0;

    if ( data->EventFlag == ImGuiInputTextFlags_CallbackResize )
    {
        // ImGui grew past current BufSize — sync std::string and rebind Buf.
        // c_str() cast to non-const is legal in C++17+ (data() returns writable).
        if ( ctx->text )
        {
            ctx->text->resize( data->BufTextLen );
            data->Buf = ctx->text->data();
        }
        return 0;
    }

    if ( ctx->userCallback )
    {
        void* saved = data->UserData;
        data->UserData = ctx->userData;
        const int result = ctx->userCallback( data );
        data->UserData = saved;
        return result;
    }
    return 0;
}

// Common implementation for both string-based overloads. `multiline` decides
// which OS keyboard shape (textarea vs input) the modal uses on mobile and
// whether the desktop widget wraps.
bool sStringInputWithMobileKeyboardImpl(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback, void* userData,
    bool multiline )
{
    auto baseFlags = flags | ImGuiInputTextFlags_CallbackResize;
    if ( multiline )
        baseFlags |= ImGuiInputTextFlags_Multiline;
    StringChainedInputContext ctx{ &text, userCallback, userData };

    if ( ImGuiHelpers::isMobileBrowser() )
    {
        const auto mobileFlags = baseFlags | ImGuiInputTextFlags_ReadOnly;
        ImGui::InputTextEx(
            id, hint, text.data(), (int)text.capacity() + 1, size, mobileFlags, sStringChainedInputCallback, &ctx );

        if ( !ImGui::IsItemClicked() )
            return false;

        ImGui::ClearActiveID();

        ImGuiHelpers::MobileTextFormOptions opts;
        opts.title = mobileModalTitle;
        opts.initialValue = text;
        opts.placeholder = hint ? hint : "";
        opts.multiline = multiline;

        auto* textPtr = &text;
        ImGuiHelpers::openMobileTextForm(
            opts,
            [textPtr, alive]( std::optional<std::string> result )
            {
                if ( alive.expired() || !result.has_value() )
                    return;
                *textPtr = result.value();
            } );
        return false;
    }

    return ImGui::InputTextEx(
        id, hint, text.data(), (int)text.capacity() + 1, size, baseFlags, sStringChainedInputCallback, &ctx );
}

// Process-lived sentinel so no-guard overloads can produce a weak_ptr that
// never expires — the modal callback's `alive.expired()` check always sees
// the caller as valid. Zero cost per call site.
const std::shared_ptr<int>& sPinnedAlive()
{
    static const std::shared_ptr<int> keep = std::make_shared<int>( 0 );
    return keep;
}

} // anonymous namespace

namespace SI::UI
{

bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::vector<char>& buffer, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback, void* userData )
{
    const auto baseFlags = flags | ImGuiInputTextFlags_Multiline | ImGuiInputTextFlags_CallbackResize;
    ChainedInputContext ctx{ &buffer, userCallback, userData };

    if ( ImGuiHelpers::isMobileBrowser() )
    {
        // On mobile browsers ImGui text input cannot capture keystrokes: there
        // is no OS keyboard bound to the WebGL canvas. Render the field read-
        // only, and on tap open a native HTML modal for editing.
        const auto mobileFlags = baseFlags | ImGuiInputTextFlags_ReadOnly;
        ImGui::InputTextEx(
            id, hint, buffer.data(), (int)buffer.size(), size, mobileFlags, sChainedInputCallback, &ctx );

        // IsItemClicked (not IsItemActivated): the read-only InputText stays
        // "active" after the first tap, so IsItemActivated only fires once.
        // IsItemClicked fires on every click release, letting the user
        // re-open the modal without first clicking away.
        if ( !ImGui::IsItemClicked() )
            return false;

        // Drop ImGui focus from the input so it doesn't stay lit while the
        // HTML modal is showing, and so the next tap is a clean fresh activation.
        ImGui::ClearActiveID();

        ImGuiHelpers::MobileTextFormOptions opts;
        opts.title = mobileModalTitle;
        opts.initialValue = std::string( buffer.data() );
        opts.placeholder = hint ? hint : "";
        opts.multiline = true;

        // Buffer is captured by pointer — the `alive` weak_ptr guards against
        // the widget being destroyed while the modal is open. Callers must
        // pass a live weak_ptr; an empty (default-constructed) one is
        // `expired()`, so the callback is a no-op — safe failure mode.
        auto* bufferPtr = &buffer;
        ImGuiHelpers::openMobileTextForm(
            opts,
            [bufferPtr, alive]( std::optional<std::string> result )
            {
                if ( alive.expired() || !result.has_value() )
                    return;
                const auto& text = result.value();
                if ( bufferPtr->size() < text.size() + 1 )
                    bufferPtr->resize( text.size() + 1024 );
                std::copy( text.begin(), text.end(), bufferPtr->begin() );
                ( *bufferPtr )[text.size()] = '\0';
            } );
        return false;
    }

    return ImGui::InputTextEx(
        id, hint, buffer.data(), (int)buffer.size(), size, baseFlags, sChainedInputCallback, &ctx );
}

bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback, void* userData )
{
    return sStringInputWithMobileKeyboardImpl(
        id, hint, text, size, flags, mobileModalTitle, alive, userCallback, userData, /*multiline=*/true );
}

bool inputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, std::weak_ptr<int> alive, ImGuiInputTextCallback userCallback, void* userData )
{
    return sStringInputWithMobileKeyboardImpl(
        id, hint, text, size, flags, mobileModalTitle, alive, userCallback, userData, /*multiline=*/false );
}

bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::vector<char>& buffer, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback, void* userData )
{
    return multilineInputWithMobileKeyboard(
        id, hint, buffer, size, flags, mobileModalTitle, std::weak_ptr<int>( sPinnedAlive() ), userCallback, userData );
}

bool multilineInputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback, void* userData )
{
    return multilineInputWithMobileKeyboard(
        id, hint, text, size, flags, mobileModalTitle, std::weak_ptr<int>( sPinnedAlive() ), userCallback, userData );
}

bool inputWithMobileKeyboard(
    const char* id, const char* hint, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags,
    const std::string& mobileModalTitle, ImGuiInputTextCallback userCallback, void* userData )
{
    return inputWithMobileKeyboard(
        id, hint, text, size, flags, mobileModalTitle, std::weak_ptr<int>( sPinnedAlive() ), userCallback, userData );
}

} // namespace SI::UI
