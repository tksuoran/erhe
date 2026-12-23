#include "level/level_queries.hpp"

#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shapes.hpp"
#include "level/kit_shape_library.hpp"
#include "level/surface_snap_search.hpp"
#include "editor_item_bits.hpp"
#include "scene/collision_shape_from_mesh.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/node_raytrace_mask.hpp"
#include "scene/scene_root.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "navigation/navigation_mesh.hpp"
#   include "scene/scene_navigation.hpp"
#endif

#include "erhe_math/curve_path.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/transform.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/ray.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <optional>
#include <utility>

namespace editor {

namespace {

constexpr float        c_max_distance  = 10000.0f;
constexpr float        c_rise_tolerance = c_surface_snap_tolerance;
// A face whose normal is this close to perpendicular to the snap direction is parallel to the line: no crossing.
constexpr float        c_parallel_cosine = 1.0e-6f;
// A line's rays reach this far past the search window, so a hit at its end is seen.
constexpr float        c_window_margin   = 1.0e-3f;
// A ray starts at least this far back from its base point, so a flat piece reaches the surface it rests on.
constexpr float        c_min_ray_height = 1.0e-3f;
// Surfaces this close to the nearest one along a ray are at the same place; one total order picks the normal.
constexpr float        c_tie_distance   = 1.0e-4f;
// A snap turning the piece less than this (1 - cosine of the turn) leaves its rotation as it is.
constexpr float        c_turn_tolerance = 1.0e-6f;
// Half width of the navigation query box around a height map hit.
constexpr float        c_walkable_half_width   = 0.05f;
// A nearest navigation point this close horizontally is over the polygon.
constexpr float        c_walkable_over_polygon = 1.0e-3f;

[[nodiscard]] auto by_id(const std::shared_ptr<erhe::scene::Mesh>& lhs, const std::shared_ptr<erhe::scene::Mesh>& rhs) -> bool
{
    return lhs->get_id() < rhs->get_id();
}

[[nodiscard]] auto get_hit_mesh(const erhe::raytrace::Hit& hit) -> const erhe::scene::Mesh*
{
    const erhe::scene::Raytrace_primitive* const raytrace_primitive = (hit.instance != nullptr)
        ? static_cast<const erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data())
        : nullptr;
    return (raytrace_primitive != nullptr) ? raytrace_primitive->mesh : nullptr;
}

// A mesh whose faces are surfaces: a content mesh that is neither excluded, pass_through (water: what rests or snaps
// passes through it to what is below) nor foliage, and one of `only` when that is not empty. Every surface ray and
// search of this file asks it.
[[nodiscard]] auto is_surface_mesh(
    const erhe::scene::Mesh* const                  mesh,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const std::span<const erhe::scene::Mesh* const> only = {}
) -> bool
{
    return
        (mesh != nullptr) &&
        ((mesh->get_flag_bits() & (Editor_item_flags::pass_through | Editor_item_flags::foliage)) == 0) &&
        (std::find(excluded.begin(), excluded.end(), mesh) == excluded.end()) &&
        (only.empty() || (std::find(only.begin(), only.end(), mesh) != only.end()));
}

// A surface is a front face (its normal faces the ray) of a surface mesh.
class Surface_hit_filter : public erhe::raytrace::IHit_filter
{
public:
    Surface_hit_filter(const glm::vec3 direction, const std::span<const erhe::scene::Mesh* const> excluded)
        : m_direction{direction}
        , m_excluded {excluded}
    {
    }

    [[nodiscard]] auto accept(const erhe::raytrace::Hit& candidate) const -> bool override
    {
        if (!(glm::dot(candidate.normal, m_direction) < 0.0f)) {
            return false;
        }
        // A hit without a mesh is no content surface (and cast_surface_ray() reads the mesh from the instance).
        return is_surface_mesh(get_hit_mesh(candidate), m_excluded);
    }

private:
    glm::vec3                                 m_direction;
    std::span<const erhe::scene::Mesh* const> m_excluded;
};

// The key of the D7.3 tie order: the normal most against the ray first, then the normal's components.
[[nodiscard]] auto tie_key(const glm::vec3 normal, const glm::vec3 direction) -> std::array<float, 4>
{
    // Quantized so normals equal up to rounding compare by their components alone.
    const float against = std::round(-glm::dot(normal, direction) * 1.0e5f);
    return std::array<float, 4>{against, normal.x, normal.y, normal.z};
}

// The nearest surface along the ray between min_distance and max_distance (D7.4, height map).
[[nodiscard]] auto cast_surface_ray(
    erhe::raytrace::IScene&                         rt_scene,
    const glm::vec3                                 origin,
    const glm::vec3                                 direction,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const float                                     min_distance,
    const float                                     max_distance
) -> Surface_ray_hit
{
    const Surface_hit_filter filter{direction, excluded};
    erhe::raytrace::Ray ray{
        .origin    = origin,
        .t_near    = min_distance,
        .direction = direction,
        .time      = 0.0f,
        .t_far     = max_distance,
        .mask      = Raytrace_node_mask::content,
        .id        = 0,
        .flags     = 0,
        .filter    = &filter
    };
    erhe::raytrace::Hit hit;
    rt_scene.intersect(ray, hit);
    if (hit.instance == nullptr) {
        return Surface_ray_hit{};
    }
    // The hit normal is the unnormalized geometric normal.
    const float length = glm::length(hit.normal);
    const erhe::scene::Raytrace_primitive* const raytrace_primitive = static_cast<const erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data());
    return Surface_ray_hit{
        .found           = true,
        .distance        = ray.t_far,
        .position        = origin + ray.t_far * direction,
        .normal          = (length > 0.0f) ? (hit.normal / length) : -direction,
        .mesh            = get_hit_mesh(hit),
        .primitive_index = (raytrace_primitive != nullptr) ? raytrace_primitive->primitive_index : static_cast<std::size_t>(-1),
        .rt_geometry     = hit.geometry,
        .triangle_id     = hit.triangle_id
    };
}

