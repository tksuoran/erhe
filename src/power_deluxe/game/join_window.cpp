#include "game/join_window.hpp"

#include "client_session.hpp"
#include "connection_store.hpp"
#include "bot_style.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "invitation.hpp"
#include "menu_window.hpp"
#include "page_parts.hpp"
#include "touch_ui.hpp"
#include "protocol.hpp"
#include "rejoin_store.hpp"
#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <random>
#include <fmt/format.h>

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace power_deluxe {

namespace {

constexpr int         player_icon_unit_type = 7; // Panzer
constexpr const char* c_own_definitions     = "This game has its own unit and terrain definitions, which are not those of this program.";

// A player of a lobby on a page: one row, with the text and the Remove button in the middle of its height
void lobby_player_row(Tile_renderer& tile_renderer, const Lobby_state& lobby, const int player, const int own_player, Game* const host_game)
{
    const std::size_t i          = static_cast<std::size_t>(player);
    const bool        is_host    = (lobby.host_role != Host_role::observer) && (player == 0);
    const bool        has_style  = !lobby.player_styles.empty() && !lobby.player_styles[i].empty();
    const std::optional<Bot_style> style = has_style ? parse_bot_style(lobby.player_styles[i]) : std::nullopt;
    const char* const style_text = !has_style ? "" : style.has_value() ? get_label(style.value()) : (lobby.player_styles[i] == c_style_by_seed) ? "By Seed" : lobby.player_styles[i].c_str();
    const Seat_state  seat_state = lobby.seat_states.empty() ? Seat_state::taken : lobby.seat_states[i];
    const char* const seat_text  = (seat_state == Seat_state::taken) ? "" : (seat_state == Seat_state::open) ? " - not here yet" : " - starts away";
    const bool        has_remove = (host_game != nullptr) && host_game->can_remove_bot(lobby.player_names[i]);

    std::array<char, 160> text{};
    fmt::format_to_n(
        text.data(), text.size() - 1, "{}{}{}{}{}{}{}",
        lobby.player_names[i], is_host ? " (host)" : "", (player == own_player) ? " (you)" : "", get_note(lobby.player_kinds[i]), has_style ? ", " : "", style_text, seat_text
    );

    const ImVec2 start        = ImGui::GetCursorScreenPos();
    const float  width        = ImGui::GetContentRegionAvail().x;
    const ImVec2 image        = Tile_renderer::get_image_size(2);
    const float  remove_width = has_remove ? std::max(dp(104.0f), get_push_button_width("Remove")) : 0.0f;
    const float  beside_width = width - image.x - remove_width - (2.0f * ImGui::GetStyle().ItemSpacing.x);
    const bool   is_below     = has_remove && (beside_width < (6.0f * ImGui::GetFontSize())); // a large font
    const float  text_width   = std::max(1.0f, is_below ? (width - image.x - ImGui::GetStyle().ItemSpacing.x) : beside_width);
    const float  text_height  = ImGui::CalcTextSize(text.data(), nullptr, false, text_width).y;
    const float  height       = std::max({get_touch_item_size(), ImGui::GetFrameHeight(), text_height});
    ImGui::PushID(player);
    ImGui::BeginGroup();
    ImGui::SetCursorScreenPos(ImVec2{start.x, start.y + (0.5f * (height - image.y))});
    tile_renderer.unit_image(tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
    ImGui::SetCursorScreenPos(ImVec2{start.x + image.x + ImGui::GetStyle().ItemSpacing.x, start.y + (0.5f * (height - text_height))});
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_width);
    ImGui::TextUnformatted(text.data());
    ImGui::PopTextWrapPos();
    if (has_remove) {
        const float button_height = std::max(get_touch_item_size(), ImGui::GetFrameHeight());
        const float button_y      = start.y + (is_below ? height : (0.5f * (height - button_height)));
        ImGui::SetCursorScreenPos(ImVec2{start.x + width - remove_width, button_y});
        if (push_button("Remove", ImVec2{remove_width, button_height})) {
            host_game->request_remove_bot(lobby.player_names[i]);
        }
    }
    ImGui::EndGroup();
    ImGui::PopID();
}

}

// What the seat says of itself; nothing for a human
[[nodiscard]] auto get_note(const Seat_kind kind) -> const char*
{
    switch (kind) {
        case Seat_kind::agent: return " - AI agent";
        case Seat_kind::bot:   return " - bot";
        default:               return "";
    }
}

void lobby_players_imgui(Tile_renderer& tile_renderer, const Lobby_state& lobby, const int own_player, Game* const host_game)
{
    const bool is_observed = lobby.host_role == Host_role::observer;
    if (is_observed) {
        const bool has_human = std::find(lobby.player_kinds.begin(), lobby.player_kinds.end(), Seat_kind::human) != lobby.player_kinds.end();
        ImGui::PushStyleColor(ImGuiCol_Text, waiting_color);
        ImGui::TextWrapped("%s", has_human ? "The host does not play, and cannot watch while a human plays" : "The host does not play and watches the whole game");
        ImGui::PopStyleColor();
    }
    for (int player = 0; player < static_cast<int>(lobby.player_names.size()); ++player) {
        if (get_ui_mode() == Ui_mode::touch) {
            lobby_player_row(tile_renderer, lobby, player, own_player, host_game);
            continue;
        }
        tile_renderer.unit_image(tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        const bool is_host = !is_observed && (player == 0);
        ImGui::Text(
            "%s%s%s%s",
            lobby.player_names[player].c_str(), is_host ? " (host)" : "", (player == own_player) ? " (you)" : "", get_note(lobby.player_kinds[player])
        );
        if (!lobby.player_styles.empty() && !lobby.player_styles[static_cast<std::size_t>(player)].empty()) {
            const std::string&             name  = lobby.player_styles[static_cast<std::size_t>(player)];
            const std::optional<Bot_style> style = parse_bot_style(name);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::Text(", %s", style.has_value() ? get_label(style.value()) : (name == c_style_by_seed) ? "By Seed" : name.c_str());
            if (style.has_value()) {
                ImGui::SetItemTooltip("%s", get_description(style.value()));
            }
        }
        if ((host_game != nullptr) && host_game->can_remove_bot(lobby.player_names[player])) {
            same_line_for(get_button_width("Remove"), scaled(16.0f));
            ImGui::PushID(player);
            if (small_button("Remove")) {
                host_game->request_remove_bot(lobby.player_names[player]);
            }
            ImGui::PopID();
        }
        const Seat_state seat_state = lobby.seat_states.empty() ? Seat_state::taken : lobby.seat_states[static_cast<std::size_t>(player)];
        if (seat_state != Seat_state::taken) {
            ImGui::SameLine(0.0f, scaled(16.0f));
            ImGui::TextColored((seat_state == Seat_state::open) ? waiting_color : warning_color, (seat_state == Seat_state::open) ? "not here yet" : "starts away");
        }
    }
    const int free_count = lobby.max_player_count - static_cast<int>(lobby.player_names.size());
    if (free_count > 0) {
        ImGui::TextDisabled("%d more can join", free_count);
    }
}

void own_definitions_imgui(const Game& game)
{
    if (game.has_own_definitions()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", c_own_definitions);
        ImGui::PopStyleColor();
    }
}

void own_definitions_note(const Game& game)
{
    if (game.has_own_definitions()) {
        ImGui::TextColored(warning_color, "Own definitions");
        ImGui::SetItemTooltip("%s", c_own_definitions);
    }
}

Join_window::Join_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer
)
    : Page_window   {imgui_renderer, imgui_windows, "Join Game", "join_game"}
    , m_game         {game}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
{
    set_initial_placement("", 0.25f, 0.55f);
    hide_window();
}

void Join_window::open()
{
    const Connection_settings& last = m_game.get_connection_store().get_settings();
    m_player_name = last.player_name.value_or(m_player_name);
    m_address     = last.address    .value_or(m_address);
    m_port        = last.port       .value_or(m_port);
    check_name();
    m_game.get_rejoin_store().load();
    m_is_form_open = false;
    show_window();
}

void Join_window::set_address(const std::string& address, const int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key)
{
    m_address     = address;
    m_port        = port;
    m_player_name = player_name;
    set_key(key);
    check_name();
}

void Join_window::set_key(const std::optional<erhe::net::Shared_key>& key)
{
    m_key          = key;
    m_key_text     = key.has_value() ? make_key_text(key.value()) : std::string{};
    m_is_key_valid = true;
}

// Takes an invitation and fills in the fields below it
void Join_window::invitation_imgui()
{
    ImGui::PushID(m_invitation_number); // the field forgets the text that it was edited with
    const bool is_edited = ImGui::InputTextWithHint("Invitation", "Paste it here", &m_invitation_text);
    const bool is_done = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::PopID();
    if (is_edited || is_done) {
        take_invitation(is_done ? Invitation_input::whole : Invitation_input::typing);
    }
}

// Fills in the fields when m_invitation_text is a whole invitation
void Join_window::take_invitation(const Invitation_input input)
{
    const std::optional<Invitation>     invitation = parse_invitation(m_invitation_text);
    const std::optional<Public_address> open_place = (input == Invitation_input::whole) ? parse_open_invitation(m_invitation_text) : std::nullopt;
    if (invitation.has_value()) {
        m_address = invitation.value().address;
        m_port    = invitation.value().port;
        set_key(invitation.value().key);
    } else if (open_place.has_value()) {
        m_address = open_place.value().address;
        m_port    = open_place.value().port.value();
        set_key(std::nullopt);
    } else {
        return;
    }
    m_invitation_text.clear();
    ++m_invitation_number;
}

void Join_window::check_name()
{
    m_is_name_valid = is_valid_player_name(m_player_name);
}

void Join_window::set_ticket(const Rejoin_ticket& ticket)
{
    m_address = ticket.address;
    m_port    = ticket.port;
    set_key(ticket.key);
    m_attempt      = Attempt::ticket;
    m_attempt_name = ticket.player_name; // the name for other games stays
}

void Join_window::connect()
{
    m_attempt = Attempt::fields;
    if (m_game.get_player_naming() == Player_naming::by_color) {
        // The host names the seat; this only has to differ from the other players of a host that does not
        std::random_device random_device;
        m_player_name = fmt::format("Mobile {}", 1000 + (random_device() % 9000));
        check_name();
    }
    m_game.request_join(m_address, m_port, m_player_name, m_key);
}

void Join_window::on_back()
{
    m_menu_window.show_menu();
}

void Join_window::key_imgui(const char* const label)
{
    if (ImGui::InputTextWithHint(label, "None", &m_key_text, ImGuiInputTextFlags_Password)) {
        m_key          = parse_key_text(m_key_text);
        m_is_key_valid = m_key_text.empty() || m_key.has_value();
    }
}

auto Join_window::can_connect() const -> bool
{
    return m_is_name_valid && m_is_key_valid && m_invitation_text.empty() && !m_address.empty();
}

auto Join_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

namespace {

// Of the fields of a row; each one's label is that of the desktop
void begin_field(const char* const label)
{
    const float width = get_row_field_width();
    begin_row(label, ImVec2{width, ImGui::GetFrameHeight()});
    ImGui::SetNextItemWidth(width);
}

}

void Join_window::name_imgui()
{
    if (m_game.get_player_naming() == Player_naming::by_color) {
        return;
    }
    begin_field("Your Name");
    if (ImGui::InputText("##name", &m_player_name)) {
        check_name();
    }
    erhe::imgui::set_item_debug_label("Your Name");
    end_row();
    if (!m_is_name_valid) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    }
}

