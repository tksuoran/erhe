#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/bake_encode_jobs.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/texture_group_document.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "assets/item_keys.hpp"
#include "assets/prepared_keys.hpp"
#include "editor_log.hpp"
#include "content_library/content_library.hpp"
#include "scene/generated/graph_bake_block_family.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/generated/graph_bake_format.hpp"
#include "scene/scene_root.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <utility>

namespace editor {

namespace {

// A deferred MCP readback runs again in every frame; the margin covers a frame without a recording command buffer.
constexpr int c_readback_hold_updates = 8;

// While released graphs hold this much, only the oldest pending bake renders, so loading a scene of many
// graphs does not hold the intermediates of all of them at once.
constexpr std::size_t c_bake_budget_bytes = std::size_t{512} * 1024 * 1024;

// The layout pixels of the encode jobs a new graph's jobs start on top of: enough for every worker, and a scene of
// many graphs does not hold the pixels of all of them.
constexpr std::size_t c_encode_budget_bytes = std::size_t{128} * 1024 * 1024;

// Safely more than frames in flight: the device frees a texture when the frames using it complete.
constexpr int c_retired_updates = 4;

void clear_bake_inputs(Graph_texture& graph_texture)
{
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        node->clear_bake_input();
        if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node.get()); (group != nullptr) && group->get_subgraph()) {
            clear_bake_inputs(*group->get_subgraph());
        }
    }
}

[[nodiscard]] auto estimate_byte_count(const erhe::graphics::Texture& texture) -> std::size_t
{
    return erhe::dataformat::get_mip_chain_byte_count(
        texture.get_pixelformat(),
        static_cast<std::size_t>(texture.get_width()),
        static_cast<std::size_t>(texture.get_height()),
        static_cast<std::size_t>(texture.get_level_count())
    );
}

} // anonymous namespace

Texture_graph_baker::Texture_graph_baker(App_context& app_context)
    : m_app_context{app_context}
    , m_encode_jobs{std::make_unique<Bake_encode_jobs>(app_context, [this](const std::weak_ptr<Graph_texture>& graph_texture) { on_encode_finished(graph_texture); })}
    , m_bake_store {std::make_unique<Graph_bake_store>(app_context)}
{
}

Texture_graph_baker::~Texture_graph_baker() noexcept = default;

void Texture_graph_baker::update()
{
    ERHE_PROFILE_FUNCTION();

    static_cast<void>(get_renderer());

    // The hand-off of finished compile tasks: a new generation wakes the nodes waiting for a program.
    Texture_program_wake wake = Texture_program_wake::none;
    erhe::graphics::Command_buffer* command_buffer = m_app_context.current_command_buffer;
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) {
        const std::uint64_t generation = m_renderer->take_finished_programs();
        if (generation != m_woken_program_generation) {
            m_woken_program_generation = generation;
            wake = Texture_program_wake::waiting_nodes;
        }
        m_renderer->begin_frame();
    }
    m_running_graphs.clear();
    m_looked_up_stored_bakes = false;
    if (m_renderer) {
        // Before this frame's bakes: those they read back were submitted.
        m_bake_store->update(*m_renderer);
        if (!m_format_requests.empty() && (m_app_context.app_scenes != nullptr)) {
            update_formats();
        }
    }

    // Evaluate + bake every Graph_texture asset in every scene, so a material
    // sampling a non-selected graph still sees a baked texture (notably right
    // after a scene load).
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
                if (graph_texture->missed_format_update()) {
                    graph_texture->clear_missed_format_update();
                    request_format_update(graph_texture);
                }
                evaluate_and_render(*graph_texture, wake);
            }
        }
    }
    // An open group asset is in no content library.
    if (const std::shared_ptr<Texture_group_document>& document = m_app_context.texture_graph_window->get_group_document(); document) {
        evaluate_and_render(*document->graph, wake);
    }
    // Only a frame that rendered tells which runs continue; another keeps the last count.
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) {
        m_iteration_run_count = m_renderer->take_continuing_iteration_runs();
        m_bake_run_count      = static_cast<std::size_t>(
            std::count_if(
                m_running_graphs.begin(), m_running_graphs.end(),
                [](const Graph_texture* graph_texture) -> bool { return graph_texture->has_pending_bake(); }
            )
        );
    }
    release_finished_graphs();
}

