#include "CommentsService.h"

#include "MainThread.h"
#include "WebServices/CommentsApi.h"
#include "WebServices/WebAuthorization.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRConfig.h"

#include <chrono>
#include <regex>

CommentsService::CommentsService()
{
    const std::chrono::time_point<std::chrono::system_clock> now = std::chrono::system_clock::now();
    lastCall_ = now;

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::CaseClosed )
            {
                // Comments of case left behind, and error of their request, are not of this one: request without
                // waiting would leave them on screen until its answer
                lastError_.clear();
                {
                    std::lock_guard<std::mutex> guard( commentsMutex_ );
                    comments_.clear();
                }
                updateServiceState_();
                // whoever shows comments by now is not left with empty list: event may come after its request
                if ( !activeClients_.empty() )
                    updateComments_( true );
            }
            else if ( event.type() == Event::Type::ConfigParamsChanged )
                restartService_();
        } );
}

void CommentsService::restartService_()
{
    // the period is handed to the loop when it starts, so a changed one takes a restart
    stopService_();
    updateServiceState_();
}

CommentsService& CommentsService::instance()
{
    static CommentsService sInstance;
    return sInstance;
}

std::vector<WebServices::CommentRecord> CommentsService::messages() const
{
    std::lock_guard<std::mutex> guard( commentsMutex_ );
    return comments_;
}

void CommentsService::updateComments_( bool force /*false*/ )
{
    if ( !DataModel::isCaseOpenedFromCMS() )
    {
        std::lock_guard<std::mutex> guard( commentsMutex_ );
        comments_ = {};
        return;
    }

    using namespace std::literals;

    const std::chrono::time_point<std::chrono::system_clock> now = std::chrono::system_clock::now();
    bool expired = std::chrono::duration_cast<std::chrono::seconds>( now - lastCall_ ) > 10s;
    if ( !force && !expired )
        return;
    // one request at a time; one asked for while it is out - after a comment was sent - goes once it is back
    if ( loading_ )
    {
        refreshAgain_ = true;
        return;
    }
    {
        lastCall_ = now;
        loading_ = true;
        const auto cloudId = DataModel::Case::instance().getCloudCMSId();
        // Without waiting: on the main thread of wasm a request that waits is a synchronous XHR, which throws out of
        // the application when the network is gone
        WebServices::receiveAllCommentsAsync(
            cloudId,
            [this, cloudId]( const MR::Expected<WebServices::CommentsPage>& page )
            {
                loading_ = false;
                if ( std::exchange( refreshAgain_, false ) )
                {
                    updateComments_( true );
                    return;
                }
                // another case opened meanwhile: its comments are asked for, nobody else may have done it
                if ( !DataModel::isCaseOpenedFromCMS() || DataModel::Case::instance().getCloudCMSId() != cloudId )
                {
                    updateComments_( true );
                    return;
                }
                if ( page )
                {
                    lastError_.clear();
                    std::lock_guard<std::mutex> guard( commentsMutex_ );
                    comments_ = page->comments;
                }
                else
                {
                    lastError_ = page.error();
                    Logs::error( "Comments of case {} were not received: {}", cloudId, page.error() );
                }
                for ( const auto& listener : activeClients_ )
                    if ( listener.second )
                        listener.second();
            } );
    }
}