class Surface_distance
{
public:
    bool  found   {false};
    float distance{0.0f}; // from the base along the direction; negative when the base is below the surface
};

// The support rays of D7.4: from the top face over each base point of the footprint, the smallest distance from the
// base to a hit.
[[nodiscard]] auto find_snap_distance(
    erhe::raytrace::IScene&                         rt_scene,
    const erhe::math::Aabb&                         local_bounds,
    const Surface_pose&                             start,
    const glm::vec3                                 direction,
    const std::span<const erhe::scene::Mesh* const> excluded
) -> Surface_distance
{
    const Surface_base_frame frame = get_surface_base_frame(start.rotation, start.scale, direction);
    Surface_distance         result{};
    for (const glm::vec3& point : get_base_points(get_footprint_bounds(local_bounds, start.scale, frame), frame)) {
        // Each ray starts at the top face above its base point, so a sunk piece rises.
        const glm::vec3       base   = get_world_point(start, point);
        const glm::vec3       top    = get_world_point(start, get_top_point(local_bounds, frame, point));
        const float           back   = glm::dot(base - top, direction);
        const glm::vec3       origin = top - (std::max(0.0f, c_min_ray_height - back) * direction);
        const Surface_ray_hit hit    = cast_surface_ray(rt_scene, origin, direction, excluded, c_rise_tolerance, c_max_distance);
        if (!hit.found) {
            continue;
        }
        const float distance = hit.distance - glm::dot(base - origin, direction);
        if (!result.found || (distance < result.distance)) {
            result.distance = distance;
            result.found    = true;
        }
    }
    return result;
}

// Faces of content meshes that are not excluded and not parallel to the snap direction.
[[nodiscard]] auto read_hit_face(
    const erhe::raytrace::Hit&                      candidate,
    const glm::vec3                                 direction,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const std::span<const erhe::scene::Mesh* const> only,
    glm::vec3&                                      out_normal
) -> bool
{
    const float length = glm::length(candidate.normal);
    if (!(length > 0.0f)) {
        return false;
    }
    out_normal = candidate.normal / length;
    if (std::abs(glm::dot(out_normal, direction)) < c_parallel_cosine) {
        return false;
    }
    return is_surface_mesh(get_hit_mesh(candidate), excluded, only);
}

// Rejects every candidate, so one traversal sees every face on the ray within its interval, and appends each.
class Hit_point_recorder : public erhe::raytrace::IHit_filter
{
public:
    Hit_point_recorder(
        const glm::vec3                                 direction,
        const float                                     height_sign,
        const std::span<const erhe::scene::Mesh* const> excluded,
        const std::span<const erhe::scene::Mesh* const> only,
        std::vector<Surface_hit_point>&                 out_hits
    )
        : m_direction  {direction}
        , m_height_sign{height_sign}
        , m_excluded   {excluded}
        , m_only       {only}
        , m_hits       {out_hits}
    {
    }

    [[nodiscard]] auto accept(const erhe::raytrace::Hit& candidate) const -> bool override
    {
        glm::vec3 normal{};
        if (read_hit_face(candidate, m_direction, m_excluded, m_only, normal)) {
            m_hits.push_back(
                Surface_hit_point{
                    .height  = m_height_sign * candidate.t,
                    .surface = (glm::dot(normal, m_direction) < 0.0f),
                    .normal  = normal,
                    .mesh    = get_hit_mesh(candidate)
                }
            );
        }
        return false;
    }

private:
    glm::vec3                                 m_direction;
    float                                     m_height_sign;
    std::span<const erhe::scene::Mesh* const> m_excluded;
    std::span<const erhe::scene::Mesh* const> m_only;
    std::vector<Surface_hit_point>&           m_hits;
};

