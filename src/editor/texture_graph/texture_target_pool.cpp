#include "texture_graph/texture_target_pool.hpp"
#include "preview/preview_texture_pool.hpp"

#include "erhe_graphics/texture.hpp"

#include <utility>

namespace editor {

namespace {

// Safely more than frames in flight: the device frees a texture when the frames using it complete.
constexpr int c_retired_frames = 4;

} // anonymous namespace

auto Texture_target_pool::take(const Texture_target_shape& shape) -> std::shared_ptr<erhe::graphics::Texture>
{
    const std::vector<Free>::iterator i = std::find_if(m_free.begin(), m_free.end(), [&shape](const Free& entry) -> bool { return entry.shape == shape; });
    if (i == m_free.end()) {
        return {};
    }
    std::shared_ptr<erhe::graphics::Texture> texture = std::move(i->texture);
    m_free.erase(i);
    note_lent(*texture, shape);
    return texture;
}

void Texture_target_pool::note_lent(const erhe::graphics::Texture& texture, const Texture_target_shape& shape)
{
    m_lent.push_back(Lent{.texture = &texture, .shape = shape});
}

void Texture_target_pool::recycle(std::shared_ptr<erhe::graphics::Texture>&& texture)
{
    const std::shared_ptr<erhe::graphics::Texture> taken = std::move(texture);
    if (!taken || (taken.use_count() > 1) || Preview_texture_pool::is_pool_texture(taken)) {
        return; // the last holder gives it back; a node preview returns to its own pool
    }
    const std::vector<Lent>::iterator i = std::find_if(m_lent.begin(), m_lent.end(), [&taken](const Lent& entry) -> bool { return entry.texture == taken.get(); });
    if (i == m_lent.end()) {
        return;
    }
    m_free.push_back(Free{.texture = taken, .shape = i->shape});
    m_lent.erase(i);
}

auto Texture_target_pool::get_missing_byte_count(const std::span<const Texture_target_shape> shapes) const -> std::size_t
{
    std::size_t       byte_count = 0;
    std::vector<bool> taken(m_free.size(), false);
    for (const Texture_target_shape& shape : shapes) {
        bool found = false;
        for (std::size_t i = 0; (i < m_free.size()) && !found; ++i) {
            if (!taken[i] && (m_free[i].shape == shape)) {
                taken[i] = true;
                found    = true;
            }
        }
        byte_count += found ? 0u : shape.get_byte_count();
    }
    return byte_count;
}

void Texture_target_pool::clear()
{
    for (const Free& entry : m_free) {
        retire(entry.shape.get_byte_count());
    }
    for (const Lent& entry : m_lent) {
        retire(entry.shape.get_byte_count());
    }
    m_free.clear();
    m_lent.clear();
}

void Texture_target_pool::retire(const std::size_t byte_count)
{
    m_retired.push_back(Retired{.byte_count = byte_count});
}

void Texture_target_pool::end_frame()
{
    for (Retired& retired : m_retired) {
        ++retired.age;
    }
    std::erase_if(m_retired, [](const Retired& retired) -> bool { return retired.age > c_retired_frames; });
}

auto Texture_target_pool::get_retired_byte_count() const -> std::size_t
{
    std::size_t byte_count = 0;
    for (const Retired& retired : m_retired) {
        byte_count += retired.byte_count;
    }
    return byte_count;
}

auto Texture_target_pool::get_byte_count() const -> std::size_t
{
    std::size_t byte_count = get_retired_byte_count();
    for (const Lent& entry : m_lent) {
        byte_count += entry.shape.get_byte_count();
    }
    for (const Free& entry : m_free) {
        byte_count += entry.shape.get_byte_count();
    }
    return byte_count;
}

} // namespace editor
