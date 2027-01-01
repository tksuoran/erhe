#include "operations/mesh_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "app_settings.hpp"
#include "items.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"
#include "tools/mesh_component_selection.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/node.hpp"

#include <geogram/basic/geofile.h>
#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_io.h>

#include <filesystem>
#include <shared_mutex>

using erhe::geometry::get_pointf;
using erhe::geometry::make_convex_hull;
using erhe::geometry::to_geo_mat4f;

namespace editor {

Mesh_operation::Mesh_operation(Mesh_operation_parameters&& parameters)
    : m_parameters{std::move(parameters)}
    , m_result_process_flags{
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
    }
{
}

auto Mesh_operation::describe_entries() const -> std::string
{
    std::stringstream ss;
    ss << fmt::format("[{}] ", get_serial());
    bool first = true;
    for (const auto& entry : m_entries) {
        if (first) {
            first = false;
        } else {
            ss << ", ";
        }
        ss << entry.scene_mesh->get_name();
    }
    return ss.str();
}

Mesh_operation::~Mesh_operation() noexcept = default;

void Mesh_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute Wait {}", describe());

    if (is_refused()) {
        return;
    }

    if (m_entries.empty()) {
        set_error("No mesh entries - selection may not contain meshes with geometry");
        log_operations->warn("Op Execute {} failed: {}", describe(), get_error());
        return;
    }
    Entry& first_entry = m_entries.front();
    erhe::scene::Mesh* first_mesh = first_entry.scene_mesh.get();
    if (first_mesh == nullptr) {
        set_error("First mesh entry is null");
        log_operations->warn("Op Execute {} failed: {}", describe(), get_error());
        return;
    }
    erhe::Item_host* item_host = first_mesh->get_item_host();
    if (item_host == nullptr) {
        set_error("Item host is null");
        log_operations->warn("Op Execute {} failed: {}", describe(), get_error());
        return;
    }
    const Scene_task_lock scene_lock{*item_host};
    // Queued by a task that finished after the scene closed.
    if (!scene_lock.is_scene_open()) {
        set_refused("the scene closed before the operation applied");
        return;
    }
    // The node may have lost its body and got a channel while the result was computed.
    for (const Entry& entry : m_entries) {
        if (entry.after.motion_mode == erhe::physics::Motion_mode::e_none) {
            continue;
        }
        std::string refusal = get_new_binding_refusal(context, *entry.scene_mesh, Physics_binding::rigid_body);
        if (!refusal.empty()) {
            set_refused(std::move(refusal));
            return;
        }
    }

    log_operations->trace("Op Execute Begin {}", describe());

    for (const auto& entry : m_entries) {
        swap_mesh_primitives(entry.scene_mesh, entry.after.primitives);
        restore_physics(*entry.scene_mesh, entry.after);
    }

    log_operations->trace("Op Execute End {}", describe());

    // Announce the geometry swap (eager housekeeping for the component-selection
    // store). Any entry for the old geometry simply goes dormant via is_live();
    // the subscriber only prunes entries that can no longer become live.
    for (const auto& entry : m_entries) {
        context.app_message_bus->mesh_geometry_changed.send_message(
            Mesh_geometry_changed_message{.mesh = entry.scene_mesh}
        );
    }

    // Move the mesh-component selection onto the components the operation produced
    // from the previously-selected ones (faces -> new faces, edges -> new edges,
    // vertices -> new vertices). The pre-operation entry stays in the store (now
    // dormant, addressed against the old Geometry which is held alive by
    // before.primitives), so undo revives it automatically and redo re-runs this -
    // find_or_create keeps it idempotent.
    if (context.mesh_component_selection != nullptr) {
        for (const auto& entry : m_entries) {
            for (const Entry::Selection_remap& remap : entry.selection_remaps) {
                context.mesh_component_selection->set_after_operation(
                    entry.scene_mesh,
                    remap.primitive_index,
                    remap.after_geometry,
                    remap.components.vertices,
                    remap.components.facets,
                    remap.components.edges
                );
            }
        }
    }
}

void Mesh_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo Wait {}", describe());

    if (m_entries.empty()) {
        log_operations->warn("Op Undo {} skipped: no entries", describe());
        return;
    }
    Entry& first_entry = m_entries.front();
    erhe::scene::Mesh* first_mesh = first_entry.scene_mesh.get();
    if (first_mesh == nullptr) { return; }
    erhe::Item_host* item_host = first_mesh->get_item_host();
    if (item_host == nullptr) { return; }
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};

    log_operations->trace("Op Undo Begin {}", describe());

    for (const auto& entry : m_entries) {
        swap_mesh_primitives(entry.scene_mesh, entry.before.primitives);
        restore_physics(*entry.scene_mesh, entry.before);
    }

    log_operations->trace("Op Undo End {}", describe());

    // Announce the geometry restore. The component-selection store re-binds the
    // original geometry (held alive by before.primitives), so any dormant entry
    // for it becomes live again automatically via is_live() - no restore needed.
    for (const auto& entry : m_entries) {
        context.app_message_bus->mesh_geometry_changed.send_message(
            Mesh_geometry_changed_message{.mesh = entry.scene_mesh}
        );
    }
}

