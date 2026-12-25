// Shadow_map_cache under extra shadow casters (doc/erhe/shadows.md "Extra
// shadow casters"): a pass is kept while the extra casters' serial stands,
// forgotten when it changes, and not kept after its extra casters answered
// pending. Deviceless: the cache is bookkeeping over the passes' keys.

#include "erhe_scene_renderer/shadow_renderer.hpp"

#include <gtest/gtest.h>

#include <glm/gtc/matrix_transform.hpp>

#include <vector>

namespace erhe::scene_renderer {

namespace {

class Stub_extra_casters : public IShadow_extra_casters
{
public:
    auto get_serial() const -> uint64_t override { return serial; }
    void get_world_bounds(std::vector<erhe::math::Aabb>&) const override {}
    auto draw(const Shadow_extra_caster_pass&) -> Shadow_extra_caster_result override { return Shadow_extra_caster_result::complete; }

    uint64_t serial{1};
};

constexpr std::size_t c_light_id   = 7;
constexpr std::size_t c_pass_index = 0;

} // anonymous namespace

// Friend of Shadow_map_cache: drives its frame steps as Shadow_renderer::draw() does.
class Shadow_map_cache_test : public ::testing::Test
{
protected:
    void begin_frame(const IShadow_extra_casters* extra_casters)
    {
        m_cache.begin_frame(
            Shadow_map_cache::Configuration{
                .extra_casters        = extra_casters,
                .extra_casters_serial = (extra_casters != nullptr) ? extra_casters->get_serial() : uint64_t{0}
            },
            std::span<const erhe::scene::Layer_id>{},
            Draw_list_content_changes{},
            shadow_caster_filter,
            Wind_parameters{}
        );
        ++m_frame_index;
    }

    [[nodiscard]] auto is_kept(const glm::mat4& clip_from_world, const Lod_column_change lod_change = Lod_column_change::none) const -> bool
    {
        return m_cache.is_kept(m_cache.m_passes_2d, c_pass_index, c_light_id, clip_from_world, Cull_view_tests{}, lod_change, m_frame_index);
    }

    void store(const glm::mat4& clip_from_world, const Shadow_extra_caster_result result, const Lod_column_change lod_change = Lod_column_change::none)
    {
        m_cache.store(
            m_cache.m_passes_2d, c_pass_index, c_light_id, clip_from_world, Cull_view_tests{}, lod_change, m_frame_index,
            Shadow_map_cache::Pass_wind::rest,
            (result == Shadow_extra_caster_result::pending) ? Shadow_map_cache::Pass_extra_casters::pending : Shadow_map_cache::Pass_extra_casters::complete
        );
    }

    Shadow_map_cache m_cache;
    uint64_t         m_frame_index{0};
};

TEST_F(Shadow_map_cache_test, extra_casters_pass_kept_while_serial_stands)
{
    Stub_extra_casters extra_casters{};
    const glm::mat4 matrix{1.0f};
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix));
    store(matrix, Shadow_extra_caster_result::complete);
    for (int frame = 0; frame < 3; ++frame) {
        begin_frame(&extra_casters);
        EXPECT_TRUE(is_kept(matrix)) << "frame " << frame;
    }
}

TEST_F(Shadow_map_cache_test, extra_casters_serial_change_forgets_pass)
{
    Stub_extra_casters extra_casters{};
    const glm::mat4 matrix{1.0f};
    begin_frame(&extra_casters);
    store(matrix, Shadow_extra_caster_result::complete);
    extra_casters.serial = 2;
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix));
    store(matrix, Shadow_extra_caster_result::complete);
    begin_frame(&extra_casters);
    EXPECT_TRUE(is_kept(matrix));
}

TEST_F(Shadow_map_cache_test, extra_casters_added_or_removed_forgets_pass)
{
    // The same serial from another (or no) caster set is another configuration.
    Stub_extra_casters extra_casters{};
    const glm::mat4 matrix{1.0f};
    begin_frame(nullptr);
    store(matrix, Shadow_extra_caster_result::complete);
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix));
    store(matrix, Shadow_extra_caster_result::complete);
    begin_frame(nullptr);
    EXPECT_FALSE(is_kept(matrix));
}

TEST_F(Shadow_map_cache_test, extra_casters_pending_pass_is_drawn_again)
{
    Stub_extra_casters extra_casters{};
    const glm::mat4 matrix{1.0f};
    begin_frame(&extra_casters);
    store(matrix, Shadow_extra_caster_result::pending);
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix));
    store(matrix, Shadow_extra_caster_result::complete);
    begin_frame(&extra_casters);
    EXPECT_TRUE(is_kept(matrix));
}

TEST_F(Shadow_map_cache_test, selected_levels_are_kept_from_the_frame_right_before_only)
{
    const glm::mat4 matrix{1.0f};
    begin_frame(nullptr);
    store(matrix, Shadow_extra_caster_result::complete, Lod_column_change::unchanged);
    begin_frame(nullptr);
    EXPECT_TRUE (is_kept(matrix, Lod_column_change::unchanged));
    EXPECT_FALSE(is_kept(matrix, Lod_column_change::changed));
    EXPECT_FALSE(is_kept(matrix, Lod_column_change::none));
    // The levels of the frame between, in which nothing asked, are not known.
    begin_frame(nullptr);
    EXPECT_FALSE(is_kept(matrix, Lod_column_change::unchanged));
}

TEST_F(Shadow_map_cache_test, template_levels_are_not_kept_for_a_view_with_selected_ones)
{
    const glm::mat4 matrix{1.0f};
    begin_frame(nullptr);
    store(matrix, Shadow_extra_caster_result::complete);
    begin_frame(nullptr);
    EXPECT_FALSE(is_kept(matrix, Lod_column_change::unchanged));
    EXPECT_TRUE (is_kept(matrix));
}

TEST_F(Shadow_map_cache_test, extra_casters_pending_replaces_older_complete_pass)
{
    // A pending store over a pass drawn under another matrix: returning to that
    // matrix must not keep the older contents.
    Stub_extra_casters extra_casters{};
    const glm::mat4 matrix_a{1.0f};
    const glm::mat4 matrix_b = glm::translate(glm::mat4{1.0f}, glm::vec3{1.0f, 0.0f, 0.0f});
    begin_frame(&extra_casters);
    store(matrix_a, Shadow_extra_caster_result::complete);
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix_b));
    store(matrix_b, Shadow_extra_caster_result::pending);
    begin_frame(&extra_casters);
    EXPECT_FALSE(is_kept(matrix_a));
    EXPECT_FALSE(is_kept(matrix_b));
}

} // namespace erhe::scene_renderer
