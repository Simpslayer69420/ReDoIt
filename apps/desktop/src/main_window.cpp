#include "main_window.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <tuple>
#include <utility>

#include "theme.hpp"
#include "widgets.hpp"

namespace redoit::desktop {

namespace {

void clear_layout(QLayout* layout) {
    if (layout == nullptr) {
        return;
    }
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        if (QLayout* child_layout = item->layout()) {
            clear_layout(child_layout);
        }
        delete item;
    }
}

[[nodiscard]] QString strip_r_prefix(const QString& input) {
    QString s = input.trimmed();
    if (s.startsWith("r/", Qt::CaseInsensitive)) {
        s = s.mid(2).trimmed();
    }
    return s;
}

}  // namespace

MainWindow::MainWindow(DesktopLaunchOptions options, QWidget* parent)
    : QMainWindow(parent),
      options_(std::move(options)),
      relays_text_(options_.relays),
      current_community_(options_.community.empty() ? std::string("rust") : options_.community) {
    if (options_.identity_path.empty()) {
        options_.identity_path = sync::default_identity_path();
    }

    setWindowTitle("ReDoIt");
    resize(1320, 840);

    worker_ = std::thread(&MainWindow::worker_loop, this);

    setup_ui();
    setStyleSheet(theme::kRedditDarkQss);
    load_initial_identity();
    update_relay_pill();
    update_sort_pills();
    update_about_card();

    if (!options_.skip_initial_refresh) {
        refresh_feed();
    } else {
        render_feed_cards();
        statusBar()->showMessage("Ready");
    }
}

MainWindow::~MainWindow() {
    alive_->store(false, std::memory_order_release);
    {
        std::lock_guard lock(job_mutex_);
        stop_worker_ = true;
        job_queue_.clear();
    }
    job_cv_.notify_one();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void MainWindow::worker_loop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock lock(job_mutex_);
            job_cv_.wait(lock, [this]() { return !job_queue_.empty() || stop_worker_; });
            if (stop_worker_ && job_queue_.empty()) {
                return;
            }
            task = std::move(job_queue_.front());
            job_queue_.pop_front();
        }
        task();
    }
}

QWidget* MainWindow::build_top_nav(QWidget* parent) {
    auto* top_nav = new QFrame(parent);
    top_nav->setObjectName("topNavBar");
    top_nav->setFixedHeight(56);
    auto* nav_layout = new QHBoxLayout(top_nav);
    nav_layout->setContentsMargins(16, 8, 16, 8);
    nav_layout->setSpacing(12);

    auto* logo_btn = new QPushButton(top_nav);
    logo_btn->setStyleSheet("background: transparent; border: none; padding: 0;");
    logo_btn->setCursor(Qt::PointingHandCursor);
    auto* logo_row = new QHBoxLayout(logo_btn);
    logo_row->setContentsMargins(0, 0, 6, 0);
    logo_row->setSpacing(8);

    auto* logo_circle = new QLabel("R", logo_btn);
    logo_circle->setFixedSize(32, 32);
    logo_circle->setAlignment(Qt::AlignCenter);
    logo_circle->setStyleSheet(
        "background-color: #FF4500; color: #FFFFFF; border-radius: 16px; "
        "font-size: 17px; font-weight: 900;");
    auto* brand_lbl = new QLabel("ReDoIt", logo_btn);
    brand_lbl->setObjectName("brandTitle");
    logo_row->addWidget(logo_circle);
    logo_row->addWidget(brand_lbl);
    logo_btn->setFixedSize(112, 36);

    jump_edit_ = new QLineEdit(top_nav);
    jump_edit_->setObjectName("searchPill");
    jump_edit_->setPlaceholderText("Jump to r/community or paste 64-hex community ID...");
    jump_edit_->setMaximumWidth(540);

    create_post_btn_ = new QPushButton("+ Create", top_nav);
    create_post_btn_->setObjectName("accentButton");

    refresh_btn_ = new QPushButton("↻", top_nav);
    refresh_btn_->setToolTip("Sync & verify feed");
    refresh_btn_->setFixedWidth(38);

    relays_btn_ = new QPushButton("Relays", top_nav);
    relays_btn_->setToolTip("Configure relay WebSocket endpoints");

    profile_btn_ = new QPushButton("Identity", top_nav);
    profile_btn_->setToolTip("Manage Master/Subkey identity");

    nav_layout->addWidget(logo_btn);
    nav_layout->addStretch(1);
    nav_layout->addWidget(jump_edit_, 2);
    nav_layout->addStretch(1);
    nav_layout->addWidget(create_post_btn_);
    nav_layout->addWidget(refresh_btn_);
    nav_layout->addWidget(relays_btn_);
    nav_layout->addWidget(profile_btn_);

    connect(logo_btn, &QPushButton::clicked, this, &MainWindow::show_feed_page);
    connect(refresh_btn_, &QPushButton::clicked, this, &MainWindow::refresh_feed);
    connect(create_post_btn_, &QPushButton::clicked, this, &MainWindow::on_new_post_clicked);
    connect(relays_btn_, &QPushButton::clicked, this, &MainWindow::on_relays_dialog_clicked);
    connect(profile_btn_, &QPushButton::clicked, this, &MainWindow::on_identity_dialog_clicked);
    connect(jump_edit_, &QLineEdit::returnPressed, this, [this]() {
        const QString target = strip_r_prefix(jump_edit_->text());
        if (!target.isEmpty()) {
            jump_edit_->clear();
            switch_to_community(target);
        }
    });

    return top_nav;
}

