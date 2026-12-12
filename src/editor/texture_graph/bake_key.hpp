#pragma once

#include "texture_graph/texture_renderer.hpp"

#include "erhe_hash/content_hash.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::texgen { class Uniform; }

// The key of a texture graph bake, made from what decides its pixels (doc/editor/graph_texture.md "Bake keys").
namespace editor {

// Bumped when Texture_renderer or a node renders other pixels for the same composition and target.
inline constexpr std::uint32_t c_bake_key_render_version = 1;

// Hashes tagged fields; text is length-prefixed and a float is its bits.
class Bake_key_hasher
{
public:
    explicit Bake_key_hasher(std::string_view tag);

    auto add_text (std::string_view text)                -> Bake_key_hasher&;
    auto add_uint (std::uint64_t value)                  -> Bake_key_hasher&;
    auto add_float(float value)                          -> Bake_key_hasher&;
    auto add_key  (const erhe::hash::Content_hash& key)  -> Bake_key_hasher&;
    auto add_target_options(const Texture_target_options& options) -> Bake_key_hasher&;

    [[nodiscard]] auto finish() const -> erhe::hash::Content_hash;

private:
    erhe::hash::Xxh3_128_hasher m_hasher;
};

// A texture a composition samples, by the key of its content.
class Bake_key_sample
{
public:
    int                      binding{0};
    erhe::hash::Content_hash key;
};

[[nodiscard]] auto make_composition_key(
    std::string_view                       fragment,
    std::span<const erhe::texgen::Uniform> uniforms,
    std::span<const Bake_key_sample>       samples
) -> erhe::hash::Content_hash;

// The key of a composition rendered into a size x size target.
[[nodiscard]] auto make_target_key(
    const erhe::hash::Content_hash& composition,
    int                             size,
    const Texture_target_options&   options
) -> erhe::hash::Content_hash;

// The key of one bake of an Output or Material output node.
class Bake_key
{
public:
    std::string                             channel; // "output", or a Material output node's "albedo", "normal", "emissive", "orm"
    int                                     size  {0};
    Texture_target_format                   format{Texture_target_format::unorm8};
    std::optional<erhe::hash::Content_hash> key; // nullopt: the bake depends on something without a content key
};

} // namespace editor
