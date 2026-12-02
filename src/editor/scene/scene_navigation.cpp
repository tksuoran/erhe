#include "scene/scene_navigation.hpp"

#include "editor_item_bits.hpp"
#include "editor_log.hpp"
#include "navigation/make_navigation_build_settings.hpp"
#include "scene/navigation_visualization.hpp"
#include "scene/scene_root.hpp"
#include "scene/static_mesh_set.hpp"
#include "terrain/terrain.hpp"
#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"

#include "erhe_hash/content_hash.hpp"
#include "erhe_item/item_flags.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <span>

namespace editor {

namespace {

// A mesh that would be navigation input if it entered after the build (the job also tests bounds, physics and animation);
// a terrain's chunk is its terrain's input.
[[nodiscard]] auto is_input_candidate(const erhe::scene::Mesh& mesh) -> bool
{
    return (find_chunk_terrain(mesh) == nullptr) && is_navigation_input_admitted(mesh, mesh.get_flag_bits()) && !mesh.skin;
}

[[nodiscard]] auto shapes_equal(const erhe::scene::Mesh& mesh, const std::vector<std::shared_ptr<const erhe::primitive::Primitive_render_shape>>& shapes) -> bool
{
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh.get_primitives();
    if (primitives.size() != shapes.size()) {
        return false;
    }
    for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
        const erhe::primitive::Primitive_render_shape* const shape = primitives[i].primitive ? primitives[i].primitive->render_shape.get() : nullptr;
        if (shape != shapes[i].get()) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto hash_terrain_navigation_content(const erhe::terrain::Terrain_data& data) -> Navigation_shape_hash
{
    const erhe::hash::Content_hash heights     = data.hash_heights();
    const erhe::hash::Content_hash walkability = data.hash_walkability();
    erhe::hash::Xxh3_128_hasher hasher;
    hasher.update_u64_le(std::bit_cast<std::uint32_t>(data.get_sample_spacing()));
    hasher.update_u64_le(static_cast<std::uint64_t>(data.get_region_size()));
    hasher.update(std::as_bytes(std::span<const std::uint8_t>{heights.bytes}));
    hasher.update(std::as_bytes(std::span<const std::uint8_t>{walkability.bytes}));
    return Navigation_shape_hash{.known = true, .bytes = hasher.finish().bytes};
}

auto make_terrain_navigation_uid(const Terrain& terrain) -> std::string
{
    return fmt::format("{:016x}", terrain.get_storage_id());
}

auto is_terrain_navigation_input(const Terrain& terrain) -> bool
{
    for (const auto& [coordinate, chunk] : terrain.get_chunks()) {
        if (chunk.mesh) {
            return is_navigation_input_admitted(*chunk.mesh, chunk.mesh->get_flag_bits());
        }
    }
    return false;
}

auto is_navigation_input_flag_admitted(const uint64_t flag_bits) -> bool
{
    return
        ((flag_bits & erhe::Item_flags::content)            != 0) &&
        ((flag_bits & erhe::Item_flags::visible)            != 0) &&
        ((flag_bits & erhe::Item_flags::render_proxy)       == 0) &&
        ((flag_bits & erhe::Item_flags::session_only)       == 0) &&
        ((flag_bits & Editor_item_flags::world_space_form)  == 0) &&
        ((flag_bits & Editor_item_flags::pass_through)      == 0);
}

auto is_navigation_input_despite_session_only(const erhe::scene::Mesh& mesh) -> bool
{
    return find_chunk_terrain(mesh) != nullptr;
}

auto is_navigation_input_admitted(const erhe::scene::Mesh& mesh, const uint64_t flag_bits) -> bool
{
    if (is_navigation_input_flag_admitted(flag_bits)) {
        return true;
    }
    // The flags first: only a session_only content mesh that is no render proxy reaches the hierarchy read (a terrain's
    // chunks, draw-mode cards), and an async load's worker registers none of those.
    return
        ((flag_bits & erhe::Item_flags::session_only) != 0) &&
        is_navigation_input_flag_admitted(flag_bits & ~erhe::Item_flags::session_only) &&
        is_navigation_input_despite_session_only(mesh);
}

auto is_navigation_input_mesh(const erhe::scene::Mesh& mesh, const std::unordered_set<const erhe::scene::Node*>& animated_nodes) -> bool
{
    // The PVS static set (doc/editor/pvs.md D3) with translucent meshes.
    return
        is_navigation_input_admitted(mesh, mesh.get_flag_bits()) &&
        !mesh.skin &&
        mesh.get_aabb_world().is_valid_3d() &&
        !is_moved_by_physics(mesh) &&
        !is_animated(mesh, animated_nodes);
}

auto are_navigation_build_settings_equal(const Navigation_build_settings& lhs, const Navigation_build_settings& rhs) -> bool
{
    return
        (lhs.cell_size               == rhs.cell_size              ) &&
        (lhs.cell_height             == rhs.cell_height            ) &&
        (lhs.agent_height            == rhs.agent_height           ) &&
        (lhs.agent_radius            == rhs.agent_radius           ) &&
        (lhs.agent_max_climb         == rhs.agent_max_climb        ) &&
        (lhs.agent_max_slope         == rhs.agent_max_slope        ) &&
        (lhs.region_min_size         == rhs.region_min_size        ) &&
        (lhs.region_merge_size       == rhs.region_merge_size      ) &&
        (lhs.partitioning            == rhs.partitioning           ) &&
        (lhs.edge_max_length         == rhs.edge_max_length        ) &&
        (lhs.edge_max_error          == rhs.edge_max_error         ) &&
        (lhs.verts_per_poly          == rhs.verts_per_poly         ) &&
        (lhs.detail_sample_distance  == rhs.detail_sample_distance ) &&
        (lhs.detail_sample_max_error == rhs.detail_sample_max_error) &&
        (lhs.tile_size               == rhs.tile_size              ) &&
        (lhs.region_min              == rhs.region_min             ) &&
        (lhs.region_max              == rhs.region_max             ) &&
        (lhs.terrain_slope_radius    == rhs.terrain_slope_radius   ) &&
        (lhs.keep_span_tops          == rhs.keep_span_tops         );
}

auto are_navigation_inputs_equal(const std::span<const Navigation_input_entry> lhs, const std::span<const Navigation_input_entry> rhs) -> bool
{
    if (lhs.size() != rhs.size()) {
        return false;
    }
    // In any order: an undo of a removal registers the mesh again at the end of its layer.
    std::unordered_map<std::size_t, const Navigation_input_entry*> rhs_entries;
    for (const Navigation_input_entry& entry : rhs) {
        rhs_entries.emplace(entry.item_id, &entry);
    }
    for (const Navigation_input_entry& entry : lhs) {
        if ((entry.item_id == 0) || !entry.shapes_known) {
            return false;
        }
        const std::unordered_map<std::size_t, const Navigation_input_entry*>::const_iterator i = rhs_entries.find(entry.item_id);
        if (
            (i == rhs_entries.end()) ||
            !i->second->shapes_known ||
            (i->second->kind != entry.kind) ||
            (i->second->root_from_node != entry.root_from_node) ||
            (i->second->shapes != entry.shapes) ||
            (i->second->content_hash != entry.content_hash)
        ) {
            return false;
        }
    }
    return true;
}

auto are_navigation_seeds_equal(const std::span<const Navigation_seed> lhs, const std::span<const Navigation_seed> rhs) -> bool
{
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (const Navigation_seed& seed : lhs) {
        const auto match = std::find_if(rhs.begin(), rhs.end(), [&seed](const Navigation_seed& other) {
            return (other.node_id == seed.node_id) && (other.point == seed.point);
        });
        if (match == rhs.end()) {
            return false;
        }
    }
    return true;
}

Scene_navigation::Scene_navigation(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
    update_status_text_locked();
}

Scene_navigation::~Scene_navigation() noexcept = default;

auto Scene_navigation::root_relative(const erhe::scene::Node& node) const -> glm::mat4
{
    // The input collection's formula: an unmoved node gives the same bits.
    const std::shared_ptr<erhe::scene::Node> root = m_scene_root.get_scene().get_root_node();
    if (!root) {
        return node.world_from_node();
    }
    return glm::inverse(root->world_from_node()) * node.world_from_node();
}

void Scene_navigation::collect_current_seeds(std::vector<Navigation_seed>& out_seeds) const
{
    out_seeds.clear();
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    m_scene_root.get_navigation_seed_nodes(nodes);
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        out_seeds.push_back(Navigation_seed{
            .node         = node,
            .node_id      = node->get_id(),
            .name         = node->get_name(),
            .uid          = node->get_gltf_uid(),
            .point        = get_navigation_seed_point(m_scene_root, *node)
        });
    }
}

void Scene_navigation::install(
    std::shared_ptr<Navigation_mesh>      mesh,
    std::vector<Navigation_seed_result>&& seed_results,
    const Navigation_build_settings&      settings,
    std::vector<Navigation_seed>&&        seeds,
    std::vector<Navigation_input_entry>&& input,
    Navigation_build_statistics&&         statistics,
    std::shared_ptr<erhe::scene::Mesh>    span_tops_mesh,
    std::shared_ptr<erhe::scene::Node>    visualization
)
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_mesh           = std::move(mesh);
        m_span_tops_mesh = std::move(span_tops_mesh);
        m_seed_results = std::move(seed_results);
        m_settings     = settings;
        m_seeds        = std::move(seeds);
        m_input        = std::move(input);
        m_statistics   = std::move(statistics);
        m_input_states.clear();
        for (const Navigation_input_entry& entry : m_input) {
            m_input_states.insert_or_assign(entry.item_id, Input_state{.root_from_node = entry.root_from_node, .shapes = entry.shapes, .content_hash = entry.content_hash});
        }
        m_invalid_count       = 0;
        m_missing_input_count = 0;
        m_added_items.clear();
        m_staleness = Navigation_staleness{};
        ++m_build_count;
        ++m_flood_count;
        observe_seeds_locked();
        update_status_text_locked();
    }
    replace_visualization(std::move(visualization));
    m_scene_root.on_navigation_mesh_changed();
}

