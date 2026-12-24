#include "geometry_graph/nodes/geometry_source_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "scene/scene_root.hpp"
#include "items.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"

#include <geogram/mesh/mesh.h>

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <string_view>
#include <unordered_set>

namespace editor {

namespace {

// A hierarchy drag carries the mesh itself or a node holding one.
[[nodiscard]] auto dropped_scene_mesh(erhe::Item_base& item) -> std::shared_ptr<erhe::scene::Mesh>
{
    return erhe::scene::get_mesh(item.shared_from_this());
}

// Copy + graph-process a captured source geometry: the source is shared with
// the referenced item (brush / mesh primitive) and must not be mutated, and
// downstream operation nodes need connectivity / edges present.
[[nodiscard]] auto make_output_geometry(const std::shared_ptr<erhe::geometry::Geometry>& source) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>(source->get_name());
    GEO::mat4f identity;
    identity.load_identity();
    geometry->copy_with_transform(*source.get(), identity);
    process_for_graph(*geometry.get());
    return geometry;
}

void show_geometry_stats(const std::shared_ptr<erhe::geometry::Geometry>& geometry)
{
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    } else {
        graph_text_line();
        ImGui::TextUnformatted("(no geometry)");
    }
}

}

// Brush_geometry_node

Brush_geometry_node::Brush_geometry_node(App_context& context)
    : Geometry_graph_node{"Brush"}
    , m_context          {context}
{
    make_output_pin(Geometry_pin_key::geometry, "geometry");
    m_brush_reference.set_user_label("graph brush source node");
}

void Brush_geometry_node::set_brush(const std::shared_ptr<Brush>& brush)
{
    m_brush_reference.adopt(*m_context.asset_manager, brush);
    // Main thread: get_geometry() may lazily run the brush's geometry
    // generator, which is not safe on the evaluation worker.
    m_source_geometry = brush ? brush->get_geometry() : std::shared_ptr<erhe::geometry::Geometry>{};
    if (brush && !m_source_geometry) {
        log_graph_editor->warn("Brush '{}' has no geometry: the graph source node has no geometry", brush->get_name());
    }
    mark_dirty();
}

void Brush_geometry_node::resolve_reference()
{
    // Main thread only (the manager verifies). A successful resolve marks
    // the node dirty so the next evaluation picks up the captured geometry.
    if (m_brush_reference.get()) {
        if (!m_source_geometry) {
            const std::shared_ptr<Brush> brush = m_brush_reference.get_as<Brush>();
            if (brush) {
                m_source_geometry = brush->get_geometry();
            }
        }
        return;
    }
    if (m_brush_reference.get_key().name.empty()) {
        return;
    }
    m_brush_reference.resolve(*m_context.asset_manager, get_owning_scene_root().get());
    const std::shared_ptr<Brush> brush = m_brush_reference.get_as<Brush>();
    if (brush) {
        m_source_geometry = brush->get_geometry();
        mark_dirty();
    }
}

void Brush_geometry_node::prepare_for_evaluation()
{
    resolve_reference();
    if (!m_brush_reference.get() && !m_brush_reference.get_key().name.empty()) {
        log_graph_editor->warn("Brush_geometry_node: brush '{}' not found (unresolved asset reference)", m_brush_reference.get_key().name);
    }
}

auto Brush_geometry_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    if (!m_brush_reference.get_key().name.empty() && (!m_brush_reference.get_as<Brush>() || !m_source_geometry)) {
        return false;
    }
    inputs.add_geometry(m_source_geometry);
    return true;
}

void Brush_geometry_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    // Shadow clones copy the live node's captured geometry instead of
    // re-resolving: a shadow must not touch the asset manager or hold a
    // usership (it can be destroyed off the main thread).
    const Brush_geometry_node* live = dynamic_cast<const Brush_geometry_node*>(&live_node);
    if (live != nullptr) {
        m_source_geometry = live->m_source_geometry;
    }
}

void Brush_geometry_node::evaluate(Geometry_graph&)
{
    if (!m_source_geometry || (m_source_geometry->get_mesh().facets.nb() == 0)) {
        set_output(0, Geometry_payload{});
        return;
    }
    set_output(0, Geometry_payload{.value = make_output_geometry(m_source_geometry)});
}

