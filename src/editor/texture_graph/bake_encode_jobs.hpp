#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/graph_bake_store.hpp"

#include "erhe_asset_store/key.hpp"

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics { class Block_compressor; }

namespace editor {

class App_context;
class Graph_texture;

// What the jobs of one owner share; outlives them.
class Bake_encode_sync
{
public:
    std::mutex              mutex;
    std::condition_variable condition;
    std::size_t             running_count   {0}; // guarded by mutex
    std::size_t             pixel_byte_count{0}; // guarded by mutex; the layout pixels alive
    bool                    closed{false};       // guarded by mutex; Bake_encode_jobs::stop()
};

// One encode of a bake for a slot (doc/editor/graph_texture.md "Encode jobs"). Holds no texture, so any thread may
// run it and drop the last reference to it.
class Bake_encode_job
{
public:
    Bake_encode_job(
        const std::shared_ptr<Bake_encode_sync>& sync,
        std::string                              name,
        Bake_layout_pixels&&                     layout,
        Graph_bake_encoder                       encoder,
        erhe::graphics::Block_compressor*        block_compressor,
        std::function<void()>&&                  on_finished // runs on the encoding thread
    );
    ~Bake_encode_job() noexcept;
    Bake_encode_job(const Bake_encode_job&) = delete;
    void operator= (const Bake_encode_job&) = delete;

    // Encodes, unless a thread has started to.
    void run();
    // run(), then waits for the thread that encodes; never for one that has not started, so any thread may call it.
    void finish();
    [[nodiscard]] auto is_finished() const -> bool;
    // Once finished; null when the encode failed (logged).
    [[nodiscard]] auto get_blocks() const -> const Graph_bake_image*;

private:
    enum class State : unsigned int {
        queued = 0,
        running,
        encoded,
        failed
    };

    std::shared_ptr<Bake_encode_sync> m_sync;
    std::string                       m_name;
    std::size_t                       m_pixel_byte_count{0};
    Bake_layout_pixels                m_layout;             // the encoding thread's once running
    Graph_bake_encoder                m_encoder;
    erhe::graphics::Block_compressor* m_block_compressor{nullptr};
    std::function<void()>             m_on_finished;
    Graph_bake_image                  m_blocks;             // written before encoded, then const
    State                             m_state{State::queued}; // guarded by m_sync->mutex
};

// The encodes of the graphs' bakes that are queued, run or wait for their graph's format update. Main thread.
class Bake_encode_jobs
{
public:
    // on_finished: main thread, once per encoded job, whether or not it was dropped meanwhile.
    Bake_encode_jobs(App_context& context, std::function<void(const std::weak_ptr<Graph_texture>&)>&& on_finished);
    // Drops every job and waits for the encodes that run.
    ~Bake_encode_jobs() noexcept;
    Bake_encode_jobs(const Bake_encode_jobs&) = delete;
    void operator=  (const Bake_encode_jobs&) = delete;

    void queue(const std::shared_ptr<Graph_texture>& graph_texture, const erhe::asset_store::Key& key, const std::string& name, Bake_layout_pixels&& layout, Graph_bake_encoder encoder);
    // key: make_bake_encode_key(); null without a job.
    [[nodiscard]] auto find(const erhe::asset_store::Key& key) const -> std::shared_ptr<Bake_encode_job>;
    // Appends the graph's jobs; one held by the caller runs although it is dropped here.
    void collect(const Graph_texture& graph_texture, std::vector<Shared_encode>& out) const;
    // Returns with every job of the graph finished; this thread encodes those no worker has started.
    void finish(const Graph_texture& graph_texture);

    // Drops the jobs of the graph whose key is not in keys; one that has not started never runs.
    void retain(const Graph_texture& graph_texture, std::span<const erhe::asset_store::Key> keys);
    // Drops every job; none starts from then on, also one a store holds.
    void stop();

    [[nodiscard]] auto has_jobs          (const Graph_texture& graph_texture) const -> bool;
    [[nodiscard]] auto has_unfinished_job(const Graph_texture& graph_texture) const -> bool;
    [[nodiscard]] auto get_graph_count   () const -> std::size_t;
    // The pixels the unfinished jobs hold, those of dropped ones that still run included.
    [[nodiscard]] auto get_pixel_byte_count() const -> std::size_t;

private:
    class Entry
    {
    public:
        std::weak_ptr<Graph_texture>     graph_texture;
        erhe::asset_store::Key           key;
        std::shared_ptr<Bake_encode_job> job;
    };

    App_context&                                             m_context;
    std::function<void(const std::weak_ptr<Graph_texture>&)> m_on_finished;
    std::shared_ptr<Bake_encode_sync>                        m_sync;
    std::vector<Entry>                                       m_entries;
};

} // namespace editor
