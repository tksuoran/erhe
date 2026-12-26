// The fingers that ImGui takes (doc/erhe/imgui.md "Fingers") and presses within one frame, in an
// ImGui context without a renderer.
#include "erhe_imgui/finger_mouse.hpp"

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
        , m_finger_mouse{*m_context}
    {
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
        ImGui::DestroyContext(m_context);
    }

    void frame()
    {
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        erhe::imgui::update_input_trickling(*m_context);
        m_finger_mouse.update();
        ImGui::NewFrame();

        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
        ImGui::SetNextWindowPos (ImVec2{0.0f, 0.0f});
        ImGui::SetNextWindowSize(ImVec2{200.0f, 300.0f});
        ImGui::Begin("Panel", nullptr, flags);
        ImGui::SetCursorPos(ImVec2{20.0f, 20.0f});
        m_click_count += ImGui::Button("Button", ImVec2{100.0f, 40.0f}) ? 1 : 0;
        m_is_hovered   = ImGui::IsItemHovered();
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
        ImGui::Render();
    }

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

    ImGuiContext*          m_context;
    Finger_mouse           m_finger_mouse;
    std::array<ImGuiID, 1> m_map_window_ids{};
    int                    m_click_count {0};
    int                    m_delete_count{0};
    float                  m_slider_value{0.0f};
    bool                   m_is_hovered  {false};
    bool                   m_open_popup  {false};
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