QWidget* MainWindow::build_left_rail(QWidget* parent) {
    auto* left_rail = new QFrame(parent);
    left_rail->setObjectName("leftRail");
    left_rail->setFixedWidth(220);
    auto* left_layout = new QVBoxLayout(left_rail);
    left_layout->setContentsMargins(12, 16, 12, 14);
    left_layout->setSpacing(10);

    auto* nav_hdr = new QLabel("COMMUNITIES", left_rail);
    nav_hdr->setObjectName("sectionHeader");
    left_layout->addWidget(nav_hdr);

    communities_nav_ = new QListWidget(left_rail);
    communities_nav_->setObjectName("communityNav");
    for (const char* name : {"rust", "cpp", "general", "meta"}) {
        communities_nav_->addItem(QString("r/") + name);
    }
    const QString initial_item = QString("r/") + QString::fromStdString(current_community_);
    if (communities_nav_->findItems(initial_item, Qt::MatchExactly).isEmpty()) {
        communities_nav_->addItem(initial_item);
    }
    const auto matches = communities_nav_->findItems(initial_item, Qt::MatchExactly);
    if (!matches.isEmpty()) {
        communities_nav_->setCurrentItem(matches.first());
    }
    left_layout->addWidget(communities_nav_, 1);

    auto* add_comm_row = new QHBoxLayout();
    add_comm_row->setSpacing(6);
    add_community_edit_ = new QLineEdit(left_rail);
    add_community_edit_->setPlaceholderText("Join r/...");
    auto* add_comm_btn = new QPushButton("+", left_rail);
    add_comm_btn->setFixedWidth(34);
    add_comm_row->addWidget(add_community_edit_, 1);
    add_comm_row->addWidget(add_comm_btn);
    left_layout->addLayout(add_comm_row);

    connect(communities_nav_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (item != nullptr) {
            switch_to_community(strip_r_prefix(item->text()));
        }
    });
    auto add_community = [this]() {
        const QString target = strip_r_prefix(add_community_edit_->text());
        if (!target.isEmpty()) {
            add_community_edit_->clear();
            switch_to_community(target);
        }
    };
    connect(add_comm_btn, &QPushButton::clicked, this, add_community);
    connect(add_community_edit_, &QLineEdit::returnPressed, this, add_community);

    return left_rail;
}

QWidget* MainWindow::build_feed_page(QWidget* parent) {
    auto* feed_scroll = new QScrollArea(parent);
    feed_scroll->setWidgetResizable(true);
    auto* feed_viewport = new QWidget(feed_scroll);
    feed_viewport->setObjectName("canvas");
    auto* feed_outer = new QHBoxLayout(feed_viewport);
    feed_outer->setContentsMargins(20, 16, 20, 24);
    feed_outer->addStretch(1);

    auto* feed_col = new QWidget(feed_viewport);
    feed_col->setObjectName("canvas");
    feed_col->setMaximumWidth(760);
    feed_col->setMinimumWidth(480);
    auto* feed_col_layout = new QVBoxLayout(feed_col);
    feed_col_layout->setContentsMargins(0, 0, 0, 0);
    feed_col_layout->setSpacing(12);

    // Community Banner Card
    auto* banner_card = new QFrame(feed_col);
    banner_card->setObjectName("bannerCard");
    auto* banner_layout = new QVBoxLayout(banner_card);
    banner_layout->setContentsMargins(0, 0, 0, 14);
    banner_layout->setSpacing(10);

    auto* banner_strip = new QFrame(banner_card);
    banner_strip->setObjectName("bannerStrip");
    banner_strip->setFixedHeight(52);
    banner_layout->addWidget(banner_strip);

    auto* banner_body = new QHBoxLayout();
    banner_body->setContentsMargins(16, 0, 16, 0);
    banner_body->setSpacing(12);

    auto* banner_icon = new QLabel("r/", banner_card);
    banner_icon->setFixedSize(48, 48);
    banner_icon->setAlignment(Qt::AlignCenter);
    banner_icon->setStyleSheet(
        "background-color: #FF4500; color: #FFFFFF; border-radius: 24px; "
        "border: 3px solid #131F23; font-size: 18px; font-weight: 900;");

    auto* banner_text_col = new QVBoxLayout();
    banner_text_col->setSpacing(2);
    banner_title_label_ =
        new QLabel(QString("r/") + QString::fromStdString(current_community_), banner_card);
    banner_title_label_->setObjectName("bannerTitle");
    banner_sub_label_ = new QLabel("Decentralized community feed", banner_card);
    banner_sub_label_->setObjectName("metaText");
    banner_text_col->addWidget(banner_title_label_);
    banner_text_col->addWidget(banner_sub_label_);

    banner_create_btn_ = new QPushButton("+ Create Post", banner_card);
    banner_create_btn_->setObjectName("accentButton");

    banner_body->addWidget(banner_icon);
    banner_body->addLayout(banner_text_col, 1);
    banner_body->addWidget(banner_create_btn_);
    banner_layout->addLayout(banner_body);
    feed_col_layout->addWidget(banner_card);

    // Sort Bar
    auto* sort_row = new QHBoxLayout();
    sort_row->setSpacing(6);
    sort_hot_btn_ = new QPushButton("Hot", feed_col);
    sort_new_btn_ = new QPushButton("New", feed_col);
    sort_top_btn_ = new QPushButton("Top", feed_col);
    sort_row->addWidget(sort_hot_btn_);
    sort_row->addWidget(sort_new_btn_);
    sort_row->addWidget(sort_top_btn_);
    sort_row->addStretch(1);
    feed_col_layout->addLayout(sort_row);

    feed_cards_host_ = new QWidget(feed_col);
    feed_cards_host_->setObjectName("canvas");
    feed_cards_layout_ = new QVBoxLayout(feed_cards_host_);
    feed_cards_layout_->setContentsMargins(0, 0, 0, 0);
    feed_cards_layout_->setSpacing(10);
    feed_col_layout->addWidget(feed_cards_host_);
    feed_col_layout->addStretch(1);

    feed_outer->addWidget(feed_col, 10);
    feed_outer->addStretch(1);
    feed_scroll->setWidget(feed_viewport);

    connect(banner_create_btn_, &QPushButton::clicked, this, &MainWindow::on_new_post_clicked);
    auto bind_sort = [this](QPushButton* btn, FeedSortMode mode) {
        connect(btn, &QPushButton::clicked, this, [this, mode]() {
            sort_mode_ = mode;
            update_sort_pills();
            render_feed_cards();
        });
    };
    bind_sort(sort_hot_btn_, FeedSortMode::Hot);
    bind_sort(sort_new_btn_, FeedSortMode::New);
    bind_sort(sort_top_btn_, FeedSortMode::Top);

    return feed_scroll;
}

