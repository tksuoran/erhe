#include "protocol.hpp"
#include "session_fixture.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

// Decodes the text of a message and writes it again
[[nodiscard]] auto recode_client(const std::string& text) -> std::string
{
    const std::optional<Client_message> message = decode_client_message(text);
    return message.has_value()
        ? std::visit([](const auto& concrete_message) -> std::string { return encode(concrete_message); }, message.value())
        : std::string{"refused"};
}

[[nodiscard]] auto command_text(const std::string& command) -> std::string
{
    return R"({"type":"command","request":1,"command":)" + command + "}";
}

}

TEST(Protocol, every_command_comes_back_from_its_text)
{
    const std::vector<Game_command> commands{
        Move_command          {.unit = 5, .target = Tile_coordinate{3, -4}},
        End_round_command     {},
        Set_production_command{.city = 7, .type = 12},
        Pause_city_command    {.city = 7, .turns = 2},
        Capture_command       {.unit = 4294967295u, .name = "A \"city\" \\ \n"},
        Rename_city_command   {.city = 8, .name = "\xc3\x84iti"},
        Load_command          {.carrier = 9, .unit = 10},
        Unload_command        {.unit = 11, .target = Tile_coordinate{32767, -32768}},
        Resign_command        {},
        Ranged_attack_command {.unit = 12, .target = Tile_coordinate{5, 6}},
        Set_mode_command      {.unit = 13, .mode = Unit_mode::low},
        Set_mode_command      {.unit = 14, .mode = Unit_mode::normal},
        Disband_command       {.unit = 15},
        Build_command         {.unit = 16, .building = Building::plain},
        Build_command         {.unit = 17, .building = Building::bridge},
        Build_command         {.unit = 18, .building = Building::demolition, .target = Tile_coordinate{11, 9}}
    };
    for (const Game_command& command : commands) {
        const std::string                   text    = encode(Command_message{.request = 17, .command = command});
        const std::optional<Client_message> message = decode_client_message(text);
        ASSERT_TRUE(message.has_value()) << text;
        const Command_message& command_message = std::get<Command_message>(message.value());
        EXPECT_EQ(command_message.request, 17u);
        EXPECT_TRUE(command_message.command == command);
        EXPECT_EQ(encode(command_message), text);
    }
    const std::optional<Client_message> capture = decode_client_message(encode(Command_message{.command = commands[4]}));
    EXPECT_EQ(std::get<Capture_command>(std::get<Command_message>(capture.value()).command).name, "A \"city\" \\ \n");
}

TEST(Protocol, a_full_view_update_comes_back_from_its_text)
{
    const View_update update{
        .turn                = 4,
        .current_player      = 1,
        .winner              = no_player,
        .technology          = 33,
        .eliminated_players  = {2},
        .terrain             = {Terrain_change{.position = Tile_coordinate{1, 2}, .terrain_tile = 65535}},
        .shown               = {Tile_coordinate{3, 4}, Tile_coordinate{5, 6}},
        .hidden              = {Tile_coordinate{7, 8}},
        .own_units           = {
            Unit{
                .id = 1, .player = 2, .type = 3, .location = Tile_coordinate{4, 5}, .experience = 6, .hit_points = 7, .terrain_defense = 8,
                .fuel = 9, .move_points = 10, .moved = true, .ammunition = 30, .shots_fired = 31, .carrier = 11, .cargo_used = 12, .loading_count = 13, .production = 14,
                .production_progress = 15, .pause_turns_left = 2, .name = "City", .mode = Unit_mode::low, .building = Building::field, .build_turns_left = 2
            }
        },
        .removed_own_units   = {16},
        .enemy_units         = {Enemy_unit{.id = 17, .player = 1, .type = 18, .location = Tile_coordinate{19, 20}, .mode = Unit_mode::low}, Enemy_unit{.id = 18, .player = 1, .type = 18, .location = Tile_coordinate{19, 21}, .hit_points = -3}},
        .removed_enemy_units = {21, 22},
        .city_names          = {City_name{.location = Tile_coordinate{3, 4}, .name = "\xc3\x84iti"}},
        .events              = {
            Known_event{
                .type = Event_type::unit_destroyed, .cause = Event_cause::terrain, .player = 1, .other_player = 0, .unit = 23, .unit_type = 24,
                .location = Tile_coordinate{25, 26}, .amount = 27
            },
            Known_event{.other_location = Tile_coordinate{28, 29}},
            Known_event{
                .type = Event_type::ranged_attack, .player = 1, .other_player = 0, .unit = 30, .unit_type = 25,
                .location = Tile_coordinate{25, 26}, .other_location = Tile_coordinate{28, 29},
                .participants = {
                    Battle_participant{.unit = 30,          .unit_type = 25},
                    Battle_participant{.unit = 4294967295u, .unit_type = 2, .side = Battle_side_index::defender}
                },
                .strikes = {Strike{.striker = 0, .target = 1, .damage = 7}, Strike{.striker = unseen_participant, .target = 1, .damage = unknown_damage}}
            },
            Known_event{.type = Event_type::unit_destroyed, .cause = Event_cause::ranged_attack}
        }
    };
    const std::optional<Host_message> message = decode_host_message(encode(update));
    ASSERT_TRUE(message.has_value());
    EXPECT_TRUE(std::get<View_message>(message.value()).update == update);
}