void Join_window::form_imgui()
{
    begin_field("Invitation");
    ImGui::PushID(m_invitation_number);
    if (ImGui::InputTextWithHint("##invitation", "Paste it here", &m_invitation_text)) {
        take_invitation(Invitation_input::typing);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        take_invitation(Invitation_input::whole);
    }
    erhe::imgui::set_item_debug_label("Invitation");
    ImGui::PopID();
    end_row();
    if (!m_invitation_text.empty()) {
        ImGui::TextColored(warning_color, "This is not a complete invitation");
    }
    begin_field("Address of the Host");
    ImGui::InputText("##address", &m_address);
    erhe::imgui::set_item_debug_label("Address of the Host");
    end_row();
    begin_field("Port");
    ImGui::InputInt("##port", &m_port, 0, 0);
    erhe::imgui::set_item_debug_label("Port");
    end_row();
    begin_field("Key");
    key_imgui("##key");
    erhe::imgui::set_item_debug_label("Key");
    end_row();
    if (!m_is_key_valid) {
        ImGui::TextColored(warning_color, "This is not a complete key");
    }
}

namespace {

[[nodiscard]] auto get_join_button_size() -> ImVec2
{
    return ImVec2{std::max(dp(112.0f), get_push_button_width("Join")), std::max(dp(56.0f), ImGui::GetFrameHeight())};
}

void format_ticket(std::span<char> text, const Rejoin_ticket& ticket)
{
    if (ticket.host_name.empty()) {
        *fmt::format_to_n(text.data(), text.size() - 1, "Your game at {} port {}, as {}", ticket.address, ticket.port, ticket.player_name).out = '\0';
    } else {
        *fmt::format_to_n(text.data(), text.size() - 1, "Your game with {}, as {}", ticket.host_name, ticket.player_name).out = '\0';
    }
}

void format_lobby(std::span<char> text, const Lobby_notice& notice)
{
    *fmt::format_to_n(
        text.data(), text.size() - 1, "{}{}{} of {} players{}",
        notice.name, notice.name.empty() ? "" : ": ", notice.player_count, notice.player_limit,
        (notice.version != protocol_version) ? ", another version of the program" : (notice.player_count >= notice.player_limit) ? ", full" : (notice.turn > 0) ? ", goes on" : ""
    ).out = '\0';
}

[[nodiscard]] auto can_join(const Lobby_notice& notice) -> bool
{
    return (notice.version == protocol_version) && (notice.player_count < notice.player_limit);
}

}

