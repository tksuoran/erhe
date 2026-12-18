#include "map_projection.hpp"
#include "pixel_lookup.hpp"
#include "tile_shape.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace hextiles::test {

namespace {

// res/hextiles/mask.png
constexpr std::array<std::string_view, Tile_shape::height> c_hex_rows{
    "...########...",
    "..##########..",
    "..##########..",
    ".############.",
    ".############.",
    "##############",
    "##############",
    ".############.",
    ".############.",
    "..##########..",
    "..##########..",
    "...########..."
};

constexpr std::array<float, 8>     c_zooms  {1.0f, 1.1f, 1.37f, 2.0f, 3.0f, 4.83f, 5.0f, 23.7f};
constexpr std::array<glm::vec2, 4> c_offsets{glm::vec2{0.0f, 0.0f}, glm::vec2{7.0f, 3.0f}, glm::vec2{3.3f, 7.6f}, glm::vec2{-123.4f, 567.8f}};

[[nodiscard]] auto is_in_hex(const int x, const int y) -> bool
{
    return c_hex_rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '#';
}

[[nodiscard]] auto make_pixel_lookup() -> Pixel_lookup
{
    Tile_mask mask;
    for (int y = 0; y < Tile_shape::height; ++y) {
        for (int x = 0; x < Tile_shape::full_width; ++x) {
            mask.set(static_cast<std::size_t>(x + (y * Tile_shape::full_width)), is_in_hex(x, y));
        }
    }
    return Pixel_lookup{mask};
}

[[nodiscard]] auto make_projection(const float zoom, const glm::vec2 offset) -> Map_projection
{
    Map_projection projection;
    projection.set_window_size(glm::ivec2{801, 603});
    projection.set_zoom(zoom);
    projection.scroll_to(Tile_coordinate{11, 20});
    projection.scroll(offset);
    return projection;
}

template <typename F>
void for_each_projection(const F& f)
{
    for (const float zoom : c_zooms) {
        for (const glm::vec2 offset : c_offsets) {
            SCOPED_TRACE(testing::Message{} << "zoom " << zoom << " offset " << offset.x << ", " << offset.y);
            f(make_projection(zoom, offset));
        }
    }
}

// The length of the part of a pixel in a texel, measured in pixels
[[nodiscard]] auto get_overlap(const double pixel_center, const double zoom, const int texel) -> double
{
    const double begin = std::max(pixel_center - (0.5 / zoom), static_cast<double>(texel));
    const double end   = std::min(pixel_center + (0.5 / zoom), static_cast<double>(texel + 1));
    return std::max(end - begin, 0.0) * zoom;
}

} // anonymous namespace

TEST(Map_projection, window_to_texel_and_back)
{
    for_each_projection(
        [](const Map_projection& projection) -> void {
            for (const glm::vec2 position : {glm::vec2{0.0f, 0.0f}, glm::vec2{400.5f, 301.5f}, glm::vec2{801.0f, 603.0f}, glm::vec2{-40.0f, 700.25f}}) {
                const glm::vec2 back = projection.texel_to_window(projection.window_to_texel(position));
                EXPECT_NEAR(back.x, position.x, 1.0e-3f);
                EXPECT_NEAR(back.y, position.y, 1.0e-3f);
            }
        }
    );
}

TEST(Map_projection, every_pixel_center_in_a_hex_finds_the_hex)
{
    const Pixel_lookup pixel_lookup = make_pixel_lookup();
    for_each_projection(
        [&pixel_lookup](const Map_projection& projection) -> void {
            int pixel_count = 0;
            for (const Tile_coordinate tile : {Tile_coordinate{0, 0}, Tile_coordinate{1, 1}, Tile_coordinate{-1, 0}, Tile_coordinate{2, -1}}) {
                const glm::vec2  corner = projection.texel_to_window(glm::vec2{Map_projection::get_tile_corner(tile)});
                const glm::ivec2 first{glm::floor(corner)};
                const int        size = static_cast<int>(std::ceil(projection.get_zoom() * Tile_shape::full_width)) + 1;
                for (int y = first.y; y < first.y + size; ++y) {
                    for (int x = first.x; x < first.x + size; ++x) {
                        const glm::vec2 texel = glm::floor(((glm::vec2{x, y} + 0.5f) - corner) / projection.get_zoom());
                        const bool is_in_image =
                            (texel.x >= 0.0f) && (texel.x < Tile_shape::full_width) &&
                            (texel.y >= 0.0f) && (texel.y < Tile_shape::height);
                        // Within float error of a boundary both texels are right
                        const glm::vec2 place    = ((glm::vec2{x, y} + 0.5f) - corner) / projection.get_zoom();
                        const glm::vec2 distance = glm::abs(place - glm::round(place));
                        if (!is_in_image || (std::min(distance.x, distance.y) < 1.0e-3f)) {
                            continue;
                        }
                        ++pixel_count;
                        const bool is_found =
                            projection.pixel_to_tile(pixel_lookup, Pixel_coordinate{x, y}) == (projection.get_center_tile() + tile);
                        EXPECT_EQ(is_found, is_in_hex(static_cast<int>(texel.x), static_cast<int>(texel.y))) << x << ", " << y;
                    }
                }
            }
            EXPECT_GT(pixel_count, 400);
        }
    );
}

