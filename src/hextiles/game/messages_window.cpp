#include "game/messages_window.hpp"

#include "game/ui_style.hpp"
#include "name_text.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "protocol.hpp"
#include "session.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <cstddef>
#include <span>
#include <utility>

namespace hextiles {

Messages_window::Messages_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Player_control&              control
)
    : Page_window{imgui_renderer, imgui_windows, "Messages", "messages"}
    , m_control   {control}
{
    set_initial_placement("Reports", 0.25f, 0.3f);
    set_show_in_menu(false);
    hide_window();
}

auto Messages_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

auto Messages_window::has_content() const -> bool
{
    return m_control.get_view() != nullptr;
}

void Messages_window::start()
{
    m_receiver = no_player;
    m_request  = no_request;
    m_text     .clear();
    m_sent_text.clear();
    m_error    .clear();
    m_wants_keyboard = false;
    set_show_in_menu(true);
}

void Messages_window::stop()
{
    set_show_in_menu(false);
    hide_window();
}

void Messages_window::open()
{
    request_window_focus();
}

auto Messages_window::get_error() const -> const std::string&
{
    return m_error;
}

void Messages_window::send()
{
    m_error.clear();
    m_request = m_control.send_message(m_receiver, m_text);
    if (m_request == no_request) {
        m_error = "The message could not be sent";
        return;
    }
    m_sent_text = std::exchange(m_text, std::string{});
}

void Messages_window::read_answer()
{
    const Message_answer& answer = m_control.get_message_answer();
    if ((m_request == no_request) || (answer.request != m_request)) {
        return;
    }
    m_request = no_request;
    if (answer.result != Message_result::ok) {
        m_error = fmt::format("{}. Not sent: {}", c_str(answer.result), m_sent_text);
    }
}

void Messages_window::receiver_imgui()
{
    const Player_view& view = *m_control.get_view();
    const auto get_name = [&view](const int player) -> const char* { return (player == no_player) ? "All" : view.players[static_cast<std::size_t>(player)].name.c_str(); };
    ImGui::SetNextItemWidth(get_combo_width(110.0f));
    if (ImGui::BeginCombo("##receiver", get_name(m_receiver))) {
        for (int player = no_player; player < static_cast<int>(view.players.size()); ++player) {
            if (player == view.player) {
                continue;
            }
            ImGui::PushID(player);
            if (row_selectable(get_name(player), player == m_receiver)) {
                m_receiver = player;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("To"); // ImGui tells the recorder no label of a combo
    }
}

void Messages_window::write_imgui()
{
    const bool is_valid = is_valid_player_message(m_text);
    const bool can_send = is_valid && !m_control.is_message_pending();
    ImGui::BeginDisabled(!m_control.is_connected());
    receiver_imgui();
    ImGui::SameLine();
    const float send_width = ImGui::CalcTextSize("Send").x + (2.0f * ImGui::GetStyle().FramePadding.x);
    ImGui::SetNextItemWidth(-(send_width + ImGui::GetStyle().ItemSpacing.x));
    const bool is_touch = get_ui_mode() == Ui_mode::touch;
    if (m_wants_keyboard) {
        ImGui::SetKeyboardFocusHere();
    }
    const bool is_entered = ImGui::InputTextWithHint("##text", "Write a message", &m_text, ImGuiInputTextFlags_EnterReturnsTrue);
    erhe::imgui::set_item_debug_label("Message");
    if (is_entered) {
        ImGui::SetKeyboardFocusHere(-1); // the next line goes here, and no key of it to the game
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_send);
    const bool is_pressed = ImGui::Button("Send");
    const bool is_send_held = ImGui::IsItemActive();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if ((is_entered || is_pressed) && can_send) {
        send();
    }
    if (is_touch) {
        // A finger on Send takes the focus of the field; the on-screen keyboard stays while it does, and after
        if (is_pressed || is_entered) {
            m_wants_keyboard = true;
        } else if (ImGui::GetCurrentContext()->InputTextState.ID == ImGui::GetActiveID()) {
            m_wants_keyboard = false;
        }
        if (is_send_held || m_wants_keyboard) {
            ImGui::GetCurrentContext()->PlatformImeData = ImGui::GetCurrentContext()->PlatformImeDataPrev;
        }
        m_wants_keyboard = m_wants_keyboard && m_control.is_connected();
        touch_reason();
        return;
    }
    if (!is_valid && !m_text.empty()) {
        ImGui::TextColored(warning_color, "A message has 1 to %d characters, this has %d", max_message_characters, static_cast<int>(count_characters(m_text)));
    } else if (!m_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", m_error.c_str());
        ImGui::PopStyleColor();
    }
}

void Messages_window::touch_reason()
{
    ImGui::PushTextWrapPos(0.0f);
    if (!m_control.is_connected()) {
        ImGui::TextColored(warning_color, "Send is off: the connection to the game is lost");
    } else if (m_control.is_message_pending()) {
        ImGui::TextDisabled("Sending...");
    } else if (m_text.empty()) {
        if (m_error.empty()) {
            ImGui::TextDisabled("Send is off until there is a text");
        } else {
            ImGui::TextColored(warning_color, "%s", m_error.c_str()); // the host refused the last one
        }
    } else if (count_characters(m_text) > static_cast<std::size_t>(max_message_characters)) {
        ImGui::TextColored(warning_color, "A message has at most %d characters, this has %d", max_message_characters, static_cast<int>(count_characters(m_text)));
    } else if (!is_valid_player_message(m_text)) {
        ImGui::TextColored(warning_color, "Send is off: a message can not be only spaces");
    } else if (!m_error.empty()) {
        ImGui::TextColored(warning_color, "%s", m_error.c_str());
    }
    ImGui::PopTextWrapPos();
}

void Messages_window::content_imgui()
{
    read_answer();
    write_imgui();
    ImGui::Separator();

    const std::span<const Player_message> messages    = m_control.get_messages();
    const int                             read_number = m_control.get_read_message_number();
    const Player_view&                    view        = *m_control.get_view();
    if (messages.empty()) {
        ImGui::TextDisabled("Nobody has written yet");
        return;
    }
    ImGui::BeginChild("##messages");
    push_child_text_wrap();
    for (std::size_t i = messages.size(); i > 0; --i) {
        const Player_message& message   = messages[i - 1];
        const bool            is_own    = message.sender == view.player;
        const char* const     sender    = is_own ? "You" : view.players[static_cast<std::size_t>(message.sender)].name.c_str();
        const char* const     receiver  =
            (message.receiver == no_player)   ? "all" :
            (message.receiver == view.player) ? "you" :
                                                view.players[static_cast<std::size_t>(message.receiver)].name.c_str();
        if (!is_own && (message.number > read_number)) {
            ImGui::TextColored(new_color, "New");
            ImGui::SameLine(0.0f, scaled(8.0f));
        }
        ImGui::TextDisabled("%s to %s, turn %d", sender, receiver, message.turn);
        ImGui::PushStyleColor(ImGuiCol_Text, is_own ? ImGui::GetStyle().Colors[ImGuiCol_Text] : waiting_color);
        ImGui::TextWrapped("%s", message.text.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();

    // Read when the player turns to the window; one that only stays open could be overlooked
    const bool is_looked_at = is_page() || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    if (is_looked_at && (messages.back().number > read_number)) {
        m_control.mark_messages_read(messages.back().number);
    }
}

} // namespace hextiles