void Mesh_operation::make_entries(
    const std::function<void(const erhe::geometry::Geometry& before_geometry, erhe::geometry::Geometry& after_geometry)> geometry_operation
)
{
    make_entries(
        [&geometry_operation](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&
        ) -> void {
            geometry_operation(before_geometry, after_geometry);
        }
    );
}

void Mesh_operation::make_entries(
    const std::function<void(const erhe::geometry::Geometry&, erhe::geometry::Geometry&, const Mesh_operation_source&)> geometry_operation
)
{
    make_entries(
        [&geometry_operation](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    source,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* /*remap_source*/,
            erhe::geometry::operation::Geometry_component_selection*       /*remap_destination*/
        ) -> void {
            geometry_operation(before_geometry, after_geometry, source);
        }
    );
}

void Mesh_operation::make_entries(
    const std::function<
        void(
            const erhe::geometry::Geometry&,
            erhe::geometry::Geometry&,
            const Mesh_operation_source&,
            const std::set<GEO::index_t>*,
            const erhe::geometry::operation::Geometry_component_selection*,
            erhe::geometry::operation::Geometry_component_selection*
        )
    > geometry_operation
)
{
    std::vector<Captured_mesh> captured_meshes;
    if (!capture_meshes(captured_meshes)) {
        return;
    }
    for (Captured_mesh& captured_mesh : captured_meshes) {
        make_entry(captured_mesh, geometry_operation);
        if (is_refused()) {
            m_entries.clear(); // all of the meshes or none
            return;
        }
        captured_mesh.primitives.clear(); // the geometry copies are large
    }
}