void Scene_navigation::install_loaded(
    std::shared_ptr<Navigation_mesh>                          mesh,
    std::vector<Navigation_seed_result>&&                     seed_results,
    const Navigation_build_settings&                          settings,
    std::vector<Navigation_seed>&&                            seeds,
    std::vector<Navigation_input_entry>&&                     input,
    const std::span<const std::shared_ptr<erhe::scene::Node>> input_nodes,
    std::unordered_set<std::size_t>&&                         added_items,
    Navigation_build_statistics&&                             statistics,
    const Navigation_item_state&                              item,
    std::shared_ptr<erhe::scene::Node>                        visualization
)
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_mesh         = std::move(mesh);
        m_span_tops_mesh.reset(); // a read mesh holds no span tops
        m_seed_results = std::move(seed_results);
        m_settings     = settings;
        m_seeds        = std::move(seeds);
        m_input        = std::move(input);
        m_statistics   = std::move(statistics);
        m_input_states.clear();
        m_invalid_count       = 0;
        m_missing_input_count = 0;
        for (std::size_t i = 0, end = m_input.size(); i < end; ++i) {
            const Navigation_input_entry&            entry = m_input[i];
            const std::shared_ptr<erhe::scene::Node> node  = (i < input_nodes.size()) ? input_nodes[i] : std::shared_ptr<erhe::scene::Node>{};
            if (!node || (entry.item_id == 0)) {
                ++m_missing_input_count;
                continue;
            }
            Input_state state{.root_from_node = entry.root_from_node, .shapes = entry.shapes, .content_hash = entry.content_hash, .shapes_known = entry.shapes_known};
            state.transform_matches = (root_relative(*node) == state.root_from_node);
            if (entry.kind == Navigation_input_kind::terrain) {
                const Terrain& terrain = static_cast<const Terrain&>(*node);
                state.admitted        = is_terrain_navigation_input(terrain);
                state.content_matches = (hash_terrain_navigation_content(terrain.get_data()) == state.content_hash);
            } else {
                const erhe::scene::Mesh& input_mesh = static_cast<const erhe::scene::Mesh&>(*node);
                state.shapes_match = state.shapes_known && shapes_equal(input_mesh, state.shapes);
                state.admitted     = is_navigation_input_admitted(input_mesh, input_mesh.get_flag_bits());
            }
            if (!state.is_valid()) {
                ++m_invalid_count;
            }
            m_input_states.insert_or_assign(entry.item_id, std::move(state));
        }
        m_added_items = std::move(added_items);
        m_staleness   = Navigation_staleness{};
        m_staleness.geometry_changed = (m_invalid_count > 0) || (m_missing_input_count > 0) || !m_added_items.empty();
        m_item = item;
        observe_seeds_locked();
        update_status_text_locked();
    }
    replace_visualization(std::move(visualization));
    // The saved settings and seeds against the opened scene's.
    on_export_settings_changed(m_scene_root.get_scene_settings().export_settings);
    on_seeds_changed();
    m_scene_root.on_navigation_mesh_changed();
}

