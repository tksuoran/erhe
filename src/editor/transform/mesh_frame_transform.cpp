#include "transform/mesh_frame_transform.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/corner_frame_edit.hpp"
#include "operations/operation_stack.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace editor {

using erhe::geometry::Corner_frame;
using erhe::geometry::Mesh_attributes;
using erhe::geometry::Normal_style;
using erhe::geometry::Raw_corner_frame;
using erhe::geometry::Stored_frame;

namespace {

constexpr double c_min_turn = 1.0e-6; // radians; a smaller turn of a vector is rounding

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

[[nodiscard]] auto to_geo_vec3f(const glm::dvec3& v) -> GEO::vec3f
{
    return GEO::vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] auto is_finite(const glm::dvec3& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

template <typename Attribute, typename Value>
void restore(Attribute& attribute, const GEO::index_t element, const std::optional<Value>& value)
{
    if (value.has_value()) {
        attribute.set(element, value.value());
    } else {
        attribute.unset(element);
    }
}

[[nodiscard]] auto is_bit_equal(const GEO::vec3f& lhs, const GEO::vec3f& rhs) -> bool
{
    return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z);
}

} // anonymous namespace

auto is_frame_transform_mode(const Mesh_transform_mode mode) -> bool
{
    return (mode == Mesh_transform_mode::rotate_normals) || (mode == Mesh_transform_mode::rotate_frames);
}

auto get_component_transform_mode(const App_context& context) -> Mesh_transform_mode
{
    const bool is_corner_mode =
        (context.mesh_component_selection != nullptr) &&
        (context.mesh_component_selection->get_mode() == Mesh_component_mode::corner);
    if (!is_corner_mode) {
        return context.editor_settings->transform_mode;
    }
    const Mesh_transform_mode mode = context.editor_settings->corner_transform_mode;
    return is_frame_transform_mode(mode) ? mode : Mesh_transform_mode::rotate_normals;
}

#pragma region Anchor
void Mesh_frame_transform::mark_anchor_stale()
{
    m_anchor_stale = true;
}

void Mesh_frame_transform::read_anchor_parts(App_context& context)
{
    ERHE_PROFILE_FUNCTION();

    m_anchor_stale = false;
    m_anchor_parts.clear();
    const Mesh_component_selection& selection = *context.mesh_component_selection;
    std::vector<GEO::index_t>       vertices;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry     = entry.geometry.lock();
        const GEO::Mesh&                                geo_mesh     = geometry->get_mesh();
        const Normal_style                              normal_style = entry.mesh.lock()->get_primitives()[entry.primitive_index].primitive->render_shape->get_normal_style();
        Anchor_part&                                    part         = m_anchor_parts.emplace_back();
        part.mesh            = entry.mesh;
        part.primitive_index = entry.primitive_index;
        part.geometry        = entry.geometry;
        part.block           = get_component_edit_block(*entry.mesh.lock());
        part.is_editable     = get_corner_frame_edit_refusal(*entry.mesh.lock(), entry.primitive_index).empty();
        if (!geometry->has_connectivity()) {
            continue; // not editable, and has no corner to facet map
        }
        selection.get_selected_corners(entry, m_corner_scratch);
        vertices.clear();
        for (const GEO::index_t corner : m_corner_scratch) {
            const Corner_frame frame = erhe::geometry::resolve_corner_frame(*geometry, corner, normal_style);
            if (vertices.empty()) {
                part.first_normal = glm::vec3{to_dvec3(frame.normal)};
            }
            part.normal_sum  += to_dvec3(frame.normal);
            part.tangent_sum += to_dvec3(frame.tangent);
            vertices.push_back(geo_mesh.facet_corners.vertex(corner));
        }
        std::sort(vertices.begin(), vertices.end());
        vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
        for (const GEO::index_t vertex : vertices) {
            part.position_sum += to_dvec3(erhe::geometry::get_pointf(geo_mesh.vertices, vertex));
        }
        part.position_count = vertices.size();
    }
}

