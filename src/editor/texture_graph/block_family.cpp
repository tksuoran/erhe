#include "texture_graph/block_family.hpp"

#include "scene/generated/graph_bake_block_family.hpp"

namespace editor {

auto c_str(const Block_family family) -> const char*
{
    switch (family) {
        case Block_family::bc:       return "bc";
        case Block_family::astc_4x4: return "astc_4x4";
        default:                     return "?";
    }
}

auto resolve_block_family(const Graph_bake_block_family choice, const Sampled_block_families& sampled) -> std::optional<Block_family>
{
    if (sampled.astc_4x4 && ((choice == Graph_bake_block_family::astc_4x4) || !sampled.bc)) {
        return Block_family::astc_4x4;
    }
    return sampled.bc ? std::optional<Block_family>{Block_family::bc} : std::nullopt;
}

} // namespace editor