auto Scene_navigation::install_flood(
    const std::shared_ptr<Navigation_mesh>& mesh,
    const std::span<const uint8_t>          reachable,
    std::vector<Navigation_seed_result>&&   seed_results,
    const Navigation_build_settings&        settings,
    std::vector<Navigation_seed>&&          seeds,
    const double                            flood_ms,
    std::shared_ptr<erhe::scene::Node>      visualization
) -> bool
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_mesh || (m_mesh != mesh)) {
            return false;
        }
        m_mesh->set_reachable(reachable);
        m_seed_results = std::move(seed_results);
        // Only the seed search extents may differ: the rest is what the mesh was built with.
        m_settings.seed_search_radius = settings.seed_search_radius;
        m_settings.seed_search_height = settings.seed_search_height;
        m_seeds                       = std::move(seeds);
        m_statistics.flood_ms         = flood_ms;
        m_staleness.seeds_changed     = false;
        ++m_flood_count;
        observe_seeds_locked();
        update_status_text_locked();
    }
    replace_visualization(std::move(visualization));
    m_scene_root.on_navigation_mesh_changed();
    return true;
}

void Scene_navigation::clear()
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_mesh.reset();
        m_span_tops_mesh.reset();
        m_seed_results.clear();
        m_settings = Navigation_build_settings{};
        m_seeds.clear();
        m_input.clear();
        m_statistics = Navigation_build_statistics{};
        m_input_states.clear();
        m_invalid_count       = 0;
        m_missing_input_count = 0;
        m_added_items.clear();
        m_seed_observers.clear();
        m_staleness = Navigation_staleness{};
        update_status_text_locked();
    }
    replace_visualization({});
    m_scene_root.on_navigation_mesh_changed();
}