// The hits from forward_distance along the direction to backward_distance plus span against it (D7.3), one ray from the
// base each way so heights near the base keep their precision; cleared and filled.
void gather_line(
    erhe::raytrace::IScene&                         rt_scene,
    const glm::vec3                                 base,
    const glm::vec3                                 direction,
    const Surface_search_window                     window,
    const float                                     span,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const std::span<const erhe::scene::Mesh* const> only,
    std::vector<Surface_hit_point>&                 out_hits
)
{
    out_hits.clear();
    for (const float sign : {1.0f, -1.0f}) {
        const Hit_point_recorder recorder{direction, sign, excluded, only, out_hits};
        const float reach = ((sign > 0.0f) ? (std::max(0.0f, window.backward_distance) + span) : std::max(0.0f, window.forward_distance)) + c_window_margin;
        erhe::raytrace::Ray ray{
            .origin    = base,
            .t_near    = 0.0f,
            .direction = -sign * direction,
            .time      = 0.0f,
            .t_far     = reach,
            .mask      = Raytrace_node_mask::content,
            .id        = 0,
            .flags     = 0,
            .filter    = &recorder
        };
        erhe::raytrace::Hit hit;
        static_cast<void>(rt_scene.intersect(ray, hit));
    }
}

constexpr std::size_t c_no_hit = static_cast<std::size_t>(-1);

// The index of the surface hit at the resting height on the line by the tie order (D7.3); c_no_hit when none.
[[nodiscard]] auto get_snapped_hit(const Surface_line& line, const float height, const glm::vec3 direction) -> std::size_t
{
    std::size_t best{c_no_hit};
    for (std::size_t i = 0, end = line.hits.size(); i < end; ++i) {
        const Surface_hit_point& hit = line.hits[i];
        if (!hit.surface || (std::abs(hit.height - height) > c_tie_distance)) {
            continue;
        }
        if ((best == c_no_hit) || (tie_key(hit.normal, direction) > tie_key(line.hits[best].normal, direction))) {
            best = i;
        }
    }
    return best;
}

// The normal of the surface hits at the resting height on the line, by the tie order (D7.3).
[[nodiscard]] auto get_snapped_normal(const Surface_line& line, const float height, const glm::vec3 direction) -> glm::vec3
{
    const std::size_t hit = get_snapped_hit(line, height, direction);
    return (hit != c_no_hit) ? line.hits[hit].normal : -direction;
}

// Persistent buffers of find_surface_placement() on one thread; nothing it calls places a surface again.
class Surface_search_scratch
{
public:
    std::array<std::vector<Surface_hit_point>, 5> hits;
    std::array<Surface_line, 5>                   lines;
};

// The first face seen from the front along a downward ray, within max_distance.
[[nodiscard]] auto cast_height_ray(erhe::raytrace::IScene& rt_scene, const glm::vec3 origin, const float max_distance) -> Surface_ray_hit
{
    return cast_surface_ray(rt_scene, origin, glm::vec3{0.0f, -1.0f, 0.0f}, {}, 0.0f, max_distance);
}

} // anonymous namespace

auto mesh_local_bounds(const erhe::scene::Mesh& mesh) -> erhe::math::Aabb
{
    return mesh_local_bounds(std::span<const erhe::scene::Mesh_primitive>{mesh.get_primitives()});
}

auto mesh_local_bounds(const std::span<const erhe::scene::Mesh_primitive> primitives) -> erhe::math::Aabb
{
    erhe::math::Aabb bounds{};
    for (const erhe::scene::Mesh_primitive& mesh_primitive : primitives) {
        if (!mesh_primitive.primitive) {
            continue;
        }
        const erhe::math::Aabb primitive_bounds = mesh_primitive.primitive->get_bounding_box();
        if (primitive_bounds.is_valid_3d()) {
            bounds.include(primitive_bounds.min);
            bounds.include(primitive_bounds.max);
        }
    }
    return bounds;
}

auto find_surface_placement(
    Scene_root&                                     scene_root,
    const erhe::math::Aabb&                         local_bounds,
    const Surface_pose&                             start,
    const Surface_options&                          options,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const std::span<const erhe::scene::Mesh* const> only
) -> Surface_placement
{
    if (!any_surface_option(options) || !local_bounds.is_valid_3d()) {
        return Surface_placement{.pose = start};
    }
    erhe::raytrace::IScene& rt_scene = scene_root.get_raytrace_scene();
    rt_scene.commit();
    return find_surface_placement(rt_scene, local_bounds, start, options, excluded, only);
}