void Brush_geometry_node::imgui()
{
    // Per-frame retry of a deferred / broken reference while the node is
    // visible (the R2 slot-resolve cadence; scene_local misses do not latch).
    resolve_reference();
    const std::shared_ptr<Brush> current_brush = m_brush_reference.get_as<Brush>();

    // Brush selection, from the owning asset's scene content library (single
    // scene fallback) - mirrors the output node's material picker.
    std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(get_owning_graph_mesh().get());
    if (!scene_root) {
        scene_root = m_context.app_scenes->get_single_scene_root();
    }
    if (scene_root) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (library) {
            const std::vector<std::shared_ptr<Brush>>& brushes = library->get_all<Brush>();
            if (!brushes.empty()) {
                char preview_buffer[128];
                const char* preview = reference_preview(
                    preview_buffer,
                    current_brush ? current_brush->get_name().c_str() : nullptr,
                    m_brush_reference.get_key().name,
                    "(no brush)"
                );
                graph_parameter_row("Brush");
                std::shared_ptr<Brush> picked{};
                if (imgui_item_combo("brush", brushes, current_brush, preview, picked, content_scale(), dropped_item_as<Brush>)) {
                    set_brush(picked);
                }
            }
        }
    }

    // The captured geometry is a snapshot; re-capture on demand.
    if (current_brush) {
        graph_line();
        if (ImGui::Button("Refresh")) {
            set_brush(current_brush);
        }
    }
    show_geometry_stats(m_source_geometry);
}

void Brush_geometry_node::write_parameters(nlohmann::json& out) const
{
    // The key is written even while unresolved, so a reference that never
    // resolved this session survives the next save (R4: no silent loss).
    const std::string& name = m_brush_reference.get_key().name;
    if (!name.empty()) {
        out["brush"] = name;
    }
}

void Brush_geometry_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("brush")) {
        // Store the key only; prepare_for_evaluation() resolves it.
        Asset_key key;
        key.scope = Asset_scope::scene_local;
        key.type  = Asset_type::brush;
        key.name  = in.value("brush", std::string{});
        m_brush_reference.set_key(key);
        m_source_geometry.reset();
    }
    mark_dirty();
}

// Scene_mesh_geometry_node

Scene_mesh_geometry_node::Scene_mesh_geometry_node(App_context& context)
    : Geometry_graph_node{"Scene Mesh"}
    , m_context          {context}
{
    make_input_pin(Geometry_pin_key::int_value, "primitive");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
    m_mesh_reference.set_user_label("graph scene mesh source node");
}

void Scene_mesh_geometry_node::set_mesh(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    m_mesh_reference.adopt(*m_context.asset_manager, mesh);
    capture_source_geometry();
    mark_dirty();
}

void Scene_mesh_geometry_node::capture_source_geometry()
{
    m_source_geometries.clear();
    const std::shared_ptr<erhe::scene::Mesh> mesh = m_mesh_reference.get_as<erhe::scene::Mesh>();
    if (!mesh) {
        return;
    }
    // One entry per mesh primitive (null where a primitive has no
    // render-shape geometry), so the "primitive" input indexes the mesh's
    // own primitive list. Main thread: get_geometry() may lazily build the
    // geometry (e.g. from an imported triangle soup), which is not safe on
    // the worker.
    bool any_geometry = false;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        std::shared_ptr<erhe::geometry::Geometry> geometry{};
        if (mesh_primitive.primitive && mesh_primitive.primitive->render_shape) {
            geometry = mesh_primitive.primitive->render_shape->get_geometry();
        }
        any_geometry = any_geometry || (geometry != nullptr);
        m_source_geometries.push_back(geometry);
    }
    if (!any_geometry) {
        log_graph_editor->warn("Scene_mesh_geometry_node: mesh '{}' has no primitive geometry", mesh->get_name());
    }
}

void Scene_mesh_geometry_node::resolve_reference()
{
    // Main thread only (the manager verifies). A successful resolve marks
    // the node dirty so the next evaluation picks up the captured geometry.
    if (m_mesh_reference.get()) {
        if (m_source_geometries.empty()) {
            capture_source_geometry();
        }
        return;
    }
    if (m_mesh_reference.get_key().name.empty()) {
        return;
    }
    m_mesh_reference.resolve(*m_context.asset_manager, get_owning_scene_root().get());
    if (m_mesh_reference.get()) {
        capture_source_geometry();
        mark_dirty();
    }
}

