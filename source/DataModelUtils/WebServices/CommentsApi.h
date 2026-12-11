#pragma once
#include "../exports.h"

namespace WebServices
{
struct CommonTags
{
    DATAMODELUTILS_API static const std::string rejectTag;
    DATAMODELUTILS_API static const std::string rejectByNameTag;
    DATAMODELUTILS_API static const std::string userTag;
};

struct CommentTag
{
    std::string tagID;
    std::string name;
    std::string value;
    bool isHidden;
    std::string createdAt;
    std::string updatedAt;

    MLHELPERS_REFLECTED(("uid", tagID)(name)(value)(isHidden)(createdAt)(updatedAt))
};

struct CommentTagItems
{
    std::vector<CommentTag> items;

    MLHELPERS_REFLECTED((items))
};

struct CommentRecord
{
    std::string content;
    std::string messageUID;
    std::string authorUID;
    std::string authorName;
    std::string creationTime;

    std::vector<CommentTag> tags;
    DATAMODELUTILS_API std::string getCreationTimeLocal() const;
    DATAMODELUTILS_API std::string getAuthor() const;
    DATAMODELUTILS_API std::string getCreationDateFormated() const;
    DATAMODELUTILS_API std::optional<std::tm> getCreationTime() const;
    DATAMODELUTILS_API bool hasTags() const { return !tags.empty(); };

    MLHELPERS_REFLECTED((content)("uid", messageUID)("createdAt", creationTime )("createdByUid", authorUID)("createdByName", authorName)(tags))
};

struct CommentsPage
{
    std::vector<CommentRecord> comments;
    int totalCount;
    int totalPages;
    int pageNumber;
    bool hasNext;
    bool hasPrev;
    MLHELPERS_REFLECTED(("items", comments)(totalCount)(totalPages)(pageNumber)(hasNext)(hasPrev))
};

DATAMODELUTILS_API MR::Expected<CommentRecord> postComment( const std::string& codeCMSId, const std::string& content );
DATAMODELUTILS_API MR::Expected<CommentRecord> modifyComment(
    const std::string& codeCMSId, const std::string& commentUID, const std::string& content );
DATAMODELUTILS_API MR::Expected<CommentsPage> receiveComments(
    const std::string& codeCMSId, size_t page, size_t count );
DATAMODELUTILS_API MR::Expected<CommentsPage> receiveAllComments( const std::string& codeCMSId );
DATAMODELUTILS_API MR::Expected<bool> deleteComment( const std::string& codeCMSId, const std::string& commentUID );

DATAMODELUTILS_API MR::Expected<bool> postTag(
    const std::string& codeCMSId, const std::string& commentId, const std::string& tagName, const std::string& tagValue,
    bool isHidden );
DATAMODELUTILS_API MR::Expected<bool> postTags(
    const std::string& codeCMSId, const std::string& commentId, const std::vector<CommentTag>& tags );
DATAMODELUTILS_API MR::Expected<bool> deleteTags( const std::string& codeCMSId, const std::string& commentUID );
DATAMODELUTILS_API MR::Expected<CommentTagItems> getTags( const std::string& codeCMSId, const std::string& commentUID );

// The same without waiting, for the main thread: the request goes by sendRequestWithoutWaiting with the session's
// token, and @p onDone gets the outcome on the main thread - an error too, the network gone
using OnCommentsPage = std::function<void( const MR::Expected<CommentsPage>& page )>;
DATAMODELUTILS_API void receiveAllCommentsAsync( const std::string& codeCMSId, OnCommentsPage onDone );
using OnCommentPosted = std::function<void( const MR::Expected<CommentRecord>& comment )>;
DATAMODELUTILS_API void postCommentAsync(
    const std::string& codeCMSId, const std::string& content, OnCommentPosted onDone );
using OnTagsPosted = std::function<void( const MR::Expected<void>& posted )>;
DATAMODELUTILS_API void postTagsAsync(
    const std::string& codeCMSId, const std::string& commentId, const std::vector<CommentTag>& tags,
    OnTagsPosted onDone );
DATAMODELUTILS_API void postTagAsync(
    const std::string& codeCMSId, const std::string& commentId, const std::string& tagName, const std::string& tagValue,
    const bool isHidden, OnTagsPosted onDone );

} // namespace WebServices