TEST(Protocol, the_other_host_messages_come_back_from_their_text)
{
    const Public_parameters parameters{1, 2, 3, 4, 5, 6, 7, 8, 9, Enemy_health::shown};
    const std::vector<std::string> names{"A", "B"};
    const std::vector<Seat_kind>   kinds{Seat_kind::agent, Seat_kind::bot};
    const std::vector<Seat_state>  states{Seat_state::open, Seat_state::dropped};

    const std::optional<Host_message> lobby = decode_host_message(
        encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = names, .player_kinds = kinds, .host_role = Host_role::observer, .max_player_count = 3, .map_width = 20, .map_height = 16, .parameters = parameters, .seat_states = states, .turn = 12, .player_styles = {"", "air_marshal"}}})
    );
    ASSERT_TRUE(lobby.has_value());
    EXPECT_EQ(std::get<Lobby_message>(lobby.value()).player, 1);
    EXPECT_TRUE(std::get<Lobby_message>(lobby.value()).lobby == (Lobby_state{names, kinds, Host_role::observer, 3, 20, 16, parameters, states, 12, {"", "air_marshal"}}));
    for (const std::vector<std::string>& styles : std::vector<std::vector<std::string>>{{"raider"}, {"", "Raider"}, {"", std::string(max_style_length + 1, 'a')}}) {
        EXPECT_FALSE(decode_host_message(encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = names, .player_kinds = kinds, .player_styles = styles}})).has_value());
    }
    EXPECT_FALSE(decode_client_message(encode(Join_message{.name = "A", .kind = Seat_kind::bot, .style = "no style"})).has_value());

    const std::optional<Host_message> start = decode_host_message(
        encode(Game_start_message{.player = 1, .map_width = 160, .map_height = 160, .parameters = parameters, .player_names = names, .player_kinds = kinds, .host_role = Host_role::observer})
    );
    ASSERT_TRUE(start.has_value());
    EXPECT_TRUE(std::get<Game_start_message>(start.value()).parameters == parameters);
    EXPECT_EQ  (std::get<Game_start_message>(start.value()).player_names, names);
    EXPECT_EQ  (std::get<Game_start_message>(start.value()).player_kinds, kinds);
    EXPECT_EQ  (std::get<Game_start_message>(start.value()).host_role,    Host_role::observer);

    const std::optional<Host_message> no_seat = decode_host_message(encode(Refusal_message{.reason = Refusal_reason::no_seat, .free_names = names}));
    ASSERT_TRUE(no_seat.has_value());
    EXPECT_EQ(std::get<Refusal_message>(no_seat.value()).reason,     Refusal_reason::no_seat);
    EXPECT_EQ(std::get<Refusal_message>(no_seat.value()).free_names, names);
    EXPECT_FALSE(decode_host_message(encode(Refusal_message{.reason = Refusal_reason::no_seat, .free_names = {"a\nb"}})).has_value());

    const std::optional<Host_message> result = decode_host_message(encode(Result_message{.request = 9, .result = Command_result::order_limit_reached}));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<Result_message>(result.value()).result, Command_result::order_limit_reached);

    for (int reason = 0; reason <= static_cast<int>(Refusal_reason::game_ended); ++reason) {
        const Refusal_message             refusal{.reason = static_cast<Refusal_reason>(reason)};
        const std::optional<Host_message> message = decode_host_message(encode(refusal));
        ASSERT_TRUE(message.has_value());
        EXPECT_EQ(std::get<Refusal_message>(message.value()).reason, refusal.reason);
        EXPECT_STRNE(c_str(refusal.reason), "?");
    }
    EXPECT_TRUE(decode_host_message(R"({"type":"refusal","reason":"of a later version"})").has_value());

    for (const int seconds : {no_turn_limit, 0, 1, 60, max_turn_limit_seconds}) {
        const std::optional<Host_message> limit = decode_host_message(encode(Turn_limit_message{.seconds_left = seconds}));
        ASSERT_TRUE(limit.has_value()) << seconds;
        EXPECT_EQ(std::get<Turn_limit_message>(limit.value()).seconds_left, seconds);
    }
    for (const std::string& seconds : {"-2", "86401", "\"5\"", "1.5", "null", "[1]", "18446744073709551615"}) {
        EXPECT_FALSE(decode_host_message(R"({"type":"turn_limit","seconds_left":)" + seconds + "}").has_value()) << seconds;
    }
    EXPECT_FALSE(decode_host_message(R"({"type":"turn_limit"})").has_value());
}

