#include "texture_graph/bake_key.hpp"

#include "erhe_texgen/shader_code.hpp"

#include <bit>
#include <cstddef>

namespace editor {

Bake_key_hasher::Bake_key_hasher(const std::string_view tag)
{
    add_uint(c_bake_key_render_version);
    add_text(tag);
}

auto Bake_key_hasher::add_text(const std::string_view text) -> Bake_key_hasher&
{
    m_hasher.update_u64_le(text.size());
    m_hasher.update(std::as_bytes(std::span<const char>{text.data(), text.size()}));
    return *this;
}

auto Bake_key_hasher::add_uint(const std::uint64_t value) -> Bake_key_hasher&
{
    m_hasher.update_u64_le(value);
    return *this;
}

auto Bake_key_hasher::add_float(const float value) -> Bake_key_hasher&
{
    return add_uint(std::bit_cast<std::uint32_t>(value));
}

auto Bake_key_hasher::add_key(const erhe::hash::Content_hash& key) -> Bake_key_hasher&
{
    m_hasher.update(std::as_bytes(std::span{key.bytes}));
    return *this;
}

auto Bake_key_hasher::add_target_options(const Texture_target_options& options) -> Bake_key_hasher&
{
    add_uint(static_cast<std::uint64_t>(options.format));
    add_uint(static_cast<std::uint64_t>(options.filter));
    return add_uint(static_cast<std::uint64_t>(options.mipmap));
}

auto Bake_key_hasher::finish() const -> erhe::hash::Content_hash
{
    return m_hasher.finish();
}

auto make_composition_key(
    const std::string_view                       fragment,
    const std::span<const erhe::texgen::Uniform> uniforms,
    const std::span<const Bake_key_sample>       samples
) -> erhe::hash::Content_hash
{
    Bake_key_hasher hasher{"composition"};
    hasher.add_text(fragment);
    hasher.add_uint(uniforms.size());
    for (const erhe::texgen::Uniform& uniform : uniforms) {
        hasher.add_text(uniform.name);
        hasher.add_uint(static_cast<std::uint64_t>(uniform.kind));
        for (const float value : uniform.value) {
            hasher.add_float(value);
        }
        hasher.add_uint(uniform.array_value.size());
        for (const std::array<float, 4>& element : uniform.array_value) {
            for (const float value : element) {
                hasher.add_float(value);
            }
        }
    }
    hasher.add_uint(samples.size());
    for (const Bake_key_sample& sample : samples) {
        hasher.add_uint(static_cast<std::uint64_t>(sample.binding));
        hasher.add_key(sample.key);
    }
    return hasher.finish();
}

auto make_target_key(
    const erhe::hash::Content_hash& composition,
    const int                       size,
    const Texture_target_options&   options
) -> erhe::hash::Content_hash
{
    Bake_key_hasher hasher{"target"};
    hasher.add_key(composition);
    hasher.add_uint(static_cast<std::uint64_t>(size));
    hasher.add_target_options(options);
    return hasher.finish();
}

} // namespace editor
