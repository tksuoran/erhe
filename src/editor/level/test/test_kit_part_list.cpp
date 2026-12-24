#include "kit_mesh_bits.hpp"
#include "kit_shape_test_support.hpp"

#include "level/kit_blocks.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <thread>

namespace {

using namespace editor;
using namespace editor::kit_test;

using Bits = std::vector<uint32_t>;
using List = std::shared_ptr<const Kit_part_list>;

[[nodiscard]] auto build(const std::function<void(Kit_mesh_builder& builder)>& add) -> Bits
{
    Kit_mesh_builder builder;
    add(builder);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    return get_mesh_bits(mesh);
}

[[nodiscard]] auto run(const List& list) -> Bits
{
    return build([&list](Kit_mesh_builder& builder) { run_kit_part_list(*list, builder); });
}

[[nodiscard]] auto make_box(const glm::vec3& lo, const glm::vec3& hi, const Kit_frame& frame = {}, const uint32_t slot = 0, const Kit_box_map& map = {}) -> List
{
    return make_kit_part(std::make_shared<const Kit_box_part>(lo, hi, map, Kit_map_space::part), frame, slot);
}

[[nodiscard]] auto make_translation(const glm::vec3& offset) -> glm::mat4
{
    glm::mat4 matrix{1.0f};
    matrix[3] = glm::vec4{offset, 1.0f};
    return matrix;
}

[[nodiscard]] auto make_matrix(const Kit_frame& frame) -> glm::mat4
{
    return glm::mat4{glm::vec4{frame.x, 0.0f}, glm::vec4{frame.y, 0.0f}, glm::vec4{frame.z, 0.0f}, glm::vec4{frame.origin, 1.0f}};
}

const glm::vec3 lo{-0.3f, 0.1f, -0.7f};
const glm::vec3 hi{ 0.9f, 1.3f,  0.2f};
const Kit_frame turned = make_kit_frame_turned(glm::vec3{0.3f, 0.7f, -1.1f}, glm::normalize(glm::vec3{3.0f, 0.0f, 1.7f}));

// A block the list and its code do not know.
class Prism_part : public Kit_part_block
{
public:
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const override
    {
        static_cast<void>(add_prism(builder, frame, 12, 0.4f, 0.0f, 1.7f));
    }
};

} // anonymous namespace

TEST(Kit_part_list, a_box_writes_the_mesh_of_basic_block)
{
    const auto check = [](const Kit_parameter_values& values) {
        const float half_x = 0.5f * values.get_float("width");
        const float height = values.get_float("height");
        const float half_z = 0.5f * values.get_float("depth");
        const Bits  actual = run(make_box(glm::vec3{-half_x, 0.0f, -half_z}, glm::vec3{half_x, height, half_z}));
        EXPECT_EQ(actual, get_mesh_bits(*generate(values)));
    };
    Kit_parameter_values values = defaults(get_shape("basic.block"));
    check(values);
    for_each_corner(values, {"width", "height", "depth"}, check);
    ASSERT_TRUE(values.set_float("width",  1.37f));
    ASSERT_TRUE(values.set_float("height", 2.713f));
    ASSERT_TRUE(values.set_float("depth",  0.619f));
    check(values);
}

TEST(Kit_part_list, runs_in_order_with_slots_and_maps)
{
    const Kit_box_map along{.mode = Kit_box_map_mode::along, .axis = Kit_axis::y, .offset = {0.1f, 0.2f}, .quarter_turns = 1};
    const List        list = join_kit_parts(join_kit_parts(make_box(lo, hi, turned, 2, along), make_box(lo, hi, {}, 1)), make_kit_part(std::make_shared<const Prism_part>(), turned, 3));
    EXPECT_EQ(list->get_part_count(), 3u);
    EXPECT_EQ(run(list), build([&along](Kit_mesh_builder& builder) {
        builder.set_slot(2);
        builder.add_box(turned, lo, hi, along);
        builder.set_slot(1);
        builder.add_box(Kit_frame{}, lo, hi);
        builder.set_slot(3);
        static_cast<void>(add_prism(builder, turned, 12, 0.4f, 0.0f, 1.7f));
    }));
    Kit_mesh_builder builder;
    builder.set_slot(7);
    run_kit_part_list(*list, builder);
    EXPECT_EQ(builder.get_slot(), 7u);
}

TEST(Kit_part_list, a_translation_adds_to_the_origin)
{
    const glm::vec3 step{0.1f, 0.3f, -0.7f};
    const List      list = transform_kit_parts(make_box(lo, hi, turned), make_translation(step));
    EXPECT_EQ(run(list), build([&step](Kit_mesh_builder& builder) {
        Kit_frame frame = turned;
        frame.origin += step;
        builder.add_box(frame, lo, hi);
    }));
}

TEST(Kit_part_list, a_matrix_on_a_part_without_a_frame_is_its_frame)
{
    EXPECT_EQ(run(transform_kit_parts(make_box(lo, hi), make_matrix(turned))), run(make_box(lo, hi, turned)));
}

TEST(Kit_part_list, a_repeat_runs_the_whole_list_per_instance)
{
    const glm::vec3 step{0.0f, 0.3f, 0.1f};
    const List      list = repeat_kit_parts(join_kit_parts(make_box(lo, hi, {}, 1), make_box(lo, hi, turned, 2)), make_translation(step), 4);
    EXPECT_EQ(list->get_part_count(), 8u);
    EXPECT_EQ(run(list), build([&step](Kit_mesh_builder& builder) {
        for (int i = 0; i < 4; ++i) {
            const glm::dvec3 offset = static_cast<double>(i) * glm::dvec3{step};
            uint32_t         slot   = 1;
            for (Kit_frame frame : {Kit_frame{}, turned}) {
                frame.origin = glm::vec3{glm::dvec3{frame.origin} + offset};
                builder.set_slot(slot++);
                builder.add_box(frame, lo, hi);
            }
        }
    }));
}

