// Text_renderer layout (doc/erhe/renderer.md, doc/erhe/ui.md): an outline moves no glyph,
// and a line is as wide as measure() says.

#include "gpu_test_fixture.hpp"

#include "erhe_renderer/text_renderer.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_math/viewport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace erhe::renderer::test {

using erhe::graphics::test::Gpu_test;

namespace {

constexpr int   c_width  = 1600;
constexpr int   c_height = 128;
constexpr float c_text_x = 32.0f;

constexpr std::array<int, 5> c_font_sizes{14, 18, 21, 28, 42};

// Every glyph shape class of the font atlas, so some are packed rotated.
constexpr std::array<std::string_view, 4> c_lines{
    "Initializing erhe editor...",
    "Prewarming shader variants",
    "0123456789 <>[]{}|_gjpqy@#",
    "The quick brown fox jumps"
};

} // anonymous namespace

class Text_renderer_gpu_test : public Gpu_test
{
protected:
    class Image
    {
    public:
        std::vector<uint8_t> red;      // c_width x c_height
        float                measured; // the width measure() gives
    };

    // White text on black.
    [[nodiscard]] auto render_text(const std::string_view text, const int font_size, const float outline_ratio) -> Image
    {
        std::unique_ptr<Text_renderer> text_renderer;
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                text_renderer = std::make_unique<Text_renderer>(device(), command_buffer, true, font_size, 1, outline_ratio);
            }
        );

        const std::shared_ptr<erhe::graphics::Texture> color_target = make_color_target(c_width, c_height);
        erhe::graphics::Render_pass_descriptor descriptor{};
        descriptor.color_attachments[0].texture       = color_target.get();
        descriptor.color_attachments[0].clear_value   = std::array<double, 4>{0.0, 0.0, 0.0, 1.0};
        descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
        descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
        descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.render_target_width  = c_width;
        descriptor.render_target_height = c_height;
        descriptor.debug_label = erhe::utility::Debug_label{"text"};

        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                text_renderer->print(glm::vec3{c_text_x, 64.0f, 0.0f}, 0xffffffffu, text);
                erhe::graphics::Render_pass            render_pass{device(), descriptor};
                erhe::graphics::Render_command_encoder encoder = device().make_render_command_encoder(command_buffer);
                {
                    const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
                    const erhe::math::Viewport               viewport{0, 0, c_width, c_height};
                    encoder.set_viewport_rect(0, 0, c_width, c_height);
                    encoder.set_scissor_rect (0, 0, c_width, c_height);
                    text_renderer->render(encoder, render_pass, viewport, false, 0, 1.0f);
                }
                text_renderer->release_frames();
            }
        );

        const std::vector<uint8_t> rgba = read_texture_rgba8(*color_target);
        Image image{};
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            image.red.push_back(rgba[i]);
        }
        image.measured = text_renderer->measure(text).size().x;
        return image;
    }
};

TEST_F(Text_renderer_gpu_test, outline_moves_no_glyph)
{
    for (const int font_size : c_font_sizes) {
        for (const std::string_view text : c_lines) {
            const Image plain    = render_text(text, font_size, 0.0f);
            const Image outlined = render_text(text, font_size, 1.0f / 14.0f);
            ASSERT_EQ(plain.red.size(), outlined.red.size());
            EXPECT_EQ(plain.measured, outlined.measured);
            // Full coverage is the same texel value in both; partial coverage is not.
            int solid   = 0;
            int differs = 0;
            for (std::size_t i = 0; i < plain.red.size(); ++i) {
                const bool plain_solid    = (plain.red[i]    == 255);
                const bool outlined_solid = (outlined.red[i] == 255);
                solid   += plain_solid ? 1 : 0;
                differs += (plain_solid != outlined_solid) ? 1 : 0;
            }
            EXPECT_GT(solid, 0)    << font_size << " '" << text << "'";
            EXPECT_EQ(differs, 0)  << font_size << " '" << text << "'";
        }
    }
}

TEST_F(Text_renderer_gpu_test, width_is_the_measured_width)
{
    for (const int font_size : c_font_sizes) {
        for (const std::string_view text : c_lines) {
            const Image image = render_text(text, font_size, 0.0f);
            int first = c_width;
            int last  = -1;
            for (int y = 0; y < c_height; ++y) {
                for (int x = 0; x < c_width; ++x) {
                    if (image.red[static_cast<std::size_t>((y * c_width) + x)] > 0) {
                        first = std::min(first, x);
                        last  = std::max(last, x);
                    }
                }
            }
            // Half a pixel of rounding and one transparent edge column at each end.
            EXPECT_NEAR(static_cast<float>(last + 1 - first), image.measured, 3.0f) << font_size << " '" << text << "'";
        }
    }
}

} // namespace erhe::renderer::test