auto Scene_navigation::paint_polygons(
    const std::shared_ptr<Navigation_mesh>& mesh,
    const std::span<const uint32_t>         polygons,
    const Navigation_area                   area,
    std::vector<Navigation_area_change>&    out_changes
) -> std::size_t
{
    std::size_t changed = 0;
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_mesh || (m_mesh != mesh)) {
            return 0;
        }
        const std::span<const Navigation_polygon> mesh_polygons = m_mesh->get_polygons();
        for (const uint32_t polygon : polygons) {
            const Navigation_area before = mesh_polygons[polygon].area_type;
            if (m_mesh->set_polygon_area(polygon, area)) {
                out_changes.push_back(Navigation_area_change{.polygon = polygon, .before = before, .after = area});
                ++changed;
            }
        }
        if (changed > 0) {
            reflood_locked();
        }
    }
    // Outside the mutex: the characters' mutex is taken inside it on the fixed step's path.
    if (changed > 0) {
        m_scene_root.on_navigation_mesh_changed();
    }
    return changed;
}

auto Scene_navigation::apply_area_changes(
    const std::shared_ptr<Navigation_mesh>&       mesh,
    const std::span<const Navigation_area_change> changes,
    const Navigation_paint_side                   side
) -> bool
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_mesh || (m_mesh != mesh)) {
            return false;
        }
        for (const Navigation_area_change& change : changes) {
            const Navigation_area area = (side == Navigation_paint_side::before) ? change.before : change.after;
            changed = m_mesh->set_polygon_area(change.polygon, area) || changed;
        }
        if (changed) {
            reflood_locked();
        }
    }
    if (changed) {
        m_scene_root.on_navigation_mesh_changed();
    }
    return true;
}