// A scene change can end or revive an entry without a message, and a lock sends none, so both are compared here.
auto Mesh_frame_transform::are_anchor_parts_live(const App_context& context) const -> bool
{
    const Mesh_component_selection& selection = *context.mesh_component_selection;
    std::size_t                     i         = 0;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        if (i >= m_anchor_parts.size()) {
            return false;
        }
        const Anchor_part&                       part = m_anchor_parts[i];
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (
            (part.primitive_index != entry.primitive_index) ||
            (part.mesh.lock()     != mesh)                  ||
            (part.geometry.lock() != entry.geometry.lock()) ||
            (part.block           != get_component_edit_block(*mesh))
        ) {
            return false;
        }
        ++i;
    }
    return i == m_anchor_parts.size();
}

auto Mesh_frame_transform::update_anchor(App_context& context, Transform_tool_shared& shared) -> bool
{
    if (m_anchor_stale || !are_anchor_parts_live(context)) {
        read_anchor_parts(context);
    }

    glm::dvec3               position{0.0};
    std::size_t              count{0};
    glm::dvec3               normal {0.0};
    glm::dvec3               tangent{0.0};
    std::optional<glm::quat> node_rotation;
    glm::dvec3               first_normal{0.0, 1.0, 0.0};
    for (const Anchor_part& part : m_anchor_parts) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = part.mesh.lock();
        if ((part.position_count == 0) || !mesh || !part.is_editable) {
            continue;
        }
        if (mesh->get_primitives()[part.primitive_index].primitive->render_shape->is_base_deferred()) {
            request_deferred_base_build(context, mesh, Deferred_base_build::full);
            continue;
        }
        const glm::dmat4 world_from_node = glm::dmat4{mesh->world_from_node()};
        const glm::dmat3 directions      = glm::dmat3{world_from_node};
        const glm::dmat3 normals         = glm::transpose(glm::inverse(directions));
        const auto       add             = [](glm::dvec3& sum, const glm::dmat3& world_from_local, const glm::dvec3& local) {
            const glm::dvec3 world  = world_from_local * local;
            const double     length = glm::length(world);
            if ((length > 0.0) && std::isfinite(length)) {
                sum += (glm::length(local) / length) * world; // the node's scale does not weigh one mesh over another
            }
        };
        if (!node_rotation.has_value()) {
            node_rotation = mesh->world_from_node_transform().get_rotation();
            first_normal  = normals * glm::dvec3{part.first_normal};
        }
        position += glm::dvec3{world_from_node * glm::dvec4{part.position_sum, static_cast<double>(part.position_count)}};
        count    += part.position_count;
        add(normal,  normals,    part.normal_sum);
        add(tangent, directions, part.tangent_sum);
    }
    shared.entries.clear();
    shared.component_mode = count > 0;
    if (count == 0) {
        return false;
    }
    position /= static_cast<double>(count);

    glm::quat rotation = node_rotation.value();
    if (shared.settings.get_reference_mode() == Transform_reference_mode::selection) {
        const glm::dvec3 up = (glm::length(normal) > 1.0e-3) ? normal : first_normal; // normals all around cancel
        if (is_finite(up) && (glm::length(up) > 0.0)) {
            rotation = make_frame_rotation_normal_up(glm::vec3{up}, glm::vec3{tangent});
        }
    }
    shared.world_from_anchor_initial_state.set_trs(glm::vec3{position}, rotation, glm::vec3{1.0f});
    shared.apply_reference_frame();
    return true;
}
#pragma endregion Anchor

#pragma region Edit
void Mesh_frame_transform::begin(App_context& context)
{
    m_groups.clear();
    m_geometry_edits.clear();
    m_mode         = get_component_transform_mode(context);
    m_driver       = Frame_edit_driver::gizmo;
    m_of_selection = true;
    add_selection(context);
    begin_holds();
}

void Mesh_frame_transform::begin(App_context& context, const Mesh_transform_mode mode, const Frame_edit_corners& corners)
{
    m_groups.clear();
    m_geometry_edits.clear();
    m_mode         = mode;
    m_driver       = Frame_edit_driver::vector;
    m_of_selection = !corners.mesh;
    if (m_of_selection) {
        add_selection(context);
    } else {
        add_group(corners.mesh, corners.primitive_index, corners.corners);
    }
    begin_holds();
}

void Mesh_frame_transform::begin_values(App_context& context)
{
    m_groups.clear();
    m_geometry_edits.clear();
    m_driver       = Frame_edit_driver::values;
    m_of_selection = true;
    m_refusal      = Frame_values_refusal::none;
    add_selection(context);
    begin_holds();
}