void CommentsService::sendComment(
    const std::string& caseCloudUID, const std::string& content, const bool parseTags, OnCommentSent onDone )
{
    std::string clearedContent = content;
    std::vector<std::string> parsedTags;
    // hash tags (excluded tags)
    if ( parseTags )
    {
        std::regex hashtagRegex( "#([\\w|\\.]+)" );

        auto words_begin = std::sregex_iterator( content.begin(), content.end(), hashtagRegex );
        auto words_end = std::sregex_iterator();

        for ( std::sregex_iterator i = words_begin; i != words_end; ++i )
        {
            std::smatch match = *i;
            // The first sub-match (index 1) is the content inside the parentheses in the regex pattern
            // which excludes the '#' symbol itself.
            parsedTags.push_back( match.str( 1 ) );
        }

        // clear text from hash tags
        clearedContent = std::regex_replace( content.data(), hashtagRegex, "" );

        // simple (visible) tags
        std::regex tagRegex( "@([\\w|\\.]+)" );

        words_begin = std::sregex_iterator( clearedContent.begin(), clearedContent.end(), tagRegex );

        for ( std::sregex_iterator i = words_begin; i != words_end; ++i )
        {
            std::smatch match = *i;
            // The first sub-match (index 1) is the content inside the parentheses in the regex pattern
            // which excludes the '@' symbol itself.
            parsedTags.push_back( match.str( 1 ) );
        }
    }

    std::vector<WebServices::CommentTag> tags;
    for ( const auto& tagValue : parsedTags )
    {
        WebServices::CommentTag tag;
        tag.name = WebServices::CommonTags::userTag;
        tag.value = tagValue;
        tag.isHidden = false;
        tags.push_back( tag );
    }

    // the comment, then its tags, then the comments again - each without waiting
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    WebServices::postCommentAsync(
        cloudId, clearedContent,
        [this, cloudId, caseCloudUID, tags,
         onDone = std::move( onDone )]( const MR::Expected<WebServices::CommentRecord>& posted )
        {
            if ( !posted )
            {
                Logs::error( "Could not send a message for {}: {}", caseCloudUID, posted.error() );
                if ( onDone )
                    onDone( MR::unexpected( posted.error() ) );
                return;
            }
            const auto commentId = posted->messageUID;
            const auto sent = [this, commentId, onDone]()
            {
                updateComments_( true );
                if ( onDone )
                    onDone( commentId );
            };
            if ( tags.empty() )
            {
                sent();
                return;
            }
            WebServices::postTagsAsync(
                cloudId, commentId, tags,
                [commentId, sent]( const MR::Expected<void>& tagged )
                {
                    // comment is on server either way: told "not sent", user would send it again
                    if ( !tagged )
                        Logs::error( "Could not set tags for message {}: {}", commentId, tagged.error() );
                    sent();
                } );
        } );
}

void CommentsService::refresh()
{
    updateComments_( true );
}

void CommentsService::addListener( const std::string& client, std::function<void()> afterCommentsReceived )
{
    if ( !client.empty() && !activeClients_.contains( client ) )
    {
        activeClients_.emplace( client, std::move( afterCommentsReceived ) );
        updateServiceState_();
    }
}

void CommentsService::removeListener( const std::string& client )
{
    activeClients_.erase( client );
    updateServiceState_();
}

void CommentsService::shutdown()
{
    activeClients_.clear();
    updateServiceState_();
}

bool CommentsService::autoupdated() const
{
    return MLHelpers::getConfig<bool, "technical.CommentsService.Autoupdate">();
}

void CommentsService::startService_()
{
    Logs::info( "starting CommentsService" );

    if ( WebServices::isWebAuthorizationEnabled() )
    {
        polling_ = true;
        const int pollPeriodMs = MLHelpers::getConfig<int, "technical.CommentsService.PollPeriod">() * 1000;
        pollTask_.start(
            [this]()
            {
                pollComments_();
                return true;
            },
            pollPeriodMs );
    }
}

void CommentsService::pollComments_()
{
    auto page = WebServices::receiveAllComments( DataModel::Case::instance().getCloudCMSId() );
    {
        std::lock_guard<std::mutex> guard( commentsMutex_ );
        if ( page )
            comments_ = page.value().comments;
        else
            comments_.clear();
    }
    if ( page )
    {
        // whoever shows comments redraws them: service has no screen. The viewer's loop, not a MainThread handed
        // over: the service has none yet, and only the application runs it (architecture.md, the table of violations)
        Threading::MainThread::viewer().post(
            [this]()
            {
                // comments are here: why earlier request failed is of no interest any more
                lastError_.clear();
                for ( const auto& listener : activeClients_ )
                    if ( listener.second )
                        listener.second();
            } );
    }
}

void CommentsService::stopService_()
{
    if ( polling_ )
    {
        Logs::info( "stopping CommentsService" );
        polling_ = false;
        pollTask_.stop();
        std::lock_guard<std::mutex> guard( commentsMutex_ );
        comments_.clear();
    }
}

bool CommentsService::availableToRun_() const
{
    if ( autoupdated() && DataModel::isCaseOpenedFromCMS() && WebServices::isWebAuthorizationEnabled() )
    {
        if ( !activeClients_.empty() )
            return true;
    }
    return false;
}

void CommentsService::updateServiceState_()
{
    if ( availableToRun_() )
    {
        // the loop polls at once when it starts
        if ( !polling_ )
            startService_();
    }
    else
        stopService_();
}