void Scene_navigation::reflood_locked()
{
    m_mesh->update_islands();
    m_seed_point_scratch.clear();
    for (const Navigation_seed& seed : m_seeds) {
        m_seed_point_scratch.push_back(seed.point);
    }
    // Every seed may have failed (its ground painted blocked): the polygons are then all unreachable.
    static_cast<void>(m_mesh->mark_reachable(m_seed_point_scratch, m_settings.get_seed_search_half_extents(), m_seed_results));
    update_status_text_locked();
}

void Scene_navigation::rebuild_visualization(App_context& context)
{
    // Only the main thread changes the mesh, so it is read outside the lock.
    const std::shared_ptr<Navigation_mesh> mesh = get_mesh();
    if (!mesh) {
        return;
    }
    const std::span<const Navigation_polygon> polygons = mesh->get_polygons();
    std::vector<uint8_t> reachable(polygons.size(), uint8_t{0});
    for (std::size_t i = 0, end = polygons.size(); i < end; ++i) {
        reachable[i] = polygons[i].reachable ? uint8_t{1} : uint8_t{0};
    }
    replace_visualization(make_navigation_visualization(context, *mesh, reachable));
}

void Scene_navigation::set_item(const Navigation_item_state& item)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_item = item;
}

void Scene_navigation::clear_item()
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_item.reset();
}

void Scene_navigation::replace_visualization(std::shared_ptr<erhe::scene::Node> visualization)
{
    std::shared_ptr<erhe::scene::Node> previous;
    std::shared_ptr<erhe::scene::Mesh> span_tops_mesh;
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        previous        = std::move(m_visualization);
        m_visualization = visualization;
        span_tops_mesh  = m_span_tops_mesh;
    }
    if (!previous && !visualization) {
        return;
    }
    const std::shared_ptr<erhe::scene::Node> root = m_scene_root.get_scene().get_root_node();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{m_scene_root.item_host_mutex};
    if (previous) {
        previous->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    }
    // The span tops do not change with a flood or a paint: the one mesh moves to the new node.
    if (span_tops_mesh) {
        erhe::scene::set_mesh_parent(span_tops_mesh, visualization);
    }
    if (visualization && root) {
        visualization->set_parent(root);
    }
}

void Scene_navigation::observe_seeds_locked()
{
    m_seed_observers.clear();
    for (const Navigation_seed& seed : m_seeds) {
        const std::shared_ptr<erhe::scene::Node> node = seed.node.lock();
        if (!node) {
            continue;
        }
        // A built seed that moves (or moves back, an undo) changes "seeds changed".
        m_seed_observers.push_back(node->add_transform_observer([this](erhe::scene::Xformable&) {
            on_seeds_changed();
        }));
    }
}