void Mesh_frame_transform::add_selection(const App_context& context)
{
    const Mesh_component_selection& selection = *context.mesh_component_selection;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        selection.get_selected_corners(entry, m_corner_scratch); // empty for an entry that is not live
        add_group(entry.mesh.lock(), entry.primitive_index, m_corner_scratch);
    }
}

void Mesh_frame_transform::add_group(
    const std::shared_ptr<erhe::scene::Mesh>& mesh,
    const std::size_t                         primitive_index,
    const std::span<const GEO::index_t>       corners
)
{
    if (corners.empty() || !mesh) {
        return;
    }
    const std::string refusal = get_corner_frame_edit_refusal(*mesh, primitive_index);
    if (!refusal.empty()) {
        log_trs_tool->info("Frame rotation leaves a mesh out: {}", refusal);
        return;
    }
    const erhe::primitive::Primitive_render_shape& render_shape = *mesh->get_primitives()[primitive_index].primitive->render_shape;
    if (render_shape.is_base_deferred()) {
        return; // update_anchor() has asked for its build
    }
    if (has_pending_mesh_operation(*render_shape.get_geometry_const())) {
        return;
    }
    Group& group = m_groups.emplace_back();
    group.mesh            = mesh;
    group.primitive_index = primitive_index;
    group.geometry        = render_shape.get_geometry_const();
    group.world_from_node = glm::dmat3{glm::mat3{mesh->world_from_node()}};
    group.corners.assign(corners.begin(), corners.end());
}

void Mesh_frame_transform::begin_holds()
{
    for (Group& group : m_groups) {
        group.begin_hold();
    }
    m_active = !m_groups.empty();
}

void Mesh_frame_transform::begin_live_writes(App_context& context)
{
    ERHE_PROFILE_FUNCTION();

    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::primitive::Primitive_render_shape> render_shape = group.get_render_shape();
        if (!render_shape) {
            continue;
        }
        group.normal_style_before = render_shape->get_normal_style();
        std::vector<Geometry_edit>::iterator i = std::find_if(
            m_geometry_edits.begin(), m_geometry_edits.end(),
            [&group](const Geometry_edit& edit) { return edit.geometry == group.geometry; }
        );
        if (i == m_geometry_edits.end()) {
            i = m_geometry_edits.emplace(m_geometry_edits.end());
            i->geometry            = group.geometry;
            i->normal_style_before = group.normal_style_before;
        }
        group.geometry_edit = static_cast<std::size_t>(i - m_geometry_edits.begin());
        ++i->group_count;
        i->corners.insert(i->corners.end(), group.corners.begin(), group.corners.end());
    }
    for (Geometry_edit& edit : m_geometry_edits) {
        capture_geometry(edit);
        watch_points(edit);
    }
    for (Group& group : m_groups) {
        if (!group.geometry_edit.has_value()) {
            continue;
        }
        const Geometry_edit& edit = m_geometry_edits[group.geometry_edit.value()];
        group.elements.reserve(group.corners.size());
        for (const GEO::index_t corner : group.corners) {
            group.elements.push_back(static_cast<std::size_t>(std::lower_bound(edit.corners.begin(), edit.corners.end(), corner) - edit.corners.begin()));
        }
        const std::shared_ptr<erhe::primitive::Primitive_render_shape> render_shape = group.get_render_shape();
        if (std::any_of(m_groups.begin(), m_groups.end(), [&render_shape](const Group& other) { return other.live_render_shape == render_shape; })) {
            continue;
        }
        // The optimized variant is dropped while the hold lives, so the original build is what is drawn.
        group.live_render_shape = render_shape;
        group.vertex_writer.begin(*context.mesh_memory, *edit.geometry, *render_shape, edit.corners);
    }
}