auto Join_window::is_attempt(const Attempt attempt, const std::string& address, const int port) const -> bool
{
    return (m_attempt == attempt) && (m_address == address) && (m_port == port);
}

void Join_window::join_lobby(const Found_lobby& lobby)
{
    m_address = lobby.address;
    m_port    = lobby.notice.port;
    m_invitation_text.clear();
    set_key(std::nullopt);
    connect();
    m_attempt = Attempt::lobby;
}

// The own games first; one whose lobby is open again is there once
void Join_window::games_imgui()
{
    const std::span<const Rejoin_ticket> tickets = m_game.get_rejoin_store().get_tickets();
    const std::span<const Found_lobby>   lobbies = m_game.get_lan_search().get_lobbies();
    const ImVec2                         size    = get_join_button_size();
    std::array<char, 160>                text;
    bool                                 is_told = m_attempt == Attempt::fields;
    const auto tell_end = [this, &is_told](const Attempt attempt, const std::string& address, const int port) -> void {
        if (!is_told && is_attempt(attempt, address, port)) {
            is_told = true;
            end_imgui();
        }
    };
    ImGui::SeparatorText("Games");
    for (const Rejoin_ticket& ticket : tickets) {
        format_ticket(text, ticket);
        begin_row(text.data(), size);
        ImGui::PushID(&ticket);
        const bool is_pressed = primary_button("Join", size);
        erhe::imgui::set_item_debug_label("Join Your Game");
        ImGui::PopID();
        end_row();
        if (is_pressed) {
            m_game.request_rejoin(ticket);
        }
        if (ticket.player_name == m_attempt_name) {
            tell_end(Attempt::ticket, ticket.address, ticket.port);
        }
    }
    for (const Found_lobby& lobby : lobbies) {
        const bool is_own = (lobby.notice.turn > 0) && std::any_of(
            tickets.begin(), tickets.end(),
            [&lobby](const Rejoin_ticket& ticket) -> bool { return (ticket.address == lobby.address) && (ticket.port == lobby.notice.port); }
        );
        if (is_own) {
            continue;
        }
        format_lobby(text, lobby.notice);
        begin_row(text.data(), size);
        ImGui::PushID(static_cast<int>(lobby.notice.id)); // the list can change while a finger is down
        ImGui::BeginDisabled(!can_join(lobby.notice) || !m_is_name_valid);
        const bool is_pressed = primary_button("Join", size);
        ImGui::EndDisabled();
        ImGui::PopID();
        end_row();
        if (is_pressed) {
            join_lobby(lobby);
        }
        tell_end(Attempt::lobby, lobby.address, lobby.notice.port);
    }
    if (!is_told) { // its row is gone
        end_imgui();
    }
    search_state_imgui();
}