template <typename F>
void Scene_navigation::change_input_locked(const std::size_t item_id, F&& change)
{
    const std::unordered_map<std::size_t, Input_state>::iterator i = m_input_states.find(item_id);
    if (i == m_input_states.end()) {
        return;
    }
    Input_state& state = i->second;
    const bool was_valid = state.is_valid();
    change(state);
    const bool is_valid = state.is_valid();
    if (was_valid && !is_valid) {
        ++m_invalid_count;
    } else if (!was_valid && is_valid) {
        --m_invalid_count;
    }
    update_geometry_changed_locked();
}

void Scene_navigation::update_geometry_changed_locked()
{
    const bool geometry_changed = (m_invalid_count > 0) || (m_missing_input_count > 0) || !m_added_items.empty();
    if (geometry_changed != m_staleness.geometry_changed) {
        m_staleness.geometry_changed = geometry_changed;
        update_status_text_locked();
    }
}

void Scene_navigation::on_mesh_transform_changed(const erhe::scene::Mesh& mesh)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    // A chunk moves with its terrain, whose transform the entry holds.
    const Terrain* const terrain = find_chunk_terrain(mesh);
    if (terrain != nullptr) {
        change_input_locked(terrain->get_id(), [this, terrain](Input_state& state) {
            state.transform_matches = (root_relative(*terrain) == state.root_from_node);
        });
        return;
    }
    change_input_locked(mesh.get_id(), [this, &mesh](Input_state& state) {
        state.transform_matches = (root_relative(mesh) == state.root_from_node);
    });
}

void Scene_navigation::on_mesh_primitives_changed(const erhe::scene::Mesh& mesh)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    // A chunk is not an entry: its rebuilds follow the terrain's content (on_terrain_content_changed()).
    change_input_locked(mesh.get_id(), [&mesh](Input_state& state) {
        state.shapes_match = state.shapes_known && shapes_equal(mesh, state.shapes);
    });
}

void Scene_navigation::on_mesh_registered(const erhe::scene::Mesh& mesh)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    if (!m_input_states.contains(mesh.get_id())) {
        if (is_input_candidate(mesh)) {
            m_added_items.insert(mesh.get_id());
            update_geometry_changed_locked();
        }
        return;
    }
    // The hooks of a mesh outside the scene do not reach here: its placement, primitives and flags are read again as it enters.
    change_input_locked(mesh.get_id(), [this, &mesh](Input_state& state) {
        state.registered        = true;
        state.transform_matches = (root_relative(mesh) == state.root_from_node);
        state.shapes_match      = state.shapes_known && shapes_equal(mesh, state.shapes);
        state.admitted          = is_navigation_input_admitted(mesh, mesh.get_flag_bits());
    });
}

void Scene_navigation::on_mesh_unregistered(const erhe::scene::Mesh& mesh)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    if (m_added_items.erase(mesh.get_id()) > 0) {
        update_geometry_changed_locked();
        return;
    }
    change_input_locked(mesh.get_id(), [](Input_state& state) {
        state.registered = false;
    });
}

void Scene_navigation::on_mesh_flags_changed(const erhe::scene::Mesh& mesh, const uint64_t old_flag_bits, const uint64_t new_flag_bits)
{
    // Hover and selection bits change often: only an admission change is followed.
    const bool was_admitted = is_navigation_input_admitted(mesh, old_flag_bits);
    const bool is_admitted  = is_navigation_input_admitted(mesh, new_flag_bits);
    if (was_admitted == is_admitted) {
        return;
    }
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh || (mesh.get_item_host() != static_cast<const erhe::Item_host*>(&m_scene_root))) {
        return;
    }
    // The chunks share their terrain's visibility: a chunk's admission is the terrain's.
    const Terrain* const terrain = find_chunk_terrain(mesh);
    const std::size_t    item_id = (terrain != nullptr) ? terrain->get_id() : mesh.get_id();
    if (m_input_states.contains(item_id)) {
        change_input_locked(item_id, [is_admitted](Input_state& state) {
            state.admitted = is_admitted;
        });
        return;
    }
    // An item the build did not read enters the input when admitted (shown), and leaves it again when not.
    if (is_admitted && !mesh.skin) {
        m_added_items.insert(item_id);
    } else {
        m_added_items.erase(item_id);
    }
    update_geometry_changed_locked();
}

