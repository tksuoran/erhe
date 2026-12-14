#include "texture_graph/bake_run.hpp"

#include "texture_graph/bake_profile.hpp"
#include "texture_graph/bake_schedule.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_target_pool.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"

#include "erhe_graph/node.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_profile/profile.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <utility>

namespace editor {

namespace {

// One pass at the largest target size, or many small ones; it bounds what a frame's command buffer holds.
constexpr std::uint64_t c_frame_texel_budget = 2048u * 2048u;

// A graph of small targets does not wait for memory below this.
constexpr std::size_t c_free_byte_count = std::size_t{64} * 1024 * 1024;

[[nodiscard]] auto to_mib(const std::size_t byte_count) -> std::size_t
{
    return (byte_count + (1024 * 1024) - 1) / (1024 * 1024);
}

// The sampled nodes have no request left, nor have their groups: a readback that composes them may go on.
void drop_render_requests(Texture_graph_node& node)
{
    for (Texture_graph_node* i = &node; i != nullptr; i = i->get_enclosing_group()) {
        i->drop_render_request();
    }
}

[[nodiscard]] auto collect_pending_outputs(const Graph_texture& graph_texture) -> std::vector<Texture_graph_node*>
{
    std::vector<Texture_graph_node*> outputs;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (node->is_bake_output() && (node->preview_needs_render() || node->is_waiting_for_program())) {
            outputs.push_back(node.get());
        }
    }
    return outputs;
}

using Node_inputs = std::unordered_map<Texture_graph_node*, std::vector<Texture_graph_node*>>;

// The nodes that render what the outputs and the held nodes sample, at any depth, each with the sampler sources it reads.
void collect_rendering_nodes(
    const std::span<Texture_graph_node* const>                 outputs,
    const std::span<const std::shared_ptr<erhe::graph::Node>> held_nodes,
    std::vector<Texture_graph_node*>&                         out_nodes,
    Node_inputs&                                              out_inputs
)
{
    std::vector<Texture_graph_node*> sources;
    for (Texture_graph_node* output : outputs) {
        for (std::size_t i = 0, end = output->get_bake_pass_count(); i < end; ++i) {
            output->collect_bake_pass_sources(i, sources);
        }
    }
    for (const std::shared_ptr<erhe::graph::Node>& held : held_nodes) {
        collect_sampled_sources(dynamic_cast<Texture_graph_node*>(held.get()), sources);
    }
    for (std::size_t i = 0; i < sources.size(); ++i) { // grows
        // An iteration zone's begin shows what its end rendered.
        const Texture_iterate_begin_node* const begin = dynamic_cast<const Texture_iterate_begin_node*>(sources[i]);
        Texture_graph_node* const               node  = (begin != nullptr) ? begin->get_end().get() : sources[i];
        if ((node == nullptr) || out_inputs.contains(node)) {
            continue;
        }
        std::vector<Texture_graph_node*> inputs;
        node->collect_bake_pass_sources(0, inputs);
        sources.insert(sources.end(), inputs.begin(), inputs.end());
        out_inputs.emplace(node, std::move(inputs));
        out_nodes.push_back(node);
    }
}

void request_output_programs(const std::span<Texture_graph_node* const> outputs, Texture_renderer& renderer)
{
    std::vector<Texture_graph_node*>       nodes;
    Node_inputs                            inputs;
    collect_rendering_nodes(outputs, {}, nodes, inputs);
    for (Texture_graph_node* node : nodes) {
        static_cast<void>(node->request_bake_pass_programs(renderer, 0));
    }
    for (Texture_graph_node* output : outputs) {
        for (std::size_t i = 0, end = output->get_bake_pass_count(); i < end; ++i) {
            static_cast<void>(output->request_bake_pass_programs(renderer, i));
        }
    }
}

} // anonymous namespace

void request_bake_programs(const Graph_texture& graph_texture, Texture_renderer& renderer)
{
    request_output_programs(collect_pending_outputs(graph_texture), renderer);
}