void Mesh_operation::make_entry(
    Captured_mesh& captured_mesh,
    const std::function<
        void(
            const erhe::geometry::Geometry&,
            erhe::geometry::Geometry&,
            const Mesh_operation_source&,
            const std::set<GEO::index_t>*,
            const erhe::geometry::operation::Geometry_component_selection*,
            erhe::geometry::operation::Geometry_component_selection*
        )
    >& geometry_operation
)
{
    Entry                            entry       = std::move(captured_mesh.entry);
    const erhe::physics::Motion_mode motion_mode = entry.before.motion_mode;

    for (const Captured_primitive& captured : captured_mesh.primitives) {
        const std::shared_ptr<erhe::geometry::Geometry>& before_geometry = captured.geometry;
        // A live mesh-component selection on this exact Geometry restricts the
        // operation to the selected facets (the snapshot was keyed by Geometry
        // identity on the main thread). No entry / empty set => whole mesh.
        const std::set<GEO::index_t>* selected_facets = nullptr;
        const auto facet_set_i = m_parameters.selected_facets.find(captured.source.scene_geometry);
        if ((facet_set_i != m_parameters.selected_facets.end()) && !facet_set_i->second.empty()) {
            selected_facets = &facet_set_i->second;
        }

        // Source component selection to remap onto the result (nullptr when this
        // primitive carries no live component selection). A selection-aware
        // operation fills remap_destination with the components produced from it.
        const erhe::geometry::operation::Geometry_component_selection* remap_source = nullptr;
        const auto component_i = m_parameters.component_selection.find(captured.source.scene_geometry);
        if ((component_i != m_parameters.component_selection.end()) && !component_i->second.is_empty()) {
            remap_source = &component_i->second;
        }
        erhe::geometry::operation::Geometry_component_selection remap_destination;

        auto after_geometry = std::make_shared<erhe::geometry::Geometry>();
        try {
            // The operation implementations reach geogram algorithms
            // (mesh_repair, CVT remesh/smooth, booleans, Delaunay)
            // which must not run concurrently with other geogram
            // invocations - deferred glTF finalize tasks and sibling
            // async operations run on other workers. See
            // erhe::geometry::geogram_lock(). Scoped to the geometry
            // operation only: the buffer-mesh / raytrace builds below
            // take their own (inner) locks. Skipped for operations
            // that lock internally exactly where Geogram is involved
            // (m_callback_requires_geogram_lock in the header).
            std::unique_lock<std::recursive_mutex> geogram_guard{erhe::geometry::geogram_lock(), std::defer_lock};
            if (m_callback_requires_geogram_lock) {
                geogram_guard.lock();
            }
            geometry_operation(*before_geometry.get(), *after_geometry.get(), captured.source, selected_facets, remap_source, &remap_destination);
        } catch (const erhe::geometry::Geogram_input_error& error) {
            set_refused(fmt::format("mesh '{}': {}", captured.source.name, error.what()));
            return;
        }
        if (is_refused()) { // by the callback
            return;
        }

        auto sanitize_warnings = after_geometry->sanitize();
        if (!sanitize_warnings.empty()) {
            // Save the input geometry that produced bad output for debugging
            const std::filesystem::path debug_dir{"debug_geometry"};
            std::filesystem::create_directories(debug_dir);
            const std::string& mesh_name = captured.source.name;
            std::string filename = fmt::format("before_op{}_{}_{}.geogram", get_serial(), describe(), mesh_name);
            for (char& c : filename) {
                if (c == ' ' || c == '(' || c == ')') c = '_';
            }
            const std::filesystem::path debug_path = debug_dir / filename;
            GEO::MeshIOFlags ioflags;
            ioflags.set_dimension(3);
            ioflags.set_attributes(GEO::MeshAttributesFlags::MESH_ALL_ATTRIBUTES);
            ioflags.set_elements(GEO::MeshElementsFlags::MESH_ALL_ELEMENTS);
            GEO::OutputGeoFile geofile{debug_path.string(), 3};
            if (GEO::mesh_save(before_geometry->get_mesh(), geofile, ioflags)) {
                log_operations->warn("{} mesh '{}' saved pre-operation geometry to {}", describe(), mesh_name, debug_path.string());
            }
            for (const auto& warning : sanitize_warnings) {
                log_operations->warn("{} mesh '{}' geometry sanitized: {}", describe(), mesh_name, warning);
            }
        }
        const std::string validation_error = after_geometry->validate();
        if (!validation_error.empty()) {
            set_refused(fmt::format("Geometry validation failed after sanitize: {}", validation_error));
            log_operations->warn("Op {} geometry validation failed after sanitize: {}", describe(), validation_error);
            return;
        }

        after_geometry->process({.flags = m_result_process_flags});

        std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(after_geometry);
        // The edited primitive keeps the LOD request of the one it
        // replaces; its build regenerates the chain.
        after_primitive->lod_settings = captured.lod_settings;
        if (!build_edit_primitive(*after_primitive, m_parameters.build_info, m_result_normal_style.value_or(captured.normal_style))) {
            set_refused(c_primitive_build_refusal);
            return;
        }
        entry.after.primitives.emplace_back(after_primitive, captured.material);

        // If this primitive carried a component selection that mapped to a
        // non-empty result, record it so execute() can move the selection onto
        // the newly created components. primitive_index is this primitive's slot
        // in the post-swap primitive list (== after.primitives index).
        if ((remap_source != nullptr) && !remap_destination.is_empty()) {
            entry.selection_remaps.push_back(
                Entry::Selection_remap{
                    .primitive_index = entry.after.primitives.size() - 1,
                    .after_geometry  = after_geometry,
                    .components      = std::move(remap_destination)
                }
            );
        }

        // Only a mesh that has a body gets its shape rebuilt; a mesh
        // without one gets none. A result with no hull leaves it without.
        const bool has_body = (motion_mode != erhe::physics::Motion_mode::e_none) && entry.before.collision_shape;
        if (has_body && has_physics_world(entry.scene_mesh->get_item_host())) {
            std::shared_ptr<erhe::physics::ICollision_shape> collision_shape = make_convex_hull_collision_shape(*after_geometry);
            if (collision_shape) {
                entry.after.collision_shape       = collision_shape;
                entry.after.collision_shape_scale = glm::vec3{1.0f};
                entry.after.motion_mode           = motion_mode;
            }
        }
    }
    add_entry(std::move(entry));
}

