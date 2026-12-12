#include "widgets.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>
#include <utility>

#include "theme.hpp"

namespace redoit::desktop {

namespace {

[[nodiscard]] QString make_body_preview(const std::string& body) {
    QString text = QString::fromStdString(body).trimmed();
    constexpr int kMaxChars = 240;
    if (text.size() > kMaxChars) {
        text = text.left(kMaxChars).trimmed() + "...";
    }
    return text;
}

}  // namespace

PostCardWidget::PostCardWidget(
    const sync::PostView& post,
    const QString& community_name,
    PostCardCallbacks callbacks,
    QWidget* parent)
    : QFrame(parent), post_id_(post.id), callbacks_(std::move(callbacks)) {
    setObjectName("postCard");
    setCursor(Qt::PointingHandCursor);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(8);

    // Meta row: avatar + r/comm · u/author · relative time
    auto* meta_row = new QHBoxLayout();
    meta_row->setSpacing(8);
    meta_row->addWidget(theme::make_avatar_badge(post.author_id, 22, this));

    const QString meta_text = QString("r/%1  •  u/%2  •  %3")
                                  .arg(community_name)
                                  .arg(theme::short_hex(post.author_id))
                                  .arg(theme::format_relative_time(post.t_eff));
    auto* meta_label = new QLabel(meta_text, this);
    meta_label->setObjectName("metaText");
    meta_label->setToolTip(
        QString("Author: %1\nRelay Time: %2")
            .arg(theme::full_hex(post.author_id))
            .arg(theme::format_exact_time(post.t_eff)));
    meta_row->addWidget(meta_label, 1);

    auto* hot_badge = new QLabel(QString("Hot %1").arg(post.hot_score, 0, 'f', 1), this);
    hot_badge->setObjectName("metaText");
    meta_row->addWidget(hot_badge);
    layout->addLayout(meta_row);

    // Title
    auto* title_label = new QLabel(QString::fromStdString(post.title), this);
    title_label->setObjectName("postCardTitle");
    title_label->setWordWrap(true);
    layout->addWidget(title_label);

    // Body snippet
    const QString preview = make_body_preview(post.body);
    if (!preview.isEmpty()) {
        auto* body_label = new QLabel(preview, this);
        body_label->setObjectName("postSnippet");
        body_label->setWordWrap(true);
        layout->addWidget(body_label);
    }

    // Action pill footer
    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);

    auto* vote_pill = new QFrame(this);
    vote_pill->setObjectName("votePill");
    auto* vote_layout = new QHBoxLayout(vote_pill);
    vote_layout->setContentsMargins(4, 2, 4, 2);
    vote_layout->setSpacing(2);

    auto* up_btn = new QPushButton("▲", vote_pill);
    up_btn->setObjectName("voteUpBtn");
    up_btn->setToolTip("Upvote post");
    auto* score_lbl = new QLabel(theme::format_score(post.weighted_score), vote_pill);
    score_lbl->setStyleSheet("font-weight: 700; font-size: 12px; padding: 0 4px;");
    auto* down_btn = new QPushButton("▼", vote_pill);
    down_btn->setObjectName("voteDownBtn");
    down_btn->setToolTip("Downvote post");

    vote_layout->addWidget(up_btn);
    vote_layout->addWidget(score_lbl);
    vote_layout->addWidget(down_btn);
    footer->addWidget(vote_pill);

    auto* comments_btn = new QPushButton(
        QString("💬  %1 Comment%2")
            .arg(post.comment_count)
            .arg(post.comment_count == 1U ? "" : "s"),
        this);
    comments_btn->setToolTip("Open thread");
    footer->addWidget(comments_btn);

    auto* endorse_btn = new QPushButton("★  Endorse", this);
    endorse_btn->setToolTip("Endorse author in Web of Trust");
    footer->addWidget(endorse_btn);
    footer->addStretch(1);

    layout->addLayout(footer);

    connect(up_btn, &QPushButton::clicked, this, [this]() {
        if (callbacks_.on_vote) {
            callbacks_.on_vote(post_id_, 1);
        }
    });
    connect(down_btn, &QPushButton::clicked, this, [this]() {
        if (callbacks_.on_vote) {
            callbacks_.on_vote(post_id_, -1);
        }
    });
    connect(comments_btn, &QPushButton::clicked, this, [this]() {
        if (callbacks_.on_open) {
            callbacks_.on_open(post_id_);
        }
    });
    connect(endorse_btn, &QPushButton::clicked, this, [this, author_id = post.author_id]() {
        if (callbacks_.on_endorse) {
            callbacks_.on_endorse(author_id);
        }
    });
}

