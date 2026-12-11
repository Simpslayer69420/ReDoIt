#pragma once

#include <QMainWindow>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "protocol_core/crypto.hpp"
#include "protocol_core/types.hpp"
#include "sync/forum_client.hpp"

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace redoit::desktop {

struct DesktopLaunchOptions {
    std::string relays = "127.0.0.1:8080";
    std::string community = "rust";
    std::filesystem::path identity_path;
    bool skip_initial_refresh = false;
};

enum class FeedSortMode {
    Hot,
    New,
    Top,
};

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(DesktopLaunchOptions options, QWidget* parent = nullptr);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

private:
    void setup_ui();
    [[nodiscard]] QWidget* build_top_nav(QWidget* parent);
    [[nodiscard]] QWidget* build_left_rail(QWidget* parent);
    [[nodiscard]] QWidget* build_feed_page(QWidget* parent);
    [[nodiscard]] QWidget* build_thread_page(QWidget* parent);
    [[nodiscard]] QWidget* build_right_rail(QWidget* parent);

    void load_initial_identity();
    void update_identity_ui();
    void update_relay_pill();
    void update_sort_pills();
    void update_about_card();

    void switch_to_community(const QString& raw_name);
    void show_feed_page();
    void open_post_thread(const protocol_core::Hash32& post_id);

    void refresh_feed();
    void render_feed_cards();
    void render_thread_view();

    void on_relays_dialog_clicked();
    void on_new_post_clicked();
    void on_identity_dialog_clicked();
    void on_keygen_clicked();
    void on_register_clicked();
    void on_revoke_clicked();
    void on_vote_post(const protocol_core::Hash32& post_id, std::int8_t value);
    void on_endorse_author(const protocol_core::Hash32& author_id);
    void on_mod_action_clicked(protocol_core::ModActionKind action);
    void on_comment_submit(const protocol_core::Hash32& parent_id, const std::string& body);

    [[nodiscard]] bool ensure_identity();
    [[nodiscard]] std::optional<std::vector<sync::RelayEndpoint>> try_current_relays();
    void set_busy(bool busy, const QString& status_message);
    void worker_loop();

    template <typename WorkFn, typename DoneFn>
    void run_async(const QString& status_message, WorkFn work, DoneFn on_done);

    template <typename WorkFn>
    void run_publish_action(
        const QString& busy_msg,
        const QString& done_label,
        WorkFn work,
        bool return_to_feed = false);

    [[nodiscard]] std::vector<sync::RelayEndpoint> current_relays() const;
    [[nodiscard]] const sync::PostView* find_selected_post() const;

    DesktopLaunchOptions options_;
    std::string relays_text_;
    std::string current_community_;
    FeedSortMode sort_mode_ = FeedSortMode::Hot;

    std::optional<protocol_core::Identity> identity_;
    sync::CommunityFeedView current_feed_;
    std::optional<protocol_core::Hash32> selected_post_id_;

    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<std::size_t> active_jobs_{0};
    std::mutex job_mutex_;
    std::condition_variable job_cv_;
    std::deque<std::function<void()>> job_queue_;
    bool stop_worker_ = false;
    std::thread worker_;

    // Top bar
    QLineEdit* jump_edit_ = nullptr;
    QPushButton* refresh_btn_ = nullptr;
    QPushButton* create_post_btn_ = nullptr;
    QPushButton* relays_btn_ = nullptr;
    QPushButton* profile_btn_ = nullptr;

    // Left community rail
    QListWidget* communities_nav_ = nullptr;
    QLineEdit* add_community_edit_ = nullptr;

    // Center stacked pages (0 = Feed, 1 = Thread)
    QStackedWidget* center_stack_ = nullptr;

    // Feed page
    QLabel* banner_title_label_ = nullptr;
    QLabel* banner_sub_label_ = nullptr;
    QPushButton* banner_create_btn_ = nullptr;
    QPushButton* sort_hot_btn_ = nullptr;
    QPushButton* sort_new_btn_ = nullptr;
    QPushButton* sort_top_btn_ = nullptr;
    QWidget* feed_cards_host_ = nullptr;
    QVBoxLayout* feed_cards_layout_ = nullptr;

    // Thread page
    QPushButton* back_to_feed_btn_ = nullptr;
    QHBoxLayout* thread_meta_row_ = nullptr;
    QLabel* thread_meta_label_ = nullptr;
    QLabel* thread_title_label_ = nullptr;
    QLabel* thread_body_label_ = nullptr;
    QPushButton* thread_up_btn_ = nullptr;
    QLabel* thread_score_label_ = nullptr;
    QPushButton* thread_down_btn_ = nullptr;
    QLabel* thread_comment_count_label_ = nullptr;
    QPushButton* thread_endorse_btn_ = nullptr;
    QPushButton* thread_hide_btn_ = nullptr;
    QPushButton* thread_ban_btn_ = nullptr;
    QPlainTextEdit* top_comment_input_ = nullptr;
    QPushButton* top_comment_submit_btn_ = nullptr;
    QWidget* comments_host_ = nullptr;
    QVBoxLayout* comments_layout_ = nullptr;

    // Right sidebar
    QLabel* about_title_label_ = nullptr;
    QLabel* about_id_label_ = nullptr;
    QLabel* about_stats_label_ = nullptr;
    QPushButton* about_create_btn_ = nullptr;
    QHBoxLayout* side_id_header_row_ = nullptr;
    QLabel* side_id_label_ = nullptr;
    QPushButton* side_keygen_btn_ = nullptr;
    QPushButton* side_register_btn_ = nullptr;
};

}  // namespace redoit::desktop
