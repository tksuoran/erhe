#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/bake_key.hpp"

#include "erhe_hash/content_hash.hpp"
#include "erhe_primitive/enums.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace erhe::asset_store { class Asset_store; }
namespace erhe::graphics    { class Texture; }

enum class Graph_bake_encoder : unsigned int; // scene/generated/graph_bake_encoder.hpp

namespace editor {

class Editor_asset;

enum class Bake_container_kind : unsigned int
{
    none         = 0, // the graph's scene stores no bakes
    editor_asset = 1, // both versions of each bake
    cache        = 2  // a prepared run: what the device samples
};

// Where the bakes of a scene's graphs are stored (doc/editor/graph_texture.md "Stored bakes").
class Bake_container
{
public:
    Bake_container_kind                             kind{Bake_container_kind::none};
    std::shared_ptr<erhe::asset_store::Asset_store> store;        // null when the cache cannot be opened
    std::shared_ptr<Editor_asset>                   editor_asset; // of an editor_asset container
};

// An uncompressed bake that left the GPU: an editor asset holds its pixels, a cache means it bakes again.
class Stored_bake
{
public:
    Bake_container container;
    Bake_key       key;
};

// An uncompressed bake: on the GPU, or released (doc/editor/graph_texture.md "Bake format").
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

// The normal bake, of the same node and bake serial, whose spread of normals widens a metallic-roughness use;
// the widened bake holds the roughness the material has, its factor included.
class Bake_variance_use
{
public:
    std::optional<erhe::hash::Content_hash> normal_key; // of the normal bake; without one the widened use has no item key
    Bake_source                             normal;     // the pixels of that bake
    float                                   normal_scale{1.0f};
    float                                   strength    {1.0f};
};

// A material slot a bake feeds, with the bake channels the material reads while the bake is uncompressed.
class Bake_use
{
public:
    Bake_slot                                       slot{Bake_slot::base_color};
    std::array<erhe::primitive::Texture_channel, 2> channels{erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g};
    Bake_mip_choice                                 mip; // of the slot's filter class
    Graph_bake_encoder                              encoder{}; // Graph_texture::get_bake_encoder()
    std::optional<Bake_variance_use>                variance; // metallic_roughness only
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