auto Mesh_operation::capture_meshes(std::vector<Captured_mesh>& out_meshes) -> bool
{
    if (m_parameters.items.empty()) {
        return false;
    }

    const std::shared_ptr<erhe::scene::Node> first_node = get<erhe::scene::Node>(m_parameters.items);
    if (!first_node) {
        return false;
    }

    erhe::Item_host* const item_host = first_node->get_item_host();
    if (item_host == nullptr) {
        set_refused("the mesh left its scene before the operation ran");
        return false;
    }
    const Scene_task_lock scene_lock{*item_host};
    if (!scene_lock.is_scene_open()) {
        set_refused("the scene closed before the operation ran");
        return false;
    }

#if !defined(NDEBUG)
    static_cast<Scene_root*>(item_host)->get_scene().sanity_check();
#endif

    for (const std::shared_ptr<erhe::Item_base>& item : m_parameters.items) {
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> scene_mesh = erhe::scene::get_mesh(node.get());
        if (!scene_mesh) {
            continue;
        }

        if (m_parameters.make_entry_node_callback) {
            m_parameters.make_entry_node_callback(node.get(), m_parameters);
        }

        Captured_mesh captured_mesh{
            .entry = Entry{
                .scene_mesh = scene_mesh,
                .before     = capture_physics(*scene_mesh)
            }
        };
        // capture_physics() records the physics state only; undo restores
        // these primitives, so they are part of the before version too.
        captured_mesh.entry.before.primitives = scene_mesh->get_primitives();

        for (const erhe::scene::Mesh_primitive& mesh_primitive : captured_mesh.entry.before.primitives) {
            const std::shared_ptr<erhe::primitive::Primitive_render_shape>& render_shape   = mesh_primitive.primitive->render_shape;
            const std::shared_ptr<erhe::geometry::Geometry>&                scene_geometry = render_shape->get_geometry();
            if (!scene_geometry) {
                continue;
            }
            // A copy: the main thread edits the scene's geometry in place (paint, vertex moves).
            std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>();
            {
                const std::shared_lock<std::shared_mutex> content_lock = scene_geometry->lock_content_for_read();
                geometry->copy_with_transform(*scene_geometry, to_geo_mat4f(glm::mat4{1.0f}));
            }
            captured_mesh.primitives.push_back(
                Captured_primitive{
                    .source = Mesh_operation_source{
                        .name            = scene_mesh->get_name(),
                        .world_from_node = scene_mesh->world_from_node(),
                        .node_from_world = scene_mesh->node_from_world(),
                        .transform       = m_parameters.transform,
                        .scene_geometry  = scene_geometry.get(),
                        .normal_style    = render_shape->get_normal_style()
                    },
                    .geometry     = std::move(geometry),
                    .material     = mesh_primitive.material,
                    .lod_settings = mesh_primitive.primitive->lod_settings,
                    .normal_style = render_shape->get_normal_style()
                }
            );
        }
        out_meshes.push_back(std::move(captured_mesh));
    }
    return true;
}

auto Mesh_operation::make_convex_hull_collision_shape(const erhe::geometry::Geometry& geometry) -> std::shared_ptr<erhe::physics::ICollision_shape>
{
    GEO::Mesh convex_hull{};
    // make_convex_hull() logs the reason when the geometry has no volume.
    if (!make_convex_hull(geometry.get_mesh(), convex_hull)) {
        return {};
    }
    std::vector<float> coordinates;
    coordinates.resize(convex_hull.vertices.nb() * 3);
    for (GEO::index_t vertex : convex_hull.vertices) {
        const GEO::vec3f p = get_pointf(convex_hull.vertices, vertex);
        coordinates[3 * vertex + 0] = p.x;
        coordinates[3 * vertex + 1] = p.y;
        coordinates[3 * vertex + 2] = p.z;
    }
    return erhe::physics::ICollision_shape::create_convex_hull_shape_shared(
        coordinates.data(),
        static_cast<int>(convex_hull.vertices.nb()),
        static_cast<int>(3 * sizeof(float))
    );
}

auto Mesh_operation::capture_physics(const erhe::scene::Node& node) -> Mesh_operation::Entry::Version
{
    Entry::Version version{};
    const std::optional<Node_physics_data> data = read_node_physics(node);
    if (!data.has_value()) {
        return version;
    }
    version.motion_mode     = data.value().motion_mode;
    const Node_physics_system* const system = find_node_physics_system(node);
    if (system != nullptr) {
        version.collision_shape       = system->get_source_collision_shape(node);
        version.collision_shape_scale = system->get_source_scale(node);
    }
    return version;
}

void Mesh_operation::restore_physics(erhe::scene::Node& node, const Mesh_operation::Entry::Version& version)
{
    Node_physics_system* const system = find_node_physics_system(node);
    if (system != nullptr) {
        system->set_collision_shape(node, version.collision_shape, version.collision_shape_scale);
    }
    if (version.motion_mode == erhe::physics::Motion_mode::e_none) {
        clear_node_physics(node);
    } else {
        node.set_value(Node_physics::motion_mode_property, version.motion_mode);
    }
}

void Mesh_operation::add_entry(Entry&& entry)
{
    m_entries.emplace_back(entry);
}

}