void Mesh_frame_transform::capture_geometry(Geometry_edit& edit)
{
    const erhe::geometry::Geometry& geometry   = *edit.geometry;
    const GEO::Mesh&                geo_mesh   = geometry.get_mesh();
    const Mesh_attributes&          attributes = geometry.get_attributes();

    std::sort(edit.corners.begin(), edit.corners.end());
    edit.corners.erase(std::unique(edit.corners.begin(), edit.corners.end()), edit.corners.end());
    edit.stored.reserve(edit.corners.size());
    edit.start .reserve(edit.corners.size());
    for (const GEO::index_t corner : edit.corners) {
        edit.stored.push_back(
            Stored_frame{
                .normal    = attributes.corner_normal   .try_get(corner),
                .tangent   = attributes.corner_tangent  .try_get(corner),
                .bitangent = attributes.corner_bitangent.try_get(corner)
            }
        );
        edit.start.push_back(erhe::geometry::resolve_corner_frame(geometry, corner, edit.normal_style_before));
    }
    edit.current = edit.start;
    edit.is_turned.assign(edit.corners.size(), 0);

    if (edit.normal_style_before == Normal_style::corner_normals) {
        return;
    }
    edit.shown.reserve(edit.corners.size());
    for (const GEO::index_t corner : edit.corners) {
        edit.shown.push_back(erhe::geometry::resolve_raw_corner_frame(geo_mesh, attributes, geometry.get_corner_facet(corner), corner, edit.normal_style_before).normal);
    }
    std::vector<GEO::index_t>::const_iterator next = edit.corners.begin();
    for (const GEO::index_t facet : geo_mesh.facets) {
        for (const GEO::index_t corner : geo_mesh.facets.corners(facet)) {
            next = std::lower_bound(next, edit.corners.cend(), corner);
            if ((next != edit.corners.cend()) && (*next == corner)) {
                continue;
            }
            edit.other_corners.push_back(corner);
            edit.other_stored .push_back(attributes.corner_normal.try_get(corner));
            edit.other_shown  .push_back(erhe::geometry::resolve_raw_corner_frame(geo_mesh, attributes, facet, corner, edit.normal_style_before).normal);
        }
    }
}

void Mesh_frame_transform::watch_points(Geometry_edit& edit)
{
    const erhe::geometry::Geometry& geometry   = *edit.geometry;
    const GEO::Mesh&                geo_mesh   = geometry.get_mesh();
    const Mesh_attributes&          attributes = geometry.get_attributes();

    std::vector<GEO::index_t> vertices;
    vertices.reserve(edit.corners.size());
    for (const GEO::index_t corner : edit.corners) {
        vertices.push_back(geo_mesh.facet_corners.vertex(corner));
    }
    std::sort(vertices.begin(), vertices.end());
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());

    for (const GEO::index_t vertex : vertices) {
        const std::size_t first = edit.watched_corners.size();
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            const std::vector<GEO::index_t>::const_iterator i     = std::lower_bound(edit.corners.begin(), edit.corners.end(), corner);
            const Raw_corner_frame                          raw   = erhe::geometry::resolve_raw_corner_frame(
                geo_mesh, attributes, geometry.get_corner_facet(corner), corner, edit.normal_style_before
            );
            Watched_corner& watched = edit.watched_corners.emplace_back();
            if ((i != edit.corners.end()) && (*i == corner)) {
                watched.element = static_cast<std::size_t>(i - edit.corners.begin());
            }
            watched.raw_normal = raw.normal;
            watched.start      = erhe::geometry::orthonormalize(raw);
        }
        // Equal frames that one group turns together stay equal.
        const Watched_corner& reference = edit.watched_corners[first];
        const bool            is_whole  =
            (edit.group_count == 1) &&
            std::all_of(edit.watched_corners.begin() + static_cast<std::ptrdiff_t>(first), edit.watched_corners.end(), [&reference](const Watched_corner& watched) {
                return
                    watched.element.has_value() &&
                    is_bit_equal(watched.raw_normal, reference.raw_normal) &&
                    is_bit_equal(watched.start.tangent, reference.start.tangent) &&
                    (watched.start.handedness == reference.start.handedness);
            });
        if (is_whole) {
            edit.watched_corners.resize(first);
        } else {
            edit.watched_points.push_back(Watched_point{.first = first, .count = edit.watched_corners.size() - first});
        }
    }
    static_cast<void>(update_relations(edit));
}