TEST(Protocol, joining_rejoining_and_who_is_away_come_back_from_their_text)
{
    const std::optional<Client_message> join = decode_client_message(encode(Join_message{.definition_hash = 18446744073709551615u, .name = "A"}));
    ASSERT_TRUE(join.has_value());
    EXPECT_EQ(std::get<Join_message>(join.value()).definition_hash, 18446744073709551615u);
    const std::optional<Client_message> rejoin = decode_client_message(encode(Rejoin_message{.definition_hash = 7, .token = "secret"}));
    ASSERT_TRUE(rejoin.has_value());
    EXPECT_EQ(std::get<Rejoin_message>(rejoin.value()).definition_hash, 7u);
    EXPECT_EQ(std::get<Rejoin_message>(rejoin.value()).token,           "secret");
    const std::optional<Host_message> away = decode_host_message(encode(Away_message{.away_players = {1, 3}}));
    ASSERT_TRUE(away.has_value());
    EXPECT_EQ(std::get<Away_message>(away.value()).away_players, (std::vector<int>{1, 3}));
    EXPECT_TRUE(std::holds_alternative<Alive_message>(decode_client_message(encode(Alive_message{})).value()));
    EXPECT_TRUE(std::holds_alternative<Alive_message>(decode_host_message  (encode(Alive_message{})).value()));
    for (const std::string& players : {"1", "[4]", "[-1]", "[\"1\"]", "[0,1,2,3,0]", "null"}) {
        EXPECT_FALSE(decode_host_message("{\"type\":\"away\",\"away_players\":" + players + "}").has_value()) << players;
    }
}

TEST(Protocol, a_join_of_another_version_is_read_whatever_else_it_has)
{
    const std::optional<Client_message> message = decode_client_message(R"({"type":"join","version":1,"nickname":[]})");
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(std::get<Join_message>(message.value()).version, 1);
    const std::optional<Client_message> rejoin = decode_client_message(R"({"type":"rejoin","version":99,"token":[]})");
    ASSERT_TRUE(rejoin.has_value());
    EXPECT_EQ(std::get<Rejoin_message>(rejoin.value()).version, 99);
}

