#pragma once

#include "Utils/TaskLoopTimer.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRUISaveChangesPopup.h"
#include "MRViewer/MRViewerPlugin.h"

class CloseCasePlugin : public MR::ViewerPlugin,
                        public MR::MultiListener<MR::PreDrawListener, MR::InterruptCloseListener>
{
public:
    virtual ~CloseCasePlugin() noexcept = default;

    // MR::ViewerPlugin overrides
    void init( MR::Viewer* viewer_ ) override;
    void shutdown() override;

    void closeCase( std::function<void()> callbackAfterClose = {} );
private:
    virtual void preDraw_() override;
    virtual bool interruptClose_() override;

    void close_( std::function<void()> callbackAfterClose );
    void closeWithSavePromt_( std::function<void()> callbackAfterClose );
    // the window is told to close, and appClosed_ set
    void closeApp_();

    void drawSaveNotificationPopup_();
    // inactivity loop runs while case is open and config has force close on. Main thread
    void updateInactivityLoop_();
    // any thread: by command of main thread sets caseOpen_, if given, and updates loop
    void postInactivityUpdate_( std::optional<bool> caseOpen );
    // one tick of inactivity loop; true - loop goes on
    bool checkInactivity_();
    void tryForceCloseCase_();
    void forceCloseCase_();

    bool saveNotificationPopupShown_ = false;
    MR::UI::SaveChangesPopupSettings dialogSettings_;
    // the Save of the dialog: the case saved and closed behind one progress dialog
    std::function<void()> saveAndClose_;

    bool appClosed_ = false; // true if application is closed
    // a close of the case this plugin ordered is under way (from the order till CasePostClosed or a failed save);
    // the window's X pressed meanwhile is kept in closeAppAfterClose_ and done once the case is closed
    bool closeUnderWay_ = false;
    bool closeAppAfterClose_ = false;

    std::shared_mutex mutex_;
    std::atomic_bool repeatForceCloseRequest_ = false;
    std::atomic_bool forceCloseInProcessing_ = false;
    Utils::Platform::TaskLoopTimer inactivityLoop_;
    bool caseOpen_ = false; // as CaseOpened and CaseClosed told; main thread only
    // false since shutdown: command posted before it must not touch plugin. Made in init, value is main thread's
    std::shared_ptr<bool> alive_;
    std::atomic_int inactivityLimitSeconds_ = 0; // from config, set on main thread for loop to read
    // activity time force close was last asked for; read and written by loop only
    std::optional<std::chrono::time_point<std::chrono::system_clock>> forceCloseRequestedForActivityTime_;
    std::string warning_;

    boost::signals2::scoped_connection dataConnection_;
};

class RibbonCloseCasePlugin : public MR::RibbonMenuItem
{
public:
    RibbonCloseCasePlugin();
    virtual ~RibbonCloseCasePlugin();

    static RibbonCloseCasePlugin* instance();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
};
