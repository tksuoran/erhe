#pragma once

#include <cstdint>

namespace editor {

enum class Preview_visibility : unsigned int
{
    visible,
    off_screen
};

inline constexpr int   preview_min_texture_size       {64};
inline constexpr int   preview_undrawn_texture_size   {128}; // of a node no window has drawn yet
inline constexpr int   preview_max_texture_size       {2048};
inline constexpr int   preview_off_screen_size_limit  {256};
inline constexpr float preview_shrink_ratio           {0.4f};
inline constexpr float preview_visibility_margin_ratio{0.25f};

// A screen rectangle in framebuffer pixels.
class Preview_screen_rect
{
public:
    float min_x{0.0f};
    float min_y{0.0f};
    float max_x{0.0f};
    float max_y{0.0f};
};

// The box is visible when it touches the clip rectangle grown on each side by 25 % of the box size.
[[nodiscard]] auto get_preview_visibility(const Preview_screen_rect& box, const Preview_screen_rect& clip) -> Preview_visibility;

// current_size 0 means no texture yet. The result is a power of two from 64 to min(2048, max_size).
[[nodiscard]] auto choose_preview_texture_size(int current_size, float display_size, Preview_visibility visibility, int max_size) -> int;

// One draw of a node preview.
class Preview_draw
{
public:
    float              display_size{0.0f}; // framebuffer pixels
    float              canvas_size {0.0f}; // the same at zoom 1
    Preview_visibility visibility  {Preview_visibility::visible};
};

// What the texture of a preview has to fit: the draw of a frame with the largest visible box, whatever the order of
// the draws. Read it outside the ImGui phase, where the draws of a frame are complete.
class Preview_draw_state
{
public:
    // frame_number is Time::get_frame_number(), which all ImGui hosts share, unlike ImGui::GetFrameCount().
    void note_draw(std::uint64_t frame_number, const Preview_draw& draw, int max_texture_size);
    // No window shows the node any more: off screen until the next draw.
    void note_hidden();

    // current_size 0 means no texture yet.
    [[nodiscard]] auto choose_texture_size(int current_size) const -> int;
    [[nodiscard]] auto get_draw           () const -> const Preview_draw&; // sizes 0 before the first draw

private:
    Preview_draw  m_draw;
    std::uint64_t m_frame_number    {0};
    int           m_max_texture_size{preview_max_texture_size};
    bool          m_is_drawn        {false}; // ever
};

} // namespace editor