void Scene_navigation::on_terrain_registered(const Terrain& terrain)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    if (!m_input_states.contains(terrain.get_id())) {
        // A new terrain has its chunks built after it enters; its regions make it input.
        if (terrain.is_visible() && (terrain.get_data().get_region_count() > 0)) {
            m_added_items.insert(terrain.get_id());
            update_geometry_changed_locked();
        }
        return;
    }
    change_input_locked(terrain.get_id(), [this, &terrain](Input_state& state) {
        state.registered        = true;
        state.transform_matches = (root_relative(terrain) == state.root_from_node);
        state.content_matches   = (hash_terrain_navigation_content(terrain.get_data()) == state.content_hash);
    });
}

void Scene_navigation::on_terrain_unregistered(const Terrain& terrain)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    if (m_added_items.erase(terrain.get_id()) > 0) {
        update_geometry_changed_locked();
        return;
    }
    change_input_locked(terrain.get_id(), [](Input_state& state) {
        state.registered = false;
    });
}

void Scene_navigation::on_terrain_content_changed(const Terrain& terrain)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh || !m_input_states.contains(terrain.get_id())) {
        return;
    }
    const Navigation_shape_hash current = hash_terrain_navigation_content(terrain.get_data());
    change_input_locked(terrain.get_id(), [&current](Input_state& state) {
        state.content_matches = (state.content_hash == current);
    });
}

void Scene_navigation::on_export_settings_changed(const std::optional<Scene_export_settings>& export_settings)
{
    // Without export settings no build can run: the installed mesh matches no settings.
    const std::optional<Navigation_build_settings> settings = export_settings.has_value()
        ? std::optional<Navigation_build_settings>{make_navigation_build_settings(export_settings->navigation)}
        : std::optional<Navigation_build_settings>{};
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    const bool settings_changed = !settings.has_value() || !are_navigation_build_settings_equal(settings.value(), m_settings);
    if (settings_changed != m_staleness.settings_changed) {
        m_staleness.settings_changed = settings_changed;
        update_status_text_locked();
    }
}

void Scene_navigation::on_seeds_changed()
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_mesh) {
            return;
        }
    }
    // Read outside m_mutex: the seed list has its own mutex in Scene_root.
    std::vector<Navigation_seed> current;
    collect_current_seeds(current);
    update_seeds_changed(current);
}

void Scene_navigation::update_seeds_changed(const std::span<const Navigation_seed> current)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_mesh) {
        return;
    }
    const bool seeds_changed = !are_navigation_seeds_equal(current, m_seeds);
    if (seeds_changed != m_staleness.seeds_changed) {
        m_staleness.seeds_changed = seeds_changed;
        update_status_text_locked();
    }
}