namespace {

auto producer_of_mesh(erhe::scene::Mesh& mesh) -> std::shared_ptr<Graph_mesh>
{
    const std::optional<Geometry_graph_mesh_data> own_binding = read_geometry_graph_mesh(mesh);
    if (own_binding.has_value()) {
        return own_binding->graph_mesh;
    }
    const std::shared_ptr<Scene_root> scene = get_hosting_scene_root(&mesh);
    const std::shared_ptr<erhe::scene::Node> parent = mesh.get_parent_node();
    if (!scene || !parent) {
        return {};
    }
    const Geometry_graph_mesh_entry* entry = scene->get_geometry_graph_mesh_system().find_entry(*parent);
    if ((entry == nullptr) || ((entry->mesh.get() != &mesh) && (entry->ghost_mesh.get() != &mesh))) {
        return {};
    }
    const std::optional<Geometry_graph_mesh_data> binding = read_geometry_graph_mesh(*parent);
    return binding.has_value() ? binding->graph_mesh : nullptr;
}

}

auto Scene_mesh_geometry_node::get_graph_mesh_producer() const -> std::shared_ptr<Graph_mesh>
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = m_mesh_reference.get_as<erhe::scene::Mesh>();
    if (mesh) {
        return producer_of_mesh(*mesh);
    }
    const std::shared_ptr<Scene_root> scene = get_owning_scene_root();
    const std::string_view mesh_name = m_mesh_reference.get_key().name;
    if (!scene || mesh_name.empty()) {
        return {};
    }
    // On scene load, generated children appear only after their graph publishes.
    erhe::scene::Mesh*            named_mesh = nullptr;
    std::shared_ptr<Graph_mesh> producer;
    bool                        ambiguous = false;
    scene->get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
        const std::string_view name = node->get_name();
        if (mesh_name == name) {
            named_mesh = dynamic_cast<erhe::scene::Mesh*>(node.get());
            if (named_mesh != nullptr) {
                return false;
            }
        }
        if (!mesh_name.starts_with(name)) {
            return true;
        }
        const std::string_view suffix = mesh_name.substr(name.size());
        if ((suffix != " Mesh") && (suffix != " Ghost Mesh")) {
            return true;
        }
        const std::optional<Geometry_graph_mesh_data> binding = read_geometry_graph_mesh(*node);
        if (binding.has_value() && binding->graph_mesh) {
            ambiguous = ambiguous || (producer && (producer != binding->graph_mesh));
            producer = binding->graph_mesh;
        }
        return true;
    });
    if (named_mesh != nullptr) {
        return producer_of_mesh(*named_mesh);
    }
    return ambiguous ? nullptr : producer;
}

namespace {

auto reaches_graph(const Graph_mesh& graph, const Graph_mesh& target, std::unordered_set<const Graph_mesh*>& seen) -> bool
{
    if (&graph == &target) {
        return true;
    }
    if (!seen.insert(&graph).second) {
        return false;
    }
    bool reaches = false;
    visit_geometry_graph_nodes(graph.nodes(), [&reaches, &target, &seen](Geometry_graph_node& node) {
        const Scene_mesh_geometry_node* source = dynamic_cast<const Scene_mesh_geometry_node*>(&node);
        if (reaches || (source == nullptr)) {
            return;
        }
        const std::shared_ptr<Graph_mesh> producer = source->get_graph_mesh_producer();
        reaches = producer && reaches_graph(*producer, target, seen);
    });
    return reaches;
}

auto creates_producer_cycle(const Scene_mesh_geometry_node& source, const Graph_mesh& producer) -> bool
{
    const std::shared_ptr<Graph_mesh> consumer = source.get_owning_graph_mesh();
    if (!consumer) {
        return false;
    }
    std::unordered_set<const Graph_mesh*> seen;
    return reaches_graph(producer, *consumer, seen);
}

}

