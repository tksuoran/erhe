// The fingers that ImGui takes (doc/erhe/imgui.md "Fingers") and presses within one frame, in an
// ImGui context without a renderer.
#include "erhe_imgui/finger_mouse.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <gtest/gtest.h>

#include <array>
#include <cfloat>

namespace {

using erhe::imgui::Finger_mouse;
using erhe::imgui::Finger_owner;
using erhe::window::Finger_event;
using erhe::window::Finger_id;
using erhe::window::Finger_phase;

constexpr glm::vec2 button_position{ 60.0f,  40.0f};
constexpr glm::vec2 slider_position{ 60.0f, 100.0f};
constexpr glm::vec2 map_position   {500.0f, 100.0f};
constexpr glm::vec2 empty_position {500.0f, 500.0f};

class Finger_mouse_test : public testing::Test
{
protected:
    Finger_mouse_test()
        : m_context     {ImGui::CreateContext()}
        , m_finger_mouse{*m_context, m_item_recorder}
    {
        m_item_recorder.set_context(m_context);
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename   = nullptr;
        io.DisplaySize   = ImVec2{800.0f, 600.0f};
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.Fonts->AddFontFromFileTTF(ERHE_IMGUI_TEST_FONT, 16.0f);
        frame(); // a window is found from its second frame on
        frame();
    }