TEST(Kit_part_list, a_texture_frame_moves_with_its_part)
{
    const Kit_box_map map{.texture_frame = Kit_texture_frame{.origin = glm::vec3{0.25f, 0.5f, 0.0f}}};
    const Kit_box_map moved{.texture_frame = Kit_texture_frame{.origin = glm::vec3{2.25f, 1.5f, 0.0f}}};
    EXPECT_EQ(
        run(transform_kit_parts(make_box(lo, hi, {}, 0, map), make_translation(glm::vec3{2.0f, 1.0f, 0.0f}))),
        run(make_box(lo, hi, Kit_frame{.origin = glm::vec3{2.0f, 1.0f, 0.0f}}, 0, moved))
    );
}

TEST(Kit_part_list, transforms_nest_outermost_last)
{
    const glm::mat4 turn  = make_matrix(turned);
    const glm::mat4 shift = make_translation(glm::vec3{1.0f, 2.0f, 3.0f});
    const List      list  = transform_kit_parts(repeat_kit_parts(transform_kit_parts(make_box(lo, hi), shift), turn, 3), shift);
    const glm::mat4 last  = shift * turn * turn * shift;
    GEO::Mesh        mesh{3, true};
    Kit_mesh_builder builder;
    run_kit_part_list(*list, builder);
    builder.write(mesh);
    ASSERT_EQ(mesh.vertices.nb(), 24u);
    const GEO::vec3f p        = erhe::geometry::get_pointf(mesh.vertices, 16);
    const glm::vec3  expected = glm::vec3{last * glm::vec4{lo, 1.0f}};
    EXPECT_NEAR(p.x, expected.x, 1.0e-5f);
    EXPECT_NEAR(p.y, expected.y, 1.0e-5f);
    EXPECT_NEAR(p.z, expected.z, 1.0e-5f);
}

TEST(Kit_part_list, the_part_count_does_not_wrap)
{
    List list = make_box(lo, hi);
    for (int i = 0; i < 100; ++i) {
        list = join_kit_parts(list, list);
    }
    EXPECT_EQ(list->get_part_count(), std::numeric_limits<std::size_t>::max());
    EXPECT_EQ(repeat_kit_parts(list, glm::mat4{1.0f}, 3)->get_part_count(), std::numeric_limits<std::size_t>::max());
}

TEST(Kit_part_list, transforms_that_mirror_or_flatten_are_told)
{
    EXPECT_TRUE(is_kit_part_transform(glm::mat4{1.0f}));
    EXPECT_TRUE(is_kit_part_transform(make_matrix(turned)));
    EXPECT_TRUE(is_kit_part_transform(make_matrix(make_kit_frame_leaning(glm::vec3{0.0f}, glm::vec2{0.5f, 2.0f}))));
    for (const float x : {-1.0f, 0.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        glm::mat4 matrix{1.0f};
        matrix[0].x = x;
        EXPECT_FALSE(is_kit_part_transform(matrix)) << x;
    }
}

TEST(Kit_part_list, a_refused_part_is_told_and_left_out)
{
    const List box  = make_box(lo, hi, {}, 4);
    const List list = repeat_kit_parts(join_kit_parts(box, join_kit_parts(make_refused_kit_part("first"), make_refused_kit_part("second"))), glm::mat4{1.0f}, 1);
    EXPECT_EQ(box->get_refusal(), nullptr);
    ASSERT_NE(list->get_refusal(), nullptr);
    EXPECT_EQ(*list->get_refusal(), "first");
    EXPECT_EQ(list->get_part_count(), 1u);
    EXPECT_EQ(list->get_slot_count(), 5u);
    EXPECT_EQ(run(list), run(box));
}

TEST(Kit_part_list, a_weld_is_of_its_own_parts)
{
    const List box    = make_box(lo, hi, {}, 4);
    const List pair   = join_kit_parts(box, box);
    const List welded = weld_kit_parts(pair, Kit_weld_edges::by_angle);
    EXPECT_EQ(welded->get_part_count(), 2u);
    EXPECT_EQ(welded->get_slot_count(), 5u);
    EXPECT_EQ(weld_kit_parts(join_kit_parts(box, make_refused_kit_part("why")), Kit_weld_edges::by_angle)->get_refusal() != nullptr, true);
    EXPECT_EQ(run(weld_kit_parts(box, Kit_weld_edges::by_angle)), run(box));
    const auto count_vertices = [](const List& list) {
        Kit_mesh_builder builder;
        run_kit_part_list(*list, builder);
        return builder.get_positions().size();
    };
    EXPECT_EQ(count_vertices(pair), 16u);
    EXPECT_EQ(count_vertices(welded), 8u);
    EXPECT_EQ(count_vertices(join_kit_parts(box, welded)), 16u); // the box outside keeps its points
    EXPECT_EQ(count_vertices(repeat_kit_parts(welded, make_matrix(turned), 2)), 16u);
}

TEST(Kit_part_list, two_threads_run_one_list)
{
    const List list     = repeat_kit_parts(join_kit_parts(make_box(lo, hi, turned), make_kit_part(std::make_shared<const Prism_part>(), turned, 1)), make_matrix(turned), 5);
    const Bits expected = run(list);
    std::array<int, 2>         difference_counts{};
    std::array<std::thread, 2> threads;
    for (std::size_t t = 0; t < threads.size(); ++t) {
        threads[t] = std::thread{[&, t]() {
            for (int i = 0; i < 200; ++i) {
                difference_counts[t] += (run(list) == expected) ? 0 : 1;
            }
        }};
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(difference_counts, (std::array<int, 2>{}));
}
