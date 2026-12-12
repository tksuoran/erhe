#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/bake_key.hpp"

#include "erhe_primitive/enums.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace erhe::graphics { class Texture; }

namespace editor {

// A material slot a bake feeds, with the bake channels the material reads while the bake is uncompressed.
class Bake_use
{
public:
    Bake_slot                                       slot{Bake_slot::base_color};
    std::array<erhe::primitive::Texture_channel, 2> channels{erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g};
};

// One bake of an Output or Material output node (Texture_graph_node::collect_bakes()).
class Node_bake
{
public:
    Bake_key                                 key;
    std::shared_ptr<erhe::graphics::Texture> texture;          // uncompressed; null while it does not show what the key names
    std::uint64_t                            bake_serial{0};   // of texture
    std::vector<Bake_use>                    uses;             // what a compression of the node encodes
};

} // namespace editor