void Texture_graph_baker::release_finished_graphs()
{
    for (Retired_bytes& retired : m_retired_bytes) {
        ++retired.age;
    }
    std::erase_if(m_retired_bytes, [](const Retired_bytes& retired) -> bool { return retired.age > c_retired_updates; });
    // A graph shown, removed or finished since it was queued does not hold up the others.
    std::erase_if(
        m_bake_queue,
        [this](const std::weak_ptr<Graph_texture>& entry) -> bool {
            return std::find(m_running_graphs.begin(), m_running_graphs.end(), entry.lock().get()) == m_running_graphs.end();
        }
    );
    // Steady state: the shown graphs only. Also a graph that left its library during its bake.
    std::erase_if(
        m_live_graphs,
        [this](const std::weak_ptr<Graph_texture>& weak_graph_texture) -> bool {
            const std::shared_ptr<Graph_texture> graph_texture = weak_graph_texture.lock();
            if (!graph_texture) {
                return true;
            }
            if (
                (get_residency(*graph_texture) == Graph_residency::shown) ||
                (std::find(m_running_graphs.begin(), m_running_graphs.end(), graph_texture.get()) != m_running_graphs.end())
            ) {
                return false;
            }
            m_retired_bytes.push_back(Retired_bytes{.byte_count = measure(graph_texture).intermediate_bytes});
            for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
                node->release_intermediates();
            }
            log_graph_editor->trace("Texture graph: '{}' released its intermediate textures", graph_texture->get_name());
            return true;
        }
    );
    // After the releases: a bake that ran within this frame counts through its retired bytes.
    if (!m_running_graphs.empty() || !m_retired_bytes.empty()) {
        m_peak_released_bytes = std::max(m_peak_released_bytes, get_released_graph_bytes());
    }
    std::erase_if(
        m_readback_holds,
        [](Readback_hold& hold) -> bool {
            ++hold.idle_updates;
            return hold.graph_texture.expired() || hold.node.expired() || (hold.idle_updates > c_readback_hold_updates);
        }
    );
}

void Texture_graph_baker::set_shown_graph(const Texture_graph_window& window, const std::shared_ptr<Graph_texture>& graph_texture)
{
    // A shown graph keeps its uncompressed bakes; a hidden one takes the scene's format.
    for (const Shown_graph& entry : m_shown_graphs) {
        if (entry.window == &window) {
            request_format_update(entry.graph_texture);
        }
    }
    std::erase_if(m_shown_graphs, [&window](const Shown_graph& entry) -> bool { return entry.window == &window; });
    if (graph_texture) {
        request_format_update(graph_texture);
        m_shown_graphs.push_back(Shown_graph{.window = &window, .graph_texture = graph_texture});
    }
}

auto Texture_graph_baker::get_residency(const Graph_texture& graph_texture) const -> Graph_residency
{
    const bool shown = std::any_of(
        m_shown_graphs.begin(), m_shown_graphs.end(),
        [&graph_texture](const Shown_graph& entry) -> bool { return entry.graph_texture.lock().get() == &graph_texture; }
    );
    return shown ? Graph_residency::shown : Graph_residency::released;
}

void Texture_graph_baker::hold_for_readback(Texture_graph_node& node)
{
    const std::shared_ptr<Graph_texture> graph_texture = node.get_owning_graph_texture();
    if (!graph_texture) {
        return;
    }
    for (Readback_hold& hold : m_readback_holds) {
        if (hold.node.lock().get() == &node) {
            hold.idle_updates = 0;
            return;
        }
    }
    m_readback_holds.push_back(Readback_hold{.graph_texture = graph_texture, .node = node.node_from_this()});
}

auto Texture_graph_baker::is_held(const Graph_texture& graph_texture) const -> bool
{
    return std::any_of(
        m_readback_holds.begin(), m_readback_holds.end(),
        [&graph_texture](const Readback_hold& hold) -> bool { return hold.graph_texture.lock().get() == &graph_texture; }
    );
}

void Texture_graph_baker::visit_bake_input(Texture_graph_node* const node)
{
    if ((node == nullptr) || !m_visited.insert(node).second) {
        return;
    }
    node->mark_bake_input();
    for (Texture_graph_node* group = node->get_enclosing_group(); group != nullptr; group = group->get_enclosing_group()) {
        group->mark_bake_input(); // renders the node
    }
    m_visit_stack.push_back(node);
}