void collect_bake_programs(const Graph_texture& graph_texture, Texture_renderer& renderer, std::vector<erhe::graphics::Portable_program_source>& out)
{
    std::vector<Texture_graph_node*> outputs;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (node->is_bake_output()) {
            outputs.push_back(node.get());
        }
    }
    const Texture_renderer::Scoped_program_collection collection{renderer, out};
    request_output_programs(outputs, renderer);
}

// Flattens the graph and its groups into passes: one per sampled texture or iteration zone, and one per final bake.
class Bake_run::Builder
{
public:
    Builder(Bake_run& run, const Texture_renderer& renderer)
        : m_run     {run}
        , m_renderer{renderer}
    {
    }

    void build()
    {
        const std::shared_ptr<Graph_texture> graph_texture = m_run.m_graph_texture.lock();
        const std::vector<Texture_graph_node*> outputs = collect_pending_outputs(*graph_texture);
        collect_rendering_nodes(outputs, m_run.m_held_nodes, m_nodes, m_inputs);

        // A zone renders the targets inside its loop.
        for (Texture_graph_node* node : m_nodes) {
            if (Texture_iterate_end_node* const zone = dynamic_cast<Texture_iterate_end_node*>(node); zone != nullptr) {
                std::vector<Texture_graph_node*> interior;
                zone->collect_bake_interior(interior);
                for (Texture_graph_node* inner : interior) {
                    m_zone_of.emplace(inner, zone);
                }
            }
        }
        for (Texture_graph_node* node : m_nodes) {
            if (!m_zone_of.contains(node)) {
                add_source_pass(*node);
            }
        }
        for (Texture_graph_node* node : m_nodes) {
            if (!m_zone_of.contains(node)) {
                add_reads(m_run.m_passes[m_pass_of.at(node)], m_inputs.at(node));
            }
        }
        for (Texture_graph_node* output : outputs) {
            add_output_passes(*output);
        }
        for (const std::shared_ptr<erhe::graph::Node>& held : m_run.m_held_nodes) {
            std::vector<Texture_graph_node*> held_sources;
            collect_sampled_sources(dynamic_cast<Texture_graph_node*>(held.get()), held_sources);
            for (Texture_graph_node* source : held_sources) {
                if (const auto found = m_resource_of.find(source); found != m_resource_of.end()) {
                    m_run.m_resources[found->second].keep = true;
                }
            }
        }
        schedule(*graph_texture);
    }

private:
    void add_resource(Pass& pass, Texture_graph_node& node)
    {
        if (!m_resource_of.emplace(&node, m_run.m_resources.size()).second) {
            return;
        }
        pass.writes.push_back(m_run.m_resources.size());
        m_run.m_resources.push_back(Resource{.node = &node, .byte_count = node.get_sampled_byte_count(m_renderer)});
    }

    void add_source_pass(Texture_graph_node& node)
    {
        Pass pass{};
        pass.node = &node;
        node.collect_bake_pass_shapes(m_renderer, 0, pass.shapes);
        pass.texels = node.get_bake_pass_texels(0);
        add_resource(pass, node);
        if (Texture_iterate_end_node* const zone = dynamic_cast<Texture_iterate_end_node*>(&node); zone != nullptr) {
            std::vector<Texture_graph_node*> interior;
            zone->collect_bake_interior(interior);
            interior.push_back(zone);
            for (Texture_graph_node* inner : interior) {
                add_resource(pass, *inner);
                if (const Texture_iterate_end_node* const inner_zone = dynamic_cast<const Texture_iterate_end_node*>(inner); inner_zone != nullptr) {
                    if (const std::shared_ptr<Texture_iterate_begin_node> begin = inner_zone->get_begin(); begin) {
                        add_resource(pass, *begin);
                    }
                }
            }
        }
        m_pass_of.emplace(&node, m_run.m_passes.size());
        m_run.m_passes.push_back(std::move(pass));
    }