QWidget* MainWindow::build_thread_page(QWidget* parent) {
    auto* thread_scroll = new QScrollArea(parent);
    thread_scroll->setWidgetResizable(true);
    auto* thread_viewport = new QWidget(thread_scroll);
    thread_viewport->setObjectName("canvas");
    auto* thread_outer = new QHBoxLayout(thread_viewport);
    thread_outer->setContentsMargins(20, 16, 20, 24);
    thread_outer->addStretch(1);

    auto* thread_col = new QWidget(thread_viewport);
    thread_col->setObjectName("canvas");
    thread_col->setMaximumWidth(760);
    thread_col->setMinimumWidth(480);
    auto* thread_col_layout = new QVBoxLayout(thread_col);
    thread_col_layout->setContentsMargins(0, 0, 0, 0);
    thread_col_layout->setSpacing(12);

    auto* back_row = new QHBoxLayout();
    back_to_feed_btn_ = new QPushButton("← Back to feed", thread_col);
    back_row->addWidget(back_to_feed_btn_);
    back_row->addStretch(1);
    thread_col_layout->addLayout(back_row);

    // Full Post Detail Card
    auto* full_post_card = new QFrame(thread_col);
    full_post_card->setObjectName("card");
    auto* fp_layout = new QVBoxLayout(full_post_card);
    fp_layout->setContentsMargins(18, 16, 18, 16);
    fp_layout->setSpacing(10);

    thread_meta_row_ = new QHBoxLayout();
    thread_meta_row_->setSpacing(8);
    thread_meta_label_ = new QLabel("", full_post_card);
    thread_meta_label_->setObjectName("metaText");
    thread_meta_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    thread_meta_row_->addWidget(thread_meta_label_, 1);
    fp_layout->addLayout(thread_meta_row_);

    thread_title_label_ = new QLabel("", full_post_card);
    thread_title_label_->setObjectName("threadTitle");
    thread_title_label_->setWordWrap(true);
    thread_title_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fp_layout->addWidget(thread_title_label_);

    thread_body_label_ = new QLabel("", full_post_card);
    thread_body_label_->setObjectName("postBody");
    thread_body_label_->setWordWrap(true);
    thread_body_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fp_layout->addWidget(thread_body_label_);

    auto* fp_actions = new QHBoxLayout();
    fp_actions->setSpacing(8);

    auto* thread_vote_pill = new QFrame(full_post_card);
    thread_vote_pill->setObjectName("votePill");
    auto* tv_layout = new QHBoxLayout(thread_vote_pill);
    tv_layout->setContentsMargins(4, 2, 4, 2);
    tv_layout->setSpacing(2);
    thread_up_btn_ = new QPushButton("▲", thread_vote_pill);
    thread_up_btn_->setObjectName("voteUpBtn");
    thread_score_label_ = new QLabel("0", thread_vote_pill);
    thread_score_label_->setStyleSheet("font-weight: 700; font-size: 12px; padding: 0 4px;");
    thread_down_btn_ = new QPushButton("▼", thread_vote_pill);
    thread_down_btn_->setObjectName("voteDownBtn");
    tv_layout->addWidget(thread_up_btn_);
    tv_layout->addWidget(thread_score_label_);
    tv_layout->addWidget(thread_down_btn_);

    thread_comment_count_label_ = new QLabel("💬 0 Comments", full_post_card);
    thread_comment_count_label_->setObjectName("metaText");
    thread_endorse_btn_ = new QPushButton("★ Endorse Author", full_post_card);
    thread_hide_btn_ = new QPushButton("Hide", full_post_card);
    thread_ban_btn_ = new QPushButton("Ban Author", full_post_card);

    fp_actions->addWidget(thread_vote_pill);
    fp_actions->addWidget(thread_comment_count_label_);
    fp_actions->addWidget(thread_endorse_btn_);
    fp_actions->addStretch(1);
    fp_actions->addWidget(thread_hide_btn_);
    fp_actions->addWidget(thread_ban_btn_);
    fp_layout->addLayout(fp_actions);
    thread_col_layout->addWidget(full_post_card);

    // Top-level Comment Composer Card
    auto* composer_card = new QFrame(thread_col);
    composer_card->setObjectName("card");
    auto* comp_layout = new QVBoxLayout(composer_card);
    comp_layout->setContentsMargins(16, 12, 16, 12);
    comp_layout->setSpacing(8);

    top_comment_input_ = new QPlainTextEdit(composer_card);
    top_comment_input_->setPlaceholderText("Add a comment...");
    top_comment_input_->setFixedHeight(78);
    comp_layout->addWidget(top_comment_input_);

    auto* comp_btn_row = new QHBoxLayout();
    comp_btn_row->addStretch(1);
    top_comment_submit_btn_ = new QPushButton("Comment", composer_card);
    top_comment_submit_btn_->setObjectName("accentButton");
    comp_btn_row->addWidget(top_comment_submit_btn_);
    comp_layout->addLayout(comp_btn_row);
    thread_col_layout->addWidget(composer_card);

    // Comments Card
    auto* comments_card = new QFrame(thread_col);
    comments_card->setObjectName("card");
    auto* comments_card_layout = new QVBoxLayout(comments_card);
    comments_card_layout->setContentsMargins(16, 14, 16, 16);
    comments_card_layout->setSpacing(8);

    auto* comments_hdr = new QLabel("Discussion", comments_card);
    comments_hdr->setObjectName("cardTitle");
    comments_card_layout->addWidget(comments_hdr);

    comments_host_ = new QWidget(comments_card);
    comments_host_->setStyleSheet("background: transparent;");
    comments_layout_ = new QVBoxLayout(comments_host_);
    comments_layout_->setContentsMargins(0, 0, 0, 0);
    comments_layout_->setSpacing(8);
    comments_card_layout->addWidget(comments_host_);
    thread_col_layout->addWidget(comments_card);
    thread_col_layout->addStretch(1);

    thread_outer->addWidget(thread_col, 10);
    thread_outer->addStretch(1);
    thread_scroll->setWidget(thread_viewport);

    connect(back_to_feed_btn_, &QPushButton::clicked, this, &MainWindow::show_feed_page);
    connect(thread_up_btn_, &QPushButton::clicked, this, [this]() {
        if (selected_post_id_.has_value()) {
            on_vote_post(*selected_post_id_, 1);
        }
    });
    connect(thread_down_btn_, &QPushButton::clicked, this, [this]() {
        if (selected_post_id_.has_value()) {
            on_vote_post(*selected_post_id_, -1);
        }
    });
    connect(thread_endorse_btn_, &QPushButton::clicked, this, [this]() {
        if (const auto* post = find_selected_post()) {
            on_endorse_author(post->author_id);
        }
    });
    connect(thread_hide_btn_, &QPushButton::clicked, this, [this]() {
        on_mod_action_clicked(protocol_core::ModActionKind::HideEvent);
    });
    connect(thread_ban_btn_, &QPushButton::clicked, this, [this]() {
        on_mod_action_clicked(protocol_core::ModActionKind::BanUser);
    });
    connect(top_comment_submit_btn_, &QPushButton::clicked, this, [this]() {
        if (!selected_post_id_.has_value()) {
            return;
        }
        const QString text = top_comment_input_->toPlainText().trimmed();
        if (!text.isEmpty()) {
            top_comment_input_->clear();
            on_comment_submit(*selected_post_id_, text.toStdString());
        }
    });

    return thread_scroll;
}

