#include "texture_graph/material_maker_import_window.hpp"

#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/material_maker_file.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/texture_group_library.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "content_library/content_library.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/mesh_material_assign_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "terrain/terrain.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_file/file.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_window/window.hpp"

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_dialog.h>
#endif

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>

namespace editor {

namespace {

template <typename T>
[[nodiscard]] auto make_unique_library_name(const Content_library& library, const std::string& base) -> std::string
{
    const auto taken = [&library](const std::string& name) {
        for (const std::shared_ptr<T>& item : library.get_all<T>()) {
            if (item->get_name() == name) {
                return true;
            }
        }
        return false;
    };
    if (!taken(base)) {
        return base;
    }
    for (int i = 2; ; ++i) {
        std::string candidate = fmt::format("{} {}", base, i);
        if (!taken(candidate)) {
            return candidate;
        }
    }
}

#if defined(ERHE_WINDOW_LIBRARY_SDL)
void s_ptex_open_callback(void* userdata, const char* const* filelist, int)
{
    if ((filelist == nullptr) || (*filelist == nullptr)) {
        return; // an error or nothing chosen
    }
    const Dialog_user_data* user_data = static_cast<const Dialog_user_data*>(userdata);
    user_data->app_message_bus->material_maker_import.queue_message(
        Material_maker_import_message{.path = std::filesystem::path{*filelist}, .groups = user_data->groups}
    );
}
#endif

} // anonymous namespace

auto import_material_maker_file(
    App_context&                         context,
    Scene_root&                          scene_root,
    const Material_maker_import_request& request
) -> Material_maker_import_outcome
{
    Material_maker_import_outcome outcome;
    const std::string path_string = erhe::file::to_string(request.path);
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (!library) {
        outcome.error = "the scene has no content library";
        log_graph_editor->warn("Material Maker import of '{}' refused: {}", path_string, outcome.error);
        return outcome;
    }
    std::error_code error_code;
    const std::uintmax_t file_size = std::filesystem::file_size(request.path, error_code);
    if (error_code) {
        outcome.error = fmt::format("cannot read '{}': {}", path_string, error_code.message());
        log_graph_editor->warn("Material Maker import: {}", outcome.error);
        return outcome;
    }
    if (file_size > c_max_material_maker_file_size) {
        outcome.error = fmt::format("'{}' is {} bytes, over the limit of {}", path_string, file_size, c_max_material_maker_file_size);
        log_graph_editor->warn("Material Maker import: {}", outcome.error);
        return outcome;
    }
    const std::optional<std::string> text = erhe::file::read("Material Maker graph", request.path);
    if (!text.has_value()) {
        outcome.error = fmt::format("cannot read '{}'", path_string);
        log_graph_editor->warn("Material Maker import: {}", outcome.error);
        return outcome;
    }

    const std::string base_name = request.name.empty() ? erhe::file::to_string(request.path.stem()) : request.name;
    const std::string name      = make_unique_library_name<Graph_texture>(*library, base_name.empty() ? std::string{"Material Maker"} : base_name);

    Material_maker_import_options options;
    options.groups          = request.groups;
    options.name            = name;
    options.attribution     = request.attribution;
    options.graph_mesh_name = make_unique_library_name<Graph_mesh>(*library, fmt::format("{} SDF", name)); // D17
    if (request.material == Material_maker_import_material::create) {
        options.material_name = make_unique_library_name<erhe::primitive::Material>(*library, name);
    }
    options.find_library_group = [](const std::string_view type_name) -> const nlohmann::json* {
        const Texture_group_library_entry* entry = find_texture_group_library_entry(type_name);
        if (entry == nullptr) {
            return nullptr;
        }
        std::string read_error;
        return read_texture_group_library_asset(*entry, read_error); // a failed read is logged once by the library
    };
    Material_maker_import_result result = import_material_maker_graph_text(text.value(), options);
    outcome.report = std::move(result.report);
    if (!result.error.empty()) {
        outcome.error = fmt::format("'{}' refused: {}", path_string, result.error);
        log_graph_editor->warn("Material Maker import: {}", outcome.error);
        return outcome;
    }

    const std::shared_ptr<Graph_texture> graph_texture = std::make_shared<Graph_texture>(name);
    if (!read_graph_texture_graph(*graph_texture, result.texture_graph, context)) {
        outcome.error = fmt::format("the graph imported from '{}' did not load (logged above)", path_string);
        log_graph_editor->error("Material Maker import: {}", outcome.error);
        return outcome;
    }
    // The 3D SDF nodes: a Graph Mesh the sdf_render nodes name, not placed in the scene (D17).
    std::shared_ptr<Graph_mesh> graph_mesh;
    if (!result.geometry_graph.is_null()) {
        graph_mesh = std::make_shared<Graph_mesh>(options.graph_mesh_name);
        if (!read_graph_mesh_graph(*graph_mesh, result.geometry_graph, context)) {
            outcome.error = fmt::format("the geometry graph imported from '{}' did not load (logged above)", path_string);
            log_graph_editor->error("Material Maker import: {}", outcome.error);
            return outcome;
        }
    }
    // The Material the importer named in the material_output node; none for a graph without one.
    std::shared_ptr<erhe::primitive::Material> material;
    if (!options.material_name.empty()) {
        const bool has_material_output = std::any_of(
            graph_texture->nodes().begin(), graph_texture->nodes().end(),
            [](const std::shared_ptr<Texture_graph_node>& node) {
                return dynamic_cast<const Texture_material_output_node*>(node.get()) != nullptr;
            }
        );
        if (has_material_output) {
            material = std::make_shared<erhe::primitive::Material>(erhe::primitive::Material_create_info{.name = options.material_name});
        } else {
            outcome.report.notes.push_back(Material_maker_note{.node = {}, .text = "no Material is created: the graph has no material node"});
        }
    }
    // One undo entry adds every asset (D11); the Graph Mesh and the Material first, so the texture's first
    // evaluation finds them.
    Compound_operation::Parameters compound{};
    if (graph_mesh) {
        compound.operations.push_back(make_resource_insert_operation(context, library, graph_mesh, {}));
    }
    if (material) {
        compound.operations.push_back(make_resource_insert_operation(context, library, material, {}));
    }
    compound.operations.push_back(make_resource_insert_operation(context, library, graph_texture, {}));
    // D6: after the Material insert, so the library holds the Material when the assignment runs.
    bool assigns = false;
    if (request.assign_mesh) {
        if (!material) {
            outcome.report.notes.push_back(Material_maker_note{.node = {}, .text = "the assignment target is ignored: no Material is created"});
        } else {
            const std::shared_ptr<Mesh_material_assign_operation> assign = request.assign_primitive.has_value()
                ? make_mesh_material_assign_operation(request.assign_mesh, request.assign_primitive.value(), material)
                : make_mesh_material_assign_operation_for_all_primitives(request.assign_mesh, material);
            if (assign) {
                compound.operations.push_back(assign);
                assigns = true;
            } else {
                // The Material is new, so no primitive already has it.
                const std::size_t primitive_count = request.assign_mesh->get_primitives().size();
                const std::optional<std::string> refusal = terrain_part_refusal(*request.assign_mesh);
                const std::string reason = refusal.has_value()
                    ? refusal.value()
                    : (primitive_count == 0)
                        ? fmt::format("mesh '{}' has no primitives", request.assign_mesh->get_name())
                        : fmt::format("mesh '{}' has no primitive {} (it has {})", request.assign_mesh->get_name(), request.assign_primitive.value_or(0), primitive_count);
                outcome.report.notes.push_back(Material_maker_note{.node = {}, .text = fmt::format("the Material is not assigned: {}", reason)});
            }
        }
    }
    const std::shared_ptr<Operation> operation = (compound.operations.size() == 1)
        ? compound.operations.front()
        : std::static_pointer_cast<Operation>(std::make_shared<Compound_operation>(std::move(compound)));
    const Operation_outcome operation_outcome = context.operation_stack->execute_now(operation);
    if (operation_outcome == Operation_outcome::refused) {
        outcome.error = fmt::format("adding the imported assets was refused: {}", operation->get_error());
        log_graph_editor->warn("Material Maker import: {}", outcome.error);
        return outcome;
    }
    outcome.graph_texture = graph_texture;
    outcome.graph_mesh    = graph_mesh;
    outcome.material      = material;
    outcome.assigned      = assigns;

    log_graph_editor->info(
        "Material Maker import '{}' -> '{}'{}{}: {} erhe nodes and {} links ({} and {} in the geometry graph) from {} nodes and {} links; {} left out, {} links left out, {} approximate, {} notes",
        path_string, name, graph_mesh ? fmt::format(" and '{}'", graph_mesh->get_name()) : std::string{},
        material ? fmt::format(" and Material '{}'", material->get_name()) : std::string{},
        outcome.report.node_count, outcome.report.link_count, outcome.report.geometry_node_count, outcome.report.geometry_link_count,
        outcome.report.source_node_count, outcome.report.source_link_count,
        outcome.report.left_out.size(), outcome.report.left_out_links.size(),
        outcome.report.approximate.size(), outcome.report.notes.size()
    );
    // The full report is in the reply and the window; the log gets its first entries.
    constexpr std::size_t max_logged = 20;
    std::size_t logged = 0;
    const auto log_entry = [&logged](auto&& write) {
        if (logged < max_logged) {
            write();
        }
        ++logged;
    };
    for (const Material_maker_left_out_node& node : outcome.report.left_out) {
        log_entry([&] { log_graph_editor->info("Material Maker import: left out {} ({}): {} {}", node.name, node.mm_type, c_str(node.reason), node.detail); });
    }
    for (const Material_maker_left_out_link& link : outcome.report.left_out_links) {
        log_entry([&] { log_graph_editor->info("Material Maker import: left out link {}:{} -> {}:{}: {} {}", link.from, link.from_port, link.to, link.to_port, c_str(link.reason), link.detail); });
    }
    for (const Material_maker_approximate_node& node : outcome.report.approximate) {
        log_entry([&] { log_graph_editor->info("Material Maker import: approximate {} ({} as {}): {}", node.name, node.mm_type, node.erhe_type, node.reason); });
    }
    for (const Material_maker_note& note : outcome.report.notes) {
        log_entry([&] { log_graph_editor->info("Material Maker import: note {}: {}", note.node.empty() ? std::string{"graph"} : note.node, note.text); });
    }
    if (logged > max_logged) {
        log_graph_editor->info("Material Maker import: {} more report entries are in the Material Maker Import window and the MCP reply", logged - max_logged);
    }

    if (context.texture_graph_window != nullptr) {
        context.texture_graph_window->set_target(graph_texture);
    }
    return outcome;
}

Material_maker_import_window::Material_maker_import_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 context,
    App_message_bus&             app_message_bus
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Material Maker Import", "material_maker_import"}
    , m_context                {context}
{
    set_default_visibility(erhe::imgui::Window_visibility::hidden);
    m_import_subscription = app_message_bus.material_maker_import.subscribe(
        [this](Material_maker_import_message& message) {
            on_import_message(message);
        }
    );
}

void Material_maker_import_window::show_file_dialog()
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    const bool has_dialog = (m_context.context_window == nullptr) || !m_context.context_window->is_headless();
#else
    constexpr bool has_dialog = false;
#endif
    if (!has_dialog) {
        m_has_report = true;
        m_path.clear();
        m_graph_name.clear();
        m_error  = "There is no native file dialog in this build or run; import with the MCP tool texture_graph_import_material_maker";
        m_report = Material_maker_import_report{};
        show_window();
        return;
    }
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    SDL_DialogFileFilter filters[2];
    filters[0].name    = "Material Maker graphs";
    filters[0].pattern = "ptex";
    filters[1].name    = "All files";
    filters[1].pattern = "*";
    SDL_Window* window = (m_context.context_window != nullptr) ? static_cast<SDL_Window*>(m_context.context_window->get_sdl_window()) : nullptr;
    m_dialog_user_data = Dialog_user_data{.app_message_bus = m_context.app_message_bus, .groups = m_groups};
    SDL_ShowOpenFileDialog(s_ptex_open_callback, &m_dialog_user_data, window, filters, 2, nullptr, false);
#endif
}