void Texture_graph_baker::mark_bake_inputs(Graph_texture& graph_texture)
{
    clear_bake_inputs(graph_texture);
    m_visited.clear();
    m_visit_stack.clear();
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (node->is_bake_output()) {
            visit_bake_input(node.get());
        }
    }
    for (const Readback_hold& hold : m_readback_holds) {
        if (hold.graph_texture.lock().get() == &graph_texture) {
            const std::shared_ptr<erhe::graph::Node> node = hold.node.lock();
            visit_bake_input(dynamic_cast<Texture_graph_node*>(node.get()));
        }
    }
    while (!m_visit_stack.empty()) {
        Texture_graph_node* const node = m_visit_stack.back();
        m_visit_stack.pop_back();
        // The compose inputs cross group boundaries.
        for (std::size_t i = 0, end = node->compose_input_count(); i < end; ++i) {
            visit_bake_input(node->compose_input(i).source_node);
        }
        if (node->forwards_outputs()) {
            for (std::size_t i = 0, end = node->get_output_pins().size(); i < end; ++i) {
                visit_bake_input(node->get_linked_output(i).source_node);
            }
        }
        // The zone's end renders what its begin shows.
        if (const Texture_iterate_begin_node* begin = dynamic_cast<const Texture_iterate_begin_node*>(node); begin != nullptr) {
            visit_bake_input(begin->get_end().get());
        }
    }
}

auto Texture_graph_baker::measure(const std::shared_ptr<Graph_texture>& graph_texture) const -> Texture_graph_memory
{
    Texture_graph_textures textures;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        node->collect_textures(textures);
    }
    Texture_graph_memory entry{
        .graph_texture = graph_texture,
        .residency     = get_residency(*graph_texture),
        .bake_pending  = graph_texture->has_pending_bake(),
        .compressed    = std::any_of(graph_texture->nodes().begin(), graph_texture->nodes().end(), [](const std::shared_ptr<Texture_graph_node>& node) -> bool { return node->has_compression(); })
    };
    std::unordered_set<const erhe::graphics::Texture*> seen{nullptr};
    for (const erhe::graphics::Texture* texture : textures.final_bakes) {
        if (seen.insert(texture).second) {
            ++entry.final_count;
            entry.final_bytes += estimate_byte_count(*texture);
        }
    }
    for (const erhe::graphics::Texture* texture : textures.intermediates) {
        if (seen.insert(texture).second) {
            ++entry.intermediate_count;
            entry.intermediate_bytes += estimate_byte_count(*texture);
        }
    }
    return entry;
}

auto Texture_graph_baker::get_released_graph_bytes() const -> std::size_t
{
    std::size_t byte_count = 0;
    for (const std::weak_ptr<Graph_texture>& weak_graph_texture : m_live_graphs) {
        const std::shared_ptr<Graph_texture> graph_texture = weak_graph_texture.lock();
        if (graph_texture && (get_residency(*graph_texture) == Graph_residency::released)) {
            byte_count += measure(graph_texture).intermediate_bytes;
        }
    }
    return byte_count + get_retired_bytes();
}

auto Texture_graph_baker::get_retired_bytes() const -> std::size_t
{
    std::size_t byte_count = 0;
    for (const Retired_bytes& retired : m_retired_bytes) {
        byte_count += retired.byte_count;
    }
    return byte_count;
}

auto Texture_graph_baker::get_peak_released_bytes() const -> std::size_t
{
    return m_peak_released_bytes;
}

void Texture_graph_baker::update_bake_queue(Graph_texture& graph_texture)
{
    const bool pending = graph_texture.has_pending_bake();
    const std::vector<std::weak_ptr<Graph_texture>>::iterator i = std::find_if(
        m_bake_queue.begin(), m_bake_queue.end(),
        [&graph_texture](const std::weak_ptr<Graph_texture>& entry) -> bool { return entry.lock().get() == &graph_texture; }
    );
    if (pending && (i == m_bake_queue.end())) {
        m_bake_queue.push_back(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()));
    } else if (!pending && (i != m_bake_queue.end())) {
        m_bake_queue.erase(i);
    }
}

