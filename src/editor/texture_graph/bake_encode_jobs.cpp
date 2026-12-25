#include "texture_graph/bake_encode_jobs.hpp"
#include "texture_graph/graph_texture.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "scene/scene_commit_queue.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"

#include <algorithm>
#include <utility>

namespace editor {

using erhe::asset_store::Key;

Bake_encode_job::Bake_encode_job(
    const std::shared_ptr<Bake_encode_sync>& sync,
    std::string                              name,
    Bake_layout_pixels&&                     layout,
    const Graph_bake_encoder                 encoder,
    erhe::graphics::Block_compressor* const  block_compressor,
    std::function<void()>&&                  on_finished
)
    : m_sync            {sync}
    , m_name            {std::move(name)}
    , m_pixel_byte_count{layout.pixels.size() + layout.normal_pixels.size()}
    , m_layout          {std::move(layout)}
    , m_encoder         {encoder}
    , m_block_compressor{block_compressor}
    , m_on_finished     {std::move(on_finished)}
{
    const std::lock_guard<std::mutex> lock{m_sync->mutex};
    m_sync->pixel_byte_count += m_pixel_byte_count;
}

Bake_encode_job::~Bake_encode_job() noexcept
{
    const std::lock_guard<std::mutex> lock{m_sync->mutex};
    if (m_state == State::queued) {
        m_sync->pixel_byte_count -= m_pixel_byte_count;
    }
}

void Bake_encode_job::run()
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<std::mutex> lock{m_sync->mutex};
        if (m_state != State::queued) {
            return;
        }
        if (m_sync->closed) {
            m_state = State::failed;
            m_sync->pixel_byte_count -= m_pixel_byte_count;
            return;
        }
        m_state = State::running;
        ++m_sync->running_count;
    }
    m_blocks.format = m_layout.policy.format;
    m_blocks.width  = m_layout.width;
    m_blocks.height = m_layout.height;
    std::string error;
    bool        ok = false;
    const std::optional<std::string> exception = erhe::task::run_caught([this, &ok, &error]() {
        ok = encode_bake(m_layout, m_encoder, m_block_compressor, m_blocks.data, m_blocks.level_count, m_blocks.encoder, error);
    });
    if (exception.has_value()) {
        ok    = false;
        error = exception.value();
    }
    if (!ok) {
        log_textures->warn("Texture graph compression: '{}' to {} failed: {}", m_name, erhe::dataformat::c_str(m_blocks.format), error);
    }
    m_layout = Bake_layout_pixels{}; // frees the pixels
    {
        const std::lock_guard<std::mutex> lock{m_sync->mutex};
        m_state = ok ? State::encoded : State::failed;
        m_sync->pixel_byte_count -= m_pixel_byte_count;
    }
    m_sync->condition.notify_all();
    m_on_finished();
    {
        // Last: the owner waits for this count before it goes away.
        const std::lock_guard<std::mutex> lock{m_sync->mutex};
        --m_sync->running_count;
    }
    m_sync->condition.notify_all();
}

void Bake_encode_job::finish()
{
    run();
    std::unique_lock<std::mutex> lock{m_sync->mutex};
    m_sync->condition.wait(lock, [this]() -> bool { return (m_state == State::encoded) || (m_state == State::failed); });
}

auto Bake_encode_job::is_finished() const -> bool
{
    const std::lock_guard<std::mutex> lock{m_sync->mutex};
    return (m_state == State::encoded) || (m_state == State::failed);
}

auto Bake_encode_job::get_blocks() const -> const Graph_bake_image*
{
    const std::lock_guard<std::mutex> lock{m_sync->mutex};
    return (m_state == State::encoded) ? &m_blocks : nullptr;
}

Bake_encode_jobs::Bake_encode_jobs(App_context& context, std::function<void(const std::weak_ptr<Graph_texture>&)>&& on_finished)
    : m_context    {context}
    , m_on_finished{std::move(on_finished)}
    , m_sync       {std::make_shared<Bake_encode_sync>()}
{
}

Bake_encode_jobs::~Bake_encode_jobs() noexcept
{
    stop();
    std::unique_lock<std::mutex> lock{m_sync->mutex};
    m_sync->condition.wait(lock, [this]() -> bool { return m_sync->running_count == 0; });
}

