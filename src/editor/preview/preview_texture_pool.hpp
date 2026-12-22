#pragma once

#include "erhe_dataformat/dataformat.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace erhe::graphics {
    class Device;
    class Texture;
}

namespace editor {

class Preview_texture_key
{
public:
    int                      size       {0}; // width and height
    erhe::dataformat::Format pixelformat{erhe::dataformat::Format::format_8_vec4_unorm};
};

// The graph editors that show previews from the pool.
enum class Preview_texture_user : unsigned int
{
    geometry_graph = 0,
    texture_graph  = 1
};

enum class Preview_graph_state : unsigned int
{
    hidden = 0,
    shown  = 1
};

class Preview_texture_pool_statistics
{
public:
    std::size_t   used_count     {0}; // referenced by a node or by a frame that draws it
    std::size_t   used_byte_count{0};
    std::size_t   free_count     {0};
    std::size_t   free_byte_count{0};
    std::uint64_t created_count  {0}; // since the start of the editor
};

// The node preview textures of the graph editors (doc/editor/geometry_nodes.md "Node previews"). Main thread; the last
// reference to a texture may drop on any thread.
class Preview_texture_pool
{
public:
    explicit Preview_texture_pool(erhe::graphics::Device& graphics_device);
    ~Preview_texture_pool() noexcept;
    Preview_texture_pool(const Preview_texture_pool&) = delete;
    auto operator=(const Preview_texture_pool&) -> Preview_texture_pool& = delete;

    // A mipmapped render target that returns to the pool when its last reference drops; its content is undefined.
    [[nodiscard]] auto acquire(const Preview_texture_key& key) -> std::shared_ptr<erhe::graphics::Texture>;

    // Whether acquire() made the reference: such a texture never becomes a target of another pool or owner.
    [[nodiscard]] static auto is_pool_texture(const std::shared_ptr<erhe::graphics::Texture>& texture) -> bool;

    // No free texture is kept while no user shows a graph.
    void set_graph_state(Preview_texture_user user, Preview_graph_state state);

    // Once per frame: takes the returned textures in and destroys the free ones over the limit.
    void update();

    [[nodiscard]] auto get_statistics() -> Preview_texture_pool_statistics;
    [[nodiscard]] auto get_free_byte_limit() const -> std::size_t;

private:
    class Returned_textures;
    class Give_back;

    void take_returned();
    void trim();

    static constexpr std::size_t c_free_byte_limit = 64u * 1024u * 1024u; // three 2048 textures of RGBA8

    erhe::graphics::Device&                               m_graphics_device;
    std::shared_ptr<Returned_textures>                    m_returned; // shared with the deleters of the textures handed out
    std::vector<std::unique_ptr<erhe::graphics::Texture>> m_taken;    // scratch of take_returned()
    std::vector<std::unique_ptr<erhe::graphics::Texture>> m_free;
    std::array<Preview_graph_state, 2>                    m_graph_states{Preview_graph_state::hidden, Preview_graph_state::hidden};
    Preview_texture_pool_statistics                       m_statistics;
};

} // namespace editor