auto Texture_graph_baker::admit_bake(const Graph_texture& graph_texture) -> bool
{
    if (!m_bake_queue.empty() && (m_bake_queue.front().lock().get() == &graph_texture)) {
        // The queue advances: only textures that frames in flight still hold make the oldest wait.
        return get_retired_bytes() < c_bake_budget_bytes;
    }
    return get_released_graph_bytes() < c_bake_budget_bytes;
}

void Texture_graph_baker::get_memory(std::vector<Texture_graph_memory>& out) const
{
    out.clear();
    const auto add = [this, &out](const std::shared_ptr<Graph_texture>& graph_texture) -> void {
        if (!graph_texture || std::any_of(out.begin(), out.end(), [&graph_texture](const Texture_graph_memory& entry) -> bool { return entry.graph_texture == graph_texture; })) {
            return;
        }
        out.push_back(measure(graph_texture));
    };
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            if (const std::shared_ptr<Content_library> content_library = scene_root->get_content_library(); content_library) {
                for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
                    add(graph_texture);
                }
            }
        }
    }
    for (const std::weak_ptr<Graph_texture>& weak_graph_texture : m_live_graphs) {
        add(weak_graph_texture.lock());
    }
}

auto Texture_graph_baker::get_bake_store() -> Graph_bake_store&
{
    return *m_bake_store;
}

auto Texture_graph_baker::get_bake_store_count() const -> std::size_t
{
    return m_bake_store->get_pending_count();
}

auto Texture_graph_baker::take_stored_bakes(Graph_texture& graph_texture) -> Stored_bake_result
{
    if (!graph_texture.wants_stored_bakes()) {
        return Stored_bake_result::none;
    }
    // The key names the graph's content, so everything the graph reads has to be there.
    if (m_looked_up_stored_bakes || graph_texture.is_waiting_for_source()) {
        return Stored_bake_result::wait;
    }
    graph_texture.clear_stored_bake_request();
    if (!m_bake_store->find_container(graph_texture).store) {
        return Stored_bake_result::none;
    }
    m_looked_up_stored_bakes = true;
    return (m_bake_store->install(graph_texture, *m_renderer, get_wanted_format(graph_texture)) > 0) ? Stored_bake_result::installed : Stored_bake_result::none;
}

void Texture_graph_baker::request_format_update(const std::weak_ptr<Graph_texture>& graph_texture)
{
    const bool requested = std::any_of(
        m_format_requests.begin(), m_format_requests.end(),
        [&graph_texture](const std::weak_ptr<Graph_texture>& entry) -> bool { return !entry.owner_before(graph_texture) && !graph_texture.owner_before(entry); }
    );
    if (!requested) {
        m_format_requests.push_back(graph_texture);
    }
}

auto Texture_graph_baker::get_format_update_count() const -> std::size_t
{
    return m_format_requests.size();
}

void Texture_graph_baker::on_bake_format_changed(const Scene_root& scene_root)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library) {
        return;
    }
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
        graph_texture->clear_compressed_by_command(); // the property is the later choice
        request_format_update(graph_texture);
    }
}

void Texture_graph_baker::on_bake_family_changed(Scene_root& scene_root)
{
    update_compressions(scene_root);
}

void Texture_graph_baker::on_bake_encoder_changed(Scene_root& scene_root)
{
    update_compressions(scene_root);
}

auto Texture_graph_baker::has_gpu_block_encoder() const -> bool
{
    return (m_app_context.block_compressor != nullptr) && m_app_context.block_compressor->is_available();
}

void Texture_graph_baker::update_compressions(Scene_root& scene_root)
{
    scene_root.get_prepared_keys().on_change(Prepared_key_change::settings);
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library) {
        return;
    }
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
        request_format_update(graph_texture); // compress_bakes() leaves the former compression
    }
}

auto Texture_graph_baker::get_sampled_block_families() -> const Sampled_block_families&
{
    if (!m_sampled_block_families.has_value()) {
        m_sampled_block_families = editor::get_sampled_block_families(*m_app_context.graphics_device);
    }
    return m_sampled_block_families.value();
}

