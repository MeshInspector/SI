#pragma once

#include "exports.h"

#include "WebServices/CommentsApi.h"

#include "Utils/PlatformDepended.h"

#include "MRMesh/MRExpected.h"

#include <boost/signals2/connection.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class CommentsService
{
public:
    CommentsService();
    ~CommentsService() noexcept = default;
    DATAMODELUTILS_API static CommentsService& instance();

    // Sends the comment, and its tags when @p parseTags, without waiting; @p onDone gets its id or why it was not sent,
    // on the main thread. The comments are asked for again after it. Main thread
    using OnCommentSent = std::function<void( const MR::Expected<std::string>& commentId )>;
    DATAMODELUTILS_API void sendComment(
        const std::string& caseCloudUID, const std::string& content, const bool parseTags, OnCommentSent onDone );

    DATAMODELUTILS_API std::vector<WebServices::CommentRecord> messages() const;
    // Asks for the comments without waiting; the listeners hear when they come, or fail. Main thread
    DATAMODELUTILS_API void refresh();
    // the comments asked for are not here yet
    bool isLoading() const { return loading_; }
    // why the comments last asked for did not come; empty once they did
    const std::string& lastError() const { return lastError_; }

    // client shows comments; afterCommentsReceived runs on main thread each time poll brings page
    DATAMODELUTILS_API void addListener( const std::string& client, std::function<void()> afterCommentsReceived );
    DATAMODELUTILS_API void removeListener( const std::string& client );

    DATAMODELUTILS_API void shutdown();
    DATAMODELUTILS_API bool autoupdated() const;
private:
    mutable std::mutex commentsMutex_;
    std::vector<WebServices::CommentRecord> comments_;
    std::chrono::time_point<std::chrono::system_clock> lastCall_;
    boost::signals2::connection dataConnection_;
    // changed and read on main thread only
    std::map<std::string, std::function<void()>> activeClients_;

    Utils::Platform::TaskLoop pollTask_;
    bool polling_ = false;
    // main thread only: a request of the comments is out, another is to follow it, and what came of the last one
    bool loading_ = false;
    bool refreshAgain_ = false;
    std::string lastError_;

    bool availableToRun_() const;
    void updateServiceState_();
    void restartService_();
    void updateComments_( bool force = false );
    void startService_();
    void stopService_();
    void pollComments_();
};