auto find_surface_placement(
    erhe::raytrace::IScene&                         rt_scene,
    const erhe::math::Aabb&                         local_bounds,
    const Surface_pose&                             start,
    const Surface_options&                          options,
    const std::span<const erhe::scene::Mesh* const> excluded,
    const std::span<const erhe::scene::Mesh* const> only
) -> Surface_placement
{
    Surface_placement result{.pose = start};
    if (!any_surface_option(options) || !local_bounds.is_valid_3d()) {
        return result;
    }

    ERHE_VERIFY(check_surface_max_distance(options.forward_distance, "surface forward distance").empty() && check_surface_max_distance(options.backward_distance, "surface backward distance").empty());
    const glm::vec3             direction = options.direction;
    const Surface_search_window window{.forward_distance = options.forward_distance, .backward_distance = options.backward_distance};
    static thread_local Surface_search_scratch scratch;
    if (options.orient == Surface_orient::on) {
        // Orient implies snapping (D7.3) and rests the -Y face whichever way the start turns it (U51). The line passes
        // through its center, the pivot of the turn, so turning moves no line and a rested pose finds its own place.
        const Orient_search      search = get_orient_search(local_bounds, start, direction, window);
        const Surface_base_frame frame  = search.frame;
        const float              span   = std::max(c_min_ray_height, search.span);
        gather_line(rt_scene, search.base_center, direction, search.window, span, excluded, only, scratch.hits[0]);
        scratch.lines[0] = Surface_line{.hits = scratch.hits[0], .span = span};
        const Surface_offset offset = find_snap_height(std::span<const Surface_line>{scratch.lines.data(), 1}, search.window);
        if (!offset.found) {
            return result;
        }
        const std::size_t snapped_hit = get_snapped_hit(scratch.lines[0], offset.height, direction);
        const glm::vec3   normal      = (snapped_hit != c_no_hit) ? scratch.lines[0].hits[snapped_hit].normal : -direction;
        const glm::vec3   up          = glm::normalize(start.rotation * frame.up_local);
        result.distance      = -offset.height;
        result.surface_found = true;
        // S2.2: the face whose normal the turn takes.
        result.support_mesh  = scratch.lines[0].hits[(snapped_hit != c_no_hit) ? snapped_hit : offset.hit].mesh;
        result.pose          = get_oriented_pose(start, local_bounds, frame, direction, offset.height, normal);
        // A start pose that already rests is the rest itself, bit for bit.
        if ((std::abs(offset.height) <= c_rise_tolerance) && (glm::dot(up, normal) >= (1.0f - c_turn_tolerance))) {
            result.pose     = start;
            result.distance = 0.0f;
        }
        return result;
    }

    if (options.rest == Surface_snap_rest::anchor) {
        // U60: the pose's origin lands on the surface on one line, with no fit test, as a drag's anchor does.
        gather_line(rt_scene, start.position, direction, window, 0.0f, excluded, only, scratch.hits[0]);
        const Anchor_rest rest = get_anchor_rest(start, direction, Surface_line{.hits = scratch.hits[0], .span = 0.0f}, window);
        result.pose          = rest.pose;
        result.distance      = rest.distance;
        result.surface_found = rest.found;
        result.support_mesh  = rest.found ? scratch.hits[0][rest.hit].mesh : nullptr;
        return result;
    }

    const Surface_base_frame frame = get_surface_base_frame(start.rotation, start.scale, direction);
    const std::array<glm::vec3, 5> base_points = get_base_points(get_footprint_bounds(local_bounds, start.scale, frame), frame);
    for (std::size_t i = 0; i < base_points.size(); ++i) {
        const glm::vec3 point = base_points[i];
        const glm::vec3 base  = get_world_point(start, point);
        const glm::vec3 top   = get_world_point(start, get_top_point(local_bounds, frame, point));
        const float     span  = std::max(c_min_ray_height, glm::dot(top - base, -direction));
        gather_line(rt_scene, base, direction, window, span, excluded, only, scratch.hits[i]);
        scratch.lines[i] = Surface_line{.hits = scratch.hits[i], .span = span};
    }
    // Base point 0 is the base center (U52).
    const Surface_offset offset = find_support_height(scratch.lines, window, options.support);
    if (!offset.found) {
        return result;
    }
    result.distance      = -offset.height;
    result.surface_found = true;
    result.support_mesh  = scratch.lines[offset.line].hits[offset.hit].mesh;
    result.pose.position = start.position - (offset.height * direction);
    // A start pose that already rests is the rest itself, bit for bit.
    if (std::abs(offset.height) <= c_rise_tolerance) {
        result.pose     = start;
        result.distance = 0.0f;
    }
    return result;
}

auto find_point_surface(
    erhe::raytrace::IScene&                         committed_rt_scene,
    const glm::vec3&                                point,
    const Surface_options&                          options,
    const std::span<const erhe::scene::Mesh* const> excluded
) -> Point_surface
{
    ERHE_VERIFY(check_surface_max_distance(options.forward_distance, "surface forward distance").empty() && check_surface_max_distance(options.backward_distance, "surface backward distance").empty());
    const glm::vec3             direction = options.direction;
    const Surface_search_window window{.forward_distance = options.forward_distance, .backward_distance = options.backward_distance};
    static thread_local std::vector<Surface_hit_point> hits;
    gather_line(committed_rt_scene, point, direction, window, 0.0f, excluded, {}, hits);
    const Surface_line line{.hits = hits, .span = 0.0f};
    const Point_rest   rest = find_point_rest(point, direction, line, window);
    if (!rest.found) {
        return Point_surface{};
    }
    return Point_surface{
        .found    = true,
        .position = rest.position,
        .normal   = get_snapped_normal(line, rest.height, direction),
        .distance = rest.distance
    };
}