void Scene_navigation::update_status_text_locked()
{
    if (!m_mesh) {
        m_status_text = "No navigation mesh";
        return;
    }
    const Navigation_totals totals = m_mesh->get_totals();
    m_status_text = fmt::format(
        "{} polygons ({} reachable), {} islands ({} reachable), {:.1f} of {:.1f} m2 reachable, {} tiles, {:.0f} ms",
        totals.polygon_count, totals.reachable_polygon_count, totals.island_count, totals.reachable_island_count, totals.reachable_area, totals.total_area,
        m_statistics.tile_count, m_statistics.build_ms + m_statistics.flood_ms
    );
    if (totals.steep_polygon_count > 0) {
        m_status_text += fmt::format(", {} steep polygons of {:.1f} m2", totals.steep_polygon_count, totals.steep_area);
    }
    if (totals.blocked_polygon_count > 0) {
        m_status_text += fmt::format(", {} blocked polygons of {:.1f} m2", totals.blocked_polygon_count, totals.blocked_area);
    }
    if (m_statistics.skipped_mesh_count > 0) {
        m_status_text += fmt::format(", {} meshes without triangles", m_statistics.skipped_mesh_count);
    }
    const Navigation_span_tops* const span_tops = m_mesh->get_span_tops();
    if (span_tops != nullptr) {
        const double kib = static_cast<double>(span_tops->get_byte_count()) / 1024.0;
        m_status_text += (kib < 1024.0)
            ? fmt::format(", {} span tops kept ({:.0f} KB)", span_tops->span_count, kib)
            : fmt::format(", {} span tops kept ({:.1f} MB)", span_tops->span_count, kib / 1024.0);
    }
    if (m_staleness.is_stale()) {
        std::string reasons;
        const std::array<bool, 3>        holds  {m_staleness.geometry_changed, m_staleness.settings_changed, m_staleness.seeds_changed};
        const std::array<const char*, 3> reason {"geometry changed", "settings changed", "seeds changed"};
        for (std::size_t i = 0; i < holds.size(); ++i) {
            if (holds[i]) {
                reasons += reasons.empty() ? std::string{reason[i]} : fmt::format(", {}", reason[i]);
            }
        }
        m_status_text += " - stale: " + reasons;
    }
}

auto Scene_navigation::get_mesh() const -> std::shared_ptr<Navigation_mesh>
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_mesh;
}

auto Scene_navigation::get_visualization() const -> std::shared_ptr<erhe::scene::Node>
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_visualization;
}

auto Scene_navigation::get_status() const -> Navigation_status
{
    std::lock_guard<std::mutex> lock{m_mutex};
    const Navigation_span_tops* const span_tops = m_mesh ? m_mesh->get_span_tops() : nullptr;
    return Navigation_status{
        .available   = static_cast<bool>(m_mesh),
        .staleness   = m_staleness,
        .totals      = m_mesh ? m_mesh->get_totals() : Navigation_totals{},
        .statistics  = m_statistics,
        .build_count = m_build_count,
        .flood_count = m_flood_count,
        .item        = m_item,
        .span_tops   = (span_tops != nullptr)
            ? Navigation_span_top_summary{
                .kept        = true,
                .span_count  = span_tops->span_count,
                .area_counts = span_tops->area_counts,
                .tile_count  = span_tops->tiles.size(),
                .bytes       = span_tops->get_byte_count()
            }
            : Navigation_span_top_summary{}
    };
}

auto Scene_navigation::is_current(const Navigation_build_settings& settings) const -> bool
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return
        m_mesh &&
        !m_staleness.is_stale() &&
        (m_settings.get_seed_search_half_extents() == settings.get_seed_search_half_extents());
}

auto Scene_navigation::get_status_text() const -> std::string
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_status_text;
}

auto Scene_navigation::get_settings() const -> Navigation_build_settings
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_settings;
}

void Scene_navigation::get_seeds(std::vector<Navigation_seed>& out_seeds) const
{
    std::lock_guard<std::mutex> lock{m_mutex};
    out_seeds = m_seeds;
}

void Scene_navigation::get_seed_results(std::vector<Navigation_seed_result>& out_results) const
{
    std::lock_guard<std::mutex> lock{m_mutex};
    out_results = m_seed_results;
}

void Scene_navigation::get_input(std::vector<Navigation_input_entry>& out_input) const
{
    std::lock_guard<std::mutex> lock{m_mutex};
    out_input = m_input;
}

auto Scene_navigation::get_statistics() const -> Navigation_build_statistics
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_statistics;
}

auto Scene_navigation::get_item() const -> std::optional<Navigation_item_state>
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_item;
}

}