QWidget* MainWindow::build_right_rail(QWidget* parent) {
    auto* right_rail = new QWidget(parent);
    right_rail->setObjectName("canvas");
    right_rail->setFixedWidth(285);
    auto* right_layout = new QVBoxLayout(right_rail);
    right_layout->setContentsMargins(0, 16, 16, 16);
    right_layout->setSpacing(12);

    // About Community Card
    auto* about_card = new QFrame(right_rail);
    about_card->setObjectName("card");
    auto* about_layout = new QVBoxLayout(about_card);
    about_layout->setContentsMargins(14, 14, 14, 14);
    about_layout->setSpacing(8);

    about_title_label_ = new QLabel("About community", about_card);
    about_title_label_->setObjectName("cardTitle");
    auto* about_desc = new QLabel(
        "Censorship-resistant forum community. Every event is signed with Ed25519 and verified locally.",
        about_card);
    about_desc->setObjectName("metaText");
    about_desc->setWordWrap(true);

    about_id_label_ = new QLabel("", about_card);
    about_id_label_->setObjectName("metaText");
    about_id_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    about_id_label_->setWordWrap(true);

    about_stats_label_ = new QLabel("", about_card);
    about_stats_label_->setStyleSheet("font-weight: 600; font-size: 12px; color: #D7E0E4;");

    about_create_btn_ = new QPushButton("Create Post", about_card);
    about_create_btn_->setObjectName("accentButton");

    about_layout->addWidget(about_title_label_);
    about_layout->addWidget(about_desc);
    about_layout->addWidget(about_id_label_);
    about_layout->addWidget(about_stats_label_);
    about_layout->addWidget(about_create_btn_);
    right_layout->addWidget(about_card);

    // Identity & WoT Card
    auto* wot_card = new QFrame(right_rail);
    wot_card->setObjectName("card");
    auto* wot_layout = new QVBoxLayout(wot_card);
    wot_layout->setContentsMargins(14, 14, 14, 14);
    wot_layout->setSpacing(8);

    auto* wot_title = new QLabel("Identity & Web of Trust", wot_card);
    wot_title->setObjectName("cardTitle");
    wot_layout->addWidget(wot_title);

    side_id_header_row_ = new QHBoxLayout();
    side_id_header_row_->setSpacing(8);
    side_id_label_ = new QLabel("No active identity", wot_card);
    side_id_label_->setObjectName("metaText");
    side_id_label_->setWordWrap(true);
    side_id_header_row_->addWidget(side_id_label_, 1);
    wot_layout->addLayout(side_id_header_row_);

    auto* side_id_btns = new QHBoxLayout();
    side_id_btns->setSpacing(6);
    side_keygen_btn_ = new QPushButton("Keygen", wot_card);
    side_register_btn_ = new QPushButton("Register", wot_card);
    side_id_btns->addWidget(side_keygen_btn_);
    side_id_btns->addWidget(side_register_btn_);
    wot_layout->addLayout(side_id_btns);

    auto* wot_note = new QLabel(
        "Scores use 3-hop out-degree normalized Web of Trust from your active Master Key.",
        wot_card);
    wot_note->setObjectName("metaText");
    wot_note->setWordWrap(true);
    wot_layout->addWidget(wot_note);
    right_layout->addWidget(wot_card);
    right_layout->addStretch(1);

    connect(about_create_btn_, &QPushButton::clicked, this, &MainWindow::on_new_post_clicked);
    connect(side_keygen_btn_, &QPushButton::clicked, this, &MainWindow::on_keygen_clicked);
    connect(side_register_btn_, &QPushButton::clicked, this, &MainWindow::on_register_clicked);

    return right_rail;
}

