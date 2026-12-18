#pragma once

#include "geometry_graph/graph_mesh_bake_item.hpp"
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

namespace erhe              { class Item_base; }
namespace erhe::asset_store { class Asset_store; }
namespace erhe::graph       { class Node; }

enum class Graph_bake_format : unsigned int; // scene/generated/graph_bake_format.hpp

namespace editor {

class App_context;
class Graph_mesh;
class Bake_encode_job;
class Derived_data_cache;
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
    // What encoded data; none for an item read from a store.
    erhe::graphics::Block_encoder encoder{erhe::graphics::Block_encoder::none};
};

// Any thread. False when the store has no readable item under the key; a damaged one is removed (logged), so it is stored again.
[[nodiscard]] auto read_graph_bake_item(erhe::asset_store::Asset_store& store, const erhe::asset_store::Key& key, Graph_bake_image& out) -> bool;

// The pixels of an uncompressed bake, read back or from its editor asset. Main thread; the render of a resident one was submitted.
[[nodiscard]] auto read_bake_source(const Bake_source& source, Texture_renderer& renderer, Graph_bake_image& out) -> bool;

// The item of a bake compressed for use in family; nullopt when the normal bake of use.variance has no key.
[[nodiscard]] auto make_graph_bake_use_key(const erhe::hash::Content_hash& bake_key, const Bake_use& use, Block_family family) -> std::optional<erhe::asset_store::Key>;

// The encode of the bake of a serial (next_bake_serial()) for use in family: the inputs of make_graph_bake_use_key(), with
// the serial in the place of the bake keys, which a bake may lack.
[[nodiscard]] auto make_bake_encode_key(std::uint64_t bake_serial, const Bake_use& use, Block_family family) -> erhe::asset_store::Key;

// An encode a format update queued and a store takes the blocks of.
class Shared_encode
{
public:
    erhe::asset_store::Key           key; // make_bake_encode_key(), or of the item the blocks go to
    std::shared_ptr<Bake_encode_job> job;
};

