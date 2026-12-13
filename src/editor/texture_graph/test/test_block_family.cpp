// The family the compressed bakes take from the scene's choice and the device (doc/editor/graph_texture.md "Bake format").

#include "texture_graph/block_family.hpp"

#include "scene/generated/graph_bake_block_family.hpp"

#include <gtest/gtest.h>

#include <optional>

namespace editor {

namespace {

constexpr Sampled_block_families c_both   {.bc = true,  .astc_4x4 = true};
constexpr Sampled_block_families c_bc     {.bc = true,  .astc_4x4 = false};
constexpr Sampled_block_families c_astc   {.bc = false, .astc_4x4 = true};
constexpr Sampled_block_families c_neither{.bc = false, .astc_4x4 = false};

void expect_row(
    const Graph_bake_block_family     choice,
    const std::optional<Block_family> both,
    const std::optional<Block_family> only_bc,
    const std::optional<Block_family> only_astc
)
{
    EXPECT_EQ(resolve_block_family(choice, c_both),    both);
    EXPECT_EQ(resolve_block_family(choice, c_bc),      only_bc);
    EXPECT_EQ(resolve_block_family(choice, c_astc),    only_astc);
    EXPECT_EQ(resolve_block_family(choice, c_neither), std::nullopt);
}

} // anonymous namespace

TEST(Block_family, automatic_is_bc_where_sampled)
{
    expect_row(Graph_bake_block_family::automatic, Block_family::bc, Block_family::bc, Block_family::astc_4x4);
}

TEST(Block_family, bc_falls_back_to_astc)
{
    expect_row(Graph_bake_block_family::bc, Block_family::bc, Block_family::bc, Block_family::astc_4x4);
}

TEST(Block_family, astc_falls_back_to_bc)
{
    expect_row(Graph_bake_block_family::astc_4x4, Block_family::astc_4x4, Block_family::bc, Block_family::astc_4x4);
}

} // namespace editor