    ~Finger_mouse_test() override
    {
        for (ImTextureData* const texture : ImGui::GetPlatformIO().Textures) {
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
        m_item_recorder.set_context(nullptr);
        ImGui::DestroyContext(m_context);
    }

    void frame(const float time_s = 1.0f / 60.0f)
    {
        ImGui::GetIO().DeltaTime = time_s;
        erhe::imgui::update_input_trickling(*m_context);
        m_finger_mouse.update(1.0f); // one pixel for each dp
        ImGui::NewFrame();

        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
        ImGui::SetNextWindowPos (ImVec2{0.0f, 0.0f});
        ImGui::SetNextWindowSize(ImVec2{200.0f, 300.0f});
        ImGui::Begin("Panel", nullptr, flags);
        ImGui::SetCursorPos(ImVec2{20.0f, 20.0f});
        m_click_count += ImGui::Button("Button", ImVec2{100.0f, 40.0f}) ? 1 : 0;
        m_is_hovered   = ImGui::IsItemHovered();
        if (m_takes_long_press) {
            erhe::imgui::set_item_takes_long_press();
        }
        ImGui::SetCursorPos(ImVec2{20.0f, 80.0f});
        ImGui::SetNextItemWidth(100.0f);
        ImGui::SliderFloat("##slider", &m_slider_value, 0.0f, 1.0f);
        m_delete_count += ImGui::IsKeyPressed(ImGuiKey_Delete, false) ? 1 : 0;
        ImGui::End();

        ImGui::SetNextWindowPos (ImVec2{400.0f, 0.0f});
        ImGui::SetNextWindowSize(ImVec2{300.0f, 300.0f});
        ImGui::Begin("Map", nullptr, flags);
        m_map_window_ids = {ImGui::GetCurrentWindow()->ID};
        if (m_open_popup) {
            m_open_popup = false;
            ImGui::OpenPopup("popup");
        }
        if (ImGui::BeginPopup("popup")) {
            ImGui::TextUnformatted("text");
            ImGui::EndPopup();
        }
        ImGui::End();
        draw_more();
        ImGui::Render();
    }

    virtual void draw_more() {}

    void frames(const int count)
    {
        for (int i = 0; i < count; ++i) {
            frame();
        }
    }

    auto send(const uint64_t finger, const Finger_phase phase, const glm::vec2 position) -> Finger_owner
    {
        return m_finger_mouse.on_finger_event(
            Finger_event{.id = Finger_id{.device = 1, .finger = finger}, .phase = phase, .x = position.x, .y = position.y, .dx = 0.0f, .dy = 0.0f},
            m_map_window_ids
        );
    }

    void expect_nothing_is_left()
    {
        const ImGuiIO& io = ImGui::GetIO();
        EXPECT_FALSE(io.MouseDown[ImGuiMouseButton_Left]);
        EXPECT_EQ(io.MousePos.x, -FLT_MAX);
        EXPECT_FALSE(m_is_hovered);
        EXPECT_EQ(m_context->ActiveId, 0u);
    }

    ImGuiContext*                    m_context;
    erhe::imgui::Imgui_item_recorder m_item_recorder;
    Finger_mouse                     m_finger_mouse;
    std::array<ImGuiID, 1> m_map_window_ids{};
    int                    m_click_count {0};
    int                    m_delete_count{0};
    float                  m_slider_value{0.0f};
    bool                   m_is_hovered  {false};
    bool                   m_open_popup  {false};
    bool                   m_takes_long_press{false};
};

TEST_F(Finger_mouse_test, tap_within_one_frame_clicks_and_leaves_no_hover)
{
    EXPECT_EQ(send(1, Finger_phase::down, button_position), Finger_owner::imgui);
    EXPECT_EQ(send(1, Finger_phase::up,   button_position), Finger_owner::imgui);
    frame();
    EXPECT_TRUE(m_is_hovered);
    EXPECT_EQ(ImGui::GetIO().MouseSource, ImGuiMouseSource_TouchScreen);
    frames(3);
    EXPECT_EQ(m_click_count, 1);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, tap_after_a_long_time_without_a_frame_is_no_long_press)
{
    m_finger_mouse.set_pending_time(20.0); // a program that draws on demand
    EXPECT_FALSE(m_finger_mouse.is_busy());
    send(1, Finger_phase::down, button_position);
    EXPECT_TRUE(m_finger_mouse.is_busy());
    frame(20.0f);
    m_finger_mouse.set_pending_time(1.0 / 60.0);
    send(1, Finger_phase::up, button_position);
    EXPECT_TRUE(m_finger_mouse.is_busy()); // it has steps left
    frames(4);
    EXPECT_FALSE(m_finger_mouse.is_busy());
    EXPECT_EQ(m_click_count, 1);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, taps_without_a_frame_become_one_cancel)
{
    for (int i = 0; i < 100; ++i) {
        m_finger_mouse.on_frame_missed();
        send(1, Finger_phase::down, button_position);
        send(1, Finger_phase::up,   button_position);
    }
    m_finger_mouse.on_frame_missed();
    EXPECT_TRUE(m_finger_mouse.is_busy());
    frame();
    EXPECT_FALSE(m_finger_mouse.is_busy()); // the cancel was all
    frames(4);
    EXPECT_EQ(m_click_count, 0);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, finger_whose_press_missed_its_frame_does_nothing_until_it_is_lifted)
{
    EXPECT_EQ(send(1, Finger_phase::down, button_position), Finger_owner::imgui);
    m_finger_mouse.on_frame_missed();
    frames(2);
    EXPECT_EQ(send(1, Finger_phase::move, button_position + glm::vec2{1.0f, 0.0f}), Finger_owner::imgui);
    EXPECT_EQ(send(1, Finger_phase::up,   button_position), Finger_owner::imgui);
    frames(4);
    EXPECT_EQ(m_click_count, 0);
    expect_nothing_is_left();
    send(1, Finger_phase::down, button_position);
    send(1, Finger_phase::up,   button_position);
    frames(4);
    EXPECT_EQ(m_click_count, 1);
}

TEST_F(Finger_mouse_test, text_cursor_asks_for_the_frames_of_its_blinking)
{
    EXPECT_FALSE(erhe::imgui::get_time_to_cursor_blink(*m_context).has_value());
    m_context->ActiveId          = 7;
    m_context->InputTextState.ID = 7;
    const auto expect_time = [this](const float cursor_time, const float expected) -> void {
        m_context->InputTextState.CursorAnim = cursor_time;
        EXPECT_NEAR(erhe::imgui::get_time_to_cursor_blink(*m_context).value_or(-1.0f), expected, 0.001f) << cursor_time;
    };
    expect_time(-0.3f, 1.1f);
    expect_time( 0.0f, 0.8f);
    expect_time( 0.9f, 0.3f);
    expect_time( 1.3f, 0.7f);
    m_context->ActiveId          = 0;
    m_context->InputTextState.ID = 0;
    EXPECT_FALSE(erhe::imgui::get_time_to_cursor_blink(*m_context).has_value());
}

TEST_F(Finger_mouse_test, two_taps_within_one_frame_click_twice)
{
    for (int i = 0; i < 2; ++i) {
        send(1, Finger_phase::down, button_position);
        send(1, Finger_phase::up,   button_position);
    }
    frames(8);
    EXPECT_EQ(m_click_count, 2);
}

TEST_F(Finger_mouse_test, drag_follows_the_finger_without_falling_behind)
{
    send(1, Finger_phase::down, slider_position);
    frames(2);
    for (int i = 0; i < 20; ++i) { // several motions in each frame
        for (int j = 0; j < 4; ++j) {
            send(1, Finger_phase::move, slider_position + glm::vec2{static_cast<float>(i) + (0.25f * static_cast<float>(j)), 0.0f});
        }
        frame();
        EXPECT_EQ(ImGui::GetIO().MousePos.x, slider_position.x + static_cast<float>(i));
    }
    const float value = m_slider_value;
    EXPECT_GT(value, 0.5f);
    send(1, Finger_phase::up, slider_position + glm::vec2{19.0f, 0.0f});
    frames(2);
    EXPECT_EQ(m_slider_value, value);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, cancel_does_not_click)
{
    send(1, Finger_phase::down, button_position);
    frames(3);
    EXPECT_NE(m_context->ActiveId, 0u);
    send(1, Finger_phase::cancel, button_position);
    frames(3);
    EXPECT_EQ(m_click_count, 0);
    expect_nothing_is_left();

    send(1, Finger_phase::down,   button_position); // within one frame
    send(1, Finger_phase::cancel, button_position);
    frames(4);
    EXPECT_EQ(m_click_count, 0);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, cancel_leaves_a_slider_where_it_is)
{
    send(1, Finger_phase::down, slider_position);
    frames(3);
    const float value = m_slider_value;
    EXPECT_GT(value, 0.0f);
    send(1, Finger_phase::cancel, slider_position);
    frames(3);
    EXPECT_EQ(m_slider_value, value);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, owner_stays_until_the_finger_is_gone)
{
    EXPECT_EQ(send(1, Finger_phase::down, map_position),    Finger_owner::application);
    EXPECT_EQ(send(2, Finger_phase::down, button_position), Finger_owner::imgui); // the ImGui mouse is free
    EXPECT_EQ(send(1, Finger_phase::move, button_position), Finger_owner::application);
    EXPECT_EQ(send(2, Finger_phase::move, map_position),    Finger_owner::imgui);
    frames(3);
    EXPECT_EQ(send(1, Finger_phase::up, button_position),   Finger_owner::application);
    EXPECT_EQ(send(2, Finger_phase::up, map_position),      Finger_owner::imgui);
    frames(3);
    EXPECT_EQ(m_click_count, 0); // it was lifted beside the button
    EXPECT_EQ(send(3, Finger_phase::down, empty_position),  Finger_owner::application);
}

TEST_F(Finger_mouse_test, second_finger_on_a_panel_is_taken_and_does_nothing)
{
    send(1, Finger_phase::down, slider_position);
    EXPECT_EQ(send(2, Finger_phase::down, button_position), Finger_owner::imgui);
    EXPECT_EQ(send(2, Finger_phase::up,   button_position), Finger_owner::imgui);
    frames(4);
    EXPECT_EQ(m_click_count, 0);
    EXPECT_TRUE(ImGui::GetIO().MouseDown[ImGuiMouseButton_Left]);
}

TEST_F(Finger_mouse_test, open_popup_takes_the_finger)
{
    m_open_popup = true;
    frames(2);
    ASSERT_FALSE(m_context->OpenPopupStack.empty());
    EXPECT_EQ(send(1, Finger_phase::down, map_position), Finger_owner::imgui);
    EXPECT_EQ(send(1, Finger_phase::up,   map_position), Finger_owner::imgui);
    frames(4);
    EXPECT_TRUE(m_context->OpenPopupStack.empty());
    EXPECT_EQ(send(1, Finger_phase::down, map_position), Finger_owner::application);
}

constexpr glm::vec2 list_button_position{ 60.0f, 340.0f};
constexpr glm::vec2 list_slider_position{ 60.0f, 400.0f};
constexpr glm::vec2 inner_position      {350.0f, 400.0f};
constexpr glm::vec2 graph_position      { 60.0f, 480.0f};
constexpr glm::vec2 wide_slider_position{600.0f, 340.0f};

// A window that scrolls down, with a child that scrolls down too, and a window that scrolls sideways
class Finger_scroll_test : public Finger_mouse_test
{
protected:
    void draw_more() override
    {
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;
        ImGui::SetNextWindowPos (ImVec2{0.0f, 320.0f});
        ImGui::SetNextWindowSize(ImVec2{500.0f, 250.0f});
        ImGui::Begin("List", nullptr, flags);
        m_list = ImGui::GetCurrentWindow();
        ImGui::SetCursorPos(ImVec2{20.0f, 10.0f});
        m_list_click_count += ImGui::Button("List button", ImVec2{100.0f, 40.0f}) ? 1 : 0;
        ImGui::SetCursorPos(ImVec2{20.0f, 70.0f});
        ImGui::SetNextItemWidth(100.0f);
        ImGui::SliderFloat("##list_slider", &m_list_slider_value, 0.0f, 1.0f);
        ImGui::SetCursorPos(ImVec2{300.0f, 40.0f});
        ImGui::BeginChild("inner", ImVec2{150.0f, 150.0f}, ImGuiChildFlags_Borders);
        m_inner = ImGui::GetCurrentWindow();
        ImGui::Dummy(ImVec2{100.0f, 400.0f});
        ImGui::EndChild();
        ImGui::SetCursorPos(ImVec2{20.0f, 130.0f});
        ImGui::InvisibleButton("##graph", ImVec2{100.0f, 60.0f});
        erhe::imgui::set_item_takes_drag();
        m_graph_is_active = ImGui::IsItemActive();
        ImGui::SetCursorPos(ImVec2{20.0f, 600.0f});
        ImGui::Dummy(ImVec2{100.0f, 100.0f});
        ImGui::End();

        ImGui::SetNextWindowPos (ImVec2{550.0f, 320.0f});
        ImGui::SetNextWindowSize(ImVec2{200.0f, 200.0f});
        ImGui::Begin("Wide", nullptr, flags | ImGuiWindowFlags_HorizontalScrollbar);
        m_wide = ImGui::GetCurrentWindow();
        ImGui::SetCursorPos(ImVec2{20.0f, 10.0f});
        ImGui::SetNextItemWidth(100.0f);
        ImGui::SliderFloat("##wide_slider", &m_wide_slider_value, 0.0f, 1.0f);
        ImGui::SetCursorPos(ImVec2{20.0f, 60.0f});
        m_wide_click_count += ImGui::Button("Wide button", ImVec2{100.0f, 40.0f}) ? 1 : 0;
        ImGui::Dummy(ImVec2{600.0f, 10.0f});
        ImGui::End();
    }