void Scene_mesh_geometry_node::prepare_for_evaluation()
{
    resolve_reference();
    const std::shared_ptr<Graph_mesh> producer = get_graph_mesh_producer();
    m_producer_input_ready = !producer || ((producer->get_baked_revision() > 0) && !creates_producer_cycle(*this, *producer));
    if (producer && m_mesh_reference.get()) {
        std::vector<std::shared_ptr<erhe::geometry::Geometry>> previous = std::move(m_source_geometries);
        capture_source_geometry();
        if (previous != m_source_geometries) {
            mark_dirty();
        }
    }
    if (!m_mesh_reference.get() && !m_mesh_reference.get_key().name.empty()) {
        log_graph_editor->warn("Scene_mesh_geometry_node: mesh '{}' not found (unresolved asset reference)", m_mesh_reference.get_key().name);
    }
}

void Scene_mesh_geometry_node::on_graph_mesh_published(const Graph_mesh& graph)
{
    if ((get_graph_mesh_producer().get() == &graph) && !creates_producer_cycle(*this, graph)) {
        prepare_for_evaluation();
    }
}

auto Scene_mesh_geometry_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = m_mesh_reference.get_as<erhe::scene::Mesh>();
    if ((!mesh && !m_mesh_reference.get_key().name.empty()) || !m_producer_input_ready) {
        return false;
    }
    inputs.fields().add_uint_setting("primitive_count", m_source_geometries.size());
    for (const std::shared_ptr<erhe::geometry::Geometry>& geometry : m_source_geometries) {
        inputs.add_geometry(geometry);
    }
    return true;
}

void Scene_mesh_geometry_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    // Shadow clones copy the live node's captured geometry instead of
    // re-resolving: a shadow must not touch the asset manager or hold a
    // usership (it can be destroyed off the main thread).
    const Scene_mesh_geometry_node* live = dynamic_cast<const Scene_mesh_geometry_node*>(&live_node);
    if (live != nullptr) {
        m_source_geometries = live->m_source_geometries;
    }
}

void Scene_mesh_geometry_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    if (m_source_geometries.empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<erhe::geometry::Geometry>& source = m_source_geometries.at(static_cast<std::size_t>(get_primitive_index()));
    if (!source || (source->get_mesh().facets.nb() == 0)) {
        set_output(0, Geometry_payload{});
        return;
    }
    set_output(0, Geometry_payload{.value = make_output_geometry(source)});
}

auto Scene_mesh_geometry_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Scene_mesh_geometry_node");
    return s_id;
}

auto Scene_mesh_geometry_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<int> Scene_mesh_geometry_node::primitive_property =
    erhe::property::Property<int>::register_member(
        "primitive", Scene_mesh_geometry_node::property_owner_type(), &Scene_mesh_geometry_node::m_primitive_index,
        erhe::property::Property_metadata{
            .flags  = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui     = erhe::property::Property_ui{
                .group   = "Parameters",
                .tooltip = "Fallback primitive index; a linked \"primitive\" input overrides it at evaluation time",
                .label   = "Primitive"
            }
        },
        mark_node_dirty
    );

void Scene_mesh_geometry_node::unregistered_parameters_imgui(App_context&)
{
    // The mesh reference picker of the canvas UI, without the primitive
    // stepper (the generic "Primitive" row edits it).
    resolve_reference();
    const std::shared_ptr<erhe::scene::Mesh> current_mesh = m_mesh_reference.get_as<erhe::scene::Mesh>();
    std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(get_owning_graph_mesh().get());
    if (!scene_root) {
        scene_root = m_context.app_scenes->get_single_scene_root();
    }
    if (scene_root) {
        const erhe::scene::Mesh_layer* content_layer = scene_root->layers().content();
        if ((content_layer != nullptr) && !content_layer->meshes.empty()) {
            const std::vector<std::shared_ptr<erhe::scene::Mesh>>& meshes = content_layer->meshes;
            char preview_buffer[128];
            const char* preview = reference_preview(
                preview_buffer,
                current_mesh ? current_mesh->get_name().c_str() : nullptr,
                m_mesh_reference.get_key().name,
                "(no mesh)"
            );
            graph_parameter_row("Mesh");
            std::shared_ptr<erhe::scene::Mesh> picked{};
            if (imgui_item_combo("mesh", meshes, current_mesh, preview, picked, content_scale(), dropped_scene_mesh)) {
                set_mesh(picked);
            }
        }
    }
    if (current_mesh) {
        graph_line();
        if (ImGui::Button("Refresh")) {
            set_mesh(current_mesh);
        }
    }
}