void Join_window::other_game_imgui()
{
    const float gap   = ImGui::GetStyle().ItemSpacing.x;
    const float width = std::floor(0.5f * (ImGui::GetContentRegionAvail().x - gap));
    const bool  is_in_line = width >= std::max(get_push_button_width("Paste Invitation"), get_push_button_width("Enter Address"));
    const ImVec2 size{is_in_line ? width : ImGui::GetContentRegionAvail().x, get_join_button_size().y};
    ImGui::SeparatorText("Game Not Listed?");
    explanation("Ask the host for the invitation, or for the address and the port.");
    if (push_button("Paste Invitation", size)) {
        const char* const clipboard = ImGui::GetClipboardText();
        m_invitation_text = (clipboard != nullptr) ? clipboard : "";
        take_invitation(Invitation_input::whole);
        ++m_invitation_number; // the field forgets the text that it was edited with
        m_is_form_open    = true;
        m_scrolls_to_form = true;
    }
    if (is_in_line) {
        ImGui::SameLine();
    }
    if (push_button(m_is_form_open ? "Hide Address###address_fields" : "Enter Address###address_fields", size)) {
        m_is_form_open    = !m_is_form_open;
        m_scrolls_to_form = m_is_form_open;
    }
    if (!m_is_form_open) {
        if (m_attempt == Attempt::fields) {
            end_imgui();
        }
        return;
    }
    form_imgui();
    ImGui::BeginDisabled(!can_connect());
    const bool is_pressed = primary_button("Join##address", get_join_button_size());
    erhe::imgui::set_item_debug_label("Join Address");
    ImGui::EndDisabled();
    if (m_scrolls_to_form) {
        m_scrolls_to_form = false;
        ImGui::SetScrollHereY(1.0f);
    }
    if (is_pressed) {
        connect();
    }
    if (m_attempt == Attempt::fields) {
        end_imgui();
    }
}