void MainWindow::setup_ui() {
    auto* root = new QWidget(this);
    root->setObjectName("canvas");
    auto* root_layout = new QVBoxLayout(root);
    root_layout->setContentsMargins(0, 0, 0, 0);
    root_layout->setSpacing(0);

    root_layout->addWidget(build_top_nav(root));

    auto* body = new QWidget(root);
    body->setObjectName("canvas");
    auto* body_layout = new QHBoxLayout(body);
    body_layout->setContentsMargins(0, 0, 0, 0);
    body_layout->setSpacing(0);

    body_layout->addWidget(build_left_rail(body));

    center_stack_ = new QStackedWidget(body);
    center_stack_->addWidget(build_feed_page(center_stack_));
    center_stack_->addWidget(build_thread_page(center_stack_));
    body_layout->addWidget(center_stack_, 1);

    body_layout->addWidget(build_right_rail(body));
    root_layout->addWidget(body, 1);

    setCentralWidget(root);
    statusBar()->showMessage("Ready");
}

void MainWindow::load_initial_identity() {
    try {
        identity_ = sync::try_load_identity_file(options_.identity_path);
    } catch (const std::exception& ex) {
        identity_ = std::nullopt;
        statusBar()->showMessage(QString("Identity warning: ") + ex.what());
    }
    update_identity_ui();
}

void MainWindow::update_identity_ui() {
    while (side_id_header_row_->count() > 1) {
        if (QLayoutItem* item = side_id_header_row_->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->deleteLater();
            }
            delete item;
        }
    }

    if (!identity_.has_value()) {
        profile_btn_->setText("Sign In / Keygen");
        side_id_label_->setText("No identity key loaded yet.");
        side_register_btn_->setEnabled(false);
        return;
    }

    const auto author_id = protocol_core::key_id(identity_->master.public_key);
    const QString short_id = theme::short_hex(author_id);
    profile_btn_->setText("u/" + short_id);
    side_id_header_row_->insertWidget(0, theme::make_avatar_badge(author_id, 28, this));
    side_id_label_->setText("u/" + short_id + "\n" +
                            QString::fromStdString(options_.identity_path.filename().string()));
    side_register_btn_->setEnabled(active_jobs_.load() == 0U);
}

void MainWindow::update_relay_pill() {
    try {
        const auto eps = current_relays();
        relays_btn_->setText(
            eps.size() == 1U
                ? QString::fromStdString(eps[0].host) + ":" + QString::number(eps[0].port)
                : QString("%1 Relays").arg(eps.size()));
    } catch (...) {
        relays_btn_->setText("Relays");
    }
}

void MainWindow::update_sort_pills() {
    auto apply = [](QPushButton* btn, bool active) {
        btn->setObjectName(active ? "sortPillActive" : "sortPill");
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    };
    apply(sort_hot_btn_, sort_mode_ == FeedSortMode::Hot);
    apply(sort_new_btn_, sort_mode_ == FeedSortMode::New);
    apply(sort_top_btn_, sort_mode_ == FeedSortMode::Top);
}

void MainWindow::update_about_card() {
    const QString comm_name = QString::fromStdString(current_community_);
    const auto comm_id = sync::resolve_community_id(current_community_);

    banner_title_label_->setText("r/" + comm_name);
    banner_sub_label_->setText("id: " + theme::short_hex(comm_id));
    about_title_label_->setText("About r/" + comm_name);
    about_id_label_->setText("Community ID:\n" + theme::full_hex(comm_id));
    back_to_feed_btn_->setText("← Back to r/" + comm_name);

    std::size_t relay_count = 0;
    try {
        relay_count = current_relays().size();
    } catch (...) {
        relay_count = 0;
    }

    about_stats_label_->setText(
        QString("%1 Post(s)   •   %2 Verified Event(s)   •   %3 Relay(s)")
            .arg(current_feed_.posts.size())
            .arg(current_feed_.verified_event_count)
            .arg(relay_count));
}

void MainWindow::switch_to_community(const QString& raw_name) {
    const QString clean = strip_r_prefix(raw_name);
    if (clean.isEmpty()) {
        return;
    }
    current_community_ = clean.toStdString();
    selected_post_id_ = std::nullopt;

    const QString nav_text = "r/" + clean;
    auto found = communities_nav_->findItems(nav_text, Qt::MatchExactly);
    if (found.isEmpty()) {
        communities_nav_->addItem(nav_text);
        found = communities_nav_->findItems(nav_text, Qt::MatchExactly);
    }
    if (!found.isEmpty()) {
        communities_nav_->setCurrentItem(found.first());
    }

    show_feed_page();
    update_about_card();
    refresh_feed();
}

void MainWindow::show_feed_page() {
    center_stack_->setCurrentIndex(0);
}

void MainWindow::open_post_thread(const protocol_core::Hash32& post_id) {
    selected_post_id_ = post_id;
    render_thread_view();
    center_stack_->setCurrentIndex(1);
}

std::vector<sync::RelayEndpoint> MainWindow::current_relays() const {
    return sync::parse_relay_list(relays_text_);
}

const sync::PostView* MainWindow::find_selected_post() const {
    if (!selected_post_id_.has_value()) {
        return nullptr;
    }
    for (const auto& p : current_feed_.posts) {
        if (p.id == *selected_post_id_) {
            return &p;
        }
    }
    return nullptr;
}

bool MainWindow::ensure_identity() {
    if (identity_.has_value()) {
        return true;
    }
    on_identity_dialog_clicked();
    return false;
}

std::optional<std::vector<sync::RelayEndpoint>> MainWindow::try_current_relays() {
    try {
        return current_relays();
    } catch (const std::exception& ex) {
        QMessageBox::warning(this, "Invalid Relays", ex.what());
        return std::nullopt;
    }
}