auto Scene_mesh_geometry_node::get_primitive_index() const -> int
{
    return std::clamp(get_input(0).get_int(m_primitive_index), 0, std::max(static_cast<int>(m_source_geometries.size()) - 1, 0));
}

auto Scene_mesh_geometry_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {{primitive_property, 0, get_primitive_index()}});
}

void Scene_mesh_geometry_node::imgui()
{
    // Per-frame retry of a deferred / broken reference while the node is
    // visible (the R2 slot-resolve cadence; scene_local misses do not latch).
    resolve_reference();
    const std::shared_ptr<erhe::scene::Mesh> current_mesh = m_mesh_reference.get_as<erhe::scene::Mesh>();

    // Mesh selection, from the owning asset's scene (single scene fallback).
    std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(get_owning_graph_mesh().get());
    if (!scene_root) {
        scene_root = m_context.app_scenes->get_single_scene_root();
    }
    if (scene_root) {
        const erhe::scene::Mesh_layer* content_layer = scene_root->layers().content();
        if ((content_layer != nullptr) && !content_layer->meshes.empty()) {
            const std::vector<std::shared_ptr<erhe::scene::Mesh>>& meshes = content_layer->meshes;
            char preview_buffer[128];
            const char* preview = reference_preview(
                preview_buffer,
                current_mesh ? current_mesh->get_name().c_str() : nullptr,
                m_mesh_reference.get_key().name,
                "(no mesh)"
            );
            graph_parameter_row("Mesh");
            std::shared_ptr<erhe::scene::Mesh> picked{};
            if (imgui_item_combo("mesh", meshes, current_mesh, preview, picked, content_scale(), dropped_scene_mesh)) {
                set_mesh(picked);
            }
        }
    }

    // Primitive selection: the output carries exactly one primitive's
    // geometry. The stepper edits the fallback index; a linked "primitive"
    // input overrides it at evaluation time.
    std::shared_ptr<erhe::geometry::Geometry> selected_geometry{};
    if (!m_source_geometries.empty()) {
        const int primitive_count = static_cast<int>(m_source_geometries.size());
        m_primitive_index = std::clamp(m_primitive_index, 0, primitive_count - 1);
        const erhe::graph::Pin& pin             = get_input_pins()[0];
        const int               primitive_index = is_linked(pin) ? get_primitive_index() : m_primitive_index;
        char preview[32];
        snprintf(preview, sizeof(preview), "%d / %d", primitive_index + 1, primitive_count);
        graph_parameter_row("Primitive");
        graph_line_pin(pin);
        {
            const Graph_input_scope scope{pin};
            ImGui::SetNextItemWidth(graph_next_item_width(content_scale()));
            if (ImGui::BeginCombo("##primitive", preview)) {
                for (int i = 0; i < primitive_count; ++i) {
                    char label[32];
                    snprintf(label, sizeof(label), "%d", i + 1);
                    ImGui::PushID(i);
                    if (ImGui::Selectable(label, i == m_primitive_index) && (i != m_primitive_index)) {
                        m_primitive_index = i;
                        mark_dirty();
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            scope.record(primitive_index);
        }
        selected_geometry = m_source_geometries.at(static_cast<std::size_t>(primitive_index));
    }

    // The captured geometry is a snapshot; re-capture on demand (e.g. after
    // mesh edit operations).
    if (current_mesh) {
        graph_line();
        if (ImGui::Button("Refresh")) {
            set_mesh(current_mesh);
        }
    }
    show_geometry_stats(selected_geometry);
}

void Scene_mesh_geometry_node::write_parameters(nlohmann::json& out) const
{
    // The key is written even while unresolved (R4: no silent loss).
    const std::string& name = m_mesh_reference.get_key().name;
    if (!name.empty()) {
        out["mesh"] = name;
    }
    out["primitive"] = m_primitive_index;
}

void Scene_mesh_geometry_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("mesh")) {
        // Store the key only; resolution is deferred to the main thread.
        Asset_key key;
        key.scope = Asset_scope::scene_local;
        key.type  = Asset_type::mesh;
        key.name  = in.value("mesh", std::string{});
        m_mesh_reference.set_key(key);
        m_source_geometries.clear();
    }
    m_primitive_index = read_json_number(in, "primitive", m_primitive_index);
    mark_dirty();
}

}
