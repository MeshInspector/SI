#pragma once
#include "exports.h"

namespace WebServices
{
struct CommentRecord;
}
struct CommentWidgetStyle;

class CommentsWidget
{
public:
    COREPLUGINS_API CommentsWidget();
    virtual ~CommentsWidget() = default;

    // what a listener of CommentsService does when poll brings page: frames for new text to settle
    COREPLUGINS_API static void redrawForReceivedComments();

    COREPLUGINS_API void draw( const ImVec2& size );
    // Sends text of field without waiting; outcome comes to callbacks, and to line above flow
    COREPLUGINS_API void trySend();
    COREPLUGINS_API void refresh();
    // message of field is on its way: dialog around widget stays until it is answered
    bool isSending() const { return sending_; }
    COREPLUGINS_API void setCallbacksAfterSendComment(
        std::function<void( const std::string& commentId, const std::string& commentText )> callbackSuccess,
        std::function<void( const std::string& error )> callbackError );

    // Height the expanded dev-mode section adds to the dialog, so it grows instead of squeezing the flow.
    // Zero when the section is folded or the dev mode is off.
    COREPLUGINS_API float extendedModeExtraHeight() const;
private:
    // the field emptied and the comments asked for again
    void reset_();
    void clearText_();
    void drawMessageFlow_(
        const std::vector<WebServices::CommentRecord>& messages, const ImVec2& winSize,
        const CommentWidgetStyle& style );
    void drawMessageBody(
        const WebServices::CommentRecord& message, const float& width, const bool active,
        const CommentWidgetStyle& style );

    std::shared_ptr<CommentWidgetStyle> style_;
    const std::string iconSend_ = "send_comment.svg";
    const std::string iconRenew_ = "renew_comments.svg";

    std::string lastMessageUid_ = {};
    std::optional<std::tm> lastMessageDate_;
    std::optional<std::string> editedCommentId_;
    std::optional<std::string> tagFilter_;
    // state of the dev-mode section: the message flow needs its height before the header is drawn
    bool customizationOpen_ = false;

    std::vector<char> buffer_;
    bool sending_ = false; // the message of the field is on its way
    bool refocusInput_ = false; // message went: field gets keyboard back once it is answered
    std::string sendError_; // why the last message was not sent, translated; empty once one was
    std::function<void( const std::string& commentId, const std::string& commentText )> callbackSuccess_;
    std::function<void( const std::string& error )> callbackError_;
    // gone with widget: answer to message sent from widget that is no more finds it expired
    std::shared_ptr<bool> alive_ = std::make_shared<bool>( true );
};
