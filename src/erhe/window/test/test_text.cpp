// Text input (doc/erhe/window.md "Text"): SDL text events of any length, read back from a headless window.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using erhe::window::Context_window;
using erhe::window::Input_event;
using erhe::window::Input_event_type;

[[nodiscard]] auto send_text(const std::string& text) -> std::vector<std::string>
{
    erhe::window::Window_configuration configuration{};
    configuration.mode = erhe::window::Window_mode::headless;
    Context_window window{configuration};
    SDL_Event event{};
    event.type      = SDL_EVENT_TEXT_INPUT;
    event.text.text = text.c_str();
    EXPECT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
    window.poll_events();
    std::vector<std::string> parts;
    for (const Input_event& input_event : window.get_input_events()) {
        EXPECT_EQ(input_event.type, Input_event_type::text_event);
        parts.emplace_back(input_event.u.text_event.utf8_text);
    }
    return parts;
}

TEST(Text, up_to_31_bytes_is_one_event)
{
    EXPECT_EQ(send_text("a"), std::vector<std::string>{"a"});
    EXPECT_EQ(send_text(std::string(31, 'a')), std::vector<std::string>{std::string(31, 'a')});
    EXPECT_TRUE(send_text("").empty());
}

TEST(Text, longer_text_arrives_whole)
{
    EXPECT_EQ(send_text(std::string(32, 'a')), (std::vector<std::string>{std::string(31, 'a'), "a"}));
    EXPECT_EQ(send_text(std::string(100, 'b')).size(), 4u);
}

TEST(Text, no_character_is_split)
{
    // a, then characters of two, three and four bytes, at every offset to the limit
    for (const std::string character : {"\xc3\xa4", "\xe2\x82\xac", "\xf0\x9f\x9a\x80"}) {
        for (std::size_t offset = 0; offset < character.size(); ++offset) {
            std::string text(offset, 'a');
            for (int i = 0; i < 40; ++i) {
                text += character;
            }
            std::string whole;
            for (const std::string& part : send_text(text)) {
                EXPECT_LE(part.size(), 31u);
                EXPECT_NE(static_cast<unsigned char>(part.front()) & 0xc0u, 0x80u) << "a part begins inside a character";
                whole += part;
            }
            EXPECT_EQ(whole, text);
        }
    }
}

}