auto is_placement_surface(const erhe::scene::Mesh& mesh) -> bool
{
    return is_surface_mesh(&mesh, {});
}

auto find_ray_surface(
    erhe::raytrace::IScene&                         committed_rt_scene,
    const glm::vec3                                 origin,
    const glm::vec3                                 direction,
    const float                                     max_distance,
    const std::span<const erhe::scene::Mesh* const> excluded
) -> Surface_ray_hit
{
    return cast_surface_ray(committed_rt_scene, origin, direction, excluded, 0.0f, max_distance);
}

void get_kit_piece_meshes(Scene_root& scene_root, std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes)
{
    out_meshes.clear();
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{scene_root.item_host_mutex};
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : scene_root.layers().content()->meshes) {
            if (mesh && carries_kit_piece(*mesh)) {
                out_meshes.push_back(mesh);
            }
        }
    }
    std::sort(out_meshes.begin(), out_meshes.end(), by_id);
}

void find_region_contents(Scene_root& scene_root, const Level_region& region, std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes)
{
    out_meshes.clear();
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{scene_root.item_host_mutex};
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : scene_root.layers().content()->meshes) {
            if (mesh && region_intersects(region, mesh->get_aabb_world())) {
                out_meshes.push_back(mesh);
            }
        }
    }
    std::sort(out_meshes.begin(), out_meshes.end(), by_id);
}

void make_height_map(Scene_root& scene_root, const Height_map_grid& grid, Height_map& out_height_map)
{
    out_height_map.grid = grid;
    out_height_map.cells.clear();
    out_height_map.navigation_available = false;
    out_height_map.navigation_stale     = false;
    const std::size_t cell_count = grid.columns * grid.rows;
    if ((cell_count == 0) || (cell_count > c_max_height_map_cells)) {
        return;
    }
    out_height_map.cells.resize(cell_count);

#if defined(ERHE_USE_DETOUR)
    Scene_navigation&                      navigation = scene_root.get_navigation();
    const std::shared_ptr<Navigation_mesh> nav_mesh   = navigation.get_mesh();
    out_height_map.navigation_available = static_cast<bool>(nav_mesh);
    out_height_map.navigation_stale     = nav_mesh && navigation.get_status().staleness.is_stale();
    // A hit is walkable when a polygon lies over or under it within the agent's climb.
    const glm::vec3 nav_half_extents = nav_mesh
        ? glm::vec3{c_walkable_half_width, std::max(nav_mesh->get_settings().agent_max_climb, c_walkable_half_width), c_walkable_half_width}
        : glm::vec3{0.0f};
#endif

    erhe::raytrace::IScene& rt_scene = scene_root.get_raytrace_scene();
    rt_scene.commit();
    const float range = grid.max.y - grid.min.y;
    for (std::size_t row = 0; row < grid.rows; ++row) {
        for (std::size_t column = 0; column < grid.columns; ++column) {
            Height_map_cell&      cell = out_height_map.cells[(row * grid.columns) + column];
            const glm::vec2       xz   = get_cell_center(grid, column, row);
            const Surface_ray_hit hit  = cast_height_ray(rt_scene, glm::vec3{xz.x, grid.max.y, xz.y}, range);
            cell = Height_map_cell{};
            if (!hit.found) {
                continue;
            }
            cell.hit    = true;
            cell.height = hit.position.y;
#if defined(ERHE_USE_DETOUR)
            if (nav_mesh) {
                const Navigation_point_result point = nav_mesh->find_nearest_point(hit.position, nav_half_extents);
                const glm::vec2 offset{point.point.x - hit.position.x, point.point.z - hit.position.z};
                if (point.found && (glm::length(offset) <= c_walkable_over_polygon)) {
                    cell.walkable = true;
                    cell.island   = static_cast<int32_t>(point.island);
                }
            }
#endif
        }
    }
}

void find_support(
    Scene_root&                                               scene_root,
    const std::span<const std::shared_ptr<erhe::scene::Mesh>> meshes,
    const float                                               tolerance,
    std::vector<Support_result>&                              out_results
)
{
    out_results.clear();
    erhe::raytrace::IScene& rt_scene = scene_root.get_raytrace_scene();
    rt_scene.commit();
    const glm::vec3 down{0.0f, -1.0f, 0.0f};
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : meshes) {
        if (!mesh) {
            continue;
        }
        const erhe::math::Aabb           local_bounds = mesh_local_bounds(*mesh);
        const erhe::scene::Trs_transform world        = mesh->world_from_node_transform();
        const erhe::scene::Mesh* const   self         = mesh.get();
        Support_result result{.mesh = mesh};
        if (local_bounds.is_valid_3d()) {
            const Surface_distance snap = find_snap_distance(
                rt_scene,
                local_bounds,
                Surface_pose{.position = world.get_translation(), .rotation = world.get_rotation(), .scale = world.get_scale()},
                down,
                std::span<const erhe::scene::Mesh* const>{&self, 1}
            );
            result.surface_found = snap.found;
            result.distance      = snap.distance;
            result.supported     = snap.found && (snap.distance <= tolerance);
        }
        out_results.push_back(std::move(result));
    }
}

