#pragma once

#include "page_window.hpp"
#include "types.hpp"

#include <cstdint>
#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Player_control;

// What the players wrote to each other (rule R20), the newest first, and a line to write
class Messages_window : public Page_window
{
public:
    Messages_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Player_control&              control
    );

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto window_flags() const -> ImGuiWindowFlags override;
    [[nodiscard]] auto has_content() const -> bool override; // while the player has a view of a game

    void start(); // a game has begun; the window stays closed until the player opens it
    void stop ();
    void open ();

private:
    void write_imgui   ();
    void receiver_imgui();
    void send          ();
    void read_answer   ();

    Player_control& m_control;
    int             m_receiver{no_player}; // no_player: all
    std::string     m_text;
    std::string     m_sent_text;
    uint32_t        m_request{0}; // of m_sent_text, until its answer
    std::string     m_error;
};

} // namespace hextiles
