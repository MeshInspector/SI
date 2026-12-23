#include "PluginCloseWithModalDialog.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRStatePlugin.h"
#include "MRViewer/MRViewerSignals.h"

PluginCloseWithModalDialog::PluginCloseWithModalDialog( MR::StateBasePlugin* parentPlagin )
{
    parentPlugin_ = parentPlagin;
}

bool PluginCloseWithModalDialog::runModalDialog()
{
    if ( forceDisableWithoutModalDialog_ )
        return false;

    showDialog_ = shouldRunModalDialog_();
    if ( showDialog_ )
    {
        MR::CommandLoop::appendCommand(
            [this]()
            {
                connectionPreDraw_.disconnect();
                connectionPreDraw_ =
                    MR::getViewerInstance().signals().preDrawSignal.connect( [this]() { drawModalDialog_(); } );
            } );
    }
    return showDialog_;
}

void PluginCloseWithModalDialog::drawModalDialog_()
{
    if ( showDialog_ )
    {
        const auto continueShow = HelpersUI::ImGuiDrawModalDialog( {
            .dialogType = modalDialogData_.dialogType,
            .name = modalDialogData_.name,
            .texts = modalDialogData_.texts,
            .yesButtonName = modalDialogData_.yesButtonName,
            .noButtonName = modalDialogData_.noButtonName,
        } );

        if ( !continueShow ) // dialog closed
        {
            showDialog_ = false;
            if ( continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonPressedYesOk )
            {
                if ( modalDialogData_.okYesCallback )
                {
                    modalDialogData_.okYesCallback();
                    // try disable parent plugin again
                    if ( parentPlugin_->enable( false ) )
                    {
                        // run callback after disable
                        if ( callBackAfterDisable_ )
                            callBackAfterDisable_();
                        callBackAfterDisable_ = nullptr;
                    }
                }
            }
            else if ( continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonPressedNo )
            {
                if ( modalDialogData_.noCallback )
                {
                    modalDialogData_.noCallback();
                    if ( closeAfterPressNo_ )
                    {
                        // try disable parent plugin after press 'No'
                        // (for example this functional may be used when we want to save changes by press 'Yes' and we
                        // don't want to save changes by press 'No' but we want to close plugin)
                        if ( parentPlugin_->enable( false ) )
                        {
                            // run callback after disable
                            if ( callBackAfterDisable_ )
                                callBackAfterDisable_();
                            callBackAfterDisable_ = nullptr;
                        }
                    }
                    else
                        callBackAfterDisable_ = nullptr;
                }
                else
                    callBackAfterDisable_ = nullptr;
            }
            else if (
                continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonCancel ||
                continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonFailed )
            {
                // stay in plugin no try disable it
                // call callback for reset data
                if ( modalDialogData_.cancelCallback )
                {
                    modalDialogData_.cancelCallback();
                }
                callBackAfterDisable_ = nullptr;
            }
            // answered whichever way: the callback ran or never will - a Yes with no okYesCallback, a plugin that would
            // not close. Kept, it would run at some later close of the plugin, for whatever is open then
            if ( !showDialog_ )
            {
                callBackAfterDisable_ = nullptr;
                MR::CommandLoop::appendCommand( [this]() { connectionPreDraw_.disconnect(); } );
            }
        }
    }
}

bool PluginCloseWithModalDialog::forceDisableWithoutModalDialog()
{
    forceDisableWithoutModalDialog_ = true;
    const auto res = parentPlugin_->enable( false );
    forceDisableWithoutModalDialog_ = false;
    // closed so, a dialog that asked is gone unanswered: what waited for its answer is not to run at a later close
    if ( res )
    {
        showDialog_ = false;
        callBackAfterDisable_ = nullptr;
    }
    return res;
}
