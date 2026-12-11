#pragma once
#include "exports.h"

#include "SIUIElements.h"

#include "DataModelUtils/WebServices/PatientServiceCommunication.h"

namespace HelpersUI
{

enum class ModalDialogType
{
    Error,
    Warning,
    Info,
    Ok,
    YesNo,
    YesNoCancel,
};

enum class ModalDialogAction
{
    ContinueShow,
    StopShowReasonPressedYesOk,
    StopShowReasonPressedNo,
    StopShowReasonCancel,
    StopShowReasonFailed, // do not create/open dialog
};

// if true continue show dialog, else dialog closed and return reason to close
struct ResultModalDialog
{
    ModalDialogAction action = ModalDialogAction::StopShowReasonFailed;
    // return true if dialog is not closed
    operator bool() const { return action == ModalDialogAction::ContinueShow; }
};

struct ModalDialogData
{
    COREPLUGINS_API static const std::string YES_BUTTON_NAME_DEFAULT;
    COREPLUGINS_API static const std::string NO_BUTTON_NAME_DEFAULT;
    COREPLUGINS_API static const std::string CANCEL_BUTTON_NAME_DEFAULT;

    ModalDialogType dialogType = ModalDialogType::Info;
    std::string name;
    std::vector<std::string> texts;
    std::function<void()> okYesCallback = nullptr;
    std::function<void()> noCallback = nullptr;
    std::function<void()> cancelCallback = nullptr;
    std::string yesButtonName = YES_BUTTON_NAME_DEFAULT;
    std::string noButtonName = NO_BUTTON_NAME_DEFAULT;
    bool closeByEsc = true;
    bool closeByMouseClickedOutDialog = false;
    // This and what follows are kept at the end so that existing positional initializations stay valid.
    std::string cancelButtonName = CANCEL_BUTTON_NAME_DEFAULT;
    // the look of each button; Ok of a one-button dialog is drawn as yes
    SI::UI::ButtonType yesButtonType = SI::UI::ButtonType::Main;
    SI::UI::ButtonType noButtonType = SI::UI::ButtonType::Main;
    SI::UI::ButtonType cancelButtonType = SI::UI::ButtonType::Main;
};

// Show a dialog via ModalDialogPlugin in preDraw_(); if name is empty we set name by dialog type. Asking
// for another one while this is up queues it: they are shown one after another, in the order asked for.
COREPLUGINS_API void ImGuiShowModalDialog( const ModalDialogData& data );
COREPLUGINS_API void ImGuiShowModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::string& text,
    const std::function<void()> okYesCallback = nullptr, const std::function<void()> noCallback = nullptr,
    const std::function<void()> cancelCallback = nullptr );

// draw modal dialog if plugin needs to show modal dialog in its preDraw_(), drawDialog(),
// etc

// simple example for using ImGuiDrawModalDialog when we want to show just info message error, warning, info
// void drawDialog( ImGuiContext* cnt )
//{
//...
//    static std::string errorMessage;
//    if ( MR::UI::button( "Run Task" ) )
//    {
//        if ( !runTask() )
//            errorMessage = "Failed Run Task";
//    }
//    if ( !errorMessage.empty() )
//    {
//        if ( !HelpersUI::ImGuiDrawModalDialog({ .dialogType = HelpersUI::ModalDialogType::Error, .name = "Error",
//        .texts = { errorMessage } } ) )
//            errorMessage = {};
//    }
//...
//}
COREPLUGINS_API ResultModalDialog ImGuiDrawModalDialog( const ModalDialogData& data );
COREPLUGINS_API ResultModalDialog ImGuiDrawModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::string& text,
    const std::function<void()> okYesCallback = nullptr, const std::function<void()> noCallback = nullptr,
    const std::function<void()> cancelCallback = nullptr );
COREPLUGINS_API ResultModalDialog ImGuiDrawModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::vector<std::string>& texts,
    const std::function<void()> okYesCallback = nullptr, const std::function<void()> noCallback = nullptr,
    const std::function<void()> cancelCallback = nullptr );

enum class ViewerLinkKind
{
    Doctor,
    Patient,
};

// Popup with the link to the exported case, call it while the caller's flag is set: returns false once
// the popup is closed. The patient link works only with what CaseManagement::savePreviewPatientSync gave.
COREPLUGINS_API bool ImGuiDrawLinkToViewerDialog(
    const ViewerLinkKind kind, const WebServices::PatientService::UploadedPreview& preview );

} // namespace HelpersUI
