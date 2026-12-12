#include "texture_graph/node_bake.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "erhe_graphics/texture.hpp"

namespace editor {

auto Bake_source::has_bake() const -> bool
{
    return texture || stored;
}

auto Bake_source::get_format() const -> erhe::dataformat::Format
{
    if (texture) {
        return texture->get_pixelformat();
    }
    return stored ? to_dataformat(stored->key.format) : erhe::dataformat::Format::format_undefined;
}

auto Bake_source::get_width() const -> int
{
    if (texture) {
        return texture->get_width();
    }
    return stored ? stored->key.size : 0;
}

auto Bake_source::get_height() const -> int
{
    if (texture) {
        return texture->get_height();
    }
    return stored ? stored->key.size : 0; // a bake is square
}

auto Bake_source::get_identity() const -> const void*
{
    return texture ? static_cast<const void*>(texture.get()) : static_cast<const void*>(stored.get());
}

} // namespace editor