void MainWindow::set_busy(bool busy, const QString& status_message) {
    refresh_btn_->setEnabled(!busy);
    create_post_btn_->setEnabled(!busy);
    banner_create_btn_->setEnabled(!busy);
    about_create_btn_->setEnabled(!busy);
    side_keygen_btn_->setEnabled(!busy);
    side_register_btn_->setEnabled(!busy && identity_.has_value());
    top_comment_submit_btn_->setEnabled(!busy);
    thread_up_btn_->setEnabled(!busy);
    thread_down_btn_->setEnabled(!busy);
    thread_endorse_btn_->setEnabled(!busy);
    thread_hide_btn_->setEnabled(!busy);
    thread_ban_btn_->setEnabled(!busy);
    statusBar()->showMessage(status_message);
}

template <typename WorkFn, typename DoneFn>
void MainWindow::run_async(const QString& status_message, WorkFn work, DoneFn on_done) {
    active_jobs_.fetch_add(1U, std::memory_order_acq_rel);
    set_busy(true, status_message);

    {
        std::lock_guard lock(job_mutex_);
        job_queue_.emplace_back([this,
                                 alive = alive_,
                                 work = std::move(work),
                                 on_done = std::move(on_done)]() mutable {
            using ResultT = std::invoke_result_t<WorkFn>;
            std::optional<ResultT> result;
            QString error_text;
            try {
                result.emplace(work());
            } catch (const std::exception& ex) {
                error_text = QString::fromUtf8(ex.what());
            } catch (...) {
                error_text = "Unknown error";
            }

            QMetaObject::invokeMethod(
                this,
                [this,
                 alive,
                 result = std::move(result),
                 error_text,
                 on_done = std::move(on_done)]() mutable {
                    if (!alive->load(std::memory_order_acquire)) {
                        return;
                    }
                    const std::size_t prev = active_jobs_.fetch_sub(1U, std::memory_order_acq_rel);
                    const bool still_busy = prev > 1U;

                    if (!error_text.isEmpty()) {
                        set_busy(still_busy, "Error: " + error_text);
                        QMessageBox::warning(this, "ReDoIt Error", error_text);
                        return;
                    }
                    on_done(std::move(*result));
                    set_busy(still_busy, statusBar()->currentMessage());
                },
                Qt::QueuedConnection);
        });
    }
    job_cv_.notify_one();
}

template <typename WorkFn>
void MainWindow::run_publish_action(
    const QString& busy_msg,
    const QString& done_label,
    WorkFn work,
    bool return_to_feed) {
    run_async(
        busy_msg,
        std::move(work),
        [this, done_label, return_to_feed](sync::PublishOutcome outcome) {
            statusBar()->showMessage(
                QString("%1 (%2/%3 relays)")
                    .arg(done_label)
                    .arg(outcome.accepted_relays)
                    .arg(outcome.total_relays));
            if (return_to_feed) {
                show_feed_page();
            }
            refresh_feed();
        });
}

void MainWindow::refresh_feed() {
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }

    std::optional<protocol_core::Hash32> anchor;
    if (identity_.has_value()) {
        anchor = protocol_core::key_id(identity_->master.public_key);
    }

    const std::string comm = current_community_;
    run_async(
        "Syncing r/" + QString::fromStdString(comm) + "...",
        [relays = std::move(*relays), comm, anchor]() {
            return sync::fetch_community_feed(relays, comm, anchor);
        },
        [this](sync::CommunityFeedView feed) {
            current_feed_ = std::move(feed);
            update_about_card();
            render_feed_cards();
            if (center_stack_->currentIndex() == 1) {
                if (find_selected_post() != nullptr) {
                    render_thread_view();
                } else {
                    show_feed_page();
                }
            }
            statusBar()->showMessage(
                QString("Loaded %1 post(s) in r/%2 (%3 verified events)")
                    .arg(current_feed_.posts.size())
                    .arg(QString::fromStdString(current_community_))
                    .arg(current_feed_.verified_event_count));
        });
}

void MainWindow::render_feed_cards() {
    clear_layout(feed_cards_layout_);

    if (current_feed_.posts.empty()) {
        auto* empty_card = new QFrame(feed_cards_host_);
        empty_card->setObjectName("card");
        auto* empty_layout = new QVBoxLayout(empty_card);
        empty_layout->setContentsMargins(24, 32, 24, 32);
        empty_layout->setSpacing(10);
        empty_layout->setAlignment(Qt::AlignCenter);

        auto* title = new QLabel(
            QString("No posts in r/%1 yet").arg(QString::fromStdString(current_community_)),
            empty_card);
        title->setObjectName("postCardTitle");
        title->setAlignment(Qt::AlignCenter);

        auto* sub = new QLabel(
            "Be the first to start a conversation, or switch communities on the left.",
            empty_card);
        sub->setObjectName("metaText");
        sub->setAlignment(Qt::AlignCenter);

        auto* cta = new QPushButton("+ Create First Post", empty_card);
        cta->setObjectName("accentButton");
        connect(cta, &QPushButton::clicked, this, &MainWindow::on_new_post_clicked);

        empty_layout->addWidget(title);
        empty_layout->addWidget(sub);
        empty_layout->addWidget(cta, 0, Qt::AlignCenter);
        feed_cards_layout_->addWidget(empty_card);
        return;
    }

    std::vector<const sync::PostView*> ordered;
    ordered.reserve(current_feed_.posts.size());
    for (const auto& p : current_feed_.posts) {
        ordered.push_back(&p);
    }

    std::sort(ordered.begin(), ordered.end(), [this](const sync::PostView* a, const sync::PostView* b) {
        switch (sort_mode_) {
            case FeedSortMode::New:
                return std::tie(a->t_eff, a->id) > std::tie(b->t_eff, b->id);
            case FeedSortMode::Top:
                if (a->weighted_score != b->weighted_score) {
                    return a->weighted_score > b->weighted_score;
                }
                return std::tie(a->t_eff, a->id) > std::tie(b->t_eff, b->id);
            case FeedSortMode::Hot:
            default:
                if (a->hot_score != b->hot_score) {
                    return a->hot_score > b->hot_score;
                }
                return std::tie(a->t_eff, a->id) > std::tie(b->t_eff, b->id);
        }
    });

    const QString comm_name = QString::fromStdString(current_community_);
    for (const sync::PostView* p : ordered) {
        PostCardCallbacks cbs{
            .on_open = [this](const protocol_core::Hash32& pid) { open_post_thread(pid); },
            .on_vote = [this](const protocol_core::Hash32& pid, std::int8_t v) {
                on_vote_post(pid, v);
            },
            .on_endorse = [this](const protocol_core::Hash32& aid) { on_endorse_author(aid); },
        };
        feed_cards_layout_->addWidget(
            new PostCardWidget(*p, comm_name, std::move(cbs), feed_cards_host_));
    }
}