// The texture graph bakes of the editor assets and of the prepared runs' cache database
// (doc/editor/graph_texture.md "Stored bakes"). Main thread; compressing and writing run as one background task at a time.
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
    // Releases the node's uncompressed bakes that no slot samples and that the graph's editor asset holds;
    // in a prepared run, those that have a key, which a bake makes again.
    void release_stored(const Graph_texture& graph_texture, Texture_graph_node& node);

    // The open editor asset of the graph's scene, the cache database for a prepared run, or none.
    [[nodiscard]] auto find_container(const Graph_texture& graph_texture) -> Bake_container;

    // Queues the items container lacks of the graph's bakes; on_done runs once they are written or
    // given up (an edit baked over them). The bakes were submitted.
    void request_store(const std::shared_ptr<Graph_texture>& graph_texture, const Bake_container& container, std::function<void()>&& on_done);
    // Whether a request_store() of the graph is not done yet.
    [[nodiscard]] auto is_store_requested(const Graph_texture& graph_texture) const -> bool;
    // Every graph of the scene, into the editor asset of the file just saved.
    void store_scene(Scene_root& scene_root, const std::filesystem::path& source_path, const std::filesystem::path& record_path);

    // The stored item of a bake compressed for use in family; one of the cache database is in use from then on.
    [[nodiscard]] auto read_blocks(
        Graph_texture&                  graph_texture,
        const Bake_container&           container,
        const erhe::hash::Content_hash& bake_key,
        const Bake_use&                 use,
        Block_family                    family,
        Graph_bake_image&               out
    ) -> bool;

    // The change site of Scene_settings::cache_limit_pc_mib and cache_limit_quest_mib.
    void on_cache_limit_changed();
    [[nodiscard]] auto get_mesh_cache_store() -> std::shared_ptr<const erhe::asset_store::Asset_store>;
    void use_mesh_bake(const std::shared_ptr<Graph_mesh>& graph, const erhe::asset_store::Key& key);
    void request_mesh_store(const std::shared_ptr<Graph_mesh>& graph, const erhe::asset_store::Key& key, const Graph_mesh_bake_geometry& geometry);

    // Once per frame, before the frame's bakes: finishes the running task and starts the next bake's.
    void update(Texture_renderer& renderer);

    // Graphs whose bakes are not stored yet, and the update of the cache database; a term of get_async_status.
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
        Bake_container                container;
        std::function<void()>         on_done;
        std::deque<Pending_bake>      bakes;
        std::vector<Shared_encode>    encodes; // in flight when the store was requested
        bool                          collected{false};
    };
    class Background_task
    {
    public:
        void finish();
        void wait();
        [[nodiscard]] auto is_done() -> bool;

    private:
        std::mutex              m_mutex;
        std::condition_variable m_condition;
        bool                    m_done{false}; // guarded by m_mutex
    };
    // One bake's items. The task owns everything but the completion handshake.
    class Store_task : public Background_task
    {
    public:
        Bake_container                      container;
        std::shared_ptr<Derived_data_cache> cache; // of a cache container
        std::string                         name;
        Graph_bake_image                    image;
        Graph_bake_image                    variance_normal; // the node's normal bake, where a use has a variance
        Bake_key                            key;
        bool                                store_uncompressed{false};
        std::vector<Bake_use>               uses; // the compressed items to make, each with a key
        std::vector<Shared_encode>          shared_encodes; // the compressed items made already
        Block_family                        family{Block_family::bc};
        erhe::graphics::Block_compressor*   block_compressor{nullptr};
    };
    // An item of the cache database a graph loaded or stored; in use while the graph lives.
    class Cache_use
    {
    public:
        std::weak_ptr<erhe::Item_base> graph;
        erhe::asset_store::Key         key;
    };

    [[nodiscard]] auto can_encode(const Bake_use& use, const std::optional<Block_family>& family) const -> bool;
    // The bake with every compressed version its slots use; false when an item is missing or damaged.
    [[nodiscard]] auto read_compressed(
        const Bake_container&              container,
        const Node_bake&                   bake,
        const std::optional<Block_family>& family,
        Texture_renderer&                  renderer,
        Installed_bake&                    out
    ) -> bool;
    // Whether the store holds the normal bake that each widened use without its compressed version is encoded with.
    [[nodiscard]] auto has_variance_source(const Bake_container& container, const Node_bake& bake, const std::optional<Block_family>& family) const -> bool;
    // One entry per bake, each compressed where its slots sample a compressed version; false when an item is missing or damaged,
    // or when a use has to be encoded with a normal bake the store does not hold, so the node bakes.
    [[nodiscard]] auto read_node_compressed(
        const Bake_container&              container,
        std::span<const Node_bake>         bakes,
        const std::optional<Block_family>& family,
        Texture_renderer&                  renderer,
        std::vector<Installed_bake>&       out
    ) -> bool;
    void add_cache_use (const std::weak_ptr<erhe::Item_base>& graph, const erhe::asset_store::Key& key);
    void add_cache_uses(const std::weak_ptr<Graph_texture>& graph_texture, const Node_bake& bake, const std::optional<Block_family>& family);
    void collect(Request& request);
    // False when the bake needs no task.
    [[nodiscard]] auto start_task(Request& request, Pending_bake& pending, Texture_renderer& renderer) -> bool;
    static void run_store_task(Store_task& task);
    void run_in_background(const std::shared_ptr<Background_task>& task, std::function<void()>&& function);
    // Records the use of the cached items and applies the size limit, once no graph waits for its lookup.
    void update_cache_database();

    App_context&                        m_context;
    std::shared_ptr<Derived_data_cache> m_cache;
    std::vector<Cache_use>              m_cache_uses;
    bool                                m_cache_changed{false}; // used, written or its limit changed since the last update
    class Mesh_store_request
    {
    public:
        erhe::asset_store::Key   key;
        Graph_mesh_bake_geometry geometry;
    };

    std::deque<Request>                 m_requests;
    std::deque<Mesh_store_request>      m_mesh_requests;
    std::shared_ptr<Background_task>    m_task;
};

// The item keys of the current bakes of the scene's graphs, uncompressed and in the scene's block family and encoder choice (the prepared status). Main thread.
void collect_graph_bake_item_keys(App_context& context, const Scene_root& scene_root, std::vector<erhe::asset_store::Key>& out);

} // namespace editor