auto Texture_graph_baker::get_block_family(const Scene_root& scene_root) -> std::optional<Block_family>
{
    return resolve_block_family(scene_root.get_scene_settings().graph_bake_block_family, get_sampled_block_families());
}

auto Texture_graph_baker::get_block_family(const Graph_texture& graph_texture) -> std::optional<Block_family>
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(&graph_texture);
    return scene_root ? get_block_family(*scene_root) : resolve_block_family(Graph_bake_block_family::automatic, get_sampled_block_families());
}

void Texture_graph_baker::on_stored_bakes_dropped(const Scene_root& scene_root)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library) {
        return;
    }
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
            const std::span<const std::shared_ptr<const Stored_bake>> released = node->get_released_bakes();
            const bool dropped = std::any_of(
                released.begin(), released.end(),
                [](const std::shared_ptr<const Stored_bake>& stored) -> bool {
                    return
                        stored && (stored->container.kind == Bake_container_kind::editor_asset) &&
                        !stored->container.store->contains(make_graph_bake_key(stored->key.key.value()));
                }
            );
            if (dropped) {
                node->request_preview_render();
            }
        }
    }
}

auto Texture_graph_baker::restore_uncompressed(Texture_graph_node& node) -> bool
{
    const std::span<const std::shared_ptr<const Stored_bake>> released = node.get_released_bakes();
    if (std::none_of(released.begin(), released.end(), [](const std::shared_ptr<const Stored_bake>& stored) -> bool { return static_cast<bool>(stored); })) {
        return true;
    }
    Texture_renderer* const renderer = get_renderer();
    if (renderer == nullptr) {
        return false;
    }
    if (m_app_context.join_render_phase) {
        m_app_context.join_render_phase();
    }
    return m_bake_store->restore(node, *renderer);
}

auto Texture_graph_baker::get_wanted_format(const Graph_texture& graph_texture) const -> Graph_bake_format
{
    if (graph_texture.is_compressed_by_command()) {
        return Graph_bake_format::native_compressed;
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(&graph_texture);
    if (!scene_root || (get_residency(graph_texture) == Graph_residency::shown)) {
        return Graph_bake_format::uncompressed;
    }
    // A prepared run needs what the device samples alone.
    return scene_root->is_prepared_run() ? Graph_bake_format::native_compressed : scene_root->get_scene_settings().graph_bake_format;
}

void Texture_graph_baker::update_formats()
{
    std::erase_if(
        m_format_requests,
        [this](const std::weak_ptr<Graph_texture>& entry) -> bool {
            const std::shared_ptr<Graph_texture> graph_texture = entry.lock();
            if (graph_texture && m_app_context.app_scenes->is_host_registered(graph_texture->get_item_host())) {
                return false;
            }
            if (graph_texture) {
                graph_texture->set_missed_format_update();
                m_encode_jobs->retain(*graph_texture, {});
            }
            return true;
        }
    );
    // A pending bake requests the update again when it is done; the request stays for what does not bake.
    const std::vector<std::weak_ptr<Graph_texture>>::iterator i = std::find_if(
        m_format_requests.begin(), m_format_requests.end(),
        [](const std::weak_ptr<Graph_texture>& entry) -> bool {
            const std::shared_ptr<Graph_texture> graph_texture = entry.lock();
            return !graph_texture->wants_stored_bakes() && !graph_texture->has_pending_bake();
        }
    );
    if (i != m_format_requests.end()) {
        const std::shared_ptr<Graph_texture> graph_texture = i->lock();
        m_format_requests.erase(i);
        update_format(graph_texture);
    }
    resume_held_format_updates(); // jobs may have been dropped
}

auto Texture_graph_baker::admit_encodes(const Graph_texture& graph_texture) const -> bool
{
    // A graph with jobs takes their blocks or replaces them.
    return m_encode_jobs->has_jobs(graph_texture) || (m_encode_jobs->get_pixel_byte_count() < c_encode_budget_bytes);
}

void Texture_graph_baker::resume_held_format_updates()
{
    if (m_held_format_requests.empty() || (m_encode_jobs->get_pixel_byte_count() >= c_encode_budget_bytes)) {
        return;
    }
    for (const std::weak_ptr<Graph_texture>& graph_texture : m_held_format_requests) {
        request_format_update(graph_texture);
    }
    m_held_format_requests.clear();
}

void Texture_graph_baker::on_encode_finished(const std::weak_ptr<Graph_texture>& weak_graph_texture)
{
    // One update once every job of the graph is done; none when the jobs were dropped or the command took them.
    const std::shared_ptr<Graph_texture> graph_texture = weak_graph_texture.lock();
    if (graph_texture && m_encode_jobs->has_jobs(*graph_texture) && !m_encode_jobs->has_unfinished_job(*graph_texture)) {
        request_format_update(graph_texture);
    }
    resume_held_format_updates();
}

auto Texture_graph_baker::get_encode_graph_count() const -> std::size_t
{
    return m_encode_jobs->get_graph_count() + m_held_format_requests.size();
}

void Texture_graph_baker::collect_encode_jobs(const Graph_texture& graph_texture, std::vector<Shared_encode>& out) const
{
    m_encode_jobs->collect(graph_texture, out);
}

void Texture_graph_baker::on_close_scene(const Scene_root& scene_root)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library) {
        return;
    }
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
        m_encode_jobs->retain(*graph_texture, {});
    }
    resume_held_format_updates();
}

