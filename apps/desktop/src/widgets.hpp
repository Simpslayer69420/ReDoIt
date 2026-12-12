#pragma once

#include <QFrame>

#include <cstdint>
#include <functional>
#include <string>

#include "protocol_core/types.hpp"
#include "sync/forum_client.hpp"

class QLineEdit;
class QMouseEvent;

namespace redoit::desktop {

struct PostCardCallbacks {
    std::function<void(const protocol_core::Hash32& post_id)> on_open;
    std::function<void(const protocol_core::Hash32& post_id, std::int8_t value)> on_vote;
    std::function<void(const protocol_core::Hash32& author_id)> on_endorse;
};

/**
 * Reddit-style rounded feed post card with avatar, preview body, and vote/comment pills.
 */
class PostCardWidget final : public QFrame {
public:
    PostCardWidget(
        const sync::PostView& post,
        const QString& community_name,
        PostCardCallbacks callbacks,
        QWidget* parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    protocol_core::Hash32 post_id_{};
    PostCardCallbacks callbacks_;
};

/**
 * Recursive Reddit-style comment card with vertical depth guide rails and inline reply composer.
 */
class CommentWidget final : public QFrame {
public:
    using ReplyCallback =
        std::function<void(const protocol_core::Hash32& parent_comment_id, const std::string& body)>;

    CommentWidget(
        const sync::CommentView& comment,
        int depth,
        ReplyCallback on_reply,
        QWidget* parent = nullptr);

private:
    QFrame* reply_box_ = nullptr;
    QLineEdit* reply_input_ = nullptr;
};

}  // namespace redoit::desktop
