#include "preview/preview_texture_pool.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <mutex>
#include <utility>

namespace editor {

class Preview_texture_pool::Returned_textures
{
public:
    // Any thread: the render thread drops the references of the frames it drew.
    void give_back(std::unique_ptr<erhe::graphics::Texture>&& texture)
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        if (m_is_open) {
            m_textures.push_back(std::move(texture));
        }
    }

    // out must be empty; its capacity is kept for the next returns.
    void take(std::vector<std::unique_ptr<erhe::graphics::Texture>>& out)
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_textures.swap(out);
    }

    // The pool ends: a texture returned from now on is destroyed by whoever drops it.
    void close()
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_open = false;
    }

private:
    std::mutex                                            m_mutex;
    std::vector<std::unique_ptr<erhe::graphics::Texture>> m_textures;
    bool                                                  m_is_open{true};
};

// The deleter of the textures handed out; its type tells them from every other texture.
class Preview_texture_pool::Give_back
{
public:
    void operator()(erhe::graphics::Texture* const unreferenced) const
    {
        returned->give_back(std::unique_ptr<erhe::graphics::Texture>{unreferenced});
    }

    std::shared_ptr<Returned_textures> returned;
};

Preview_texture_pool::Preview_texture_pool(erhe::graphics::Device& graphics_device)
    : m_graphics_device{graphics_device}
    , m_returned       {std::make_shared<Returned_textures>()}
{
}

Preview_texture_pool::~Preview_texture_pool() noexcept
{
    m_returned->close();
    m_returned->take(m_taken);
}

auto Preview_texture_pool::acquire(const Preview_texture_key& key) -> std::shared_ptr<erhe::graphics::Texture>
{
    erhe::utility::Thread_roles::assert_main_thread();
    ERHE_VERIFY(key.size > 0);
    take_returned();

    std::unique_ptr<erhe::graphics::Texture> texture;
    const std::vector<std::unique_ptr<erhe::graphics::Texture>>::iterator i = std::find_if(
        m_free.begin(),
        m_free.end(),
        [&key](const std::unique_ptr<erhe::graphics::Texture>& entry) -> bool {
            return (entry->get_width() == key.size) && (entry->get_pixelformat() == key.pixelformat);
        }
    );
    if (i != m_free.end()) {
        texture = std::move(*i);
        m_free.erase(i);
        --m_statistics.free_count;
        m_statistics.free_byte_count -= texture->get_estimated_byte_count();
    } else {
        texture = std::make_unique<erhe::graphics::Texture>(
            m_graphics_device,
            erhe::graphics::Texture_create_info{
                .device      = m_graphics_device,
                .usage_mask  =
                    erhe::graphics::Image_usage_flag_bit_mask::color_attachment |
                    erhe::graphics::Image_usage_flag_bit_mask::sampled |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_src |
                    erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = key.pixelformat,
                .use_mipmaps = true,
                .width       = key.size,
                .height      = key.size,
                .debug_label = "Graph node preview"
            }
        );
        ++m_statistics.created_count;
    }
    ++m_statistics.used_count;
    m_statistics.used_byte_count += texture->get_estimated_byte_count();
    return std::shared_ptr<erhe::graphics::Texture>{texture.release(), Give_back{.returned = m_returned}};
}

auto Preview_texture_pool::is_pool_texture(const std::shared_ptr<erhe::graphics::Texture>& texture) -> bool
{
    return std::get_deleter<Give_back>(texture) != nullptr;
}

void Preview_texture_pool::set_graph_state(const Preview_texture_user user, const Preview_graph_state state)
{
    m_graph_states.at(static_cast<std::size_t>(user)) = state;
}

// The returns come from the render thread and a texture is destroyed on the main thread, so this looks once per frame.
void Preview_texture_pool::update()
{
    erhe::utility::Thread_roles::assert_main_thread();
    take_returned();
    trim();
}

auto Preview_texture_pool::get_statistics() -> Preview_texture_pool_statistics
{
    erhe::utility::Thread_roles::assert_main_thread();
    take_returned();
    return m_statistics;
}

auto Preview_texture_pool::get_free_byte_limit() const -> std::size_t
{
    const bool is_any_shown = std::find(m_graph_states.begin(), m_graph_states.end(), Preview_graph_state::shown) != m_graph_states.end();
    return is_any_shown ? c_free_byte_limit : 0;
}

void Preview_texture_pool::take_returned()
{
    m_returned->take(m_taken);
    for (std::unique_ptr<erhe::graphics::Texture>& texture : m_taken) {
        const std::size_t byte_count = texture->get_estimated_byte_count();
        --m_statistics.used_count;
        ++m_statistics.free_count;
        m_statistics.used_byte_count -= byte_count;
        m_statistics.free_byte_count += byte_count;
        m_free.push_back(std::move(texture));
    }
    m_taken.clear();
}

void Preview_texture_pool::trim()
{
    const std::size_t limit = get_free_byte_limit();
    while (m_statistics.free_byte_count > limit) {
        const std::vector<std::unique_ptr<erhe::graphics::Texture>>::iterator largest = std::max_element(
            m_free.begin(),
            m_free.end(),
            [](const std::unique_ptr<erhe::graphics::Texture>& lhs, const std::unique_ptr<erhe::graphics::Texture>& rhs) -> bool {
                return lhs->get_estimated_byte_count() < rhs->get_estimated_byte_count();
            }
        );
        ERHE_VERIFY(largest != m_free.end());
        --m_statistics.free_count;
        m_statistics.free_byte_count -= (*largest)->get_estimated_byte_count();
        m_free.erase(largest);
    }
}

} // namespace editor