void Texture_graph_baker::stop_encode_jobs()
{
    m_encode_jobs->stop();
    m_held_format_requests.clear();
}

void Texture_graph_baker::update_format(const std::shared_ptr<Graph_texture>& graph_texture)
{
    std::erase_if(m_held_format_requests, [&graph_texture](const std::weak_ptr<Graph_texture>& entry) -> bool { return entry.lock() == graph_texture; });
    if (graph_texture->wants_store_after_load()) {
        graph_texture->clear_store_after_load();
        // Stored first, so a compression takes the stored blocks and nothing is encoded twice.
        if (const Bake_container container = m_bake_store->find_container(*graph_texture); container.store) {
            const std::weak_ptr<Graph_texture> weak_graph_texture = graph_texture;
            m_bake_store->request_store(graph_texture, container, [this, weak_graph_texture]() { request_format_update(weak_graph_texture); });
            return;
        }
    }
    const bool shown = (get_residency(*graph_texture) == Graph_residency::shown);
    if (get_wanted_format(*graph_texture) == Graph_bake_format::native_compressed) {
        // A store in progress writes the blocks, then requests the update again.
        const Missing_blocks missing_blocks = m_bake_store->is_store_requested(*graph_texture) ? Missing_blocks::wait_for_store : Missing_blocks::encode;
        if ((missing_blocks == Missing_blocks::encode) && !admit_encodes(*graph_texture)) {
            m_held_format_requests.push_back(graph_texture);
            return;
        }
        Bake_compression_report report{};
        compress_bakes(graph_texture, missing_blocks, report);
        if (report.bake_pending) {
            return; // the bake requests the update again
        }
        if (!report.error.empty()) {
            log_textures->info("Texture graph '{}' keeps its uncompressed bakes: {}", graph_texture->get_name(), report.error);
        }
    } else {
        m_encode_jobs->retain(*graph_texture, {});
    }
    const bool compressed = (get_wanted_format(*graph_texture) == Graph_bake_format::native_compressed);
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        if (compressed && !shown) {
            break;
        }
        if (!restore_uncompressed(*node)) {
            node->request_preview_render(); // its stored copy is gone; the bake drops the compression
        } else if (!compressed) {
            node->drop_compression();
        }
    }
    if (compressed && !shown) {
        release_stored_bakes(*graph_texture);
    }
}

void Texture_graph_baker::release_stored_bakes(Graph_texture& graph_texture)
{
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (node->has_compression()) {
            m_bake_store->release_stored(graph_texture, *node);
        }
    }
}

auto Texture_graph_baker::get_bake_run_count() const -> std::size_t
{
    return m_bake_run_count;
}

auto Texture_graph_baker::get_pending_program_count() const -> std::size_t
{
    return m_renderer ? m_renderer->get_pending_program_count() : 0u;
}

auto Texture_graph_baker::get_iteration_run_count() const -> std::size_t
{
    return m_iteration_run_count;
}

