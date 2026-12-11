#pragma once
#include "exports.h"

#include "UIShowModal.h"

namespace MR
{

class StateBasePlugin;

}

// Interface for run dialog when disable state plugin, this class must be base class for StatePlugin, and state plugin
// must override shouldRunModalDialog_ for setting reasons to run dialog and to set dialog data and callbacks to resole
// or skip them optionally drawModalDialog_() may be overridden for customize dialog
class PluginCloseWithModalDialog
{
public:
    COREPLUGINS_API PluginCloseWithModalDialog( MR::StateBasePlugin* parentPlagin );
    COREPLUGINS_API virtual ~PluginCloseWithModalDialog() = default;

    // set callback witch will call after close parent plugin
    void setCallbackAfterDisable( const std::function<void()> callBackAfterDisable )
    {
        callBackAfterDisable_ = callBackAfterDisable;
    }
    COREPLUGINS_API bool runModalDialog();
    // The dialog asks the user now: the callback after disable waits for the answer. Once it is gone the plugin either
    // closed and the callback ran, or it stays open and the callback is dropped
    bool isDialogShown() const { return showDialog_; }
    // disable parent plugin without modal dialog
    bool forceDisableWithoutModalDialog();
protected:
    COREPLUGINS_API virtual bool shouldRunModalDialog_() { return false; }
    // can be overriden in parent plugin for customize dialog
    COREPLUGINS_API virtual void drawModalDialog_();

    HelpersUI::ModalDialogData modalDialogData_;
    bool showDialog_ = false;
    bool closeAfterPressNo_ = false; // if true we try close plugin after call noCallback
private:
    MR::StateBasePlugin* parentPlugin_;
    std::function<void()> callBackAfterDisable_ = nullptr;

    bool forceDisableWithoutModalDialog_ = false;

    boost::signals2::scoped_connection connectionPreDraw_;
};