    // A finger that goes down, moves in steps of one frame and is lifted
    void swipe(const glm::vec2 from, const glm::vec2 by)
    {
        send(1, Finger_phase::down, from);
        frames(3);
        for (int i = 1; i <= 8; ++i) {
            send(1, Finger_phase::move, from + ((static_cast<float>(i) / 8.0f) * by));
            frame();
        }
        send(1, Finger_phase::up, from + by);
        frames(4);
    }

    ImGuiWindow* m_list             {nullptr};
    ImGuiWindow* m_inner            {nullptr};
    ImGuiWindow* m_wide             {nullptr};
    int          m_list_click_count {0};
    int          m_wide_click_count {0};
    float        m_list_slider_value{0.0f};
    float        m_wide_slider_value{0.0f};
    bool         m_graph_is_active  {false};
};

TEST_F(Finger_scroll_test, item_that_takes_the_drag_keeps_a_finger_that_moves_up)
{
    frames(2);
    send(1, Finger_phase::down, graph_position);
    frames(3);
    send(1, Finger_phase::move, graph_position - glm::vec2{0.0f, 30.0f});
    frames(3);
    EXPECT_TRUE(m_graph_is_active);
    EXPECT_EQ(m_list->Scroll.y, 0.0f);
    send(1, Finger_phase::up, graph_position - glm::vec2{0.0f, 30.0f});
    frames(3);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, drag_over_a_button_scrolls_and_does_not_click)
{
    frames(2);
    swipe(list_button_position, glm::vec2{0.0f, -15.0f});
    EXPECT_EQ(m_list->Scroll.y, 15.0f); // the whole way of the finger
    swipe(list_button_position, glm::vec2{0.0f, 10.0f});
    EXPECT_EQ(m_list->Scroll.y, 5.0f);
    EXPECT_EQ(m_list_click_count, 0);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, tap_clicks_and_a_small_motion_does_not_scroll)
{
    frames(2);
    send(1, Finger_phase::down, list_button_position);
    send(1, Finger_phase::up,   list_button_position); // within one frame
    frames(5);
    EXPECT_EQ(m_list_click_count, 1);
    swipe(list_button_position, glm::vec2{0.0f, -6.0f});
    EXPECT_EQ(m_list_click_count, 2);
    EXPECT_EQ(m_list->Scroll.y, 0.0f);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, flick_within_one_frame_scrolls)
{
    frames(2);
    send(1, Finger_phase::down, list_button_position);
    send(1, Finger_phase::move, list_button_position - glm::vec2{0.0f, 40.0f});
    send(1, Finger_phase::up,   list_button_position - glm::vec2{0.0f, 40.0f});
    frames(5);
    EXPECT_EQ(m_list->Scroll.y, 40.0f);
    EXPECT_EQ(m_list_click_count, 0);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, sideways_finger_drags_a_slider_and_downward_finger_scrolls_over_it)
{
    frames(2);
    swipe(list_slider_position, glm::vec2{40.0f, 0.0f});
    const float value = m_list_slider_value;
    EXPECT_GT(value, 0.6f);
    EXPECT_EQ(m_list->Scroll.y, 0.0f);
    swipe(list_slider_position, glm::vec2{0.0f, -30.0f});
    EXPECT_EQ(m_list_slider_value, value);
    EXPECT_EQ(m_list->Scroll.y, 30.0f);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, slider_keeps_the_finger_in_a_window_that_scrolls_sideways)
{
    frames(2);
    swipe(wide_slider_position, glm::vec2{40.0f, 0.0f});
    EXPECT_GT(m_wide_slider_value, 0.6f);
    EXPECT_EQ(m_wide->Scroll.x, 0.0f);
    swipe(wide_slider_position + glm::vec2{0.0f, 50.0f}, glm::vec2{-40.0f, 0.0f});
    EXPECT_EQ(m_wide->Scroll.x, 40.0f);
    EXPECT_EQ(m_wide_click_count, 0);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, nested_window_scrolls_first_and_passes_on_at_its_end)
{
    frames(2);
    swipe(inner_position, glm::vec2{0.0f, -30.0f});
    EXPECT_EQ(m_inner->Scroll.y, 30.0f);
    EXPECT_EQ(m_list->Scroll.y, 0.0f);
    swipe(inner_position, glm::vec2{0.0f, -30.0f});
    EXPECT_EQ(m_inner->Scroll.y, 60.0f);
    ImGui::SetScrollY(m_inner, m_inner->ScrollMax.y);
    frames(2);
    swipe(inner_position, glm::vec2{0.0f, -30.0f});
    EXPECT_EQ(m_list->Scroll.y, 30.0f);
    expect_nothing_is_left();
}

TEST_F(Finger_scroll_test, rested_finger_is_the_items_and_clicks_when_lifted)
{
    frames(2);
    send(1, Finger_phase::down, list_slider_position);
    frames(40); // past the time of a long press
    EXPECT_NE(m_context->ActiveId, 0u);
    send(1, Finger_phase::move, list_slider_position + glm::vec2{40.0f, 0.0f});
    frames(2);
    EXPECT_GT(m_list_slider_value, 0.6f);
    send(1, Finger_phase::up, list_slider_position + glm::vec2{40.0f, 0.0f});
    frames(3);
    send(1, Finger_phase::down, list_button_position);
    frames(40);
    send(1, Finger_phase::up, list_button_position);
    frames(4);
    EXPECT_EQ(m_list_click_count, 1);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, long_press_clicks_when_the_finger_is_lifted_and_leaves_a_slider)
{
    send(1, Finger_phase::down, button_position);
    frames(40);
    EXPECT_EQ(m_click_count, 0);
    send(1, Finger_phase::up, button_position);
    frames(4);
    EXPECT_EQ(m_click_count, 1);
    expect_nothing_is_left();

    send(1, Finger_phase::down, slider_position);
    frames(40);
    const float value = m_slider_value;
    EXPECT_GT(value, 0.0f);
    send(1, Finger_phase::up, slider_position);
    frames(4);
    EXPECT_EQ(m_slider_value, value);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, an_item_with_a_long_press_of_its_own_is_not_clicked_by_one)
{
    m_takes_long_press = true;
    send(1, Finger_phase::down, button_position);
    frames(40);
    EXPECT_NE(m_context->ActiveId, 0u);
    send(1, Finger_phase::up, button_position);
    frames(4);
    EXPECT_EQ(m_click_count, 0);
    expect_nothing_is_left();

    send(1, Finger_phase::down, button_position);
    send(1, Finger_phase::up,   button_position);
    frames(4);
    EXPECT_EQ(m_click_count, 1);
    expect_nothing_is_left();
}

TEST_F(Finger_mouse_test, mouse_click_within_one_frame_is_not_lost)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(button_position.x, button_position.y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frames(2);
    EXPECT_EQ(m_click_count, 1);
    EXPECT_EQ(io.MouseSource, ImGuiMouseSource_Mouse);
}

TEST_F(Finger_mouse_test, key_press_within_one_frame_is_not_lost)
{
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Delete, true);
    io.AddKeyEvent(ImGuiKey_Delete, false);
    frames(2);
    EXPECT_EQ(m_delete_count, 1);
}

// The reason why trickling is not on in every frame: a thumbstick sends both in each frame.
TEST_F(Finger_mouse_test, wheel_and_motion_in_each_frame_do_not_fall_behind)
{
    ImGuiIO& io = ImGui::GetIO();
    for (int i = 0; i < 30; ++i) {
        const float x = button_position.x + static_cast<float>(i);
        io.AddMousePosEvent(x, button_position.y);
        io.AddMouseWheelEvent(0.0f, 0.25f);
        frame();
        EXPECT_EQ(io.MousePos.x, x);
        EXPECT_EQ(m_context->InputEventsQueue.Size, 0);
    }
}

}
