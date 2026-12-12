#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/texture_group_document.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"

#include <optional>

namespace editor {

Texture_graph_baker::Texture_graph_baker(App_context& app_context)
    : m_app_context{app_context}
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
    }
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

        m_renderer->begin_frame();
        // Render in topological order (the graph is sorted by evaluate_if_dirty()),
        // so a buffer node renders its texture before any downstream consumer that
        // samples it - including a buffer feeding another buffer.
        for (erhe::graph::Node* graph_node : graph_texture.graph().get_nodes()) {
            Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
            // preview_render_pending: composition changed, or (display-scaled
            // thumbnails) the on-canvas display size outgrew the texture (zoom).
            // Cleared first: a render that requests another one (a group's inner zone) keeps the request for the next frame.
            if ((node != nullptr) && node->preview_render_pending()) {
                node->clear_preview_needs_render();
                const std::uint64_t deferred_before = m_renderer->get_deferred_render_count();
                node->render_products(m_app_context, *m_renderer);
                if (m_renderer->get_deferred_render_count() != deferred_before) {
                    node->mark_program_wait();
                }
                rendered = true;
            }
        }
    }

    // After the bakes: a bake binds materials, which registers users too.
    if (graph_texture.take_users_changed()) {
        graph_texture.on_users_changed();
    }

    // The load request is compressed once a bake's frame is submitted: the
    // queue runs at the start of the next frame.
    if (rendered && graph_texture.has_compression_request() && (m_app_context.imgui_windows != nullptr)) {
        const std::weak_ptr<Graph_texture> weak_graph_texture = std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this());
        m_app_context.imgui_windows->queue(
            [this, weak_graph_texture]() {
                const std::shared_ptr<Graph_texture> target = weak_graph_texture.lock();
                if (!target || !m_app_context.app_scenes->is_host_registered(target->get_item_host())) {
                    return; // removed or its scene closed since the bake
                }
                if (!target->has_compression_request()) {
                    return; // compressed already, or a user edit cancelled the request
                }
                Bake_compression_report report{};
                compress_graph_texture(*target, report);
                if (report.bake_pending) {
                    log_textures->warn("Texture graph compression after load: '{}': {}; the request waits for the next bake", target->get_name(), report.error);
                    return;
                }
                target->clear_compression_request();
                if (!report.error.empty()) {
                    log_textures->warn("Texture graph compression after load: '{}': {}", target->get_name(), report.error);
                }
            }
        );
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

auto Texture_graph_baker::get_block_compressor() -> erhe::graphics::Block_compressor*
{
    return m_app_context.block_compressor;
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
    Texture_renderer* renderer = get_renderer();
    if (renderer == nullptr) {
        report.error = "no graphics device";
        return;
    }
    if (graph_texture.has_pending_bake()) {
        report.error        = "bake pending: the graph has not baked its last change yet; compress once it has";
        report.bake_pending = true;
        return;
    }
    erhe::graphics::Block_compressor* const block_compressor = get_block_compressor();
    if ((block_compressor == nullptr) || !block_compressor->is_available()) {
        report.error = "the GPU block compressor is unavailable on this graphics backend; the bakes stay uncompressed";
        return;
    }
    const std::optional<Block_family> family = get_block_family(*m_app_context.graphics_device);
    if (!family.has_value()) {
        report.error = "the device samples neither the BC nor the ASTC 4x4 formats of the bake policy; the bakes stay uncompressed";
        return;
    }
    report.family = family.value();

    // The bakes rendered in a frame whose render phase may still be in flight (frame pipelining).
    if (m_app_context.join_render_phase) {
        m_app_context.join_render_phase();
    }

    Bake_compressor compressor{*renderer, *block_compressor, family.value(), report};
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (Texture_output_node* output = dynamic_cast<Texture_output_node*>(node.get()); output != nullptr) {
            output->compress(compressor);
        } else if (Texture_material_output_node* material_output = dynamic_cast<Texture_material_output_node*>(node.get()); material_output != nullptr) {
            material_output->compress(compressor);
        }
    }
    if (!report.compressed.empty()) {
        graph_texture.clear_compression_request();
    } else {
        report.error = "no bake was compressed (no output node has a bake bound to a material slot, or every encode failed; see the log)";
    }
    log_textures->info(
        "Texture graph compression: '{}' {} bake(s) compressed ({})",
        graph_texture.get_name(), report.compressed.size(), c_str(report.family)
    );
}

} // namespace editor