namespace {

// The body's view of the node: world rotation and translation, no scale (node_physics_system.cpp).
[[nodiscard]] auto physics_transform(const erhe::scene::Mesh& mesh) -> erhe::physics::Transform
{
    const erhe::scene::Trs_transform& world = mesh.world_from_node_transform();
    return erhe::physics::Transform{glm::mat3_cast(world.get_rotation()), world.get_translation()};
}

[[nodiscard]] auto get_hull(Overlap_report& report, const std::size_t index) -> const erhe::physics::ICollision_shape*
{
    if (!report.hulls[index]) {
        // In mesh space; the body's view carries no scale, so the hull takes the node's world scale as a body shape does.
        report.hulls[index] = make_node_scaled_collision_shape(
            build_shape_from_mesh(report.tested[index].get(), true), report.tested[index]->world_from_node_transform().get_scale()
        );
    }
    return report.hulls[index].get();
}

class Measured_depth
{
public:
    std::optional<float> depth;
    Overlap_measure      measure{Overlap_measure::not_measured};
};

[[nodiscard]] auto measure_pair(Overlap_report& report, const Bounds_pair& pair) -> Measured_depth
{
    using erhe::physics::ICollision_shape;
    const erhe::physics::Transform transform_a = physics_transform(*report.tested[pair.a]);
    const erhe::physics::Transform transform_b = physics_transform(*report.tested[pair.b]);
    const ICollision_shape* const  shape_a     = report.shapes[pair.a].get();
    const ICollision_shape* const  shape_b     = report.shapes[pair.b].get();
    if ((shape_a != nullptr) && (shape_b != nullptr)) {
        const std::optional<float> depth = ICollision_shape::get_penetration_depth(*shape_a, transform_a, *shape_b, transform_b);
        if (depth.has_value()) {
            return Measured_depth{.depth = depth, .measure = Overlap_measure::exact};
        }
    }
    // A hull for a missing shape; for two shapes the backend cannot collide (two triangle meshes)
    // each against the other's hull, the smaller depth: each bounds the depth of the two from above.
    const ICollision_shape* const hull_a = get_hull(report, pair.a);
    const ICollision_shape* const hull_b = get_hull(report, pair.b);
    std::optional<float> best{};
    const auto consider = [&best](const ICollision_shape* lhs, const erhe::physics::Transform& lhs_transform, const ICollision_shape* rhs, const erhe::physics::Transform& rhs_transform) {
        if ((lhs == nullptr) || (rhs == nullptr)) {
            return;
        }
        const std::optional<float> depth = ICollision_shape::get_penetration_depth(*lhs, lhs_transform, *rhs, rhs_transform);
        if (depth.has_value() && (!best.has_value() || (depth.value() < best.value()))) {
            best = depth;
        }
    };
    if ((shape_a != nullptr) && (shape_b != nullptr)) {
        consider(hull_a,  transform_a, shape_b, transform_b);
        consider(shape_a, transform_a, hull_b,  transform_b);
    } else {
        consider((shape_a != nullptr) ? shape_a : hull_a, transform_a, (shape_b != nullptr) ? shape_b : hull_b, transform_b);
    }
    if (best.has_value()) {
        return Measured_depth{.depth = best, .measure = Overlap_measure::convex_hull};
    }
    return Measured_depth{};
}

} // anonymous namespace

auto c_str(const Overlap_measure measure) -> const char*
{
    switch (measure) {
        case Overlap_measure::exact:        return "exact";
        case Overlap_measure::convex_hull:  return "convex_hull";
        case Overlap_measure::not_measured: return "not_measured";
        default:                            return "?";
    }
}

