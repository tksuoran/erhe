#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/bake_key.hpp"

#include "erhe_primitive/enums.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace erhe::graphics { class Texture; }

namespace editor {

class Editor_asset;

// Where an uncompressed bake that left the GPU is stored.
class Stored_bake
{
public:
    std::shared_ptr<Editor_asset> editor_asset;
    Bake_key                      key;
};

// An uncompressed bake: on the GPU, or released and in the editor asset (doc/editor/graph_texture.md "Bake format").
class Bake_source
{
public:
    [[nodiscard]] auto has_bake    () const -> bool;
    [[nodiscard]] auto get_format  () const -> erhe::dataformat::Format;
    [[nodiscard]] auto get_width   () const -> int;
    [[nodiscard]] auto get_height  () const -> int;
    // One per bake while the source lives.
    [[nodiscard]] auto get_identity() const -> const void*;

    std::shared_ptr<erhe::graphics::Texture> texture;
    std::shared_ptr<const Stored_bake>       stored; // set only while texture is null
};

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
    std::size_t                              index{0};         // of the bake in its node
    Bake_source                              source;           // none while it does not show what the key names
    std::uint64_t                            bake_serial{0};   // of source
    std::vector<Bake_use>                    uses;             // what a compression of the node encodes
};

class Compressed_slot
{
public:
    Bake_slot                                slot{Bake_slot::base_color};
    std::shared_ptr<erhe::graphics::Texture> texture;
};

// A bake an output node shows in the place of a rendered one (Texture_graph_node::install_bakes()).
class Installed_bake
{
public:
    Bake_source                  source;
    std::vector<Compressed_slot> compressed; // one per Node_bake::uses when source is released, else empty
};

} // namespace editor