void Texture_graph_baker::evaluate_and_render(Graph_texture& graph_texture, const Texture_program_wake wake)
{
    graph_texture.graph().evaluate_if_dirty();

    bool rendered = false;
    bool baked    = false;
    erhe::graphics::Command_buffer* command_buffer = m_app_context.current_command_buffer;
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) { // else window hidden / no swapchain image
        // Before the render pass, so no node reads a waiting mark of a node woken later in the order.
        if (wake == Texture_program_wake::waiting_nodes) {
            for (erhe::graph::Node* graph_node : graph_texture.graph().get_nodes()) {
                Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
                if ((node != nullptr) && node->is_waiting_for_program()) {
                    node->request_preview_render();
                }
            }
        }

        // A graph no window shows renders only what its bakes sample, and only while one is pending.
        const Stored_bake_result stored_bakes = take_stored_bakes(graph_texture);
        rendered = (stored_bakes == Stored_bake_result::installed);
        baked    = rendered;
        const bool shown  = (get_residency(graph_texture) == Graph_residency::shown);
        if (!shown) {
            update_bake_queue(graph_texture);
        }
        const bool active =
            (stored_bakes != Stored_bake_result::wait) &&
            (shown || is_held(graph_texture) || (graph_texture.has_pending_bake() && admit_bake(graph_texture)));
        if (active && !shown) {
            mark_bake_inputs(graph_texture);
        }

        // Render in topological order (the graph is sorted by evaluate_if_dirty()),
        // so a buffer node renders its texture before any downstream consumer that
        // samples it - including a buffer feeding another buffer.
        for (erhe::graph::Node* graph_node : graph_texture.graph().get_nodes()) {
            Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
            // preview_render_pending: composition changed, or (display-scaled
            // thumbnails) the on-canvas display size outgrew the texture (zoom).
            // Cleared first: a render that requests another one (a group's inner zone) keeps the request for the next frame.
            if (!active || (node == nullptr) || !node->preview_render_pending()) {
                continue;
            }
            Texture_group_node* const group = dynamic_cast<Texture_group_node*>(node);
            const bool renders_for_bake = node->is_bake_input() && ((group != nullptr) || node->is_sampler_source() || node->is_bake_output());
            if (shown || renders_for_bake) {
                node->clear_preview_needs_render();
                const std::uint64_t deferred_before = m_renderer->get_deferred_render_count();
                if (!shown && (group != nullptr)) {
                    group->render_bake_inputs(m_app_context, *m_renderer);
                } else {
                    node->render_products(m_app_context, *m_renderer);
                }
                if (m_renderer->get_deferred_render_count() != deferred_before) {
                    node->mark_program_wait();
                }
                rendered = true;
                baked    = baked || node->is_bake_output();
            }
        }
    }

    if (rendered) {
        const bool is_live = std::any_of(
            m_live_graphs.begin(), m_live_graphs.end(),
            [&graph_texture](const std::weak_ptr<Graph_texture>& entry) -> bool { return entry.lock().get() == &graph_texture; }
        );
        if (!is_live) {
            m_live_graphs.push_back(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()));
        }
    }

    // After the bakes: a bake binds materials, which registers users too.
    if (graph_texture.take_users_changed()) {
        graph_texture.on_users_changed();
    }

    if ((get_residency(graph_texture) == Graph_residency::released) && (graph_texture.has_pending_bake() || is_held(graph_texture))) {
        m_running_graphs.push_back(&graph_texture);
    }

    if (baked) {
        graph_texture.clear_compressed_by_command(); // the command compressed the bakes before this one
        request_format_update(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()));
    }
}

auto Texture_graph_baker::get_renderer() -> Texture_renderer*
{
    // Created on first use: the graphics device does not exist during part construction.
    if (!m_renderer && (m_app_context.graphics_device != nullptr)) {
        m_renderer = std::make_unique<Texture_renderer>(*m_app_context.graphics_device, m_app_context.foreground_executor);
    }
    return m_renderer.get();
}

auto Texture_graph_baker::has_pending_bakes() const -> bool
{
    if (m_app_context.app_scenes == nullptr) {
        return false;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
        if (!content_library) {
            continue;
        }
        for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
            if (graph_texture->has_pending_bake()) {
                return true;
            }
        }
    }
    return false;
}