void PostCardWidget::mousePressEvent(QMouseEvent* event) {
    if (event != nullptr && event->button() == Qt::LeftButton && callbacks_.on_open) {
        callbacks_.on_open(post_id_);
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

CommentWidget::CommentWidget(
    const sync::CommentView& comment,
    int depth,
    ReplyCallback on_reply,
    QWidget* parent)
    : QFrame(parent) {
    static constexpr std::array<const char*, 4> kRailColors{
        "#2A3A42",
        "#374E5A",
        "#485A6B",
        "#3A4756",
    };

    const QString rail_color =
        QString::fromLatin1(kRailColors[static_cast<std::size_t>(depth) % kRailColors.size()]);

    if (depth > 0) {
        setStyleSheet(QString("CommentWidget { background: transparent; border: none; "
                              "border-left: 2px solid %1; margin-left: 14px; padding-left: 12px; }")
                          .arg(rail_color));
    } else {
        setStyleSheet(
            "CommentWidget { background: transparent; border: none; padding-top: 6px; }");
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(depth > 0 ? 12 : 0, 4, 0, 4);
    layout->setSpacing(6);

    // Header: avatar + u/author + relative time
    auto* header_row = new QHBoxLayout();
    header_row->setSpacing(8);
    header_row->addWidget(theme::make_avatar_badge(comment.author_id, 20, this));

    auto* author_lbl = new QLabel(
        QString("u/%1  •  %2")
            .arg(theme::short_hex(comment.author_id))
            .arg(theme::format_relative_time(comment.t_eff)),
        this);
    author_lbl->setObjectName("metaText");
    author_lbl->setToolTip(
        QString("Author: %1\nComment ID: %2\nRelay Time: %3")
            .arg(theme::full_hex(comment.author_id))
            .arg(theme::full_hex(comment.id))
            .arg(theme::format_exact_time(comment.t_eff)));
    header_row->addWidget(author_lbl, 1);
    layout->addLayout(header_row);

    // Comment body
    auto* body_lbl = new QLabel(QString::fromStdString(comment.body), this);
    body_lbl->setObjectName("postBody");
    body_lbl->setWordWrap(true);
    body_lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(body_lbl);

    // Action row
    auto* action_row = new QHBoxLayout();
    action_row->setSpacing(6);
    auto* reply_btn = new QPushButton("↩ Reply", this);
    reply_btn->setObjectName("ghostButton");
    action_row->addWidget(reply_btn);
    action_row->addStretch(1);
    layout->addLayout(action_row);

    // Inline reply composer (hidden until Reply clicked)
    reply_box_ = new QFrame(this);
    reply_box_->setVisible(false);
    auto* reply_layout = new QHBoxLayout(reply_box_);
    reply_layout->setContentsMargins(0, 2, 0, 4);
    reply_layout->setSpacing(6);

    reply_input_ = new QLineEdit(reply_box_);
    reply_input_->setPlaceholderText("Write a reply...");
    auto* send_btn = new QPushButton("Reply", reply_box_);
    send_btn->setObjectName("accentButton");
    auto* cancel_btn = new QPushButton("Cancel", reply_box_);
    cancel_btn->setObjectName("ghostButton");

    reply_layout->addWidget(reply_input_, 1);
    reply_layout->addWidget(send_btn);
    reply_layout->addWidget(cancel_btn);
    layout->addWidget(reply_box_);

    connect(reply_btn, &QPushButton::clicked, this, [this]() {
        const bool show = !reply_box_->isVisible();
        reply_box_->setVisible(show);
        if (show) {
            reply_input_->setFocus();
        }
    });
    connect(cancel_btn, &QPushButton::clicked, this, [this]() {
        reply_input_->clear();
        reply_box_->setVisible(false);
    });

    auto submit = [this, cid = comment.id, on_reply]() {
        const QString text = reply_input_->text().trimmed();
        if (text.isEmpty()) {
            return;
        }
        reply_input_->clear();
        reply_box_->setVisible(false);
        if (on_reply) {
            on_reply(cid, text.toStdString());
        }
    };
    connect(send_btn, &QPushButton::clicked, this, submit);
    connect(reply_input_, &QLineEdit::returnPressed, this, submit);

    // Render nested replies recursively
    for (const auto& child : comment.replies) {
        layout->addWidget(new CommentWidget(child, depth + 1, on_reply, this));
    }
}

}  // namespace redoit::desktop