// The tests of erhe::geometry::Weld_state and of the tangents Mesh_frame_overlay draws as one.
auto Mesh_frame_transform::update_relations(Geometry_edit& edit) -> bool
{
    enum class Relation : std::uint8_t { separate = 0, welded, same_tangent };

    const bool is_first   = edit.relations.empty();
    bool       is_changed = false;
    std::size_t pair      = 0;
    const auto is_turned  = [&edit](const Watched_corner& watched) -> bool {
        return (edit.state == State::edited) && watched.element.has_value() && (edit.is_turned[watched.element.value()] != 0);
    };
    const auto get_normal = [&edit, &is_turned](const Watched_corner& watched) -> const GEO::vec3f& {
        return is_turned(watched) ? edit.current[watched.element.value()].normal : watched.raw_normal;
    };
    const auto get_tangent = [&edit, &is_turned](const Watched_corner& watched) -> const GEO::vec3f& {
        return is_turned(watched) ? edit.current[watched.element.value()].tangent : watched.start.tangent;
    };
    for (const Watched_point& point : edit.watched_points) {
        for (std::size_t i = point.first, end = point.first + point.count; i < end; ++i) {
            const Watched_corner& a = edit.watched_corners[i];
            for (std::size_t j = i + 1; j < end; ++j) {
                const Watched_corner& b = edit.watched_corners[j];
                if (!a.element.has_value() && !b.element.has_value()) {
                    continue;
                }
                const bool is_welded = erhe::geometry::are_normals_welded(get_normal(a), get_normal(b));
                const bool is_same   = is_welded && (a.start.handedness == b.start.handedness) && erhe::geometry::are_normals_welded(get_tangent(a), get_tangent(b));
                const std::uint8_t relation = static_cast<std::uint8_t>(is_same ? Relation::same_tangent : is_welded ? Relation::welded : Relation::separate);
                if (is_first) {
                    edit.relations.push_back(relation);
                } else if (edit.relations[pair] != relation) {
                    edit.relations[pair] = relation;
                    is_changed = true;
                }
                ++pair;
            }
        }
    }
    return is_changed;
}

auto Mesh_frame_transform::has_turned(const Geometry_edit& edit) -> bool
{
    return std::any_of(edit.is_turned.begin(), edit.is_turned.end(), [](const std::uint8_t is_turned) { return is_turned != 0; });
}

auto Mesh_frame_transform::rotate_corners(const Frame_turn& frame_turn) -> bool
{
    ERHE_PROFILE_FUNCTION();

    // A normal is shown through the inverse transpose of the node's matrix M and a tangent through M, so the turn R in the
    // world is transpose(M) R inverse(transpose(M)) on a normal of the mesh and inverse(M) R M on a tangent.
    const bool       is_twist   = frame_turn.kind == Frame_turn::Kind::twist;
    const bool       is_values  = frame_turn.kind == Frame_turn::Kind::values;
    const glm::dmat3 turn       = glm::mat3_cast(frame_turn.rotation);
    const double     cosine     = std::cos(frame_turn.angle);
    const double     sine       = std::sin(frame_turn.angle);
    for (Geometry_edit& edit : m_geometry_edits) {
        std::fill(edit.is_turned.begin(), edit.is_turned.end(), std::uint8_t{0});
    }
    for (const Group& group : m_groups) {
        if (!group.geometry_edit.has_value()) {
            continue;
        }
        Geometry_edit&   edit         = m_geometry_edits[group.geometry_edit.value()];
        const glm::dmat3 to_node      = glm::inverse(group.world_from_node);
        const glm::dmat3 normal_turn  = glm::transpose(group.world_from_node) * turn * glm::transpose(to_node);
        const glm::dmat3 tangent_turn = to_node * turn * group.world_from_node;
        for (const std::size_t element : group.elements) {
            const Corner_frame& start          = edit.start[element];
            const glm::dvec3    start_normal   = to_dvec3(start.normal);
            const glm::dvec3    start_tangent  = to_dvec3(start.tangent);
            glm::dvec3          normal         = start_normal;
            glm::dvec3          tangent        = start_tangent;
            if (is_values) {
                Corner_frame&       current = edit.current[element];
                const Frame_values& values  = frame_turn.values;
                current = start;
                m_refusal = set_values(current, values);
                if (m_refusal != Frame_values_refusal::none) {
                    return false;
                }
                const bool is_new =
                    (current.handedness != start.handedness) ||
                    (glm::distance(to_dvec3(current.normal),  start_normal)  > c_min_turn) ||
                    (glm::distance(to_dvec3(current.tangent), start_tangent) > c_min_turn);
                if (!is_new) {
                    current = start;
                }
                edit.is_turned[element] = is_new ? 1 : 0;
                continue;
            }
            if (is_twist) {
                const glm::dvec3 shown_normal  = glm::normalize(glm::transpose(to_node) * start_normal);
                const glm::dvec3 shown_tangent = glm::normalize(group.world_from_node * start_tangent);
                tangent = glm::normalize(to_node * ((cosine * shown_tangent) + (sine * glm::cross(shown_normal, shown_tangent))));
            } else {
                normal = glm::normalize(normal_turn * start_normal);
                if (m_mode == Mesh_transform_mode::rotate_frames) {
                    tangent = glm::normalize(tangent_turn * start_tangent);
                }
            }
            const bool          is_turned      = (glm::distance(normal, start_normal) > c_min_turn) || (glm::distance(tangent, start_tangent) > c_min_turn);
            Corner_frame&       current        = edit.current[element];
            if (!is_turned || !is_finite(normal) || !is_finite(tangent)) { // a node without a volume has no turn
                current                 = start;
                edit.is_turned[element] = 0;
                continue;
            }
            edit.is_turned[element] = 1;
            if (is_twist || (glm::distance(normal, start_normal) <= c_min_turn)) { // or a turn about the normal
                current         = start; // its normal, bit for bit
                current.tangent = erhe::geometry::orthonormalize(
                    Raw_corner_frame{.normal = start.normal, .tangent = GEO::vec4f{to_geo_vec3f(tangent), start.handedness}}
                ).tangent;
                continue;
            }
            current = (m_mode == Mesh_transform_mode::rotate_frames)
                ? erhe::geometry::orthonormalize(Raw_corner_frame{.normal = to_geo_vec3f(normal), .tangent = GEO::vec4f{to_geo_vec3f(tangent), start.handedness}})
                : erhe::geometry::set_normal(start, to_geo_vec3f(normal));
        }
    }
    return std::any_of(m_geometry_edits.begin(), m_geometry_edits.end(), &Mesh_frame_transform::has_turned);
}

