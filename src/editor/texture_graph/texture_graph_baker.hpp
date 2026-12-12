#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace erhe::graphics {
    class Block_compressor;
}

namespace editor {

class App_context;
class Bake_compression_report;
class Graph_texture;
class Texture_renderer;

enum class Texture_program_wake : unsigned int
{
    none          = 0,
    waiting_nodes = 1 // a program arrived: the nodes waiting for one render again
};

// Evaluates and bakes the texture graphs of every open scene (doc/editor/graph_texture.md "Baking").
class Texture_graph_baker
{
public:
    explicit Texture_graph_baker(App_context& app_context);
    ~Texture_graph_baker() noexcept;

    Texture_graph_baker(const Texture_graph_baker&) = delete;
    void operator=     (const Texture_graph_baker&) = delete;

    // Main thread, once per frame; records into the frame command buffer.
    void update();

    // Null only without a graphics device.
    [[nodiscard]] auto get_renderer() -> Texture_renderer*;

    // Main thread, after the bakes were submitted (doc/editor/graph_texture.md "Compressed bakes"); sets report.error on failure.
    void compress_graph_texture(Graph_texture& graph_texture, Bake_compression_report& report);

    // Whether a Graph_texture of an open scene has a bake pending (Graph_texture::has_pending_bake()).
    [[nodiscard]] auto has_pending_bakes() const -> bool;

    // The editor's compressor (App_context::block_compressor); null without a graphics device.
    [[nodiscard]] auto get_block_compressor() -> erhe::graphics::Block_compressor*;
    // The renderer's compile tasks whose programs are not installed yet; a term of get_async_status.
    [[nodiscard]] auto get_pending_program_count() const -> std::size_t;
    // Iteration zones whose run continued in the last rendered frame; a term of get_async_status.
    [[nodiscard]] auto get_iteration_run_count() const -> std::size_t;

private:
    void evaluate_and_render(Graph_texture& graph_texture, Texture_program_wake wake);

    App_context&                      m_app_context;
    std::unique_ptr<Texture_renderer> m_renderer;
    std::uint64_t                     m_woken_program_generation{0};
    std::size_t                       m_iteration_run_count{0};
};

} // namespace editor
