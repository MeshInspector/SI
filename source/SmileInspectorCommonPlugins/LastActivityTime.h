#pragma once
#include "exports.h"

#include "MRViewer/MRViewerPlugin.h"

class LastActivityTime : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    LastActivityTime();
    virtual ~LastActivityTime();

    COREPLUGINS_API static LastActivityTime* instance();
    std::optional<std::chrono::time_point<std::chrono::system_clock>> getLastActivityAppTime() const
    {
        return toTimePoint_( lastActivityTimeCount_ );
    }
    std::optional<std::chrono::time_point<std::chrono::system_clock>> getCaseLastActivityTime() const
    {
        return toTimePoint_( caseLastActivityTimeCount_ );
    }
    // skip frames if we no need to reset case activivty
    COREPLUGINS_API void skipCaseActivityFrames( int skipFrames = 1 );
    // Draws @p frames more frames and wakes loop, frames not counted as work on case: for state that background has
    // changed with nobody touching window. Main thread only
    COREPLUGINS_API static void redrawWithoutActivity( int frames = 2 );
private:
    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    virtual void preDraw_() override;

    void resetCaseActivityTime_( const bool caseOpened );

    // a zero count means the time was never set
    static std::optional<std::chrono::time_point<std::chrono::system_clock>> toTimePoint_(
        const std::chrono::system_clock::rep count )
    {
        if ( count == 0 )
            return {};
        return std::chrono::time_point<std::chrono::system_clock>( std::chrono::system_clock::duration( count ) );
    }

    // last activivty application time
    std::atomic<std::chrono::system_clock::rep> lastActivityTimeCount_ = 0;
    // last case activity time
    std::atomic<std::chrono::system_clock::rep> caseLastActivityTimeCount_ = 0;

    std::atomic<int> skipFrames_ = 0;

    boost::signals2::scoped_connection dataConnection_;
};