// The name and the games at the left, what a game that is not among them needs at the right; in a lobby that is at the right
void Join_window::page_imgui()
{
    const Client_session* const client  = m_game.get_client_session();
    const Session_state         state   = (client != nullptr) ? client->get_session_state() : Session_state::closed;
    const bool                  is_open = state != Session_state::closed;
    const Page_columns          columns = get_page_columns(get_page_layout().wide_page_body, 0.0f);

    const auto left = [&]() -> void {
        if (begin_region("##left", columns.left)) {
            ImGui::BeginDisabled(is_open);
            name_imgui();
            ImGui::EndDisabled();
            if (!is_open) {
                games_imgui();
            } else {
                if (push_button("Cancel", ImVec2{dp(160.0f), get_join_button_size().y})) {
                    m_game.request_leave();
                }
                if (state == Session_state::connecting) {
                    ImGui::TextColored(waiting_color, "Connecting...");
                }
            }
        }
        end_region();
    };
    const auto right = [&]() -> void {
        if (begin_region(columns.right_name, columns.right)) {
            if (state == Session_state::lobby) {
                lobby_imgui(client->get_lobby(), client->get_player());
            } else if (!is_open) {
                other_game_imgui();
            }
        }
        end_region();
    };
    if (columns.is_single() && (state == Session_state::lobby)) { // it begins with the players
        right();
        left();
    } else {
        left();
        right();
    }
}

void Join_window::content_imgui()
{
    if (is_page()) {
        page_imgui();
        return;
    }
    constexpr float button_width = 130.0f;

    const Client_session* const client  = m_game.get_client_session();
    const Session_state         state   = (client != nullptr) ? client->get_session_state() : Session_state::closed;
    const bool                  is_open = state != Session_state::closed;

    ImGui::PushItemWidth(get_field_width(200.0f));
    ImGui::BeginDisabled(is_open);
    if (ImGui::InputText("Your Name", &m_player_name)) {
        check_name();
    }
    invitation_imgui();
    if (!m_invitation_text.empty()) {
        ImGui::TextColored(warning_color, "This is not a complete invitation");
    }
    ImGui::InputText("Address of the Host", &m_address);
    ImGui::InputInt("Port", &m_port, 0, 0);
    key_imgui("Key");
    ImGui::SetItemTooltip("Comes with the invitation; only a game that requires one has a key");
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (!m_is_name_valid) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    }
    if (!m_is_key_valid) {
        ImGui::TextColored(warning_color, "This is not a complete key");
    }

    ImGui::Spacing();
    if (is_open) {
        if (sized_button("Cancel", button_width)) {
            m_game.request_leave();
        }
    } else {
        ImGui::BeginDisabled(!can_connect());
        if (sized_button("Join##address", button_width)) {
            connect();
        }
        erhe::imgui::set_item_debug_label("Join Address");
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (sized_button("Back to Menu", button_width)) {
        m_menu_window.show_menu();
    }

    ImGui::Spacing();
    if (state == Session_state::connecting) {
        ImGui::TextColored(waiting_color, "Connecting...");
    } else if (state == Session_state::lobby) {
        lobby_imgui(client->get_lobby(), client->get_player());
    } else if (state == Session_state::closed) {
        end_imgui();
        open_lobbies_imgui();
        rejoin_imgui();
    }
}