void Texture_graph_baker::compress_graph_texture(Graph_texture& graph_texture, Bake_compression_report& report)
{
    erhe::utility::Thread_roles::assert_main_thread();
    if (get_renderer() == nullptr) {
        report.error = "no graphics device";
        return;
    }
    if (graph_texture.has_pending_bake()) {
        report.error        = "bake pending: the graph has not baked its last change yet; compress once it has";
        report.bake_pending = true;
        return;
    }
    const std::shared_ptr<Graph_texture> shared_graph_texture = std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this());
    compress_bakes(shared_graph_texture, Missing_blocks::encode, report);
    if (report.pending_count > 0) {
        m_encode_jobs->finish(graph_texture);
        report = Bake_compression_report{};
        compress_bakes(shared_graph_texture, Missing_blocks::encode, report);
        ERHE_VERIFY(report.pending_count == 0);
    }
    if (!report.compressed.empty()) {
        graph_texture.set_compressed_by_command();
        if (get_residency(graph_texture) == Graph_residency::released) {
            release_stored_bakes(graph_texture);
        }
    }
}

auto Texture_graph_baker::leave_other_compression(Graph_texture& graph_texture, const Block_family family) -> bool
{
    const Graph_bake_encoder encoder = graph_texture.get_bake_encoder();
    bool ok = true;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (!node->has_compression() || ((node->get_compressed_family() == family) && (node->get_compressed_encoder() == encoder))) {
            continue;
        }
        if (restore_uncompressed(*node)) {
            node->drop_compression();
        } else {
            node->request_preview_render(); // its stored copy is gone; the bake drops the compression
            ok = false;
        }
    }
    return ok;
}

void Texture_graph_baker::compress_bakes(const std::shared_ptr<Graph_texture>& shared_graph_texture, const Missing_blocks missing_blocks, Bake_compression_report& report)
{
    Graph_texture& graph_texture = *shared_graph_texture;
    const std::optional<Block_family> family = get_block_family(graph_texture);
    if (!family.has_value()) {
        report.error = "the device samples neither the BC nor the ASTC 4x4 formats of the bake policy; the bakes stay uncompressed";
        return;
    }
    report.family = family.value();

    // The bakes rendered in a frame whose render phase may still be in flight (frame pipelining).
    if (m_app_context.join_render_phase) {
        m_app_context.join_render_phase();
    }

    if (!leave_other_compression(graph_texture, family.value())) {
        report.error        = "bake pending: the compressed bakes are of another block family or encoder choice, and an uncompressed one has to bake again; compress once it has";
        report.bake_pending = true;
        return;
    }

    // The blocks the scene's container holds of the graph's bakes, by the uncompressed bake.
    const Bake_container   container = m_bake_store->find_container(graph_texture);
    std::vector<Node_bake> bakes;
    if (container.store) {
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
            node->collect_bakes(bakes);
        }
    }
    Bake_compressor compressor{
        *m_renderer, *m_encode_jobs, shared_graph_texture, family.value(), missing_blocks, report,
        [this, &graph_texture, &container, &bakes, &family](
            const erhe::graphics::Texture& source,
            const Bake_use&                use,
            Graph_bake_image&              out
        ) -> bool {
            for (const Node_bake& bake : bakes) {
                if ((bake.source.texture.get() == &source) && bake.key.key.has_value()) {
                    return m_bake_store->read_blocks(graph_texture, container, bake.key.key.value(), use, family.value(), out);
                }
            }
            return false;
        }
    };
    std::size_t compressed_before = 0; // of the nodes that keep their compression
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        const bool        keeps = node->has_compression();
        const std::size_t begin = report.compressed.size();
        node->compress(compressor);
        compressor.end_node();
        compressed_before += keeps ? (report.compressed.size() - begin) : 0u;
    }
    // The jobs of an earlier bake, use, family or encoder choice, and those whose blocks the nodes took.
    m_encode_jobs->retain(graph_texture, compressor.get_needed_jobs());
    if (report.compressed.empty() && (report.pending_count > 0)) {
        return;
    }
    if (report.compressed.empty()) {
        report.error = "no bake was compressed (no output node has a bake bound to a material slot, or every encode failed; see the log)";
        return;
    }
    if (report.compressed.size() > compressed_before) {
        log_textures->info(
            "Texture graph compression: '{}' {} bake(s) compressed ({})",
            graph_texture.get_name(), report.compressed.size() - compressed_before, c_str(report.family)
        );
    }
}

} // namespace editor