TEST(Protocol, bad_client_messages_are_refused)
{
    const std::string deep_array  = std::string(2000, '[') + std::string(2000, ']');
    const std::string open_array  = std::string(4000, '[');
    const std::vector<std::string> texts{
        "",
        " ",
        "null",
        "1",
        "[]",
        "{}",
        "\"join\"",
        "{\"type\":\"join\"",
        "{'type':'join'}",
        std::string("\0\0\0", 3),
        "\xff\xfe",
        "{\"type\":\"join\",\"version\":11,\"definition_hash\":5,\"name\":\"\xff\",\"kind\":0}",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":5,"name":"\ud800","kind":0})",
        R"({"type":"welcome","token":"x"})",
        R"({"type":1})",
        R"({"type":["join"]})",
        R"({"type":"join"})",
        R"({"type":"join","version":21,"definition_hash":5,"name":"A","kind":2})",
        R"({"type":"join","version":21})",
        R"({"type":"join","version":21,"name":"A","kind":0})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":-5,"name":"A","kind":0})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":"5","name":"A","kind":0})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":18446744073709551616,"name":"A","kind":0})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":5,"name":"A"})",
        R"({"type":"rejoin"})",
        R"({"type":"rejoin","version":21})",
        R"({"type":"rejoin","version":21,"definition_hash":5})",
        R"({"type":"rejoin","version":21,"token":"x"})",
        R"({"type":"rejoin","version":21,"definition_hash":5,"token":5})",
        R"({"type":"rejoin","version":21,"definition_hash":5,"token":null})",
        R"({"type":"rejoin","version":21,"definition_hash":5.0,"token":"x"})",
        R"({"type":"away","away_players":[1]})",
        R"({"type":"join","version":"1","name":"A"})",
        R"({"type":"join","version":21.0,"name":"A","kind":0})",
        R"({"type":"join","version":-1,"name":"A"})",
        R"({"type":"join","version":1e999,"name":"A"})",
        R"({"type":"join","version":18446744073709551615,"name":"A"})",
        R"({"type":"join","version":99999999999999999999999999,"name":"A"})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":5,"name":{"a":1},"kind":0})",
        R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":5,"name":null,"kind":0})",
        R"({"type":"command"})",
        R"({"type":"command","request":1})",
        R"({"type":"command","request":-1,"command":{"name":"end_round"}})",
        R"({"type":"command","request":4294967296,"command":{"name":"end_round"}})",
        command_text("null"),
        command_text("[]"),
        command_text("{}"),
        command_text(R"({"name":"surrender"})"),
        command_text(R"({"name":"move"})"),
        command_text(R"({"name":"move","unit":1})"),
        command_text(R"({"name":"move","unit":"1","target":[1,1]})"),
        command_text(R"({"name":"move","unit":true,"target":[1,1]})"),
        command_text(R"({"name":"move","unit":1,"target":1})"),
        command_text(R"({"name":"move","unit":1,"target":[1]})"),
        command_text(R"({"name":"move","unit":1,"target":[1,1,1]})"),
        command_text(R"({"name":"move","unit":1,"target":[1,"1"]})"),
        command_text(R"({"name":"move","unit":1,"target":[32768,0]})"),
        command_text(R"({"name":"move","unit":1,"target":[0,-9223372036854775808]})"),
        command_text(R"({"name":"set_production","city":1,"unit_type":2147483648})"),
        command_text(R"({"name":"capture","unit":1})"),
        command_text(R"({"name":"capture","unit":1,"city_name":5})"),
        command_text(R"({"name":"load","carrier":1})"),
        command_text(R"({"name":"build"})"),
        command_text(R"({"name":"build","unit":1})"),
        command_text(R"({"name":"build","unit":1,"building":7})"),
        command_text(R"({"name":"build","unit":1,"building":-1})"),
        command_text(R"({"name":"build","unit":1,"building":"road"})"),
        command_text(R"({"name":"build","unit":1,"building":6,"target":[1]})"),
        command_text(R"({"name":"disband"})"),
        command_text(R"({"name":"disband","unit":-1})"),
        command_text(R"({"name":"set_mode","unit":1})"),
        command_text(R"({"name":"set_mode","unit":1,"mode":2})"),
        command_text(R"({"name":"set_mode","unit":1,"mode":true})"),
        command_text(R"({"name":"ranged_attack"})"),
        command_text(R"({"name":"ranged_attack","unit":1})"),
        command_text(R"({"name":"ranged_attack","unit":-1,"target":[1,1]})"),
        command_text(R"({"name":"ranged_attack","unit":1,"target":[1,32768]})"),
        deep_array,
        open_array,
        command_text(deep_array)
    };
    for (const std::string& text : texts) {
        EXPECT_FALSE(decode_client_message(text).has_value()) << text;
    }
    EXPECT_EQ(recode_client(command_text(R"({"name":"end_round","more":["[[[[[[[[[["]})")), encode(Command_message{.request = 1, .command = End_round_command{}}));
}

TEST(Protocol, every_message_with_one_bad_field_is_refused)
{
    const std::string start = encode(Game_start_message{.player = 0, .map_width = 2, .map_height = 2, .parameters = make_test_parameters(), .player_names = {"A"}, .player_kinds = {Seat_kind::human}});
    const std::string view  = encode(
        View_update{
            .player_counts = {Player_count{.cities = 3, .units = 4}},
            .own_units   = {Unit{.id = 1}},
            .enemy_units = {Enemy_unit{.id = 2}},
            .city_names  = {City_name{.location = Tile_coordinate{1, 1}, .name = "Oulu"}},
            .events      = {Known_event{.location = Tile_coordinate{1, 1}, .participants = {Battle_participant{.unit = 1}}, .strikes = {Strike{}}}}
        }
    );
    for (const std::string& text : {start, view}) {
        ASSERT_TRUE(decode_host_message(text).has_value());
        // Each value in turn becomes one of another type
        int change_count = 0;
        for (std::size_t colon = text.find("\":"); colon != std::string::npos; colon = text.find("\":", colon + 1)) {
            std::string changed = text;
            changed.insert(colon + 2, "{\"x\":");
            std::size_t depth = 0;
            std::size_t end   = colon + 7;
            bool        in_string = false;
            for (; end < changed.size(); ++end) {
                const char c = changed[end];
                if (c == '"') {
                    in_string = !in_string;
                } else if (!in_string && ((c == '[') || (c == '{'))) {
                    ++depth;
                } else if (!in_string && (depth > 0) && ((c == ']') || (c == '}'))) {
                    --depth;
                } else if (!in_string && (depth == 0) && ((c == ',') || (c == '}') || (c == ']'))) {
                    break;
                }
            }
            changed.insert(end, "}");
            EXPECT_FALSE(decode_host_message(changed).has_value()) << changed;
            ++change_count;
        }
        EXPECT_GT(change_count, 10);
    }
    EXPECT_FALSE(decode_host_message(encode(Game_start_message{.player = 0, .map_width = 161, .map_height = 160, .parameters = make_test_parameters(), .player_names = {"A"}, .player_kinds = {Seat_kind::human}})).has_value());
    EXPECT_FALSE(decode_host_message(encode(Game_start_message{.player = 1, .map_width = 2,   .map_height = 2,   .parameters = make_test_parameters(), .player_names = {"A"}, .player_kinds = {Seat_kind::human}})).has_value());
    EXPECT_FALSE(decode_host_message(encode(Game_start_message{.player = 0, .map_width = 0,   .map_height = 2,   .parameters = make_test_parameters(), .player_names = {"A"}, .player_kinds = {Seat_kind::human}})).has_value());
}

TEST(Protocol, a_host_gives_only_names_that_can_join)
{
    for (const std::vector<std::string>& names : {std::vector<std::string>{}, {"A", ""}, {"A", "B\n"}, {"A", std::string(33, 'x')}, {"A", "B", "C", "D", "E"}}) {
        const std::vector<Seat_kind> kinds(names.size(), Seat_kind::human);
        EXPECT_FALSE(decode_host_message(encode(Lobby_message{.player = 0, .lobby = Lobby_state{.player_names = names, .player_kinds = kinds}})).has_value());
        EXPECT_FALSE(decode_host_message(encode(Game_start_message{.player = 0, .map_width = 2, .map_height = 2, .parameters = make_test_parameters(), .player_names = names, .player_kinds = kinds})).has_value());
    }
}

TEST(Protocol, kinds_and_the_role_of_the_host_are_in_range)
{
    for (const Seat_kind kind : {Seat_kind::human, Seat_kind::agent, Seat_kind::bot}) {
        const std::optional<Client_message> join = decode_client_message(encode(Join_message{.name = "A", .kind = kind}));
        ASSERT_TRUE(join.has_value());
        EXPECT_EQ(std::get<Join_message>(join.value()).kind, kind);
    }
    for (const std::string& kind : {"-1", "3", "\"bot\"", "1.0", "null", "[1]", "18446744073709551615"}) {
        EXPECT_FALSE(decode_client_message(R"({"type":"join","version":21,"style":"","style_display":0,"definition_hash":5,"name":"A","kind":)" + kind + "}").has_value()) << kind;
    }
    const std::vector<std::string> names{"A", "B"};
    const auto is_taken = [&names](const std::vector<Seat_kind>& kinds, const Host_role role) -> bool {
        const bool in_lobby = decode_host_message(
            encode(Lobby_message{.player = 0, .lobby = Lobby_state{.player_names = names, .player_kinds = kinds, .host_role = role}})
        ).has_value();
        const bool at_start = decode_host_message(
            encode(Game_start_message{.player = 0, .map_width = 2, .map_height = 2, .parameters = make_test_parameters(), .player_names = names, .player_kinds = kinds, .host_role = role})
        ).has_value();
        EXPECT_EQ(in_lobby, at_start);
        return in_lobby;
    };
    EXPECT_TRUE (is_taken({Seat_kind::human, Seat_kind::bot},                 Host_role::player));
    EXPECT_FALSE(is_taken({Seat_kind::human},                                 Host_role::player));
    EXPECT_FALSE(is_taken({Seat_kind::human, Seat_kind::bot, Seat_kind::bot}, Host_role::player));
    EXPECT_FALSE(is_taken({Seat_kind::human, static_cast<Seat_kind>(3)},      Host_role::player));
    EXPECT_FALSE(is_taken({Seat_kind::human, Seat_kind::bot},                 static_cast<Host_role>(2)));
}

TEST(Protocol, notes)
{
    const std::string longest = std::string(max_note_length - 1, '"') + "\n";
    EXPECT_LE(encode(Note_message{.text = longest}).size(), max_client_message_size);
    for (const std::string& text : {std::string{"The panzer wins \"here\"\nand there"}, std::string{"\xc3\x84"}, longest}) {
        EXPECT_TRUE(is_valid_note(text));
        const std::optional<Client_message> note = decode_client_message(encode(Note_message{.text = text}));
        ASSERT_TRUE(note.has_value());
        EXPECT_EQ(std::get<Note_message>(note.value()).text, text);
    }
    const std::vector<std::string> bad_texts{
        "", std::string(max_note_length + 1, 'x'), "a\tb", "\x1b[2J", "\x7f", std::string("a\0b", 3)
    };
    for (const std::string& text : bad_texts) {
        EXPECT_FALSE(is_valid_note(text));
        EXPECT_FALSE(decode_client_message(encode(Note_message{.text = text})).has_value());
    }
    EXPECT_FALSE(is_valid_note("\xff"));
    for (const std::string& text : {R"({"type":"note"})", R"({"type":"note","text":5})", R"({"type":"note","text":null})"}) {
        EXPECT_FALSE(decode_client_message(text).has_value()) << text;
    }
}

TEST(Protocol, player_names)
{
    EXPECT_TRUE (is_valid_player_name("A"));
    EXPECT_TRUE (is_valid_player_name("J\xc3\xa4nis \"the\" \\ 2"));
    EXPECT_TRUE (is_valid_player_name(std::string(32, 'x')));
    EXPECT_FALSE(is_valid_player_name(std::string(33, 'x')));
    EXPECT_FALSE(is_valid_player_name(""));
    EXPECT_FALSE(is_valid_player_name(" A"));
    EXPECT_FALSE(is_valid_player_name("A "));
    EXPECT_FALSE(is_valid_player_name("A\nB"));
    EXPECT_FALSE(is_valid_player_name("A\x7f"));
    EXPECT_FALSE(is_valid_player_name(std::string("A\0B", 3)));

    // The first and the last of each length, and around the surrogates
    for (const char* const name : {"\xc2\x80", "\xdf\xbf", "\xe0\xa0\x80", "\xed\x9f\xbf", "\xee\x80\x80", "\xef\xbf\xbf", "\xf0\x90\x80\x80", "\xf4\x8f\xbf\xbf"}) {
        EXPECT_TRUE(is_valid_player_name(name));
        EXPECT_TRUE(is_valid_player_name("A" + std::string{name} + "B"));
    }
    const std::vector<std::string> not_utf8{
        "\x80", "\xbf", "\xc3", "\xc3" "A", "\xc3\xc3", "\xe2\x82", "\xe2\x82" "A", "\xf0\x9f\x98", "\xf0\x9f\x98" "A", "\xfe", "\xff",
        "\xc0\x80", "\xc1\xbf", "\xe0\x9f\xbf", "\xf0\x8f\xbf\xbf", // overlong
        "\xed\xa0\x80", "\xed\xbf\xbf",                             // surrogates
        "\xf4\x90\x80\x80", "\xf5\x80\x80\x80"                      // above U+10FFFF
    };
    for (const std::string& name : not_utf8) {
        EXPECT_FALSE(is_valid_player_name(name))             << testing::PrintToString(name);
        EXPECT_FALSE(is_valid_player_name("A" + name + "B")) << testing::PrintToString(name);
    }
}

TEST(Protocol, the_strikes_of_an_event_are_in_range)
{
    const std::string text = encode(
        View_update{
            .events = {
                Known_event{
                    .participants = {Battle_participant{.unit = 11}, Battle_participant{.unit = 12, .side = Battle_side_index::defender}},
                    .strikes      = {Strike{.striker = 0, .target = 1, .damage = 3}}
                }
            }
        }
    );
    const std::string participants = R"("participants":[11,0,0,0,12,0,1,0])";
    const std::string strikes      = R"("strikes":[0,1,3])";
    const auto change = [&text](const std::string& from, const std::string& to) -> std::string {
        const std::size_t at = text.find(from);
        EXPECT_NE(at, std::string::npos) << text;
        return (at != std::string::npos) ? std::string{text}.replace(at, from.size(), to) : text;
    };
    const auto make_list = [](const std::string& key, const std::string& values, const int count) -> std::string {
        std::string list = "\"" + key + "\":[";
        for (int i = 0; i < count; ++i) {
            list += (i == 0) ? values : ("," + values);
        }
        return list + "]";
    };
    ASSERT_TRUE(decode_host_message(text).has_value());
    EXPECT_TRUE (decode_host_message(change(strikes,      make_list("strikes",      "0,1,3",    max_strike_count)))                .has_value());
    EXPECT_FALSE(decode_host_message(change(strikes,      make_list("strikes",      "0,1,3",    max_strike_count + 1)))            .has_value());
    EXPECT_TRUE (decode_host_message(change(participants, make_list("participants", "11,0,0,0", max_battle_participant_count)))    .has_value());
    EXPECT_FALSE(decode_host_message(change(participants, make_list("participants", "11,0,0,0", max_battle_participant_count + 1))).has_value());
    for (const std::string& values : {"[0,1]", "[0,1,3,0]", "[0,2,3]", "[2,1,3]", "[-2,1,3]", "[0,-1,3]", "[0,1,-2]", "[0,1,\"3\"]", "[[0,1,3]]", "{}", "null", "[0,1,2147483648]"}) {
        EXPECT_FALSE(decode_host_message(change(strikes, "\"strikes\":" + values)).has_value()) << values;
    }
    for (const std::string& values : {"[]", "[11,0,0]", "[11,0,2,0,12,0,1,0]", "[-1,0,0,0,12,0,1,0]", "[11,-1,0,0,12,0,1,0]", "[11,0,0,-1,12,0,1,0]", "7"}) {
        EXPECT_FALSE(decode_host_message(change(participants, "\"participants\":" + values)).has_value()) << values;
    }
    EXPECT_FALSE(decode_host_message(change(strikes, "\"x\":0")).has_value()); // one without the other
}

TEST(Protocol, a_token_has_the_form_that_the_host_gives_it)
{
    const auto is_taken = [](const std::string& token) -> bool { return decode_host_message(encode(Welcome_message{.token = token})).has_value(); };
    EXPECT_TRUE (is_taken(std::string(token_length, '0')));
    EXPECT_TRUE (is_taken("0123456789abcdef" + std::string(token_length - 16, 'f')));
    EXPECT_FALSE(is_taken(""));
    EXPECT_FALSE(is_taken(std::string(token_length - 1, 'a')));
    EXPECT_FALSE(is_taken(std::string(token_length + 1, 'a')));
    for (const char* const digit : {"A", "g", "/", ":", "`", " "}) {
        EXPECT_FALSE(is_taken(std::string(token_length - 1, 'a') + digit)) << digit;
    }
}

TEST(Protocol, the_game_of_a_lobby_is_in_range)
{
    const auto is_taken = [](const int width, const int height, const Public_parameters& parameters, const int turn) -> bool {
        const Lobby_state lobby{
            .player_names = {"A"}, .player_kinds = {Seat_kind::human}, .map_width = width, .map_height = height, .parameters = parameters, .turn = turn
        };
        return decode_host_message(encode(Lobby_message{.player = 0, .lobby = lobby})).has_value();
    };
    const Public_parameters valid = make_test_parameters();
    EXPECT_TRUE (is_taken(  0,   0, Public_parameters{}, 0)); // no map yet
    EXPECT_FALSE(is_taken(  0,   0, valid,               0));
    EXPECT_FALSE(is_taken(  0, 160, valid,               0));
    EXPECT_TRUE (is_taken(160, 160, valid,               highest_turn));
    EXPECT_FALSE(is_taken(160, 160, valid,               highest_turn + 1));
    EXPECT_FALSE(is_taken(160, 161, valid,               0));
    EXPECT_FALSE(is_taken(160, 160, Public_parameters{}, 0));

    // The host still changes them, so in a lobby they need not fit together
    Public_parameters parameters = valid;
    parameters.max_turn_count = parameters.protection_turn_count;
    EXPECT_TRUE(is_taken(160, 160, parameters, 0));
    const auto can_start = [](const Public_parameters& of_start) -> bool {
        return decode_host_message(encode(Game_start_message{.player = 0, .map_width = 2, .map_height = 2, .parameters = of_start, .player_names = {"A"}, .player_kinds = {Seat_kind::human}})).has_value();
    };
    EXPECT_TRUE (can_start(valid));
    EXPECT_FALSE(can_start(parameters));
    EXPECT_FALSE(can_start(Public_parameters{}));
}

TEST(Protocol, a_list_of_messages_is_no_longer_than_the_host_makes_it)
{
    const auto is_taken = [](const std::size_t count, const int turn) -> bool {
        const std::vector<Player_message> messages(count, Player_message{.number = 1, .sender = 0, .turn = turn, .text = "a"});
        return decode_host_message(encode(Player_messages_message{.messages = messages})).has_value();
    };
    EXPECT_TRUE (is_taken(max_resent_messages,     highest_turn));
    EXPECT_FALSE(is_taken(max_resent_messages + 1, highest_turn));
    EXPECT_FALSE(is_taken(1,                       highest_turn + 1));
}

} // namespace power_deluxe::test