void MainWindow::render_thread_view() {
    const sync::PostView* post = find_selected_post();
    if (post == nullptr) {
        show_feed_page();
        return;
    }

    while (thread_meta_row_->count() > 1) {
        if (QLayoutItem* item = thread_meta_row_->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->deleteLater();
            }
            delete item;
        }
    }
    thread_meta_row_->insertWidget(0, theme::make_avatar_badge(post->author_id, 24, this));
    thread_meta_label_->setText(
        QString("r/%1  •  u/%2  •  %3   (id: %4)")
            .arg(QString::fromStdString(current_community_))
            .arg(theme::short_hex(post->author_id))
            .arg(theme::format_relative_time(post->t_eff))
            .arg(theme::short_hex(post->id)));
    thread_meta_label_->setToolTip(
        QString("Author: %1\nPost ID: %2\nRelay Time: %3")
            .arg(theme::full_hex(post->author_id))
            .arg(theme::full_hex(post->id))
            .arg(theme::format_exact_time(post->t_eff)));

    thread_title_label_->setText(QString::fromStdString(post->title));
    thread_body_label_->setText(QString::fromStdString(post->body));
    thread_body_label_->setVisible(!post->body.empty());

    thread_score_label_->setText(theme::format_score(post->weighted_score));
    thread_comment_count_label_->setText(
        QString("💬 %1 Comment%2")
            .arg(post->comment_count)
            .arg(post->comment_count == 1U ? "" : "s"));

    clear_layout(comments_layout_);
    if (post->comments.empty()) {
        auto* empty_lbl = new QLabel(
            "No comments yet. Be the first to share what you think!",
            comments_host_);
        empty_lbl->setObjectName("metaText");
        comments_layout_->addWidget(empty_lbl);
        return;
    }

    auto on_reply = [this](const protocol_core::Hash32& parent_id, const std::string& body) {
        on_comment_submit(parent_id, body);
    };
    for (const auto& c : post->comments) {
        comments_layout_->addWidget(new CommentWidget(c, 0, on_reply, comments_host_));
    }
}

void MainWindow::on_relays_dialog_clicked() {
    QDialog dlg(this);
    dlg.setWindowTitle("Configure Relays");
    dlg.resize(480, 150);
    auto* layout = new QVBoxLayout(&dlg);
    auto* label = new QLabel("Comma-separated WebSocket relay endpoints (HOST:PORT):", &dlg);
    auto* edit = new QLineEdit(QString::fromStdString(relays_text_), &dlg);
    layout->addWidget(label);
    layout->addWidget(edit);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    try {
        const std::string candidate = edit->text().trimmed().toStdString();
        (void)sync::parse_relay_list(candidate);
        relays_text_ = candidate;
        update_relay_pill();
        update_about_card();
        refresh_feed();
    } catch (const std::exception& ex) {
        QMessageBox::warning(this, "Invalid Relays", ex.what());
    }
}