auto Mesh_frame_transform::set_values(Corner_frame& frame, const Frame_values& values) -> Frame_values_refusal
{
    const auto merged = [](const GEO::vec3f& own, const glm::vec3& typed, const std::uint32_t mask) {
        return glm::dvec3{
            ((mask & 1u) != 0u) ? typed.x : own.x,
            ((mask & 2u) != 0u) ? typed.y : own.y,
            ((mask & 4u) != 0u) ? typed.z : own.z
        };
    };
    const auto is_direction = [](const glm::dvec3& v) {
        return is_finite(v) && (glm::length(v) > c_min_turn);
    };
    if (values.normal_mask != 0u) {
        const glm::dvec3 normal = merged(frame.normal, values.normal, values.normal_mask);
        if (!is_direction(normal)) {
            return Frame_values_refusal::normal;
        }
        frame = erhe::geometry::set_normal(frame, to_geo_vec3f(glm::normalize(normal)));
    }
    if (values.tangent_mask != 0u) {
        const glm::dvec3 tangent = merged(frame.tangent, values.tangent, values.tangent_mask);
        if (!is_direction(tangent) || (glm::length(glm::cross(to_dvec3(frame.normal), glm::normalize(tangent))) < erhe::geometry::c_min_tangent_sine)) {
            return Frame_values_refusal::tangent;
        }
        frame.tangent = erhe::geometry::orthonormalize(
            Raw_corner_frame{.normal = frame.normal, .tangent = GEO::vec4f{to_geo_vec3f(glm::normalize(tangent)), frame.handedness}}
        ).tangent;
    }
    if (values.handedness != 0.0f) {
        frame.handedness = values.handedness;
    }
    return Frame_values_refusal::none;
}

void Mesh_frame_transform::write_geometry(Geometry_edit& edit, const State state)
{
    const std::unique_lock<std::shared_mutex> content_lock = edit.geometry->lock_content_for_edit();
    Mesh_attributes& attributes = edit.geometry->get_attributes();
    for (std::size_t i = 0, end = edit.corners.size(); i < end; ++i) {
        const GEO::index_t corner = edit.corners[i];
        if ((state == State::edited) && (edit.is_turned[i] != 0)) {
            erhe::geometry::write_corner_frame(attributes, corner, edit.current[i]);
            continue;
        }
        restore(attributes.corner_normal,    corner, edit.stored[i].normal);
        restore(attributes.corner_tangent,   corner, edit.stored[i].tangent);
        restore(attributes.corner_bitangent, corner, edit.stored[i].bitangent);
        if ((state == State::edited) && !edit.shown.empty()) {
            attributes.corner_normal.set(corner, edit.shown[i]); // as the other corners of the Geometry
        }
    }
    if (state == edit.state) {
        return;
    }
    for (std::size_t i = 0, end = edit.other_corners.size(); i < end; ++i) {
        if (state == State::edited) {
            attributes.corner_normal.set(edit.other_corners[i], edit.other_shown[i]);
        } else {
            restore(attributes.corner_normal, edit.other_corners[i], edit.other_stored[i]);
        }
    }
    edit.state = state;
}

