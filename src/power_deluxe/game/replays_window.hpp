#pragma once

#include "page_window.hpp"
#include "recording_file.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Game;
class Menu_window;

enum class Recording_filter : unsigned int {
    all = 0,
    unfinished // the games without a winner, which can go on
};

// The recordings directory, newest first; as Replays or as Continue Game. It is read when the window opens and with Refresh, not while it is drawn.
class Replays_window : public Page_window
{
public:
    Replays_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Menu_window&                 menu_window
    );

    // Implements Page_window
    void content_imgui() override;
    void on_back() override; // to the menu
    [[nodiscard]] auto get_page_title() const -> const char* override;
    [[nodiscard]] auto get_page_body (const Touch_layout& layout) const -> const Dp_rectangle& override;
    [[nodiscard]] auto window_flags() const -> ImGuiWindowFlags override;

    void open   (Recording_filter filter); // shows the window with the list as it is now
    void refresh();
    void set_message(const std::string& text); // why the last file did not open

    [[nodiscard]] auto get_row_count() const -> std::size_t;
    [[nodiscard]] auto get_message  () const -> const std::string&;
    [[nodiscard]] auto get_summaries() const -> const std::vector<Recording_summary>&;

private:
    class Row
    {
    public:
        std::string date;
        std::string file;
        std::string players;
        std::string result;
        std::string state;
        bool        can_open{false};
        bool        can_continue{false};
    };

    void page_imgui            (); // the rows of both lists on a page of the touch interface
    void table_imgui           ();
    void unfinished_imgui      ();
    void date_and_players_imgui(const Row& row);
    void continue_button       (std::size_t row);

    Game&                          m_game;
    Menu_window&                   m_menu_window;
    Recording_filter               m_filter{Recording_filter::all};
    int                            m_unreadable_count{0}; // files that are not in the list of unfinished games
    std::vector<Recording_summary> m_summaries;           // of the rows
    std::vector<Row>               m_rows;
    std::string                    m_message;
};

// "2026-12-18 14:03:22" in local time
[[nodiscard]] auto format_recording_time(std::int64_t started) -> std::string;

} // namespace power_deluxe