// Runs in the message bus pump, outside the ImGui iteration.
void Material_maker_import_window::on_import_message(const Material_maker_import_message& message)
{
    m_has_report = true;
    m_path       = erhe::file::to_string(message.path);
    m_graph_name.clear();
    m_graph_mesh_name.clear();
    m_material_name.clear();
    m_assigned = false;
    m_assign_requested = static_cast<bool>(message.assign_mesh);
    m_error.clear();
    m_report = Material_maker_import_report{};

    std::shared_ptr<Scene_root> scene_root = message.scene_root;
    if (!scene_root) {
        scene_root = (m_context.selection != nullptr) ? m_context.selection->get_active_scene_root() : std::shared_ptr<Scene_root>{};
    }
    if (!scene_root && (m_context.app_scenes != nullptr) && !m_context.app_scenes->get_scene_roots().empty()) {
        scene_root = m_context.app_scenes->get_scene_roots().front();
    }
    bool scene_open = false;
    if (scene_root && (m_context.app_scenes != nullptr)) {
        const std::vector<std::shared_ptr<Scene_root>>& open_scenes = m_context.app_scenes->get_scene_roots();
        scene_open = (std::find(open_scenes.begin(), open_scenes.end(), scene_root) != open_scenes.end());
    }
    if (!scene_root) {
        m_error = "No scene to import into";
        log_graph_editor->warn("Material Maker import: {}", m_error);
    } else if (!scene_open) {
        m_error = fmt::format("the scene '{}' was closed", scene_root->get_name());
        log_graph_editor->warn("Material Maker import: {}", m_error);
    } else {
        Material_maker_import_request request{
            .path             = message.path,
            .material         = message.material,
            .groups           = message.groups,
            .assign_mesh      = message.assign_mesh,
            .assign_primitive = message.assign_primitive
        };
        // D7: the manifest record of the file's folder names and credits the asset.
        const std::optional<Material_maker_manifest_record> record = find_material_maker_manifest_record(message.path);
        if (record.has_value()) {
            request.name        = record->attribution.name;
            request.attribution = record->attribution;
        }
        Material_maker_import_outcome outcome = import_material_maker_file(m_context, *scene_root, request);
        m_error  = std::move(outcome.error);
        m_report = std::move(outcome.report);
        if (outcome.graph_texture) {
            m_graph_name = outcome.graph_texture->get_name();
        }
        if (outcome.graph_mesh) {
            m_graph_mesh_name = outcome.graph_mesh->get_name();
        }
        if (outcome.material) {
            m_material_name = outcome.material->get_name();
        }
        m_assigned = outcome.assigned;
    }
    show_window();
}