void Mesh_frame_transform::write_state(App_context& context, const State edit_state)
{
    ERHE_PROFILE_FUNCTION();

    for (Geometry_edit& edit : m_geometry_edits) {
        const State state = has_turned(edit) ? edit_state : State::start;
        if ((state == State::start) && (edit.state == State::start)) {
            continue;
        }
        const bool is_style_changed = (edit.state != state) && (edit.normal_style_before != Normal_style::corner_normals);
        write_geometry(edit, state);
        for (Group& group : m_groups) {
            if (group.live_render_shape && (group.geometry == edit.geometry)) {
                group.live_render_shape->set_normal_style((state == State::edited) ? Normal_style::corner_normals : group.normal_style_before);
                group.vertex_writer.write(*context.mesh_memory, *edit.geometry, *group.live_render_shape);
            }
        }
        const bool is_split = update_relations(edit);
        if (context.mesh_component_selection_tool != nullptr) {
            context.mesh_component_selection_tool->on_corner_frames_edited(
                *edit.geometry, edit.corners, (is_split || is_style_changed) ? Welded_groups::changed : Welded_groups::kept
            );
        }
    }
}

void Mesh_frame_transform::apply(App_context& context, const Transform_tool_shared& shared, const glm::mat4& updated_world_from_anchor)
{
    if (!m_active) {
        return;
    }
    const glm::mat3 turn = glm::mat3{updated_world_from_anchor * shared.world_from_anchor_initial_state.get_inverse_matrix()};
    apply(
        context,
        is_nontrivial_delta(glm::mat4{turn}) ? Frame_turn{.rotation = glm::normalize(glm::quat_cast(glm::dmat3{turn}))} : Frame_turn{}
    );
}

void Mesh_frame_transform::apply(App_context& context, const Frame_turn& turn)
{
    if (!m_active || is_geometry_replaced()) { // replaced: the cancel is on its way
        return;
    }
    m_refusal = Frame_values_refusal::none;
    bool is_turned = false;
    switch (turn.kind) {
        case Frame_turn::Kind::world: {
            is_turned = glm::length(glm::dvec3{turn.rotation.x, turn.rotation.y, turn.rotation.z}) > (0.5 * c_min_turn);
            break;
        }
        case Frame_turn::Kind::twist: {
            is_turned = std::abs(turn.angle) > c_min_turn;
            break;
        }
        case Frame_turn::Kind::values: {
            is_turned            = (turn.values.normal_mask != 0u) || (turn.values.tangent_mask != 0u) || (turn.values.handedness != 0.0f);
            m_values_description = (turn.values.normal_mask != 0u) ? "Set Normals" : (turn.values.tangent_mask != 0u) ? "Set Tangents" : "Set Handedness";
            break;
        }
    }
    if (is_turned && m_geometry_edits.empty()) {
        for (Group& group : m_groups) {
            group.fork_if_shared(context);
        }
        if (is_geometry_replaced()) {
            return; // a fork was refused
        }
        begin_live_writes(context);
    }
    if (m_geometry_edits.empty()) {
        return;
    }
    const bool is_changed = is_turned && rotate_corners(turn);
    write_state(context, is_changed ? State::edited : State::start);
}