TEST(Map_projection, zoom_keeps_the_texel_at_the_position)
{
    for (const glm::vec2 position : {glm::vec2{0.0f, 0.0f}, glm::vec2{123.0f, 456.0f}, glm::vec2{801.0f, 603.0f}}) {
        Map_projection projection = make_projection(1.37f, glm::vec2{3.3f, 7.6f});
        for (int step = 0; step < 30; ++step) {
            const Tile_coordinate center_before = projection.get_center_tile();
            const glm::vec2       texel_before  = projection.window_to_texel(position);
            projection.zoom_at((step < 18) ? 1.1f : 0.9f, position);
            const Tile_coordinate moved = projection.get_center_tile() - center_before;
            const glm::vec2       texel = projection.window_to_texel(position) + glm::vec2{moved.x * Tile_shape::interleave_width, moved.y * Tile_shape::height};
            EXPECT_NEAR(texel.x, texel_before.x, 2.0e-3f);
            EXPECT_NEAR(texel.y, texel_before.y, 2.0e-3f);
            EXPECT_TRUE(projection.get_center_tile().is_even());
        }
    }
}

TEST(Map_projection, zoom_is_at_least_one)
{
    Map_projection projection = make_projection(1.05f, glm::vec2{0.0f, 0.0f});
    projection.zoom_at(0.5f, glm::vec2{10.0f, 20.0f});
    EXPECT_EQ(projection.get_zoom(), 1.0f);
    projection.set_zoom(0.25f);
    EXPECT_EQ(projection.get_zoom(), 1.0f);
}

TEST(Map_projection, view_has_every_texel_and_fits_the_texture)
{
    for_each_projection(
        [](const Map_projection& projection) -> void {
            const Texel_rectangle texels = projection.get_texels_in_view();
            const glm::vec2       first  = projection.texel_to_window(glm::vec2{texels.position});
            const glm::vec2       end    = projection.texel_to_window(glm::vec2{texels.position + texels.size});
            EXPECT_LE(first.x, 1.0e-3f - projection.get_zoom());
            EXPECT_LE(first.y, 1.0e-3f - projection.get_zoom());
            EXPECT_GE(end.x, 801.0f + projection.get_zoom() - 1.0e-3f);
            EXPECT_GE(end.y, 603.0f + projection.get_zoom() - 1.0e-3f);
            EXPECT_LE(texels.size.x, 801 + Map_projection::max_extra_texels);
            EXPECT_LE(texels.size.y, 603 + Map_projection::max_extra_texels);

            // The tiles in view are exactly those with a texel there, in both kinds of columns
            const Tile_range tiles     = projection.get_tiles_in_view();
            const glm::ivec2 tile_size {Tile_shape::full_width, Tile_shape::height};
            for (int x = tiles.first.x - 2; x <= tiles.last.x + 2; ++x) {
                for (int y = tiles.first.y - 2; y <= tiles.last.y + 2; ++y) {
                    const glm::ivec2 corner  = Map_projection::get_tile_corner(Tile_coordinate{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)});
                    const glm::ivec2 far_end = corner + tile_size;
                    const bool is_in_view =
                        (far_end.x > texels.position.x) && (corner.x < texels.position.x + texels.size.x) &&
                        (far_end.y > texels.position.y) && (corner.y < texels.position.y + texels.size.y);
                    const bool is_in_range = (x >= tiles.first.x) && (x <= tiles.last.x) && (y >= tiles.first.y) && (y <= tiles.last.y);
                    EXPECT_TRUE(!is_in_view || is_in_range) << x << ", " << y;
                }
            }
        }
    );
}

TEST(Texel_sample, is_the_average_of_the_texels_under_the_pixel)
{
    for_each_projection(
        [](const Map_projection& projection) -> void {
            const float zoom = projection.get_zoom();
            for (int pixel = 0; pixel < 801; ++pixel) {
                const float        texel  = projection.window_to_texel(glm::vec2{static_cast<float>(pixel) + 0.5f, 0.0f}).x;
                const Texel_sample sample = get_texel_sample(texel, zoom);
                EXPECT_GE(sample.second_weight, 0.0f);
                EXPECT_LE(sample.second_weight, 1.0f);
                EXPECT_NEAR(1.0 - sample.second_weight, get_overlap(texel, zoom, sample.first_texel),     2.0e-3);
                EXPECT_NEAR(sample.second_weight,       get_overlap(texel, zoom, sample.first_texel + 1), 2.0e-3);

                // What a bilinear sample at the coordinate does
                const float from_center = sample.coordinate - (static_cast<float>(sample.first_texel) + 0.5f);
                EXPECT_NEAR(from_center, sample.second_weight, 1.0e-4f);
            }
        }
    );
}

TEST(Texel_sample, whole_zoom_has_one_texel)
{
    for (const float zoom : {1.0f, 2.0f, 3.0f, 5.0f, 8.0f, 21.0f}) {
        const Map_projection projection = make_projection(zoom, glm::vec2{7.0f, 3.0f});
        for (int pixel = 0; pixel < 801; ++pixel) {
            const float        texel  = projection.window_to_texel(glm::vec2{static_cast<float>(pixel) + 0.5f, 0.0f}).x;
            const Texel_sample sample = get_texel_sample(texel, zoom);
            const bool         is_second = sample.second_weight > 0.5f;
            EXPECT_NEAR(sample.second_weight, is_second ? 1.0f : 0.0f, 1.0f / 1024.0f); // a sampler has steps of 1/256
            EXPECT_EQ(sample.first_texel + (is_second ? 1 : 0), static_cast<int>(std::floor(texel)));
        }
    }
}

TEST(Texel_sample, coverage_is_the_share_inside_the_image)
{
    constexpr int size = Tile_shape::full_width;
    for (const float zoom : c_zooms) {
        for (float texel = -2.0f; texel < size + 2.0f; texel += 0.0371f) {
            double inside = 0.0;
            for (int i = 0; i < size; ++i) {
                inside += get_overlap(texel, zoom, i);
            }
            EXPECT_NEAR(get_texel_coverage(texel, zoom, static_cast<float>(size)), inside, 1.0e-4) << zoom << " " << texel;
        }
    }
}

} // namespace hextiles::test