    void add_reads(Pass& pass, const std::vector<Texture_graph_node*>& sources) const
    {
        for (Texture_graph_node* source : sources) {
            const auto found = m_resource_of.find(source);
            if (found == m_resource_of.end()) {
                continue; // a begin without its zone has no image
            }
            const std::size_t resource = found->second;
            if (
                (std::find(pass.writes.begin(), pass.writes.end(), resource) == pass.writes.end()) && // inside the zone
                (std::find(pass.reads.begin(),  pass.reads.end(),  resource) == pass.reads.end())
            ) {
                pass.reads.push_back(resource);
            }
        }
    }

    void add_output_passes(Texture_graph_node& output)
    {
        const std::size_t pass_count = output.get_bake_pass_count();
        m_run.m_outputs.push_back(Output{.node = &output, .unfinished_passes = pass_count});
        for (std::size_t i = 0; i < pass_count; ++i) {
            Pass pass{};
            pass.node   = &output;
            pass.index  = i;
            pass.texels = output.get_bake_pass_texels(i);
            std::vector<Texture_target_shape> shapes; // not of the pool: the bake stays
            output.collect_bake_pass_shapes(m_renderer, i, shapes);
            for (const Texture_target_shape& shape : shapes) {
                pass.writes.push_back(m_run.m_resources.size());
                m_run.m_resources.push_back(Resource{.byte_count = shape.get_byte_count(), .keep = true});
            }
            std::vector<Texture_graph_node*> sources;
            output.collect_bake_pass_sources(i, sources);
            add_reads(pass, sources);
            m_run.m_passes.push_back(std::move(pass));
        }
    }

    void schedule(const Graph_texture& graph_texture)
    {
        std::vector<Bake_schedule_resource> resources;
        resources.reserve(m_run.m_resources.size());
        std::size_t all_byte_count = 0;
        for (const Resource& resource : m_run.m_resources) {
            resources.push_back(Bake_schedule_resource{.byte_count = resource.byte_count, .keep = resource.keep});
            all_byte_count += resource.byte_count;
        }
        std::vector<Bake_schedule_pass> passes;
        passes.reserve(m_run.m_passes.size());
        for (const Pass& pass : m_run.m_passes) {
            std::size_t taken   = 0;
            std::size_t written = 0;
            for (const Texture_target_shape& shape : pass.shapes) {
                taken += shape.get_byte_count();
            }
            for (const std::size_t r : pass.writes) {
                written += m_run.m_resources[r].byte_count;
            }
            passes.push_back(Bake_schedule_pass{.reads = pass.reads, .writes = pass.writes, .scratch_byte_count = (taken > written) ? (taken - written) : 0u});
        }
        const Bake_schedule schedule = make_bake_schedule(resources, passes);
        std::vector<Pass> ordered;
        ordered.reserve(m_run.m_passes.size());
        for (const std::size_t p : schedule.order) {
            ordered.push_back(std::move(m_run.m_passes[p]));
        }
        if (schedule.order.size() != m_run.m_passes.size()) {
            log_graph_editor->error("Texture graph '{}': its {} bake passes have no order", graph_texture.get_name(), m_run.m_passes.size());
            for (Output& output : m_run.m_outputs) {
                output.unfinished_passes = 0;
            }
        }
        m_run.m_passes          = std::move(ordered);
        m_run.m_peak_byte_count = schedule.peak_byte_count;
        for (const Pass& pass : m_run.m_passes) {
            for (const std::size_t r : pass.reads) {
                ++m_run.m_resources[r].reader_count;
            }
        }
        log_graph_editor->info(
            "Texture graph '{}': bake of {} passes, {} textures of {} MiB, peak {} MiB{}",
            graph_texture.get_name(), m_run.m_passes.size(), m_run.m_resources.size(), to_mib(all_byte_count), to_mib(schedule.peak_byte_count),
            (schedule.lower_bound == schedule.peak_byte_count) ? std::string{} : fmt::format(" (no order is below {} MiB)", to_mib(schedule.lower_bound))
        );
    }