void Mesh_frame_transform::commit(App_context& context)
{
    if (!m_active) {
        return;
    }
    const bool is_edited = std::any_of(m_geometry_edits.begin(), m_geometry_edits.end(), [](const Geometry_edit& edit) { return edit.state == State::edited; });
    const bool is_hosted = std::all_of(m_groups.begin(), m_groups.end(), [](const Group& group) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        return mesh && (mesh->get_item_host() != nullptr);
    });
    if (!is_edited || !is_hosted || is_geometry_replaced() || context.operation_stack->refuse_during_play("Mesh component edit")) {
        cancel(context);
        return;
    }

    // The operations make the edit from the start again, and their undo restores the primitives as they were then.
    write_state(context, State::start);

    const std::string                       description =
        (m_driver == Frame_edit_driver::values)       ? m_values_description :
        (m_mode == Mesh_transform_mode::rotate_frames) ? "Rotate Frames"      : "Rotate Normals";
    std::vector<std::shared_ptr<Operation>> operations;
    std::vector<Corner_frame_edit>          edits;
    std::vector<bool>                       is_operation_made(m_geometry_edits.size(), false);
    for (const Group& group : m_groups) {
        if (!group.geometry_edit.has_value() || !has_turned(m_geometry_edits[group.geometry_edit.value()])) {
            continue;
        }
        if (group.forked) {
            operations.push_back(group.make_fork_operation());
        }
        if (is_operation_made[group.geometry_edit.value()]) {
            continue; // one operation per Geometry
        }
        is_operation_made[group.geometry_edit.value()] = true;
        const Geometry_edit& edit = m_geometry_edits[group.geometry_edit.value()];
        edits.clear();
        edits.reserve(edit.corners.size());
        for (std::size_t i = 0, end = edit.corners.size(); i < end; ++i) {
            if (edit.is_turned[i] != 0) {
                edits.push_back(Corner_frame_edit{.corner = edit.corners[i], .frame = edit.current[i], .normal = edit.current[i].normal});
            }
        }
        std::string                error;
        std::shared_ptr<Operation> operation = make_set_corner_frames_operation(
            context, group.mesh.lock(), group.primitive_index, edits, Shared_geometry_edit::geometry_edit_mode, description, error
        );
        if (!operation) {
            log_trs_tool->warn("{} is taken back: {}", description, error);
            cancel(context);
            return;
        }
        operations.push_back(std::move(operation));
    }
    for (Group& group : m_groups) {
        if (group.geometry_edit.has_value() && has_turned(m_geometry_edits[group.geometry_edit.value()])) {
            group.end_hold();
        } else {
            group.end_cancelled(context, group.forked ? &group.fork_before : nullptr);
        }
    }
    finish();
    context.operation_stack->queue(
        (operations.size() == 1)
            ? operations.front()
            : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations), .description = description})
    );
}

void Mesh_frame_transform::cancel(App_context& context)
{
    if (!m_active) {
        return;
    }
    write_state(context, State::start);
    for (Group& group : m_groups) {
        group.end_cancelled(context, group.forked ? &group.fork_before : nullptr);
    }
    finish();
}

void Mesh_frame_transform::finish()
{
    m_active = false;
    m_groups.clear();
    m_geometry_edits.clear();
    m_anchor_stale = true;
}

auto Mesh_frame_transform::is_selection_kept(const App_context& context) -> bool
{
    if (!m_of_selection) {
        return true;
    }
    const Mesh_component_selection& selection = *context.mesh_component_selection;
    std::size_t                     kept      = 0;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        selection.get_selected_corners(entry, m_corner_scratch);
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (m_corner_scratch.empty() || !mesh || !get_corner_frame_edit_refusal(*mesh, entry.primitive_index).empty()) {
            continue;
        }
        const bool is_kept = std::any_of(m_groups.begin(), m_groups.end(), [this, &mesh, &entry](const Group& group) {
            return (group.mesh.lock() == mesh) && (group.primitive_index == entry.primitive_index) && (group.corners == m_corner_scratch);
        });
        if (!is_kept) {
            return false;
        }
        ++kept;
    }
    return kept == m_groups.size();
}

auto Mesh_frame_transform::references_item_host(const erhe::Item_host* const item_host) const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [item_host](const Group& group) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        return mesh && (mesh->get_item_host() == item_host);
    });
}

auto Mesh_frame_transform::references_any(const std::unordered_set<const erhe::Item_base*>& items) const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [&items](const Group& group) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        return !mesh || items.contains(static_cast<const erhe::Item_base*>(mesh.get()));
    });
}

auto Mesh_frame_transform::references_geometry(const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [&mesh, &geometry](const Group& group) {
        return (group.mesh.lock().get() == &mesh) || (group.geometry.get() == &geometry);
    });
}

auto Mesh_frame_transform::is_geometry_replaced() const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [](const Group& group) { return group.refused || group.is_geometry_replaced(); });
}
#pragma endregion Edit

} // namespace editor