void MainWindow::on_new_post_clicked() {
    if (!identity_.has_value()) {
        QMessageBox::information(
            this,
            "Identity Required",
            "Generate and register an identity before creating a post.");
        on_identity_dialog_clicked();
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Create Post in r/") + QString::fromStdString(current_community_));
    dlg.resize(540, 380);
    auto* layout = new QVBoxLayout(&dlg);
    layout->setSpacing(10);

    auto* title_edit = new QLineEdit(&dlg);
    title_edit->setPlaceholderText("Title");
    auto* body_edit = new QPlainTextEdit(&dlg);
    body_edit->setPlaceholderText("Body text (optional)");
    layout->addWidget(title_edit);
    layout->addWidget(body_edit, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText("Post");
    buttons->button(QDialogButtonBox::Ok)->setObjectName("accentButton");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }

    const protocol_core::Hash32 community_id = sync::resolve_community_id(current_community_);
    const std::string title = title_edit->text().toStdString();
    const std::string body = body_edit->toPlainText().toStdString();
    const protocol_core::Identity id = *identity_;

    run_async(
        "Mining PoW & publishing post...",
        [id, relays = std::move(*relays), community_id, title, body]() {
            return sync::publish_post(id, relays, community_id, title, body);
        },
        [this](sync::PublishOutcome outcome) {
            selected_post_id_ = outcome.event_id;
            statusBar()->showMessage(
                QString("Published post %1 (%2/%3 relays)")
                    .arg(theme::short_hex(outcome.event_id))
                    .arg(outcome.accepted_relays)
                    .arg(outcome.total_relays));
            refresh_feed();
        });
}

void MainWindow::on_identity_dialog_clicked() {
    QDialog dlg(this);
    dlg.setWindowTitle("Identity & Subkey Delegation");
    dlg.resize(580, 270);
    auto* layout = new QVBoxLayout(&dlg);
    auto* form = new QFormLayout();

    auto* path_label = new QLabel(QString::fromStdString(options_.identity_path.string()), &dlg);
    path_label->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* author_edit = new QLineEdit(&dlg);
    author_edit->setReadOnly(true);
    auto* subkey_edit = new QLineEdit(&dlg);
    subkey_edit->setReadOnly(true);

    auto sync_fields = [&]() {
        if (identity_.has_value()) {
            author_edit->setText(
                theme::full_hex(protocol_core::key_id(identity_->master.public_key)));
            subkey_edit->setText(
                theme::full_hex(protocol_core::key_id(identity_->subkey.public_key)));
        } else {
            author_edit->setText("<none>");
            subkey_edit->setText("<none>");
        }
    };
    sync_fields();

    form->addRow("Key File:", path_label);
    form->addRow("Master Author ID:", author_edit);
    form->addRow("Signing Subkey FP:", subkey_edit);
    layout->addLayout(form);

    auto* btn_row = new QHBoxLayout();
    auto* keygen_btn = new QPushButton("Generate New Identity", &dlg);
    auto* reg_btn = new QPushButton("Register Subkey on Relays", &dlg);
    reg_btn->setObjectName("accentButton");
    auto* rev_btn = new QPushButton("Revoke Subkey", &dlg);
    auto* close_btn = new QPushButton("Close", &dlg);
    reg_btn->setEnabled(identity_.has_value());
    rev_btn->setEnabled(identity_.has_value());
    btn_row->addWidget(keygen_btn);
    btn_row->addWidget(reg_btn);
    btn_row->addWidget(rev_btn);
    btn_row->addStretch(1);
    btn_row->addWidget(close_btn);
    layout->addLayout(btn_row);

    connect(keygen_btn, &QPushButton::clicked, &dlg, [&]() {
        on_keygen_clicked();
        sync_fields();
        reg_btn->setEnabled(identity_.has_value());
        rev_btn->setEnabled(identity_.has_value());
    });
    connect(reg_btn, &QPushButton::clicked, &dlg, [&]() {
        dlg.accept();
        on_register_clicked();
    });
    connect(rev_btn, &QPushButton::clicked, &dlg, [&]() {
        dlg.accept();
        on_revoke_clicked();
    });
    connect(close_btn, &QPushButton::clicked, &dlg, &QDialog::accept);

    dlg.exec();
}

void MainWindow::on_keygen_clicked() {
    if (identity_.has_value()) {
        const auto choice = QMessageBox::question(
            this,
            "Overwrite Identity?",
            "An identity already exists at this path. Generate and overwrite with a new keypair?");
        if (choice != QMessageBox::Yes) {
            return;
        }
    }

    try {
        const auto fresh = protocol_core::generate_identity();
        sync::save_identity_file(options_.identity_path, fresh);
        identity_ = fresh;
        update_identity_ui();
        statusBar()->showMessage(
            "Generated u/" +
            theme::short_hex(protocol_core::key_id(fresh.master.public_key)) +
            " — click Register to delegate subkey.");
    } catch (const std::exception& ex) {
        QMessageBox::warning(this, "Keygen Failed", ex.what());
    }
}

void MainWindow::on_register_clicked() {
    if (!ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    run_publish_action(
        "Mining PoW & registering subkey delegation...",
        "Registered delegation",
        [id, relays = std::move(*relays)]() { return sync::register_identity(id, relays); });
}

void MainWindow::on_revoke_clicked() {
    if (!ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    run_publish_action(
        "Mining PoW & revoking current subkey...",
        "Revoked subkey",
        [id, relays = std::move(*relays)]() { return sync::revoke_current_subkey(id, relays); });
}

void MainWindow::on_vote_post(const protocol_core::Hash32& post_id, std::int8_t value) {
    if (!ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    const protocol_core::Hash32 community_id = sync::resolve_community_id(current_community_);
    run_publish_action(
        value > 0 ? "Mining PoW & publishing upvote..." : "Mining PoW & publishing downvote...",
        "Vote accepted",
        [id, relays = std::move(*relays), community_id, post_id, value]() {
            return sync::publish_vote(id, relays, community_id, post_id, value);
        });
}

void MainWindow::on_endorse_author(const protocol_core::Hash32& author_id) {
    if (!ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    const protocol_core::Hash32 community_id = sync::resolve_community_id(current_community_);
    run_publish_action(
        "Mining PoW & endorsing author...",
        "Endorsed author",
        [id, relays = std::move(*relays), community_id, author_id]() {
            return sync::publish_endorse(id, relays, community_id, author_id);
        });
}

void MainWindow::on_mod_action_clicked(protocol_core::ModActionKind action) {
    const sync::PostView* post = find_selected_post();
    if (post == nullptr || !ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    const protocol_core::Hash32 community_id = sync::resolve_community_id(current_community_);
    const protocol_core::Hash32 target_id =
        (action == protocol_core::ModActionKind::HideEvent) ? post->id : post->author_id;
    run_publish_action(
        "Publishing local moderation filter...",
        "Moderation filter published",
        [id, relays = std::move(*relays), community_id, action, target_id]() {
            return sync::publish_mod_action(
                id,
                relays,
                community_id,
                action,
                target_id,
                "filtered from desktop client");
        },
        true);
}

void MainWindow::on_comment_submit(
    const protocol_core::Hash32& parent_id,
    const std::string& body) {
    if (!ensure_identity()) {
        return;
    }
    auto relays = try_current_relays();
    if (!relays.has_value()) {
        return;
    }
    const protocol_core::Identity id = *identity_;
    const protocol_core::Hash32 community_id = sync::resolve_community_id(current_community_);
    run_publish_action(
        "Mining PoW & publishing reply...",
        "Reply published",
        [id, relays = std::move(*relays), community_id, parent_id, body]() {
            return sync::publish_comment(id, relays, community_id, parent_id, body);
        });
}

}  // namespace redoit::desktop