    Bake_run&                                                                 m_run;
    const Texture_renderer&                                                   m_renderer;
    std::vector<Texture_graph_node*>                                          m_nodes;  // that render a sampled texture
    Node_inputs                                                               m_inputs; // by rendering node
    std::unordered_map<Texture_graph_node*, Texture_iterate_end_node*>        m_zone_of; // by node inside a loop
    std::unordered_map<Texture_graph_node*, std::size_t>                      m_pass_of;
    std::unordered_map<Texture_graph_node*, std::size_t>                      m_resource_of;
};

Bake_run::Bake_run(
    const std::shared_ptr<Graph_texture>&             graph_texture,
    std::vector<std::shared_ptr<erhe::graph::Node>>&& held_nodes,
    const Texture_renderer&                           renderer
)
    : m_graph_texture{graph_texture}
    , m_held_nodes   {std::move(held_nodes)}
{
    ERHE_PROFILE_FUNCTION();

    // A graph that was shown before holds the textures of every node.
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        node->release_intermediates();
    }
    {
        const Scoped_bake_span span{"schedule", graph_texture->get_name()};
        Builder{*this, renderer}.build();
    }
    // From here on a request is one for another bake.
    for (const Output& output : m_outputs) {
        output.node->clear_preview_needs_render();
        output.node->begin_bake();
    }
}

Bake_run::~Bake_run() noexcept = default;

auto Bake_run::is_complete() const -> bool
{
    return m_next == m_passes.size();
}

auto Bake_run::holds(const erhe::graph::Node* const node) const -> bool
{
    return std::any_of(m_held_nodes.begin(), m_held_nodes.end(), [node](const std::shared_ptr<erhe::graph::Node>& held) -> bool { return held.get() == node; });
}

auto Bake_run::has_outputs() const -> bool
{
    return !m_outputs.empty();
}

auto Bake_run::get_graph_texture() const -> std::shared_ptr<Graph_texture>
{
    return m_graph_texture.lock();
}

auto Bake_run::reserve(const Pass& pass, Texture_target_pool& pool, const Bake_pace pace) const -> bool
{
    std::size_t kept_byte_count = 0; // final bakes, which are none of the pool's
    for (const Resource& resource : m_resources) {
        if (resource.written && (resource.node == nullptr)) {
            kept_byte_count += resource.byte_count;
        }
    }
    for (const std::size_t r : pass.writes) {
        kept_byte_count += (m_resources[r].node == nullptr) ? m_resources[r].byte_count : 0u;
    }
    const std::size_t limit = std::max(m_peak_byte_count, c_free_byte_count);
    const auto next_use = [this](const Texture_target_shape& shape) -> std::size_t {
        for (std::size_t i = m_next; i < m_passes.size(); ++i) {
            if (std::find(m_passes[i].shapes.begin(), m_passes[i].shapes.end(), shape) != m_passes[i].shapes.end()) {
                return i;
            }
        }
        return std::numeric_limits<std::size_t>::max();
    };
    for (;;) {
        const std::size_t retired = pool.get_retired_byte_count();
        const std::size_t total   = pool.get_byte_count() + pool.get_missing_byte_count(pass.shapes) + kept_byte_count;
        if (total <= limit) {
            return true;
        }
        if (((total - retired) <= limit) || !pool.evict(pass.shapes, next_use)) {
            return (retired == 0) || (pace == Bake_pace::whole);
        }
    }
}

void Bake_run::finish_pass(const Pass& pass, Texture_target_pool& pool)
{
    const auto release_unread = [this, &pool](const std::size_t r) -> void {
        const Resource& resource = m_resources[r];
        if ((resource.reader_count == 0) && !resource.keep && (resource.node != nullptr)) {
            resource.node->recycle_targets(pool);
        }
    };
    for (const std::size_t r : pass.writes) {
        m_resources[r].written = true;
        if (m_resources[r].node != nullptr) {
            drop_render_requests(*m_resources[r].node);
        }
    }
    for (const std::size_t r : pass.writes) {
        release_unread(r);
    }
    for (const std::size_t r : pass.reads) {
        --m_resources[r].reader_count;
        release_unread(r);
    }
    for (Output& output : m_outputs) {
        if ((output.node == pass.node) && (--output.unfinished_passes == 0)) {
            output.node->end_bake();
        }
    }
}