void Material_maker_import_window::imgui()
{
    static const char* const c_group_labels[] = {"Keep", "Flatten"};
    int group_index = (m_groups == Material_maker_group_mode::flatten) ? 1 : 0;
    if (ImGui::Combo("Groups", &group_index, c_group_labels, 2)) {
        m_groups = (group_index == 1) ? Material_maker_group_mode::flatten : Material_maker_group_mode::keep;
    }
    if (!m_has_report) {
        ImGui::TextUnformatted("No import yet. Import Material Maker Graph... in the Texture Graph window starts one.");
        return;
    }
    ImGui::TextWrapped("File: %s", m_path.c_str());
    if (!m_error.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        erhe::imgui::recorded_text(fmt::format("Not imported: {}", m_error));
        ImGui::PopTextWrapPos();
        return;
    }
    erhe::imgui::recorded_text(fmt::format("Graph Texture: {}", m_graph_name));
    if (!m_material_name.empty()) {
        erhe::imgui::recorded_text(fmt::format("Material: {}", m_material_name));
        if (m_assign_requested) {
            erhe::imgui::recorded_text(m_assigned ? "Material assigned to the target" : "Material not assigned");
        }
    }
    if (!m_graph_mesh_name.empty()) {
        ImGui::Text("Graph Mesh (3D SDF nodes): %s, nodes: %zu, links: %zu", m_graph_mesh_name.c_str(), m_report.geometry_node_count, m_report.geometry_link_count);
    }
    erhe::imgui::recorded_text(m_report.is_complete() ? "Complete" : "Partial");
    erhe::imgui::recorded_text(
        fmt::format(
            "erhe nodes: {}, links: {}   Material Maker nodes: {}, links: {}",
            m_report.node_count, m_report.link_count, m_report.source_node_count, m_report.source_link_count
        )
    );
    if (!m_report.left_out.empty() && ImGui::CollapsingHeader("Left-out nodes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const Material_maker_left_out_node& node : m_report.left_out) {
            ImGui::BulletText("%s (%s): %s %s", node.name.c_str(), node.mm_type.c_str(), c_str(node.reason), node.detail.c_str());
            for (const std::string& lost_input : node.lost_inputs) {
                ImGui::Indent();
                ImGui::Text("lost input %s", lost_input.c_str());
                ImGui::Unindent();
            }
        }
    }
    if (!m_report.left_out_links.empty() && ImGui::CollapsingHeader("Left-out links", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const Material_maker_left_out_link& link : m_report.left_out_links) {
            ImGui::BulletText(
                "%s:%d -> %s:%d: %s %s",
                link.from.c_str(), link.from_port, link.to.c_str(), link.to_port, c_str(link.reason), link.detail.c_str()
            );
        }
    }
    if (!m_report.approximate.empty() && ImGui::CollapsingHeader("Approximate nodes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const Material_maker_approximate_node& node : m_report.approximate) {
            ImGui::BulletText("%s (%s as %s): %s", node.name.c_str(), node.mm_type.c_str(), node.erhe_type.c_str(), node.reason.c_str());
        }
    }
    if (!m_report.notes.empty() && ImGui::CollapsingHeader("Notes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const Material_maker_note& note : m_report.notes) {
            ImGui::BulletText("%s: %s", note.node.empty() ? "graph" : note.node.c_str(), note.text.c_str());
        }
    }
}

} // namespace editor
