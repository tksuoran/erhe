#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_hash/content_hash.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::asset_store { class Asset_store; }
namespace erhe::graph       { class Node; }

enum class Graph_bake_format : unsigned int; // scene/generated/graph_bake_format.hpp

namespace editor {

class App_context;
class Editor_asset;
class Graph_texture;
class Scene_root;
class Texture_graph_node;
class Texture_renderer;

// A bake as an item holds it: level 0 of an uncompressed bake, the full mip chain of a compressed one.
class Graph_bake_image
{
public:
    erhe::dataformat::Format  format{erhe::dataformat::Format::format_undefined};
    int                       width      {0};
    int                       height     {0};
    int                       level_count{0};
    std::vector<std::uint8_t> data;
};

// Any thread. False when the store has no readable item under the key; a damaged one is removed (logged), so it is stored again.
[[nodiscard]] auto read_graph_bake_item(erhe::asset_store::Asset_store& store, const erhe::asset_store::Key& key, Graph_bake_image& out) -> bool;

// The pixels of an uncompressed bake, read back or from its editor asset. Main thread; the render of a resident one was submitted.
[[nodiscard]] auto read_bake_source(const Bake_source& source, Texture_renderer& renderer, Graph_bake_image& out) -> bool;

// The item of a bake compressed for use in family.
[[nodiscard]] auto make_graph_bake_use_key(const erhe::hash::Content_hash& bake_key, const Bake_use& use, Block_family family) -> erhe::asset_store::Key;

// The texture graph bakes of the editor assets (doc/editor/graph_texture.md "Stored bakes"). Main thread;
// compressing and writing run as one background task at a time.
class Graph_bake_store
{
public:
    explicit Graph_bake_store(App_context& context);
    // Waits for the running task.
    ~Graph_bake_store() noexcept;
    Graph_bake_store(const Graph_bake_store&) = delete;
    void operator=  (const Graph_bake_store&) = delete;

    // Uploads the stored bakes of every output node whose bakes are all stored, in format where each is
    // stored in it, else uncompressed; returns the node count.
    auto install(Graph_texture& graph_texture, Texture_renderer& renderer, Graph_bake_format format) -> std::size_t;

    // Uploads the node's released uncompressed bakes; false when one could not be read.
    [[nodiscard]] auto restore(Texture_graph_node& node, Texture_renderer& renderer) -> bool;
    // Releases the node's uncompressed bakes that no slot samples and that the graph's editor asset holds.
    void release_stored(const Graph_texture& graph_texture, Texture_graph_node& node);

    // The open editor asset of the graph's scene; null without one.
    [[nodiscard]] auto find_editor_asset(const Graph_texture& graph_texture) const -> std::shared_ptr<Editor_asset>;

    // Queues the bakes the editor asset lacks, in both versions; on_done runs once they are written or
    // given up (an edit baked over them). The bakes were submitted.
    void request_store(const std::shared_ptr<Graph_texture>& graph_texture, const std::shared_ptr<Editor_asset>& editor_asset, std::function<void()>&& on_done);
    // Every graph of the scene, into the editor asset of the file just saved.
    void store_scene(Scene_root& scene_root, const std::filesystem::path& source_path, const std::filesystem::path& record_path);

    // Once per frame, before the frame's bakes: finishes the running task and starts the next bake's.
    void update(Texture_renderer& renderer);

    // Graphs whose bakes are not stored yet; a term of get_async_status.
    [[nodiscard]] auto get_pending_count() const -> std::size_t;

private:
    class Pending_bake
    {
    public:
        std::weak_ptr<erhe::graph::Node> node;
        Node_bake                        bake;
    };
    class Request
    {
    public:
        std::weak_ptr<Graph_texture>  graph_texture;
        std::shared_ptr<Editor_asset> editor_asset;
        std::function<void()>         on_done;
        std::deque<Pending_bake>      bakes;
        bool                          collected{false};
    };
    // One bake's items. The task owns everything but the completion handshake.
    class Task
    {
    public:
        std::shared_ptr<Editor_asset>    editor_asset;
        std::string                      name;
        Graph_bake_image                 image;
        Bake_key                         key;
        bool                             store_uncompressed{false};
        std::vector<Bake_use>            uses; // the compressed items to make
        Block_family                     family{Block_family::bc};
        erhe::graphics::Block_compressor* block_compressor{nullptr};
        std::mutex                       mutex;
        std::condition_variable          condition;
        bool                             done{false}; // guarded by mutex
    };

    [[nodiscard]] auto get_family() -> const std::optional<Block_family>&;
    // The node's bakes with every compressed version its slots use; false when an item is missing or damaged.
    [[nodiscard]] auto read_compressed(
        erhe::asset_store::Asset_store&      store,
        const std::shared_ptr<Editor_asset>& editor_asset,
        std::span<const Node_bake>           bakes,
        Texture_renderer&                    renderer,
        std::vector<Installed_bake>&         out
    ) -> bool;
    void collect(Request& request);
    // False when the bake needs no task.
    [[nodiscard]] auto start_task(Request& request, Pending_bake& pending, Texture_renderer& renderer) -> bool;
    static void run_task(Task& task);

    App_context&                  m_context;
    std::deque<Request>           m_requests;
    std::shared_ptr<Task>         m_task;
    std::optional<Block_family>   m_family;
    bool                          m_family_known{false};
};

// The item keys of the current bakes of the scene's graphs, both versions (the prepared status). Main thread.
void collect_graph_bake_item_keys(App_context& context, const Scene_root& scene_root, std::vector<erhe::asset_store::Key>& out);

} // namespace editor