void Bake_encode_jobs::queue(const std::shared_ptr<Graph_texture>& graph_texture, const Key& key, const std::string& name, Bake_layout_pixels&& layout, const Graph_bake_encoder encoder)
{
    const std::weak_ptr<Graph_texture>     weak_graph_texture = graph_texture;
    const std::shared_ptr<Bake_encode_job> job = std::make_shared<Bake_encode_job>(
        m_sync, name, std::move(layout), encoder, m_context.block_compressor,
        [this, weak_graph_texture]() {
            m_context.scene_commit_queue->enqueue([this, weak_graph_texture]() { m_on_finished(weak_graph_texture); });
        }
    );
    m_entries.push_back(Entry{.graph_texture = weak_graph_texture, .key = key, .job = job});
    if (m_context.background_executor == nullptr) {
        job->run();
        return;
    }
    // Weak: a job dropped before a worker takes it does not run.
    const std::weak_ptr<Bake_encode_job> weak_job = job;
    erhe::task::spawn(
        *m_context.background_executor,
        [weak_job]() {
            if (const std::shared_ptr<Bake_encode_job> queued_job = weak_job.lock(); queued_job) {
                queued_job->run();
            }
        }
    );
}

auto Bake_encode_jobs::find(const Key& key) const -> std::shared_ptr<Bake_encode_job>
{
    for (const Entry& entry : m_entries) {
        if (entry.key == key) {
            return entry.job;
        }
    }
    return {};
}

void Bake_encode_jobs::collect(const Graph_texture& graph_texture, std::vector<Shared_encode>& out) const
{
    for (const Entry& entry : m_entries) {
        if (entry.graph_texture.lock().get() == &graph_texture) {
            out.push_back(Shared_encode{.key = entry.key, .job = entry.job});
        }
    }
}

void Bake_encode_jobs::finish(const Graph_texture& graph_texture)
{
    ERHE_PROFILE_FUNCTION();

    // Every encode is started before the first wait.
    for (const Entry& entry : m_entries) {
        if (entry.graph_texture.lock().get() == &graph_texture) {
            entry.job->run();
        }
    }
    for (const Entry& entry : m_entries) {
        if (entry.graph_texture.lock().get() == &graph_texture) {
            entry.job->finish();
        }
    }
}

void Bake_encode_jobs::retain(const Graph_texture& graph_texture, const std::span<const Key> keys)
{
    std::erase_if(
        m_entries,
        [&graph_texture, keys](const Entry& entry) -> bool {
            const std::shared_ptr<Graph_texture> entry_graph_texture = entry.graph_texture.lock();
            return !entry_graph_texture || ((entry_graph_texture.get() == &graph_texture) && (std::find(keys.begin(), keys.end(), entry.key) == keys.end()));
        }
    );
}

void Bake_encode_jobs::stop()
{
    {
        const std::lock_guard<std::mutex> lock{m_sync->mutex};
        m_sync->closed = true;
    }
    m_entries.clear();
}

auto Bake_encode_jobs::has_jobs(const Graph_texture& graph_texture) const -> bool
{
    return std::any_of(
        m_entries.begin(), m_entries.end(),
        [&graph_texture](const Entry& entry) -> bool { return entry.graph_texture.lock().get() == &graph_texture; }
    );
}

auto Bake_encode_jobs::has_unfinished_job(const Graph_texture& graph_texture) const -> bool
{
    return std::any_of(
        m_entries.begin(), m_entries.end(),
        [&graph_texture](const Entry& entry) -> bool { return (entry.graph_texture.lock().get() == &graph_texture) && !entry.job->is_finished(); }
    );
}

auto Bake_encode_jobs::get_graph_count() const -> std::size_t
{
    std::size_t count = 0;
    for (std::size_t i = 0, end = m_entries.size(); i < end; ++i) {
        const std::weak_ptr<Graph_texture>& graph_texture = m_entries[i].graph_texture;
        const bool counted = std::any_of(
            m_entries.begin(), m_entries.begin() + static_cast<std::ptrdiff_t>(i),
            [&graph_texture](const Entry& entry) -> bool { return !entry.graph_texture.owner_before(graph_texture) && !graph_texture.owner_before(entry.graph_texture); }
        );
        count += counted ? 0u : 1u;
    }
    return count;
}

auto Bake_encode_jobs::get_pixel_byte_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_sync->mutex};
    return m_sync->pixel_byte_count;
}

} // namespace editor