void Join_window::open_lobbies_imgui()
{
    const Lan_search& search = m_game.get_lan_search();
    if (!search.is_active()) {
        return;
    }
    ImGui::SeparatorText("Open Games in Your Network");
    search_state_imgui();
    std::array<char, 160> text;
    for (const Found_lobby& lobby : search.get_lobbies()) {
        format_lobby(text, lobby.notice);
        ImGui::PushID(static_cast<int>(lobby.notice.id));
        ImGui::BeginDisabled(!can_join(lobby.notice) || !m_is_name_valid);
        const bool is_pressed = ImGui::Button("Join");
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextUnformatted(text.data());
        if (is_pressed) {
            join_lobby(lobby);
        }
    }
}

void Join_window::search_state_imgui()
{
    const Lan_search& search = m_game.get_lan_search();
    if (!search.is_active()) {
        return;
    }
    if (!search.has_network()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("This device has no network connection. Check its Wi-Fi.");
        ImGui::PopStyleColor();
    } else if (search.get_lobbies().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, waiting_color);
        ImGui::TextWrapped("Searching your network... A game that requires an invitation is not found.");
        ImGui::PopStyleColor();
    }
}

void Join_window::rejoin_imgui()
{
    const std::span<const Rejoin_ticket> tickets = m_game.get_rejoin_store().get_tickets();
    if (tickets.empty()) {
        return;
    }
    ImGui::SeparatorText("Games You Can Come Back To");
    std::array<char, 160> text;
    for (const Rejoin_ticket& ticket : tickets) {
        ImGui::PushID(&ticket);
        const bool is_pressed = ImGui::Button("Join");
        erhe::imgui::set_item_debug_label("Join Your Game");
        ImGui::PopID();
        ImGui::SameLine();
        format_ticket(text, ticket);
        ImGui::TextUnformatted(text.data());
        if (is_pressed) {
            m_game.request_rejoin(ticket);
        }
    }
}

void Join_window::lobby_imgui(const Lobby_state& lobby, const int own_player)
{
    if (lobby.turn > 0) {
        ImGui::Text("The game goes on in turn %d", lobby.turn);
    }
    own_definitions_imgui(m_game);
    ImGui::SeparatorText("Players");
    lobby_players_imgui(m_tile_renderer, lobby, own_player);
    ImGui::SeparatorText("Game");
    if (lobby.map_width > 0) {
        const Public_parameters& p = lobby.parameters;
        ImGui::Text("Map %d x %d",                          lobby.map_width, lobby.map_height);
        ImGui::Text("Cities: %d coastal, %d land",          p.coastal_city_count, p.land_city_count);
        ImGui::Text("Cities of each player at the start: %d", p.starting_city_count);
        ImGui::Text("Distance between cities: %d or more",  p.minimum_city_distance);
        ImGui::Text("Turns under protection: %d",           p.protection_turn_count);
        ImGui::Text("Technology at the start: %d",          p.starting_technology);
        ImGui::Text("Technology factor: %d",                p.technology_factor);
        ImGui::Text("Production factor: %d",                p.production_factor);
        if (p.max_turn_count > 0) {
            ImGui::Text("Turn limit: %d, then the most cities win", p.max_turn_count);
        } else {
            ImGui::TextUnformatted("No turn limit");
        }
        ImGui::TextUnformatted((p.enemy_health == Enemy_health::shown) ? "The health of enemies in sight is shown" : "The health of enemies is hidden");
    }
    ImGui::Spacing();
    ImGui::TextColored(waiting_color, "Waiting for the host to start the game");
}

void Join_window::end_imgui()
{
    const Client_session* const client = m_game.get_client_session();
    if ((client == nullptr) || (client->get_end() == Session_end::none) || (client->get_end() == Session_end::closed_by_user)) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
    ImGui::TextWrapped("%s", client->get_end_text());
    const bool is_by_color = m_game.get_player_naming() == Player_naming::by_color;
    for (const std::string& name : client->get_free_names()) {
        if (!is_by_color) {
            ImGui::BulletText("%s is free", name.c_str());
        }
    }
    ImGui::PopStyleColor();
    if (!is_by_color) {
        return;
    }
    for (const std::string& name : client->get_free_names()) { // no name field: a free seat is taken by its button
        if (push_button(fmt::format("Join as {}", name).c_str())) {
            m_player_name = name;
            m_game.request_join(m_address, m_port, m_player_name, m_key);
            break;
        }
    }
}

} // namespace power_deluxe
