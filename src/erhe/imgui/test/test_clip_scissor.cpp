// The scissor in place of the clip distances of the ImGui vertex shader (doc/erhe/imgui.md "Clipping").
#include "erhe_imgui/clip_scissor.hpp"

#include "erhe_graphics/enums.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace {

using erhe::graphics::Surface_transform;
using erhe::imgui::Layout_size;
using erhe::imgui::Scissor_rectangle;
using erhe::imgui::get_clip_rotation;
using erhe::imgui::get_clip_scissor;
using erhe::imgui::get_frame_rectangle;

constexpr Layout_size layout_size{.width = 19, .height = 12};

constexpr std::array<Surface_transform, 4> all_transforms{
    Surface_transform::identity, Surface_transform::rotate_90, Surface_transform::rotate_180, Surface_transform::rotate_270
};

class Point
{
public:
    float x;
    float y;
};

// What the vertex shader and the viewport do with a point of the layout
auto get_framebuffer_point(const Point point, const Surface_transform transform) -> Point
{
    const Scissor_rectangle    frame    = get_frame_rectangle(layout_size, transform);
    const std::array<float, 4> rotation = get_clip_rotation(transform);
    const float x = ((2.0f * point.x) / static_cast<float>(layout_size.width)) - 1.0f;
    const float y = 1.0f - ((2.0f * point.y) / static_cast<float>(layout_size.height));
    const float turned_x = (rotation[0] * x) + (rotation[2] * y);
    const float turned_y = (rotation[1] * x) + (rotation[3] * y);
    return Point{
        .x = 0.5f * (1.0f + turned_x) * static_cast<float>(frame.width),
        .y = 0.5f * (1.0f - turned_y) * static_cast<float>(frame.height)
    };
}

auto contains(const Scissor_rectangle& rectangle, const Point point) -> bool
{
    return
        (point.x >= static_cast<float>(rectangle.x)) && (point.x < static_cast<float>(rectangle.x + rectangle.width)) &&
        (point.y >= static_cast<float>(rectangle.y)) && (point.y < static_cast<float>(rectangle.y + rectangle.height));
}

TEST(Clip_scissor, has_the_pixels_that_the_clip_distances_keep)
{
    for (const Surface_transform transform : all_transforms) {
        for (const std::array<float, 4>& clip : {
            std::array<float, 4>{ 3.0f, 2.0f,  8.0f, 11.0f},
            std::array<float, 4>{ 3.4f, 2.6f,  8.4f, 10.6f},
            std::array<float, 4>{-5.0f, 4.0f, 90.0f,  5.0f},
            std::array<float, 4>{ 0.0f, 0.0f, 19.0f, 12.0f}
        }) {
            const Scissor_rectangle scissor = get_clip_scissor(clip, layout_size, transform);
            for (int y = 0; y < layout_size.height; ++y) {
                for (int x = 0; x < layout_size.width; ++x) {
                    const Point center{.x = static_cast<float>(x) + 0.5f, .y = static_cast<float>(y) + 0.5f};
                    const bool is_kept = (center.x >= clip[0]) && (center.y >= clip[1]) && (center.x <= clip[2]) && (center.y <= clip[3]);
                    EXPECT_EQ(contains(scissor, get_framebuffer_point(center, transform)), is_kept)
                        << "transform " << static_cast<unsigned int>(transform) << " pixel " << x << ", " << y;
                }
            }
        }
    }
}

TEST(Clip_scissor, turns)
{
    constexpr std::array<float, 4> clip{3.0f, 2.0f, 8.0f, 11.0f};
    EXPECT_EQ(get_clip_scissor(clip, layout_size, Surface_transform::identity),   (Scissor_rectangle{.x =  3, .y =  2, .width = 5, .height = 9}));
    EXPECT_EQ(get_clip_scissor(clip, layout_size, Surface_transform::rotate_90),  (Scissor_rectangle{.x =  1, .y =  3, .width = 9, .height = 5}));
    EXPECT_EQ(get_clip_scissor(clip, layout_size, Surface_transform::rotate_180), (Scissor_rectangle{.x = 11, .y =  1, .width = 5, .height = 9}));
    EXPECT_EQ(get_clip_scissor(clip, layout_size, Surface_transform::rotate_270), (Scissor_rectangle{.x =  2, .y = 11, .width = 9, .height = 5}));
}

TEST(Clip_scissor, stays_in_the_frame)
{
    constexpr float maximum = std::numeric_limits<float>::max();
    for (const Surface_transform transform : all_transforms) {
        EXPECT_EQ(
            get_clip_scissor({-maximum, -maximum, maximum, maximum}, layout_size, transform),
            get_frame_rectangle(layout_size, transform)
        );
    }
}

TEST(Clip_scissor, is_empty_without_a_pixel)
{
    for (const Surface_transform transform : all_transforms) {
        for (const std::array<float, 4>& clip : {
            std::array<float, 4>{ 3.0f,  2.0f,  3.0f, 11.0f}, // no width
            std::array<float, 4>{ 8.0f,  2.0f,  3.0f, 11.0f}, // turned over
            std::array<float, 4>{ 3.6f,  2.0f,  4.4f, 11.0f}, // between two centers
            std::array<float, 4>{-9.0f,  2.0f, -1.0f, 11.0f}, // left of the frame
            std::array<float, 4>{ 3.0f, 12.0f,  8.0f, 20.0f}  // below the frame
        }) {
            EXPECT_TRUE(get_clip_scissor(clip, layout_size, transform).is_empty());
        }
    }
}

TEST(Clip_scissor, an_edge_on_a_center_belongs_to_the_pixel_after_it)
{
    EXPECT_EQ(
        get_clip_scissor({3.5f, 2.5f, 8.5f, 10.5f}, layout_size, Surface_transform::identity),
        (Scissor_rectangle{.x = 3, .y = 2, .width = 5, .height = 8})
    );
}

} // anonymous namespace
