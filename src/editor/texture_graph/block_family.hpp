#pragma once

#include <optional>

enum class Graph_bake_block_family : unsigned int; // scene/generated/graph_bake_block_family.hpp

namespace editor {

enum class Block_family : unsigned int {
    bc = 0,
    astc_4x4
};

[[nodiscard]] auto c_str(Block_family family) -> const char*;

// The families whose every format of the bake policy a device samples with filtering.
class Sampled_block_families
{
public:
    bool bc      {false};
    bool astc_4x4{false};
};

// The family choice means on a device: the chosen one where it is sampled, else the other; automatic prefers BC.
[[nodiscard]] auto resolve_block_family(Graph_bake_block_family choice, const Sampled_block_families& sampled) -> std::optional<Block_family>;

} // namespace editor