void find_overlaps(
    const std::span<const std::shared_ptr<erhe::scene::Mesh>> meshes,
    const float                                               tolerance,
    const std::span<const std::string>                        exclude_tags,
    Overlap_report&                                           out_report
)
{
    ERHE_PROFILE_FUNCTION();
    out_report.overlaps.clear();
    out_report.tested.clear();
    out_report.bounds.clear();
    out_report.shapes.clear();
    out_report.hulls.clear();
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : meshes) {
        if (mesh && !has_any_tag(mesh->get_tags(), exclude_tags)) {
            out_report.tested.push_back(mesh);
            out_report.bounds.push_back(mesh->get_aabb_world());
            out_report.shapes.push_back(get_node_collision_shape(*mesh));
            out_report.hulls.emplace_back();
        }
    }
    out_report.tested_count = out_report.tested.size();
    find_bounds_pairs(out_report.bounds, tolerance, out_report.order, out_report.pairs);
    out_report.bounds_pair_count = out_report.pairs.size();
    for (const Bounds_pair& pair : out_report.pairs) {
        const Measured_depth measured = measure_pair(out_report, pair);
        const float depth = measured.depth.has_value()
            ? measured.depth.value()
            : get_bounds_overlap(out_report.bounds[pair.a], out_report.bounds[pair.b]);
        if (!(depth > tolerance)) {
            continue;
        }
        std::shared_ptr<erhe::scene::Mesh> mesh_a = out_report.tested[pair.a];
        std::shared_ptr<erhe::scene::Mesh> mesh_b = out_report.tested[pair.b];
        if (mesh_b->get_id() < mesh_a->get_id()) {
            std::swap(mesh_a, mesh_b);
        }
        out_report.overlaps.push_back(Overlap_result{
            .mesh_a   = std::move(mesh_a),
            .mesh_b   = std::move(mesh_b),
            .depth    = depth,
            .measure  = measured.measure,
            .position = get_bounds_overlap_center(out_report.bounds[pair.a], out_report.bounds[pair.b])
        });
    }
    std::sort(
        out_report.overlaps.begin(), out_report.overlaps.end(),
        [](const Overlap_result& lhs, const Overlap_result& rhs) -> bool {
            return (lhs.mesh_a->get_id() < rhs.mesh_a->get_id()) ||
                ((lhs.mesh_a->get_id() == rhs.mesh_a->get_id()) && (lhs.mesh_b->get_id() < rhs.mesh_b->get_id()));
        }
    );
    // Only the results hold meshes after the call.
    out_report.tested.clear();
    out_report.shapes.clear();
    out_report.hulls.clear();
}

namespace {

void add_finding(Level_check& check, Level_finding&& finding)
{
    check.findings.push_back(std::move(finding));
}

[[nodiscard]] auto base_center(const erhe::math::Aabb& bounds) -> glm::vec3
{
    const glm::vec3 center = bounds.center();
    return glm::vec3{center.x, bounds.min.y, center.z};
}

} // anonymous namespace

void run_level_check(
    Scene_root&                scene_root,
    const Kit_shape_library&   library,
    const Level_check_options& options,
    Level_check&               out_check
)
{
    ERHE_PROFILE_FUNCTION();
    out_check.findings.clear();
    out_check.tested.clear();
    out_check.navigation_available = false;
    out_check.navigation_stale     = false;
    out_check.island_count         = 0;
    out_check.agent                = Kit_agent{};
    get_kit_piece_meshes(scene_root, out_check.pieces);
    out_check.piece_count = out_check.pieces.size();
    // F1.6: foliage overlaps by intent and rests on what it was painted on.
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : out_check.pieces) {
        if (!has_any_tag(mesh->get_tags(), options.exclude_tags) && ((mesh->get_flag_bits() & Editor_item_flags::foliage) == 0)) {
            out_check.tested.push_back(mesh);
        }
    }
    out_check.excluded_count = out_check.piece_count - out_check.tested.size();

    // R10.4
    find_support(scene_root, out_check.tested, options.support_tolerance, out_check.support);
    for (const Support_result& result : out_check.support) {
        if (result.supported) {
            continue;
        }
        add_finding(out_check, Level_finding{
            .kind       = Level_finding_kind::unsupported,
            .position   = base_center(result.mesh->get_aabb_world()),
            .meshes     = {result.mesh, {}},
            .mesh_count = 1,
            .value      = result.distance,
            .has_value  = result.surface_found,
            .detail     = result.surface_found
                ? fmt::format("{}: the nearest surface is {:.3f} m under the base", result.mesh->get_name(), result.distance)
                : fmt::format("{}: no surface under the base", result.mesh->get_name())
        });
    }
    out_check.support.clear();

    // R10.3
    find_overlaps(out_check.tested, options.overlap_tolerance, std::span<const std::string>{}, out_check.overlap);
    for (const Overlap_result& overlap : out_check.overlap.overlaps) {
        add_finding(out_check, Level_finding{
            .kind       = Level_finding_kind::overlap,
            .position   = overlap.position,
            .meshes     = {overlap.mesh_a, overlap.mesh_b},
            .mesh_count = 2,
            .value      = overlap.depth,
            .has_value  = true,
            .measure    = overlap.measure,
            .detail     = fmt::format(
                "{} and {} interpenetrate by {:.3f} m{}", overlap.mesh_a->get_name(), overlap.mesh_b->get_name(), overlap.depth,
                (overlap.measure == Overlap_measure::exact) ? "" : fmt::format(" ({})", c_str(overlap.measure))
            )
        });
    }
    out_check.overlap.overlaps.clear();

    // R9.10
