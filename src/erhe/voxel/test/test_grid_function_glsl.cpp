// Grid_function::emit_glsl() (doc/erhe/voxel.md "Grid function"; D11, D14 of
// doc/plans/geometry_graph/nanovdb_preview.md).

#include "sdf_test_nodes.hpp"

#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>

namespace erhe::voxel::test {

namespace {

[[nodiscard]] auto make_sphere_grid(const float voxel_size, const float radius) -> std::shared_ptr<const Grid>
{
    return std::make_shared<const Grid>(Grid::make_sphere(Grid_create_info{.voxel_size = voxel_size}, glm::vec3{0.0f}, radius));
}

[[nodiscard]] auto emit(const erhe::sdf::Sdf_function& function) -> erhe::sdf::Sdf_glsl_program
{
    erhe::sdf::Sdf_glsl_emitter emitter;
    return emitter.emit(function);
}

// The tree shape of the source hash checks: smooth union of the leaf with a box, translated.
[[nodiscard]] auto make_tree(const Sdf_function_ptr& leaf) -> Sdf_function_ptr
{
    const Sdf_function_ptr box = make_sdf_node("sdf3d_box", {}, {});
    const Sdf_function_ptr smooth = make_sdf_node("sdf3d_smoothboolean", {leaf, box}, {});
    return make_sdf_node("sdf3d_translate", {smooth}, {{"x", sdf_float(0.1f)}});
}

} // anonymous namespace

TEST(Sdf_grid_function, emit_glsl_leaf_is_supported)
{
    const Grid_function function{make_sphere_grid(0.05f, 0.5f)};
    const erhe::sdf::Sdf_glsl_program program = emit(function);
    EXPECT_TRUE(program.unsupported.empty()) << program.unsupported;
    EXPECT_FALSE(program.over_capacity);
    EXPECT_FALSE(program.over_buffer_capacity);
    EXPECT_NE(program.source.find("#define ERHE_PNANOVDB_VALUE_TYPE 0\n"), std::string::npos) << program.source;
    EXPECT_NE(program.source.find("#include \"erhe_pnanovdb.glsl\""), std::string::npos) << program.source;
    EXPECT_NE(program.source.find("erhe_pnanovdb_sample("), std::string::npos) << program.source;
    ASSERT_EQ(program.buffer_entries.size(), 1u);
    EXPECT_EQ(program.buffer_entries[0].word_offset, 0u);
    EXPECT_EQ(program.buffer_entries[0].data->words, function.get_grid()->to_nanovdb(Nanovdb_value_type::float32));
    EXPECT_EQ(program.buffer_word_count, program.buffer_entries[0].data->words.size());
    EXPECT_NE(program.buffer_key, 0u);
    EXPECT_EQ(function.get_value_type(), Nanovdb_value_type::float32);
}

TEST(Sdf_grid_function, emit_glsl_hash_independent_of_grid_contents)
{
    const std::shared_ptr<const Grid_function> leaf_a = std::make_shared<const Grid_function>(make_sphere_grid(0.05f, 0.5f));
    const std::shared_ptr<const Grid_function> leaf_b = std::make_shared<const Grid_function>(make_sphere_grid(0.02f, 0.3f));
    const erhe::sdf::Sdf_glsl_program program_a = emit(*make_tree(leaf_a));
    const erhe::sdf::Sdf_glsl_program program_b = emit(*make_tree(leaf_b));
    EXPECT_EQ(program_a.source, program_b.source);
    EXPECT_EQ(program_a.source_hash, program_b.source_hash);
    EXPECT_NE(program_a.parameter_slots, program_b.parameter_slots); // the inverse voxel size
    EXPECT_NE(program_a.buffer_key, program_b.buffer_key);
    EXPECT_NE(program_a.buffer_word_count, program_b.buffer_word_count);
}

TEST(Sdf_grid_function, emit_glsl_shared_grid_is_one_entry)
{
    const std::shared_ptr<const Grid> grid  = make_sphere_grid(0.05f, 0.5f);
    const std::shared_ptr<const Grid> other = make_sphere_grid(0.03f, 0.4f);
    const Sdf_function_ptr leaf_a = std::make_shared<const Grid_function>(grid);
    const Sdf_function_ptr leaf_b = std::make_shared<const Grid_function>(grid); // another function of the same grid
    const Sdf_function_ptr leaf_c = std::make_shared<const Grid_function>(other);

    // The same function twice, and two functions of one grid: one entry, converted once.
    const erhe::sdf::Sdf_glsl_program same_function = emit(*make_sdf_node("sdf3d_boolean", {leaf_a, leaf_a}, {}));
    ASSERT_EQ(same_function.buffer_entries.size(), 1u);
    const erhe::sdf::Sdf_glsl_program same_grid = emit(
        *make_sdf_node("sdf3d_boolean", {leaf_a, make_sdf_node("sdf3d_translate", {leaf_b}, {{"y", sdf_float(0.2f)}})}, {})
    );
    ASSERT_EQ(same_grid.buffer_entries.size(), 1u);
    EXPECT_EQ(same_grid.buffer_entries[0].data, same_function.buffer_entries[0].data);
    EXPECT_EQ(same_grid.buffer_key, same_function.buffer_key);

    // Two grids: two entries, the second at a multiple of 8 words.
    const erhe::sdf::Sdf_glsl_program two_grids = emit(*make_sdf_node("sdf3d_boolean", {leaf_a, leaf_c}, {}));
    ASSERT_EQ(two_grids.buffer_entries.size(), 2u);
    EXPECT_EQ(two_grids.buffer_entries[0].data, same_function.buffer_entries[0].data);
    EXPECT_NE(two_grids.buffer_entries[1].data, two_grids.buffer_entries[0].data);
    EXPECT_EQ(two_grids.buffer_entries[1].word_offset % erhe::sdf::sdf_glsl_buffer_entry_alignment_words, 0u);
    EXPECT_GE(two_grids.buffer_entries[1].word_offset, two_grids.buffer_entries[0].data->words.size());
    EXPECT_NE(two_grids.buffer_key, same_function.buffer_key);
    // One include for both leaves.
    const std::string include = "#include \"erhe_pnanovdb.glsl\"";
    const std::size_t first = two_grids.source.find(include);
    ASSERT_NE(first, std::string::npos);
    EXPECT_EQ(two_grids.source.find(include, first + 1), std::string::npos);
}

TEST(Sdf_grid_function, emit_glsl_value_type_enters_hash)
{
    const std::shared_ptr<const Grid> grid = make_sphere_grid(0.05f, 0.5f);
    const Grid_function float32{grid, Nanovdb_value_type::float32};
    const Grid_function half16 {grid, Nanovdb_value_type::half16};
    const erhe::sdf::Sdf_glsl_program program_float32 = emit(float32);
    const erhe::sdf::Sdf_glsl_program program_half16  = emit(half16);
    EXPECT_NE(program_float32.source_hash, program_half16.source_hash);
    EXPECT_NE(program_half16.source.find("#define ERHE_PNANOVDB_VALUE_TYPE 1\n"), std::string::npos) << program_half16.source;
    ASSERT_EQ(program_float32.buffer_entries.size(), 1u);
    ASSERT_EQ(program_half16.buffer_entries.size(), 1u);
    EXPECT_NE(program_float32.buffer_entries[0].data, program_half16.buffer_entries[0].data);
    EXPECT_NE(program_float32.buffer_key, program_half16.buffer_key);
}

TEST(Sdf_grid_function, emit_glsl_mixed_value_types_are_unsupported)
{
    const std::shared_ptr<const Grid> grid = make_sphere_grid(0.05f, 0.5f);
    const Sdf_function_ptr float32 = std::make_shared<const Grid_function>(grid, Nanovdb_value_type::float32);
    const Sdf_function_ptr half16  = std::make_shared<const Grid_function>(grid, Nanovdb_value_type::half16);
    const Sdf_function_ptr other   = std::make_shared<const Grid_function>(make_sphere_grid(0.03f, 0.4f), Nanovdb_value_type::float32);

    const erhe::sdf::Sdf_glsl_program mixed = emit(*make_sdf_node("sdf3d_boolean", {float32, half16}, {}));
    EXPECT_EQ(mixed.unsupported, "grids of different NanoVDB value types");
    EXPECT_EQ(mixed.source.find("#define ERHE_PNANOVDB_VALUE_TYPE 1"), std::string::npos) << mixed.source;
    EXPECT_EQ(mixed.source.find("#error"), std::string::npos) << mixed.source;
    EXPECT_EQ(mixed.buffer_entries.size(), 1u);

    // One value type in several grids stays supported.
    const erhe::sdf::Sdf_glsl_program same = emit(*make_sdf_node("sdf3d_boolean", {float32, other}, {}));
    EXPECT_TRUE(same.unsupported.empty()) << same.unsupported;
}

TEST(Sdf_grid_function, emit_glsl_converts_again_after_release)
{
    const std::shared_ptr<const Grid> grid = make_sphere_grid(0.05f, 0.5f);
    std::uint64_t first_id = 0;
    {
        const Grid_function function{grid};
        first_id = emit(function).buffer_entries.at(0).data->id;
    }
    // The first function and its program are gone, so nothing holds the converted words.
    const Grid_function function{grid};
    const erhe::sdf::Sdf_glsl_program program = emit(function);
    ASSERT_EQ(program.buffer_entries.size(), 1u);
    EXPECT_NE(program.buffer_entries[0].data->id, first_id);
    EXPECT_EQ(emit(function).buffer_entries.at(0).data, program.buffer_entries[0].data);
}

} // namespace erhe::voxel::test