auto Bake_run::get_updated_pass_count() const -> std::size_t
{
    return m_updated_pass_count;
}

auto Bake_run::update(
    App_context&         context,
    Texture_renderer&    renderer,
    Texture_target_pool& pool,
    const Bake_pace      pace,
    Bake_gpu_timers*     gpu_timers
) -> Bake_run_stop
{
    ERHE_PROFILE_FUNCTION();

    if (!m_requested_programs) {
        // All at once, so their compiles run together.
        m_requested_programs = true;
        for (const Pass& pass : m_passes) {
            static_cast<void>(pass.node->request_bake_pass_programs(renderer, pass.index));
        }
    }
    m_updated_pass_count = 0;
    std::uint64_t texels = 0;
    while (m_next < m_passes.size()) {
        const Pass& pass = m_passes[m_next];
        if (!m_pass_continues) {
            if (pass.node->request_bake_pass_programs(renderer, pass.index) == Texture_program_state::pending) {
                return Bake_run_stop::programs;
            }
            if ((pace == Bake_pace::spread) && (texels != 0) && ((texels + pass.texels) > c_frame_texel_budget)) {
                return Bake_run_stop::budget;
            }
            if (!reserve(pass, pool, pace)) {
                return Bake_run_stop::memory;
            }
            for (const std::size_t r : pass.writes) {
                if (m_resources[r].node != nullptr) {
                    m_resources[r].node->clear_preview_needs_render();
                }
            }
        }
        const std::uint64_t deferred_before = renderer.get_deferred_render_count();
        {
            const Texture_renderer::Scoped_target_pool scoped_pool{renderer, pass.node->is_bake_output() ? nullptr : &pool};
            if (gpu_timers != nullptr) {
                const std::shared_ptr<Graph_texture> graph_texture = m_graph_texture.lock();
                gpu_timers->begin(
                    *context.current_command_buffer,
                    fmt::format("{} {} {}:{} {}", graph_texture ? graph_texture->get_name() : std::string{}, pass.node->get_name(), pass.node->get_id(), pass.index, pass.node->render_target_size())
                );
            }
            pass.node->render_bake_pass(context, renderer, pass.index);
            if (gpu_timers != nullptr) {
                gpu_timers->end(*context.current_command_buffer);
            }
        }
        if (renderer.get_deferred_render_count() != deferred_before) {
            return Bake_run_stop::programs; // a program is pending after all: the pass renders again
        }
        ++m_updated_pass_count;
        m_pass_continues = !pass.node->is_bake_output() && pass.node->has_run_in_progress();
        if (m_pass_continues) {
            return Bake_run_stop::budget;
        }
        texels += pass.texels;
        finish_pass(pass, pool);
        ++m_next;
    }
    return Bake_run_stop::complete;
}

void Bake_run::finish(Texture_target_pool& pool)
{
    const std::shared_ptr<Graph_texture> graph_texture = m_graph_texture.lock();
    if (graph_texture) {
        // Not through the passes: an evaluation may have removed their nodes.
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
            const bool incomplete = std::any_of(
                m_outputs.begin(), m_outputs.end(),
                [&node](const Output& output) -> bool { return (output.node == node.get()) && (output.unfinished_passes != 0); }
            );
            if (incomplete) {
                node->request_preview_render();
            }
        }
        if (is_complete()) {
            for (const Resource& resource : m_resources) {
                if (resource.keep && (resource.node != nullptr)) {
                    resource.node->recycle_targets(pool);
                }
            }
        }
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
            node->release_intermediates();
        }
    }
    if (!is_complete()) {
        pool.clear(); // what it lent went with the nodes
    }
    m_passes.clear();
    m_resources.clear();
    m_outputs.clear();
    m_next = 0;
}

} // namespace editor