#if defined(ERHE_USE_DETOUR)
    Scene_navigation&                      navigation = scene_root.get_navigation();
    const Navigation_build_settings        settings   = navigation.get_settings();
    const std::shared_ptr<Navigation_mesh> nav_mesh   = navigation.get_mesh();
    out_check.agent = Kit_agent{
        .height            = settings.agent_height,
        .radius            = settings.agent_radius,
        .max_climb         = settings.agent_max_climb,
        .max_slope_degrees = settings.agent_max_slope
    };
    out_check.navigation_available = static_cast<bool>(nav_mesh);
    out_check.navigation_stale     = nav_mesh && navigation.get_status().staleness.is_stale();
    if (nav_mesh) {
        const std::span<const Navigation_island> islands = nav_mesh->get_islands();
        out_check.island_count = islands.size();
        erhe::raytrace::IScene& rt_scene = scene_root.get_raytrace_scene();
        rt_scene.commit();
        const float climb = std::max(nav_mesh->get_settings().agent_max_climb, c_walkable_half_width);
        for (std::size_t i = 0, end = islands.size(); i < end; ++i) {
            const Navigation_island& island = islands[i];
            if (island.reachable || !(island.area > static_cast<double>(options.min_island_area))) {
                continue;
            }
            // The piece under the island's point: the first upward face within the climb.
            const Surface_ray_hit hit = cast_height_ray(rt_scene, island.point + glm::vec3{0.0f, climb, 0.0f}, 2.0f * climb);
            std::shared_ptr<erhe::scene::Mesh> mesh{};
            if (hit.found && (hit.mesh != nullptr)) {
                for (const std::shared_ptr<erhe::scene::Mesh>& piece : out_check.pieces) {
                    if (piece.get() == hit.mesh) {
                        mesh = piece;
                        break;
                    }
                }
            }
            add_finding(out_check, Level_finding{
                .kind       = Level_finding_kind::unreachable_island,
                .position   = island.point,
                .meshes     = {mesh, {}},
                .mesh_count = mesh ? std::size_t{1} : std::size_t{0},
                .value      = static_cast<float>(island.area),
                .has_value  = true,
                .island     = static_cast<uint32_t>(i),
                .detail     = fmt::format(
                    "island {} of {:.2f} m2 is unreachable{}", i, island.area, mesh ? fmt::format(", on {}", mesh->get_name()) : std::string{}
                )
            });
        }
    }
#endif

    // R2.10
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : out_check.pieces) {
        const std::optional<Kit_piece_data> record = read_kit_piece(*mesh);
        if (!record.has_value()) {
            continue;
        }
        const Kit_shape_definition* const shape = library.find(record.value().shape);
        std::string problem{};
        Level_finding_kind kind = Level_finding_kind::unwalkable_parameters;
        if (shape == nullptr) {
            kind    = Level_finding_kind::unreadable_piece;
            problem = fmt::format("{}: {}", mesh->get_name(), library.explain_missing_shape(record.value().shape));
        } else if (shape->check_walkability) {
            Kit_parameter_values values{*shape};
            const std::string error = parse_canonical_text(*shape, record.value().parameters, values);
            if (!error.empty()) {
                kind    = Level_finding_kind::unreadable_piece;
                problem = fmt::format("{}: {}", mesh->get_name(), error);
            } else {
                problem = shape->check_walkability(values, out_check.agent);
                if (!problem.empty()) {
                    problem = fmt::format("{}: {}", mesh->get_name(), problem);
                }
            }
        }
        if (problem.empty()) {
            continue;
        }
        add_finding(out_check, Level_finding{
            .kind       = kind,
            .position   = mesh->world_from_node_transform().get_translation(),
            .meshes     = {mesh, {}},
            .mesh_count = 1,
            .detail     = std::move(problem)
        });
    }
    // R2.10 for the staircase a stairs layout generated: its largest step, its flight slope and its width, as basic.stairs.
    std::vector<std::shared_ptr<erhe::scene::Mesh>> staircases;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{scene_root.item_host_mutex};
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : scene_root.layers().content()->meshes) {
            if (mesh && !read_layout_generated_source(*mesh).empty() && !has_any_tag(mesh->get_tags(), options.exclude_tags)) {
                staircases.push_back(mesh);
            }
        }
    }
    std::sort(staircases.begin(), staircases.end(), by_id);
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : staircases) {
        erhe::math::Curve_path path;
        Stairs_values          values;
        Level_finding_kind     kind    = Level_finding_kind::unwalkable_parameters;
        std::string            problem = parse_stairs_source_text(read_layout_generated_source(*mesh), path, values);
        if (problem.empty()) {
            erhe::math::Curve_path_table table;
            Stairs_report                report;
            table.build(path);
            problem = make_stairs(table, values, report, nullptr);
            if (problem.empty()) {
                float step_rise = 0.0f;
                for (const Stairs_flight& flight : report.fit.flights) {
                    step_rise = std::max(step_rise, std::abs(flight.rise));
                }
                problem = check_stairs_walkability("stairs layout", step_rise, values.min_tread, values.width, out_check.agent);
            } else {
                kind = Level_finding_kind::unreadable_piece;
            }
        } else {
            kind = Level_finding_kind::unreadable_piece;
        }
        if (problem.empty()) {
            continue;
        }
        add_finding(out_check, Level_finding{
            .kind       = kind,
            .position   = mesh->world_from_node_transform().get_translation(),
            .meshes     = {mesh, {}},
            .mesh_count = 1,
            .detail     = fmt::format("{}: {}", mesh->get_name(), problem)
        });
    }
    out_check.tested.clear();
}

} // namespace editor
