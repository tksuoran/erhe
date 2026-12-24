#include "tools/mesh_frame_overlay.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "tools/weld_state_cache.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <tuple>

using erhe::geometry::Weld_state;
using erhe::geometry::get_pointf;
using erhe::geometry::to_glm_vec3;

namespace editor {

namespace {

[[nodiscard]] constexpr auto kind_bit(const Frame_vector_kind kind) -> unsigned int
{
    return 1u << static_cast<unsigned int>(kind);
}

constexpr unsigned int c_normal_kinds  = kind_bit(Frame_vector_kind::normal);
constexpr unsigned int c_tangent_kinds = kind_bit(Frame_vector_kind::tangent) | kind_bit(Frame_vector_kind::bitangent);

constexpr std::array<Frame_vector_kind, c_frame_vector_kind_count> c_kinds{
    Frame_vector_kind::normal, Frame_vector_kind::tangent, Frame_vector_kind::bitangent
};

constexpr std::size_t c_mirrored_bitangent_color = 3; // after the three kinds, in m_lines

constexpr unsigned int c_vector_stencil_reference{4}; // over the point and corner marks (3), under the gizmo's arrows (6)

constexpr float c_tip_grab_limit  {0.35f}; // of the grab radius, in vector lengths: short vectors leave room for other gestures
constexpr float c_tip_cover_margin{0.5f};  // how far behind the content a tip still counts as on it, in vector lengths
constexpr float c_same_place      {1.0f};  // pixels: of tips this close together a selected one is picked, then the nearest to the camera

constexpr unsigned int c_disc_stencil_reference{6}; // over the rings, the hovered one (5) too

constexpr int   c_rest_segments      {32};    // of a ring: a quarter of a pixel off the circle
constexpr float c_gizmo_line_width   {-2.0f}; // pixels
constexpr float c_gizmo_blocked_alpha{0.35f};
constexpr float c_rest_disc_size     {0.1f};  // of the sphere's radius
constexpr float c_far_disc_alpha     {0.35f};
constexpr float c_enter_margin       {4.0f};  // pixels: a disc at the outline of the sphere sticks out

[[nodiscard]] auto count_kinds(const unsigned int kinds) -> std::size_t
{
    return static_cast<std::size_t>(std::count_if(c_kinds.begin(), c_kinds.end(), [kinds](const Frame_vector_kind kind) { return (kinds & kind_bit(kind)) != 0; }));
}

[[nodiscard]] auto get_enabled_kinds(const Mesh_component_style& style) -> unsigned int
{
    return
        (style.show_normals    ? kind_bit(Frame_vector_kind::normal)    : 0u) |
        (style.show_tangents   ? kind_bit(Frame_vector_kind::tangent)   : 0u) |
        (style.show_bitangents ? kind_bit(Frame_vector_kind::bitangent) : 0u);
}

// The render shape of a mesh primitive when it shows this Geometry, else null.
[[nodiscard]] auto get_shape(const erhe::scene::Mesh& mesh, const std::size_t primitive_index, const std::shared_ptr<erhe::geometry::Geometry>& geometry) -> const erhe::primitive::Primitive_render_shape*
{
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh.get_primitives();
    if ((primitive_index >= primitives.size()) || !primitives[primitive_index].primitive || !primitives[primitive_index].primitive->render_shape) {
        return nullptr;
    }
    const erhe::primitive::Primitive_render_shape& shape = *primitives[primitive_index].primitive->render_shape;
    return (shape.get_geometry_const() == geometry) ? &shape : nullptr;
}

[[nodiscard]] auto get_group_corners(const Weld_state& weld_state, const std::size_t group) -> std::span<const GEO::index_t>
{
    return std::span<const GEO::index_t>{weld_state.corners}.subspan(weld_state.groups[group].first, weld_state.groups[group].count);
}

[[nodiscard]] auto get_side_length(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> float
{
    const GEO::index_t next = (corner + 1 == mesh.facets.corners_end(facet)) ? mesh.facets.corners_begin(facet) : (corner + 1);
    return GEO::distance(get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)), get_pointf(mesh.vertices, mesh.facet_corners.vertex(next)));
}

// By the inverse of a point's distance: how many pixels a length across the view has.
[[nodiscard]] auto get_pixel_scale(const Frame_pick& pick) -> float
{
    return pick.half_viewport.y * glm::length(glm::vec3{pick.clip_from_world[0][1], pick.clip_from_world[1][1], pick.clip_from_world[2][1]});
}

[[nodiscard]] auto get_pixels_per_length(const Frame_pick& pick, const float pixel_scale, const glm::vec3& position) -> float
{
    const float w = (pick.clip_from_world * glm::vec4{position, 1.0f}).w;
    return (w > 0.0f) ? (pixel_scale / w) : 0.0f; // 0: behind the eye
}

[[nodiscard]] auto normalize_or_zero(const glm::vec3& v) -> glm::vec3
{
    const float length = glm::length(v);
    return (length > 0.0f) ? (v / length) : glm::vec3{0.0f};
}

template <typename T>
[[nodiscard]] auto is_same_owner(const std::weak_ptr<T>& lhs, const std::weak_ptr<T>& rhs) -> bool
{
    return !lhs.owner_before(rhs) && !rhs.owner_before(lhs);
}

} // anonymous namespace

auto c_str(const Frame_vector_kind kind) -> const char*
{
    switch (kind) {
        case Frame_vector_kind::normal:    return "normal";
        case Frame_vector_kind::tangent:   return "tangent";
        case Frame_vector_kind::bitangent: return "bitangent";
    }
    return "";
}

auto c_str(const Frame_vector_strength strength) -> const char*
{
    switch (strength) {
        case Frame_vector_strength::other:    return "other";
        case Frame_vector_strength::selected: return "selected";
        case Frame_vector_strength::hovered:  return "hovered";
    }
    return "";
}

auto Mesh_frame_overlay::Geometry_data::get_mean_side_length() const -> float
{
    return side_lengths.empty() ? 0.0f : static_cast<float>(side_length_sum / static_cast<double>(side_lengths.size()));
}

void Mesh_frame_overlay::Vector_list::clear()
{
    records.clear();
    corners.clear();
    facets .clear();
    points .clear();
    facet_normals.clear();
    left_out = 0;
}

auto Mesh_frame_overlay::Target::is_same(const Target& other) const -> bool
{
    return is_same_owner(mesh, other.mesh) && is_same_owner(geometry, other.geometry) && (primitive_index == other.primitive_index);
}

auto Mesh_frame_overlay::Target::is_live(const Mesh_component_selection& selection) const -> bool
{
    return selection.is_live(mesh.lock(), primitive_index, geometry.lock());
}

auto c_str(const Frame_gizmo_state state) -> const char*
{
    switch (state) {
        case Frame_gizmo_state::rest:         return "rest";
        case Frame_gizmo_state::large:        return "large";
        case Frame_gizmo_state::beside_large: return "beside_large";
        case Frame_gizmo_state::hidden:       return "hidden";
    }
    return "";
}

auto Frame_gizmo::get_disc_position() const -> glm::vec3
{
    return center + (radius * axes[static_cast<int>(Frame_vector_kind::normal)]);
}

auto get_disc_strength(const glm::vec3& center, const glm::vec3& position, const glm::vec3& eye) -> float
{
    const bool is_far_side = (glm::dot(position - center, eye - position) < 0.0f) && (glm::distance(eye, center) > glm::distance(position, center));
    return is_far_side ? c_far_disc_alpha : 1.0f;
}

auto make_rings(const Frame_gizmo_view& view, const Frame_gizmo& gizmo) -> Rotate_rings
{
    const glm::vec3 eye = view.get_eye(gizmo.center);
    return Rotate_rings{
        .eye    = eye,
        .center = gizmo.center,
        .frames = make_ring_frames(gizmo.axes),
        .radii  = {gizmo.radius, gizmo.radius, gizmo.radius},
        .arcs   = (glm::distance(eye, gizmo.center) > gizmo.radius) ? view.arcs : Ring_arcs::all // from inside, the discs hide what is ahead
    };
}

Mesh_frame_overlay::Mesh_frame_overlay(App_context& context, const Mesh_component_selection& selection, Weld_state_cache& weld_states)
    : m_context    {context}
    , m_selection  {selection}
    , m_weld_states{weld_states}
{
}

#pragma region Changes
void Mesh_frame_overlay::on_lists_changed()
{
    ++m_revision;
    m_lists_dirty = true;
    if (!is_mesh_component_mode(m_selection.get_mode())) {
        update(); // nothing is drawn: let the lists go
    }
}

void Mesh_frame_overlay::on_geometry_changed(const erhe::scene::Mesh& mesh)
{
    ++m_revision;
    // An entry or a hover of the mesh may show another Geometry now, also one without data yet.
    m_lists_dirty = m_lists_dirty || (m_hover_mesh.lock().get() == &mesh);
    for (const Mesh_component_entry& entry : m_selection.get_entries()) {
        m_lists_dirty = m_lists_dirty || (entry.mesh.lock().get() == &mesh);
    }
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        if (mesh_primitive.primitive && mesh_primitive.primitive->render_shape && mesh_primitive.primitive->render_shape->get_geometry_const()) {
            on_geometry_changed(*mesh_primitive.primitive->render_shape->get_geometry_const());
        }
    }
}

void Mesh_frame_overlay::on_geometry_changed(const erhe::geometry::Geometry& geometry)
{
    ++m_revision;
    const auto is_of_geometry = [&geometry](const std::unique_ptr<Geometry_data>& data) { return data->geometry.lock().get() == &geometry; };
    if (std::any_of(m_geometry_data.begin(), m_geometry_data.end(), is_of_geometry)) {
        clear_lists(); // they point to the data
        std::erase_if(m_geometry_data, is_of_geometry);
        m_lists_dirty = true;
    }
}

auto Mesh_frame_overlay::set_hover(const Hovered_component& hover) -> Focus_change
{
    const Mesh_component_mode mode    = m_selection.get_mode();
    const bool                is_same_mesh =
        (m_hover_mesh.lock() == hover.mesh) && (m_hover_geometry.lock() == hover.geometry) && (m_hover_element.primitive_index == hover.primitive_index);
    const bool is_same_element =
        ((mode != Mesh_component_mode::vertex) || (m_hover_element.vertex == hover.vertex)) &&
        ((mode != Mesh_component_mode::corner) || (m_hover_element.corner == hover.corner)) &&
        ((mode != Mesh_component_mode::face  ) || (m_hover_element.facet  == hover.facet )) &&
        ((mode != Mesh_component_mode::edge  ) || (m_hover_element.edge   == hover.edge  ));
    if (is_same_mesh && (!hover.mesh || is_same_element)) {
        return Focus_change::none;
    }
    ++m_revision;
    m_hover_dirty    = true;
    m_hover_mesh     = hover.mesh;
    m_hover_geometry = hover.geometry;
    m_hover_element  = hover;
    m_hover_element.mesh    .reset();
    m_hover_element.geometry.reset();
    if (!is_same_mesh && (m_context.editor_settings->mesh_component_style.vectors_of == Mesh_vector_elements::all)) {
        m_lists_dirty = true;
    }
    if (!hover.mesh || (is_same_owner(m_focus_geometry, m_hover_geometry) && (m_focus_vertex == hover.vertex))) {
        return Focus_change::none;
    }
    m_focus_geometry = hover.geometry;
    m_focus_vertex   = hover.vertex;
    const std::span<Target> targets = get_targets();
    m_lists_dirty = m_lists_dirty || std::any_of(targets.begin(), targets.end(), [this](const Target& target) {
        return target.is_capped() && is_same_owner(target.geometry, m_focus_geometry);
    });
    m_gizmos_dirty = m_gizmos_dirty || std::any_of(targets.begin(), targets.end(), [](const Target& target) { return target.gizmos_left_out > 0; });
    return Focus_change::moved;
}

void Mesh_frame_overlay::update_corners(const erhe::geometry::Geometry& geometry, const std::span<const GEO::index_t> corners)
{
    ERHE_PROFILE_FUNCTION();

    ++m_revision;
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (const std::unique_ptr<Geometry_data>& data : m_geometry_data) {
        if (data->geometry.lock().get() != &geometry) {
            continue;
        }
        for (const GEO::index_t corner : corners) {
            const float length = get_side_length(mesh, geometry.get_corner_facet(corner), corner);
            data->side_length_sum += static_cast<double>(length) - static_cast<double>(data->side_lengths[corner]);
            data->side_lengths[corner] = length;
            data->marks       [corner] = 1;
            data->known_normals[geometry.get_corner_facet(corner)] = 0;
        }
        const auto write_list = [&](Vector_list& list) {
            for (Record& record : list.records) {
                const std::span<const GEO::index_t> record_corners = std::span<const GEO::index_t>{list.corners}.subspan(record.first, record.count);
                if (std::any_of(record_corners.begin(), record_corners.end(), [&data](const GEO::index_t corner) { return data->marks[corner] != 0; })) {
                    write_record(geometry, data->normal_style, list, record);
                }
            }
        };
        const auto write_points = [&](Vector_list& list) {
            for (const Point& point : list.points) {
                const std::span<const GEO::index_t> point_corners = geometry.has_connectivity() ? std::span<const GEO::index_t>{geometry.get_vertex_corners(point.vertex)} : std::span<const GEO::index_t>{};
                if (std::any_of(point_corners.begin(), point_corners.end(), [&data](const GEO::index_t corner) { return data->marks[corner] != 0; })) {
                    write_point(geometry, *data, list, point);
                }
            }
        };
        for (Target& target : get_targets()) {
            if (target.data == data.get()) {
                write_list(target.selected);
                write_list(target.others);
                write_points(target.selected);
                write_points(target.others);
                for (Gizmo& gizmo : target.gizmos) {
                    if (data->marks[gizmo.corner] != 0) {
                        write_gizmo(geometry, data->normal_style, gizmo);
                    }
                }
            }
        }
        if (m_hover_target.data == data.get()) {
            write_list(m_hover_target.selected);
            write_points(m_hover_target.selected);
        }
        for (const GEO::index_t corner : corners) {
            data->marks[corner] = 0;
        }
        ++m_corner_updates;
    }
}

auto Mesh_frame_overlay::is_hovered(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) const -> bool
{
    return (m_hover_mesh.lock().get() == &mesh) && (m_hover_element.primitive_index == primitive_index);
}

auto Mesh_frame_overlay::get_focus_vertex(const erhe::geometry::Geometry& geometry) const -> std::optional<GEO::index_t>
{
    if ((m_focus_geometry.lock().get() == &geometry) && (m_focus_vertex < geometry.get_mesh().vertices.nb())) {
        return m_focus_vertex;
    }
    return {};
}
#pragma endregion Changes

#pragma region Lists
void Mesh_frame_overlay::clear_lists()
{
    for (Target& target : get_targets()) {
        target.data = nullptr;
        target.selected.clear();
        target.others  .clear();
        target.gizmos  .clear();
        target.gizmo_corners.clear();
        target.gizmos_left_out = 0;
    }
    m_target_count = 0;
    m_hover_target.data = nullptr;
    m_hover_target.selected.clear();
}

auto Mesh_frame_overlay::get_targets() -> std::span<Target>
{
    return std::span<Target>{m_targets}.first(m_target_count);
}

auto Mesh_frame_overlay::add_target() -> Target&
{
    if (m_target_count == m_targets.size()) {
        m_targets.emplace_back();
    }
    Target& target = m_targets[m_target_count++];
    target.named.clear();
    return target;
}

auto Mesh_frame_overlay::get_geometry_data(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) -> Geometry_data&
{
    const erhe::primitive::Primitive_render_shape&   shape        = *mesh.get_primitives().at(primitive_index).primitive->render_shape;
    const std::shared_ptr<erhe::geometry::Geometry>& geometry     = shape.get_geometry_const();
    const erhe::geometry::Normal_style               normal_style = shape.get_normal_style();
    for (const std::unique_ptr<Geometry_data>& data : m_geometry_data) {
        if ((data->normal_style == normal_style) && (data->geometry.lock() == geometry)) {
            return *data;
        }
    }
    Geometry_data& data = *m_geometry_data.emplace_back(std::make_unique<Geometry_data>());
    data.geometry     = geometry;
    data.normal_style = normal_style;
    const GEO::Mesh& geo_mesh = geometry->get_mesh();
    data.side_lengths.resize(geo_mesh.facet_corners.nb());
    data.marks       .resize(geo_mesh.facet_corners.nb(), 0);
    data.point_indices.resize(geo_mesh.vertices.nb(), 0);
    data.facet_normals.resize(geo_mesh.facets.nb());
    data.known_normals.resize(geo_mesh.facets.nb(), 0);
    for (const GEO::index_t facet : geo_mesh.facets) {
        for (const GEO::index_t corner : geo_mesh.facets.corners(facet)) {
            data.side_lengths[corner] = get_side_length(geo_mesh, facet, corner);
            data.side_length_sum += static_cast<double>(data.side_lengths[corner]);
        }
    }
    return data;
}

auto Mesh_frame_overlay::make_build(Target& target, const std::shared_ptr<erhe::scene::Mesh>& mesh, const std::shared_ptr<erhe::geometry::Geometry>& geometry) -> Build
{
    target.data = &get_geometry_data(*mesh, target.primitive_index);
    const Build build{.geometry = *geometry, .weld_state = m_weld_states.get(*mesh, target.primitive_index), .data = *target.data};
    if (((m_kinds & c_tangent_kinds) != 0) && !build.data.has_classes) {
        compute_classes(build);
    }
    m_group_marks.resize(std::max(m_group_marks.size(), build.weld_state.groups.size()), 0);
    return build;
}

void Mesh_frame_overlay::compute_classes(const Build& build)
{
    const GEO::Mesh&                        mesh       = build.geometry.get_mesh();
    const erhe::geometry::Mesh_attributes&  attributes = build.geometry.get_attributes();
    std::vector<erhe::geometry::Corner_frame> frames(mesh.facet_corners.nb());
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            frames[corner] = erhe::geometry::orthonormalize(erhe::geometry::resolve_raw_corner_frame(mesh, attributes, facet, corner, build.data.normal_style));
        }
    }
    build.data.corner_classes.resize(frames.size());
    build.data.class_count = 0;
    for (std::size_t group = 0, end = build.weld_state.groups.size(); group < end; ++group) {
        const std::span<const GEO::index_t> corners = get_group_corners(build.weld_state, group);
        for (const GEO::index_t corner : corners) {
            const GEO::index_t representative = *std::find_if(corners.begin(), corners.end(), [&](const GEO::index_t other) {
                return
                    (other == corner) ||
                    (
                        (build.data.corner_classes[other] == other) &&
                        (frames[other].handedness == frames[corner].handedness) &&
                        erhe::geometry::are_normals_welded(frames[other].tangent, frames[corner].tangent)
                    );
            });
            build.data.corner_classes[corner] = representative;
            build.data.class_count += (representative == corner) ? 1 : 0;
        }
    }
    build.data.has_classes = true;
}

void Mesh_frame_overlay::set_named_marks(const Target& target, const std::uint8_t value)
{
    for (const GEO::index_t corner : target.named) {
        target.data->marks[corner] = value;
    }
}

// Corner mode: a group named as a whole is one item, else each named corner is one of its own and the group is among the
// rest. The other modes: the group's normal is named with any of its corners, and so is each tangent.
auto Mesh_frame_overlay::count_group(const Build& build, const std::size_t group, const Role role) const -> std::size_t
{
    const std::span<const GEO::index_t> corners       = get_group_corners(build.weld_state, group);
    const std::size_t                   normal_count  = count_kinds(m_kinds & c_normal_kinds);
    const std::size_t                   tangent_count = count_kinds(m_kinds & c_tangent_kinds);
    const auto                          is_named      = [&build](const GEO::index_t corner) { return build.data.marks[corner] != 0; };
    const std::size_t                   named_count   = static_cast<std::size_t>(std::count_if(corners.begin(), corners.end(), is_named));
    std::size_t                         class_count      {0};
    std::size_t                         named_class_count{0};
    if (tangent_count > 0) {
        for (const GEO::index_t corner : corners) {
            if (build.data.corner_classes[corner] == corner) {
                ++class_count;
                named_class_count += std::any_of(corners.begin(), corners.end(), [&](const GEO::index_t other) { return is_named(other) && (build.data.corner_classes[other] == corner); }) ? 1 : 0;
            }
        }
    }
    const std::size_t whole = normal_count + (class_count * tangent_count);
    if (m_mode == Mesh_component_mode::corner) {
        const bool is_whole = named_count == corners.size();
        return (role == Role::named)
            ? (is_whole ? whole : (named_count * (normal_count + tangent_count)))
            : (is_whole ? 0     : whole);
    }
    const std::size_t named = ((named_count > 0) ? normal_count : 0) + (named_class_count * tangent_count);
    return (role == Role::named) ? named : (whole - named);
}

void Mesh_frame_overlay::append_group(const Build& build, const std::size_t group, const Role role, Vector_list& list)
{
    const Weld_state::Group&            weld_group  = build.weld_state.groups[group];
    const std::span<const GEO::index_t> corners     = get_group_corners(build.weld_state, group);
    const auto                          is_named    = [&build](const GEO::index_t corner) { return build.data.marks[corner] != 0; };
    const std::size_t                   named_count = static_cast<std::size_t>(std::count_if(corners.begin(), corners.end(), is_named));
    const auto                          append      = [&](const unsigned int kinds, auto&& includes) {
        m_members      .clear();
        m_member_facets.clear();
        for (std::size_t i = weld_group.first, end = weld_group.first + weld_group.count; i < end; ++i) {
            if (includes(build.weld_state.corners[i])) {
                m_members      .push_back(build.weld_state.corners[i]);
                m_member_facets.push_back(build.weld_state.corner_facets[i]);
            }
        }
        append_record(build, kinds, list);
    };

    const bool is_corner_mode = m_mode == Mesh_component_mode::corner;
    const bool is_whole       = named_count == corners.size();
    if (is_corner_mode && (role == Role::named) && !is_whole) {
        for (const GEO::index_t corner : corners) {
            if (is_named(corner)) {
                append(m_kinds, [corner](const GEO::index_t other) { return other == corner; });
            }
        }
        return;
    }
    if (is_corner_mode && (role == Role::rest) && is_whole) {
        return;
    }
    // One record when one frame does for the whole group.
    const auto class_of     = [&build](const GEO::index_t corner) { return build.data.corner_classes[corner]; };
    const bool has_tangents = (m_kinds & c_tangent_kinds) != 0;
    const bool has_normal   = ((m_kinds & c_normal_kinds) != 0) && (is_corner_mode || ((named_count > 0) == (role == Role::named)));
    const bool is_one_class = has_tangents && std::all_of(corners.begin(), corners.end(), [&](const GEO::index_t corner) { return class_of(corner) == corners.front(); });
    if (has_normal) {
        append(is_one_class ? m_kinds : c_normal_kinds, [](GEO::index_t) { return true; });
        if (is_one_class) {
            return;
        }
    }
    if (!has_tangents) {
        return;
    }
    for (const GEO::index_t representative : corners) {
        if (class_of(representative) != representative) {
            continue;
        }
        const bool is_class_named = std::any_of(corners.begin(), corners.end(), [&](const GEO::index_t corner) { return is_named(corner) && (class_of(corner) == representative); });
        if (is_corner_mode || (is_class_named == (role == Role::named))) {
            append(m_kinds & c_tangent_kinds, [&](const GEO::index_t corner) { return class_of(corner) == representative; });
        }
    }
}

void Mesh_frame_overlay::append_record(const Build& build, const unsigned int kinds, Vector_list& list)
{
    Record& record = list.records.emplace_back();
    record.first = list.corners.size();
    record.count = m_members.size();
    record.kinds = kinds;
    list.corners.insert(list.corners.end(), m_members.begin(), m_members.end());
    list.facets .insert(list.facets .end(), m_member_facets.begin(), m_member_facets.end());
    write_record(build.geometry, build.data.normal_style, list, record);

    const GEO::index_t vertex      = build.geometry.get_mesh().facet_corners.vertex(m_members.front());
    std::uint32_t&     point_index = build.data.point_indices[vertex];
    if (point_index == 0) {
        const std::size_t count = build.geometry.has_connectivity() ? build.geometry.get_vertex_corners(vertex).size() : 0;
        list.points.push_back(Point{.vertex = vertex, .first = list.facet_normals.size(), .count = count});
        list.facet_normals.resize(list.facet_normals.size() + count);
        write_point(build.geometry, build.data, list, list.points.back());
        point_index = static_cast<std::uint32_t>(list.points.size());
    }
    record.point_index = point_index - 1;
}

void Mesh_frame_overlay::write_point(const erhe::geometry::Geometry& geometry, Geometry_data& data, Vector_list& list, const Point& point)
{
    if (point.count == 0) {
        return;
    }
    std::size_t i = point.first;
    for (const GEO::index_t corner : geometry.get_vertex_corners(point.vertex)) {
        const GEO::index_t facet = geometry.get_corner_facet(corner);
        if (data.known_normals[facet] == 0) {
            data.facet_normals[facet] = normalize_or_zero(to_glm_vec3(erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), facet)));
            data.known_normals[facet] = 1;
        }
        list.facet_normals[i++] = data.facet_normals[facet];
    }
}

void Mesh_frame_overlay::end_points(const Build& build, const Vector_list& list)
{
    for (const Point& point : list.points) {
        build.data.point_indices[point.vertex] = 0;
    }
}

void Mesh_frame_overlay::write_record(const erhe::geometry::Geometry& geometry, const erhe::geometry::Normal_style normal_style, Vector_list& list, Record& record)
{
    const GEO::Mesh&                   mesh   = geometry.get_mesh();
    const GEO::index_t                 corner = list.corners[record.first];
    const erhe::geometry::Corner_frame frame  = erhe::geometry::orthonormalize(
        erhe::geometry::resolve_raw_corner_frame(mesh, geometry.get_attributes(), list.facets[record.first], corner, normal_style)
    );
    record.point      = to_glm_vec3(get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)));
    record.normal     = to_glm_vec3(frame.normal);
    record.tangent    = to_glm_vec3(frame.tangent);
    record.handedness = frame.handedness;
}

void Mesh_frame_overlay::walk_groups(const Build& build, const GEO::index_t seed, const Role role, std::size_t& budget, Vector_list& list)
{
    const auto append_within_budget = [&](const std::size_t group) -> Walk_step {
        const std::size_t count = count_group(build, group, role);
        if (count > budget) {
            return Walk_step::stop;
        }
        if (count > 0) {
            append_group(build, group, role, list);
            budget -= count;
        }
        return Walk_step::proceed;
    };
    if (!build.geometry.has_connectivity()) {
        for (std::size_t group = 0, end = build.weld_state.groups.size(); group < end; ++group) {
            if (append_within_budget(group) == Walk_step::stop) {
                return;
            }
        }
        return;
    }
    m_walk.run(build.geometry, seed, [&](const GEO::index_t vertex) -> Walk_step {
        for (const GEO::index_t corner : build.geometry.get_vertex_corners(vertex)) {
            const std::size_t group = build.weld_state.corner_groups[corner];
            if (get_group_corners(build.weld_state, group).front() != corner) {
                continue;
            }
            if ((budget == 0) || (append_within_budget(group) == Walk_step::stop)) {
                return Walk_step::stop;
            }
        }
        return Walk_step::proceed;
    });
}

// The marks of target.named are set. Appends what fits the budget and takes it from it.
void Mesh_frame_overlay::build_named(const Build& build, Target& target, std::size_t& budget)
{
    const auto for_each_named_group = [&](auto&& visit) {
        for (const GEO::index_t corner : target.named) {
            const std::size_t group = build.weld_state.corner_groups[corner];
            if (m_group_marks[group] == 0) {
                m_group_marks[group] = 1;
                visit(group);
            }
        }
        for (const GEO::index_t corner : target.named) {
            m_group_marks[build.weld_state.corner_groups[corner]] = 0;
        }
    };
    std::size_t count = 0;
    for_each_named_group([&](const std::size_t group) { count += count_group(build, group, Role::named); });
    if (count <= budget) {
        for_each_named_group([&](const std::size_t group) { append_group(build, group, Role::named, target.selected); });
        budget -= count;
        return;
    }
    const std::size_t  budget_before = budget;
    const GEO::index_t first_vertex  = build.geometry.get_mesh().facet_corners.vertex(target.named.front());
    walk_groups(build, get_focus_vertex(build.geometry).value_or(first_vertex), Role::named, budget, target.selected);
    target.selected.left_out = count - (budget_before - budget);
    budget = 0; // selected ones come first: nothing else takes what a large group left
}

void Mesh_frame_overlay::build_rest(const Build& build, Target& target, std::size_t& budget)
{
    const std::size_t group_count = build.weld_state.groups.size();
    std::size_t       count       = (group_count * count_kinds(m_kinds & c_normal_kinds));
    if ((m_kinds & c_tangent_kinds) != 0) {
        count += build.data.class_count * count_kinds(m_kinds & c_tangent_kinds);
    }
    // What the named list shows is not among the rest, except that a partly named group has a mark of its own in corner mode.
    for (const GEO::index_t corner : target.named) {
        const std::size_t group = build.weld_state.corner_groups[corner];
        if (m_group_marks[group] == 0) {
            m_group_marks[group] = 1;
            const bool has_both = (m_mode == Mesh_component_mode::corner) && (count_group(build, group, Role::rest) > 0);
            count -= has_both ? 0 : count_group(build, group, Role::named);
        }
    }
    for (const GEO::index_t corner : target.named) {
        m_group_marks[build.weld_state.corner_groups[corner]] = 0;
    }
    if (count <= budget) {
        for (std::size_t group = 0; group < group_count; ++group) {
            if (count_group(build, group, Role::rest) > 0) {
                append_group(build, group, Role::rest, target.others);
            }
        }
        budget -= count;
        return;
    }
    const std::size_t  budget_before = budget;
    const GEO::index_t first_vertex  = target.named.empty() ? 0 : build.geometry.get_mesh().facet_corners.vertex(target.named.front());
    if (budget > 0) {
        walk_groups(build, get_focus_vertex(build.geometry).value_or(first_vertex), Role::rest, budget, target.others);
    }
    target.others.left_out = count - (budget_before - budget);
    budget = 0;
}

void Mesh_frame_overlay::rebuild_lists()
{
    ERHE_PROFILE_FUNCTION();

    clear_lists();
    std::erase_if(m_geometry_data, [](const std::unique_ptr<Geometry_data>& data) { return data->geometry.expired(); });
    const Mesh_component_style& style = m_context.editor_settings->mesh_component_style;
    m_mode  = m_selection.get_mode();
    m_kinds = is_mesh_component_mode(m_mode) ? get_enabled_kinds(style) : 0;
    ++m_list_rebuilds;
    if (m_kinds == 0) {
        m_geometry_data.clear();
        return;
    }

    // An entry whose mesh is out of the scene stays a target, for its return, after those in it.
    const std::shared_ptr<erhe::scene::Mesh>        hover_mesh     = m_hover_mesh.lock();
    const std::shared_ptr<erhe::geometry::Geometry> hover_geometry = m_hover_geometry.lock();
    const bool shows_all = style.vectors_of == Mesh_vector_elements::all;
    if (shows_all && hover_mesh && (get_shape(*hover_mesh, m_hover_element.primitive_index, hover_geometry) != nullptr)) {
        Target& target = add_target(); // first: its rest is preferred
        target.mesh            = m_hover_mesh;
        target.primitive_index = m_hover_element.primitive_index;
        target.geometry        = m_hover_geometry;
    }
    for (const bool is_live : {true, false}) {
        for (const Mesh_component_entry& entry : m_selection.get_entries()) {
            const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
            const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
            if (!mesh || !geometry || (get_shape(*mesh, entry.primitive_index, geometry) == nullptr) || (m_selection.is_live(entry) != is_live)) {
                continue;
            }
            const bool is_hover_target = (m_target_count > 0) && shows_all && (mesh == hover_mesh) && (geometry == hover_geometry) && (entry.primitive_index == m_hover_element.primitive_index);
            Target&    target          = is_hover_target ? m_targets.front() : add_target();
            target.mesh            = entry.mesh;
            target.primitive_index = entry.primitive_index;
            target.geometry        = entry.geometry;
            m_selection.get_selected_corners(entry, target.named);
        }
    }

    std::size_t budget = c_max_vectors;
    const auto for_each_build = [this](auto&& f) {
        for (Target& target : get_targets()) {
            const std::shared_ptr<erhe::scene::Mesh>        mesh     = target.mesh.lock();
            const std::shared_ptr<erhe::geometry::Geometry> geometry = target.geometry.lock();
            const Build build = make_build(target, mesh, geometry);
            set_named_marks(target, 1);
            f(build, target);
            set_named_marks(target, 0);
        }
    };
    for_each_build([&](const Build& build, Target& target) {
        if (!target.named.empty()) {
            build_named(build, target, budget);
            end_points(build, target.selected);
        }
    });
    if (shows_all) {
        for_each_build([&](const Build& build, Target& target) {
            build_rest(build, target, budget);
            end_points(build, target.others);
        });
    }
}

void Mesh_frame_overlay::rebuild_hover()
{
    ERHE_PROFILE_FUNCTION();

    ++m_hover_rebuilds;
    m_hover_target.data = nullptr;
    m_hover_target.named   .clear();
    m_hover_target.selected.clear();
    for (Target& target : get_targets()) {
        for (Record& record : target.selected.records) {
            record.is_hovered = false;
        }
        for (Record& record : target.others.records) {
            record.is_covered = false;
        }
    }
    const std::shared_ptr<erhe::scene::Mesh>        mesh     = m_hover_mesh.lock();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = m_hover_geometry.lock();
    if ((m_kinds == 0) || !mesh || !geometry || (get_shape(*mesh, m_hover_element.primitive_index, geometry) == nullptr)) {
        return;
    }
    m_hover_target.mesh            = mesh;
    m_hover_target.primitive_index = m_hover_element.primitive_index;
    m_hover_target.geometry        = geometry;
    std::vector<GEO::index_t>& named = m_hover_target.named;
    switch (m_mode) {
        case Mesh_component_mode::corner: {
            named.push_back(m_hover_element.corner);
            break;
        }
        case Mesh_component_mode::face: {
            erhe::geometry::get_corners_of_facet(*geometry, m_hover_element.facet, named);
            break;
        }
        case Mesh_component_mode::vertex: {
            if (geometry->has_connectivity()) {
                erhe::geometry::get_corners_of_vertex(*geometry, m_hover_element.vertex, named);
            }
            break;
        }
        case Mesh_component_mode::edge: {
            const GEO::index_t edge = geometry->has_edge_connectivity() ? geometry->get_edge(m_hover_element.edge.first, m_hover_element.edge.second) : GEO::NO_EDGE;
            if (edge != GEO::NO_EDGE) {
                erhe::geometry::get_corners_of_edge(*geometry, edge, named);
            }
            break;
        }
        default: {
            break;
        }
    }
    if (named.empty()) {
        return;
    }
    std::size_t budget = c_max_vectors;
    const Build build  = make_build(m_hover_target, mesh, geometry);
    set_named_marks(m_hover_target, 1);
    build_named(build, m_hover_target, budget);
    end_points(build, m_hover_target.selected);
    set_named_marks(m_hover_target, 0);

    // The same vectors in another list: a selected one is highlighted there, another one is drawn here only.
    const auto get_key = [](const Vector_list& list, const Record& record) {
        return std::tuple<GEO::index_t, std::size_t, unsigned int>{list.corners[record.first], record.count, record.kinds};
    };
    Vector_list& hover_list = m_hover_target.selected;
    const auto find_hovered = [&](const Vector_list& list, const Record& record) -> Record* {
        // The marks of the named corners say whether a search is worth it.
        if (build.data.marks[list.corners[record.first]] == 0) {
            return nullptr;
        }
        const auto i = std::find_if(hover_list.records.begin(), hover_list.records.end(), [&](const Record& hovered) { return get_key(hover_list, hovered) == get_key(list, record); });
        return (i != hover_list.records.end()) ? &*i : nullptr;
    };
    for (const Record& record : hover_list.records) {
        build.data.marks[hover_list.corners[record.first]] = 1;
    }
    for (Target& target : get_targets()) {
        if (!target.is_same(m_hover_target)) {
            continue;
        }
        for (Record& record : target.selected.records) {
            Record* const hovered = find_hovered(target.selected, record);
            if (hovered != nullptr) {
                record.is_hovered   = true;
                hovered->is_covered = true;
            }
        }
        for (Record& record : target.others.records) {
            record.is_covered = find_hovered(target.others, record) != nullptr;
        }
    }
    for (const Record& record : hover_list.records) {
        build.data.marks[hover_list.corners[record.first]] = 0;
    }
}

// Those around the point last hovered first, else around the selection.
void Mesh_frame_overlay::assign_gizmos()
{
    ERHE_PROFILE_FUNCTION();

    std::size_t budget = c_max_gizmos;
    for (const bool is_focus : {true, false}) {
        for (Target& target : get_targets()) {
            if (is_same_owner(target.geometry, m_focus_geometry) == is_focus) {
                assign_gizmos(target, budget);
            }
        }
    }
}

void Mesh_frame_overlay::assign_gizmos(Target& target, std::size_t& budget)
{
    target.gizmos       .clear();
    target.gizmo_corners.clear();
    target.gizmos_left_out = 0;
    const std::shared_ptr<erhe::geometry::Geometry> geometry = target.geometry.lock();
    if ((target.data == nullptr) || !geometry || target.named.empty()) {
        return;
    }
    const GEO::Mesh&     mesh    = geometry->get_mesh();
    const GEO::index_t   focus   = get_focus_vertex(*geometry).value_or(mesh.facet_corners.vertex(target.named.front()));
    const glm::vec3      middle  = to_glm_vec3(get_pointf(mesh.vertices, focus));
    std::vector<Record>& records = target.selected.records;
    m_gizmo_candidates.clear();
    for (std::size_t i = 0, end = records.size(); i < end; ++i) {
        Record& record = records[i];
        record.has_gizmo = false;
        if ((record.kinds & c_normal_kinds) == 0) {
            continue;
        }
        std::size_t named = record.first;
        while (!std::binary_search(target.named.begin(), target.named.end(), target.selected.corners[named])) {
            ++named; // a selected record has a named corner
        }
        const glm::vec3 offset = record.point - middle;
        m_gizmo_candidates.push_back(Gizmo_candidate{
            .vertex   = mesh.facet_corners.vertex(target.selected.corners[named]),
            .corner   = target.selected.corners[named],
            .facet    = target.selected.facets[named],
            .record   = i,
            .distance = glm::dot(offset, offset)
        });
    }
    const auto is_before = [](const Gizmo_candidate& a, const Gizmo_candidate& b) { return std::pair{a.vertex, a.corner} < std::pair{b.vertex, b.corner}; };
    std::sort(m_gizmo_candidates.begin(), m_gizmo_candidates.end(), is_before);

    // One for each normal; in Point mode one for each point.
    m_gizmo_choice.clear();
    for (std::size_t first = 0, end = 0, count = m_gizmo_candidates.size(); first < count; first = end) {
        ++end;
        while ((m_mode == Mesh_component_mode::vertex) && (end < count) && (m_gizmo_candidates[end].vertex == m_gizmo_candidates[first].vertex)) {
            ++end;
        }
        m_gizmo_choice.push_back(m_gizmo_candidates[first]);
        m_gizmo_choice.back().first = first;
        m_gizmo_choice.back().end   = end;
    }
    const std::size_t count = std::min(budget, m_gizmo_choice.size());
    target.gizmos_left_out = m_gizmo_choice.size() - count;
    budget -= count;
    if (target.gizmos_left_out > 0) {
        std::partial_sort(m_gizmo_choice.begin(), m_gizmo_choice.begin() + static_cast<std::ptrdiff_t>(count), m_gizmo_choice.end(), [&is_before](const Gizmo_candidate& a, const Gizmo_candidate& b) {
            return (a.distance != b.distance) ? (a.distance < b.distance) : is_before(a, b);
        });
        m_gizmo_choice.resize(count);
        std::sort(m_gizmo_choice.begin(), m_gizmo_choice.end(), is_before);
    }

    for (const Gizmo_candidate& choice : m_gizmo_choice) {
        Gizmo& gizmo = target.gizmos.emplace_back();
        gizmo.first  = target.gizmo_corners.size();
        gizmo.vertex = choice.vertex;
        gizmo.corner = choice.corner;
        gizmo.facet  = choice.facet;
        for (std::size_t i = choice.first; i < choice.end; ++i) {
            const Record& record = records[m_gizmo_candidates[i].record];
            const auto    begin  = target.selected.corners.begin() + static_cast<std::ptrdiff_t>(record.first);
            target.gizmo_corners.insert(target.gizmo_corners.end(), begin, begin + static_cast<std::ptrdiff_t>(record.count));
        }
        gizmo.count = target.gizmo_corners.size() - gizmo.first;
        std::sort(target.gizmo_corners.begin() + static_cast<std::ptrdiff_t>(gizmo.first), target.gizmo_corners.end());
        records[choice.record].has_gizmo = true;
        write_gizmo(*geometry, target.data->normal_style, gizmo);
    }
    for (std::size_t first = 0, end = 0; first < count; first = end) {
        while ((end < count) && (target.gizmos[end].vertex == target.gizmos[first].vertex)) {
            ++end;
        }
        for (std::size_t i = first; i < end; ++i) {
            target.gizmos[i].nest_index = i - first;
            target.gizmos[i].nest_count = end - first;
        }
    }
}

void Mesh_frame_overlay::write_gizmo(const erhe::geometry::Geometry& geometry, const erhe::geometry::Normal_style normal_style, Gizmo& gizmo)
{
    const GEO::Mesh&                   mesh  = geometry.get_mesh();
    const erhe::geometry::Corner_frame frame = erhe::geometry::orthonormalize(
        erhe::geometry::resolve_raw_corner_frame(mesh, geometry.get_attributes(), gizmo.facet, gizmo.corner, normal_style)
    );
    gizmo.point      = to_glm_vec3(get_pointf(mesh.vertices, mesh.facet_corners.vertex(gizmo.corner)));
    gizmo.normal     = to_glm_vec3(frame.normal);
    gizmo.tangent    = to_glm_vec3(frame.tangent);
    gizmo.handedness = frame.handedness;
}

void Mesh_frame_overlay::update()
{
    if (m_lists_dirty) {
        rebuild_lists();
    }
    if (m_lists_dirty || m_hover_dirty) {
        rebuild_hover();
    }
    if (m_lists_dirty || m_gizmos_dirty) {
        assign_gizmos();
    }
    m_lists_dirty  = false;
    m_hover_dirty  = false;
    m_gizmos_dirty = false;
}
#pragma endregion Lists

#pragma region Use
auto Mesh_frame_overlay::get_vector_length(const Target& target, const glm::mat3& vector_from_node) const -> float
{
    const float scale = (glm::length(vector_from_node[0]) + glm::length(vector_from_node[1]) + glm::length(vector_from_node[2])) / 3.0f;
    return m_context.editor_settings->mesh_component_style.vector_length * target.data->get_mean_side_length() * scale;
}

template <typename F>
void Mesh_frame_overlay::for_each_vector(const Frame_overlay_view& view, const Pass pass, F&& f)
{
    const bool shows_hover = view.hover_vectors == Hover_vectors::shown;
    const auto visit_list  = [&](Target& target, const Vector_list& list, const Frame_vector_strength strength, auto&& includes) {
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = target.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = target.geometry.lock();
        if (list.records.empty() || !m_selection.is_live(mesh, target.primitive_index, geometry) || (mesh->get_item_host() != view.scene_root)) {
            return;
        }
        const glm::mat4 world_from_node  = mesh->world_from_node();
        const glm::mat3 vector_from_node{world_from_node};
        const glm::mat3 normal_from_node = glm::transpose(glm::inverse(vector_from_node));
        const float     length           = get_vector_length(target, vector_from_node);
        for (const Record& record : list.records) {
            if (!includes(record)) {
                continue;
            }
            const glm::vec3 start        = glm::vec3{world_from_node * glm::vec4{record.point, 1.0f}};
            // As res/shaders/standard.vert makes them.
            const bool      has_tangents = (record.kinds & c_tangent_kinds) != 0;
            const glm::vec3 normal       = normalize_or_zero(normal_from_node * record.normal);
            const glm::vec3 tangent      = has_tangents ? normalize_or_zero(vector_from_node * record.tangent) : glm::vec3{0.0f};
            const std::array<glm::vec3, c_frame_vector_kind_count> directions{normal, tangent, has_tangents ? (glm::cross(normal, tangent) * record.handedness) : glm::vec3{0.0f}};
            for (const Frame_vector_kind kind : c_kinds) {
                if ((record.kinds & kind_bit(kind)) != 0) {
                    f(Drawn_vector{
                        .mesh             = *mesh,
                        .target           = target,
                        .list             = list,
                        .record           = record,
                        .strength         = strength,
                        .kind             = kind,
                        .start            = start,
                        .tip              = start + (length * directions[static_cast<std::size_t>(kind)]),
                        .normal           = normal,
                        .normal_from_node = normal_from_node,
                        .has_gizmo        = record.has_gizmo && view.gizmos.has_value() && (kind == Frame_vector_kind::normal)
                    });
                }
            }
        }
    };
    switch (pass) {
        case Pass::others: {
            for (Target& target : get_targets()) {
                visit_list(target, target.others, Frame_vector_strength::other, [&](const Record& record) { return !shows_hover || !record.is_covered; });
            }
            break;
        }
        case Pass::selected: {
            for (Target& target : get_targets()) {
                visit_list(target, target.selected, Frame_vector_strength::selected, [&](const Record& record) { return !shows_hover || !record.is_hovered; });
            }
            break;
        }
        case Pass::highlighted: {
            if (shows_hover) {
                for (Target& target : get_targets()) {
                    visit_list(target, target.selected, Frame_vector_strength::selected, [](const Record& record) { return record.is_hovered; });
                }
                visit_list(m_hover_target, m_hover_target.selected, Frame_vector_strength::hovered, [](const Record& record) { return !record.is_covered; });
            }
            break;
        }
    }
}

template <typename F>
void Mesh_frame_overlay::for_each_gizmo(const Frame_overlay_view& view, F&& f)
{
    if (!view.gizmos.has_value()) {
        return;
    }
    const auto get_live_mesh = [&](const Target& target) -> std::shared_ptr<erhe::scene::Mesh> {
        const std::shared_ptr<erhe::scene::Mesh> mesh = target.mesh.lock();
        return (!target.gizmos.empty() && target.is_live(m_selection) && (mesh->get_item_host() == view.scene_root)) ? mesh : std::shared_ptr<erhe::scene::Mesh>{};
    };
    const auto is_of_target = [](const Frame_gizmo_id& id, const erhe::scene::Mesh* const mesh, const Target& target) { return (id.mesh == mesh) && (id.primitive_index == target.primitive_index); };

    // The large one says what the others are.
    std::optional<glm::vec3> large_center;
    GEO::index_t             large_vertex{GEO::NO_INDEX};
    float                    large_radius{0.0f};
    bool                     fills_view  {false};
    const auto get_large_radius = [&view](const glm::vec3& center, const std::size_t nest_count, const float line_length) -> float {
        return std::max(line_length, view.gizmos->get_rest_radius(center, nest_count - 1, nest_count));
    };
    if (view.large_gizmo.has_value()) {
        for (const Target& target : get_targets()) {
            const std::shared_ptr<erhe::scene::Mesh> mesh = get_live_mesh(target);
            if (!mesh || !is_of_target(view.large_gizmo.value(), mesh.get(), target)) {
                continue;
            }
            const auto i = std::find_if(target.gizmos.begin(), target.gizmos.end(), [&view](const Gizmo& gizmo) { return gizmo.corner == view.large_gizmo->corner; });
            if (i != target.gizmos.end()) {
                const glm::mat4 world_from_node = mesh->world_from_node();
                large_center = glm::vec3{world_from_node * glm::vec4{i->point, 1.0f}};
                large_vertex = i->vertex;
                large_radius = view.held_radius.value_or(get_large_radius(large_center.value(), i->nest_count, get_vector_length(target, glm::mat3{world_from_node})));
                fills_view   = view.gizmos->is_view_filled(large_center.value(), large_radius);
            }
        }
    }
    // On the screen. A sphere that fills the view would hide all others for as long as the pointer is in the view.
    const auto is_hidden = [&](const glm::vec3& center) -> bool { return !fills_view && view.gizmos->is_seen_in_sphere(center, large_center.value(), large_radius); };

    for (const Target& target : get_targets()) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = get_live_mesh(target);
        if (!mesh) {
            continue;
        }
        const glm::mat4 world_from_node  = mesh->world_from_node();
        const glm::mat3 vector_from_node{world_from_node};
        const glm::mat3 normal_from_node = glm::transpose(glm::inverse(vector_from_node));
        const bool      is_blocked       = get_component_edit_block(*mesh) != Component_edit_block::none;
        const float     line_length      = get_vector_length(target, vector_from_node);
        const bool      is_large_target  = large_center.has_value() && is_of_target(view.large_gizmo.value(), mesh.get(), target);
        for (const Gizmo& gizmo : target.gizmos) {
            const glm::vec3         center  = glm::vec3{world_from_node * glm::vec4{gizmo.point, 1.0f}};
            const glm::vec3         normal  = normalize_or_zero(normal_from_node * gizmo.normal);
            const glm::vec3         tangent = normalize_or_zero(vector_from_node * gizmo.tangent);
            const Frame_gizmo_state state   =
                !large_center.has_value()                                      ? Frame_gizmo_state::rest         :
                (is_large_target && (gizmo.corner == view.large_gizmo->corner)) ? Frame_gizmo_state::large        :
                (is_large_target && (gizmo.vertex == large_vertex))             ? Frame_gizmo_state::beside_large :
                is_hidden(center)                                              ? Frame_gizmo_state::hidden       : Frame_gizmo_state::rest;
            const bool is_on_large_sphere = (state == Frame_gizmo_state::large) || (state == Frame_gizmo_state::beside_large);
            const float     rest_radius = view.gizmos->get_rest_radius(center, gizmo.nest_index, gizmo.nest_count);
            const glm::vec3 large_disc  = center + (large_radius * normal);
            f(Frame_gizmo{
                .id           = Frame_gizmo_id{.mesh = mesh.get(), .primitive_index = target.primitive_index, .corner = gizmo.corner},
                .corners      = std::span<const GEO::index_t>{target.gizmo_corners}.subspan(gizmo.first, gizmo.count),
                .center       = center,
                .axes         = glm::mat3{normal, tangent, gizmo.handedness * glm::cross(normal, tangent)},
                .handedness   = gizmo.handedness,
                .radius       = is_on_large_sphere ? large_radius : rest_radius,
                .disc_radius  = is_on_large_sphere ? view.gizmos->get_large_disc_radius(large_disc) : (c_rest_disc_size * rest_radius),
                .line_length  = line_length,
                .large_radius = is_on_large_sphere ? large_radius : get_large_radius(center, gizmo.nest_count, line_length),
                .rest_area    = view.gizmos->get_rest_radius(center, gizmo.nest_count - 1, gizmo.nest_count),
                .nest_index   = gizmo.nest_index,
                .state        = state,
                .is_blocked   = is_blocked,
                .fills_view   = fills_view && (state == Frame_gizmo_state::large)
            });
        }
    }
}

// Unselected ones a pixel thinner, those under the pointer a pixel thicker; a size in the world by a third.
auto Mesh_frame_overlay::get_root_width(const float thickness, const Pass pass) -> float
{
    const float step = (pass == Pass::others) ? -1.0f : ((pass == Pass::highlighted) ? 1.0f : 0.0f);
    return (thickness < 0.0f) ? std::min(thickness - step, -1.0f) : (thickness * (1.0f + (step / 3.0f)));
}

void Mesh_frame_overlay::render(const Render_context& context, const Frame_overlay_view& view)
{
    ERHE_PROFILE_FUNCTION();

    update();
    if (m_kinds == 0) {
        return;
    }
    const Mesh_component_style& style = m_context.editor_settings->mesh_component_style;
    const std::array<glm::vec4, 4> colors{style.normal_color, style.tangent_color, style.bitangent_color, style.mirrored_bitangent_color};
    const std::optional<Frame_gizmo_view> eye  = make_frame_gizmo_view(m_context, context.scene_view);
    const Dot_view                        dots = make_dot_view(m_context, context);
    render_gizmos(context, view);
    render_discs (context, view, dots);
    for (const Pass pass : {Pass::others, Pass::selected, Pass::highlighted}) {
        const float root_width = get_root_width(style.vector_thickness, pass);
        for_each_vector(view, pass, [&](const Drawn_vector& drawn) {
            // The line shader draws a line in the plane of its normal, which holds a tangent or bitangent but not the normal itself.
            const bool        is_normal   = drawn.kind == Frame_vector_kind::normal;
            const bool        is_mirrored = (drawn.kind == Frame_vector_kind::bitangent) && (drawn.record.handedness < 0.0f);
            const std::size_t color       = is_mirrored ? c_mirrored_bitangent_color : static_cast<std::size_t>(drawn.kind);
            const glm::vec3   start       = (is_normal && eye.has_value()) ? lift_root(drawn, eye.value(), dots, root_width) : drawn.start;
            m_lines       [color].push_back(erhe::renderer::Line{start, drawn.tip});
            m_line_normals[color].push_back(is_normal ? glm::vec3{0.0f} : drawn.normal);
        });
        for (std::size_t color = 0; color < colors.size(); ++color) {
            if (m_lines[color].empty()) {
                continue;
            }
            erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, c_vector_stencil_reference, true, true});
            const float alpha = (pass == Pass::others) ? style.unselected_vector_strength : 1.0f;
            line_renderer.add_lines(
                glm::mat4{1.0f}, glm::vec4{glm::vec3{colors[color]}, alpha * colors[color].a}, root_width, 0.0f,
                std::span<const erhe::renderer::Line>{m_lines[color]},
                std::span<const glm::vec3>{m_line_normals[color]}
            );
            m_lines       [color].clear();
            m_line_normals[color].clear();
        }
    }
}

void Mesh_frame_overlay::render_gizmos(const Render_context& context, const Frame_overlay_view& view)
{
    const Mesh_component_style&    style = m_context.editor_settings->mesh_component_style;
    const std::array<glm::vec4, 4> colors{style.normal_color, style.tangent_color, style.bitangent_color, style.mirrored_bitangent_color};
    // Those that can be dragged, then the others, dimmed; the large one is seen through the surface, as the transform gizmo is.
    for (const Frame_gizmo_state state : {Frame_gizmo_state::large, Frame_gizmo_state::rest}) {
        const bool is_large = state == Frame_gizmo_state::large;
        for (const bool is_usable : {true, false}) {
            for_each_gizmo(view, [&](const Frame_gizmo& gizmo) {
                if ((gizmo.state != state) || (is_draggable(view, gizmo) != is_usable) || (view.dragged_gizmo == gizmo.id)) {
                    return;
                }
                const Rotate_rings rings         = make_rings(view.gizmos.value(), gizmo);
                const int          segment_count = is_large ? view.gizmos->get_large_segment_count(gizmo.center, gizmo.radius) : c_rest_segments;
                for (const Frame_vector_kind kind : c_kinds) {
                    const bool        is_mirrored = (kind == Frame_vector_kind::bitangent) && (gizmo.handedness < 0.0f);
                    const std::size_t ring        = static_cast<std::size_t>(kind);
                    rings.append_ring(static_cast<int>(ring), segment_count, m_lines[is_mirrored ? c_mirrored_bitangent_color : ring]);
                }
            });
            for (std::size_t color = 0; color < colors.size(); ++color) {
                if (m_lines[color].empty()) {
                    continue;
                }
                erhe::renderer::Primitive_renderer line_renderer = context.get(
                    {.primitive_type = erhe::graphics::Primitive_type::line, .stencil_reference = c_vector_stencil_reference, .draw_visible = true, .draw_hidden = true, .xray = is_large}
                );
                line_renderer.set_thickness(c_gizmo_line_width);
                line_renderer.set_line_color(glm::vec4{glm::vec3{colors[color]}, (is_usable ? 1.0f : c_gizmo_blocked_alpha) * colors[color].a});
                line_renderer.add_lines(m_lines[color]);
                m_lines[color].clear();
            }
        }
    }
}

void Mesh_frame_overlay::render_discs(const Render_context& context, const Frame_overlay_view& view, const Dot_view& dots)
{
    const Mesh_component_style& style = m_context.editor_settings->mesh_component_style;
    for_each_gizmo(view, [&](const Frame_gizmo& gizmo) {
        if ((gizmo.state == Frame_gizmo_state::hidden) || (view.hot_disc == gizmo.id)) {
            return;
        }
        const glm::vec3 position = gizmo.get_disc_position();
        const float     strength = get_disc_strength(gizmo.center, position, view.gizmos->get_eye(gizmo.center)) * (is_draggable(view, gizmo) ? 1.0f : c_gizmo_blocked_alpha);
        m_dots.clear();
        dots.append(position, gizmo.disc_radius, m_dots);
        context.get(
            {.primitive_type = erhe::graphics::Primitive_type::line, .stencil_reference = c_disc_stencil_reference, .draw_visible = true, .draw_hidden = true, .xray = true}
        ).add_dots(glm::vec4{glm::vec3{style.normal_color}, strength * style.normal_color.a}, m_dots);
    });
}

auto Mesh_frame_overlay::is_draggable(const Frame_overlay_view& view, const Frame_gizmo& gizmo) -> bool
{
    return !gizmo.is_blocked && (view.draggable_tips != Draggable_tips::none);
}

auto Mesh_frame_overlay::lift_root(const Drawn_vector& drawn, const Frame_gizmo_view& view, const Dot_view& dots, const float width) -> glm::vec3
{
    // By the facet at the point that faces the eye most; at a point of which none does, the surface hides the root. In plain
    // floats: this runs for each drawn normal in each frame, in a debug build too.
    const Point&           point   = drawn.list.points[drawn.record.point_index];
    const glm::vec3* const normals = drawn.list.facet_normals.data() + point.first;
    const glm::mat3&       m       = drawn.normal_from_node;
    const glm::vec3        eye     = view.get_eye(drawn.start);
    const float            x       = eye.x - drawn.start.x;
    const float            y       = eye.y - drawn.start.y;
    const float            z       = eye.z - drawn.start.z;
    // In mesh space by the transpose, the inverse of world_from_node; the sign of the product is the one in the world.
    const float* const     c0      = &m[0].x;
    const float* const     c1      = &m[1].x;
    const float* const     c2      = &m[2].x;
    const float            node_x  = (c0[0] * x) + (c0[1] * y) + (c0[2] * z);
    const float            node_y  = (c1[0] * x) + (c1[1] * y) + (c1[2] * z);
    const float            node_z  = (c2[0] * x) + (c2[1] * y) + (c2[2] * z);
    const glm::vec3*       best       {nullptr};
    float                  best_cosine{0.0f};
    for (const glm::vec3* n = normals, * const end = normals + point.count; n != end; ++n) {
        const float cosine = (n->x * node_x) + (n->y * node_y) + (n->z * node_z);
        if (cosine > best_cosine) {
            best_cosine = cosine;
            best        = n;
        }
    }
    if (best == nullptr) {
        return drawn.start;
    }
    const glm::vec3 to_eye{x, y, z};
    return drawn.start + (get_surface_lift(to_eye, normalize_or_zero(m * *best), dots.get_line_radius(width, drawn.start)) * to_eye);
}

void Mesh_frame_overlay::get_gizmos(const Frame_overlay_view& view, std::vector<Frame_gizmo>& out_gizmos)
{
    out_gizmos.clear();
    update();
    for_each_gizmo(view, [&out_gizmos](const Frame_gizmo& gizmo) { out_gizmos.push_back(gizmo); });
}

auto Mesh_frame_overlay::has_gizmos() -> bool
{
    update();
    const std::span<Target> targets = get_targets();
    return std::any_of(targets.begin(), targets.end(), [this](const Target& target) { return !target.gizmos.empty() && target.is_live(m_selection); });
}

auto Mesh_frame_overlay::pick_area(const Frame_overlay_view& view, const Frame_pick& pick) -> std::optional<Frame_gizmo_id>
{
    ERHE_PROFILE_FUNCTION();

    if (view.draggable_tips == Draggable_tips::none) {
        return {};
    }
    update();
    ++m_ring_scans;
    const float scale = get_pixel_scale(pick);
    std::optional<Frame_gizmo> large;                   // the pointer is in its sphere
    bool                       is_at_large_rest{false}; // and in the one it has at rest
    std::optional<Frame_gizmo> best;                    // of the others
    bool                       best_is_covered{false};
    float                      best_distance  {0.0f};
    float                      best_t         {0.0f};
    for_each_gizmo(view, [&](const Frame_gizmo& gizmo) {
        if (gizmo.is_blocked) {
            return;
        }
        const float t                 = glm::dot(gizmo.center - pick.ray_origin, pick.ray_direction);
        const float pixels_per_length = get_pixels_per_length(pick, scale, gizmo.center);
        const float distance          = pixels_per_length * glm::distance(gizmo.center, pick.ray_origin + (t * pick.ray_direction));
        const bool  is_at_rest_area   = (t > 0.0f) && (pixels_per_length > 0.0f) && (distance <= ((pixels_per_length * gizmo.rest_area) + c_enter_margin));
        if (gizmo.state == Frame_gizmo_state::large) {
            // What sticks out of the sphere can be grabbed there. The eye can be inside, with the center behind it.
            const glm::vec3 nearest = pick.ray_origin + (std::max(t, 0.0f) * pick.ray_direction);
            const float     there   = get_pixels_per_length(pick, scale, nearest);
            const float     margin  = ((t > 0.0f) && (there > 0.0f)) ? (c_disc_grab_radius / there) : 0.0f;
            if (glm::distance(gizmo.center, nearest) <= (gizmo.radius + margin)) {
                large            = gizmo;
                is_at_large_rest = is_at_rest_area;
            }
            return;
        }
        if (!is_at_rest_area) {
            return;
        }
        const bool is_covered    = pick.content_t.has_value() && (pick.content_t.value() < (t - gizmo.rest_area));
        const bool is_same_place = best.has_value() && (std::abs(distance - best_distance) <= c_same_place);
        const bool is_same_point = is_same_place && (best->center == gizmo.center);
        const bool is_better     =
            !best.has_value()               ? true                       :
            (is_covered != best_is_covered) ? best_is_covered            :
            is_same_point                   ? (gizmo.nest_index < best->nest_index) :
            !is_same_place                  ? (distance < best_distance) :
            (t < best_t);
        if (is_better) {
            best            = gizmo;
            best_is_covered = is_covered;
            best_distance   = distance;
            best_t          = t;
        }
    });
    if (large.has_value()) {
        const bool gives_way = large->fills_view && !is_at_large_rest && best.has_value() && !best_is_covered && !pick_part(view, pick).has_value();
        return gives_way ? best->id : large->id;
    }
    return best.has_value() ? std::optional<Frame_gizmo_id>{best->id} : std::nullopt;
}

auto Mesh_frame_overlay::pick_part(const Frame_overlay_view& view, const Frame_pick& pick) -> std::optional<Frame_gizmo_part>
{
    ERHE_PROFILE_FUNCTION();

    if (!view.large_gizmo.has_value() || (view.draggable_tips == Draggable_tips::none)) {
        return {};
    }
    update();
    const float scale = get_pixel_scale(pick);
    std::optional<Frame_gizmo_part> best_disc;
    std::optional<Frame_gizmo_part> best_ring;
    float                           best_disc_distance{0.0f};
    float                           best_disc_t       {0.0f};
    float                           best_ring_distance{0.0f};
    float                           best_ring_t       {0.0f};
    const auto take = [](std::optional<Frame_gizmo_part>& best, float& best_distance, float& best_t, const Frame_gizmo_part& part, const float distance, const float t) {
        const bool is_same_place = best.has_value() && (std::abs(distance - best_distance) <= c_same_place);
        if (!best.has_value() || (is_same_place ? (t < best_t) : (distance < best_distance))) {
            best          = part;
            best_distance = distance;
            best_t        = t;
        }
    };
    for_each_gizmo(view, [&](const Frame_gizmo& gizmo) {
        const bool is_large = gizmo.state == Frame_gizmo_state::large;
        if (gizmo.is_blocked || (!is_large && (gizmo.state != Frame_gizmo_state::beside_large))) {
            return;
        }
        // Each by the pixels at its own place: a large sphere is much nearer to the eye on one side.
        const auto      get_pixels    = [&](const glm::vec3& position) { return get_pixels_per_length(pick, scale, position); };
        const glm::vec3 disc          = gizmo.get_disc_position();
        const float     disc_t        = glm::dot(disc - pick.ray_origin, pick.ray_direction);
        const float     disc_distance = get_pixels(disc) * glm::distance(disc, pick.ray_origin + (disc_t * pick.ray_direction));
        if ((disc_t > 0.0f) && (get_pixels(disc) > 0.0f) && (disc_distance <= c_disc_grab_radius)) {
            take(best_disc, best_disc_distance, best_disc_t, Frame_gizmo_part{.gizmo = gizmo, .kind = Frame_gizmo_part_kind::disc, .position = disc}, disc_distance, disc_t);
        }
        if (!is_large) {
            return;
        }
        const Rotate_rings rings = make_rings(view.gizmos.value(), gizmo);
        const auto get_grab_radius = [&](const glm::vec3& point) -> float {
            const float pixels = get_pixels(point);
            return (pixels > 0.0f) ? (c_ring_grab_radius / pixels) : 0.0f;
        };
        for (const Frame_vector_kind kind : c_kinds) {
            rings.for_each_hit(static_cast<int>(kind), pick.ray_origin, pick.ray_direction, get_grab_radius, [&](const float t, const glm::vec3& point, const float length) {
                take(best_ring, best_ring_distance, best_ring_t, Frame_gizmo_part{.gizmo = gizmo, .kind = Frame_gizmo_part_kind::ring, .axis = kind, .position = point}, get_pixels(point) * length, t);
            });
        }
    });
    return best_disc.has_value() ? best_disc : best_ring;
}

void Mesh_frame_overlay::get_vectors(const Frame_overlay_view& view, std::vector<Frame_vector>& out_vectors)
{
    out_vectors.clear();
    update();
    for (const Pass pass : {Pass::highlighted, Pass::selected, Pass::others}) {
        for_each_vector(view, pass, [&out_vectors](const Drawn_vector& drawn) { out_vectors.push_back(make_vector(drawn)); });
    }
}

auto Mesh_frame_overlay::pick_tip(const Frame_overlay_view& view, const Frame_pick& pick, const float radius) -> std::optional<Frame_vector>
{
    ERHE_PROFILE_FUNCTION();

    if (view.draggable_tips == Draggable_tips::none) {
        return {};
    }
    update();
    ++m_tip_scans;
    const glm::vec4 clip_pointer = pick.clip_from_world * glm::vec4{pick.ray_origin + pick.ray_direction, 1.0f};
    const glm::vec2 pointer      = glm::vec2{clip_pointer} / clip_pointer.w;
    const float     scale        = get_pixel_scale(pick);

    std::optional<Frame_vector> best;
    bool                        best_is_covered{false};
    float                       best_distance  {0.0f};
    float                       best_t         {0.0f};
    for (const Pass pass : {Pass::highlighted, Pass::selected, Pass::others}) {
        for_each_vector(view, pass, [&](const Drawn_vector& drawn) {
            const Frame_vector_strength strength = drawn.strength;
            const glm::vec3&            start    = drawn.start;
            const glm::vec3&            tip      = drawn.tip;
            if (drawn.has_gizmo || ((view.draggable_tips != Draggable_tips::all) && (strength != Frame_vector_strength::selected))) {
                return;
            }
            const float     t    = glm::dot(tip - pick.ray_origin, pick.ray_direction);
            const glm::vec4 clip = pick.clip_from_world * glm::vec4{tip, 1.0f};
            if (!(t > 0.0f) || !(clip.w > 0.0f)) {
                return;
            }
            const float distance = glm::length(((glm::vec2{clip} / clip.w) - pointer) * pick.half_viewport);
            if (!(distance <= std::min(radius, c_tip_grab_limit * scale * glm::distance(start, tip) / clip.w))) {
                return;
            }
            // A tip on the surface is no more covered than its vector is long.
            const bool is_covered = pick.content_t.has_value() && (pick.content_t.value() < (t - (c_tip_cover_margin * glm::distance(start, tip))));
            if (is_covered && (strength == Frame_vector_strength::other)) {
                return;
            }
            // Vectors of one point can share a tip, too.
            const bool is_selected   = strength == Frame_vector_strength::selected;
            const bool is_same_place = best.has_value() && (std::abs(distance - best_distance) <= c_same_place);
            const bool is_better     =
                !best.has_value()               ? true                      :
                (is_covered != best_is_covered) ? best_is_covered           :
                !is_same_place                  ? (distance < best_distance) :
                (is_selected != (best->strength == Frame_vector_strength::selected)) ? is_selected :
                (t < best_t);
            if (is_better) {
                best            = make_vector(drawn);
                best_is_covered = is_covered;
                best_distance   = distance;
                best_t          = t;
            }
        });
    }
    return best;
}

auto Mesh_frame_overlay::make_vector(const Drawn_vector& drawn) -> Frame_vector
{
    return Frame_vector{
        .mesh            = &drawn.mesh,
        .primitive_index = drawn.target.primitive_index,
        .corners         = std::span<const GEO::index_t>{drawn.list.corners}.subspan(drawn.record.first, drawn.record.count),
        .kind            = drawn.kind,
        .strength        = drawn.strength,
        .start           = drawn.start,
        .tip             = drawn.tip,
        .normal          = drawn.normal,
        .has_gizmo       = drawn.has_gizmo
    };
}

auto Mesh_frame_overlay::get_pick_stamp() const -> Frame_pick_stamp
{
    // Transform serials only grow, so the sum changes with each move.
    Frame_pick_stamp stamp{.changes = m_revision};
    const auto add = [&stamp](const Target& target) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = target.mesh.lock();
        if (mesh) {
            stamp.changes         += mesh->node_data.transforms.world_from_node_serial;
            stamp.blocked_targets += (get_component_edit_block(*mesh) != Component_edit_block::none) ? 1 : 0;
        }
    };
    for (std::size_t i = 0; i < m_target_count; ++i) {
        add(m_targets[i]);
    }
    add(m_hover_target);
    return stamp;
}

auto Mesh_frame_overlay::is_capped(const Shown_gizmos shown_gizmos) const -> bool
{
    const auto end = m_targets.begin() + static_cast<std::ptrdiff_t>(m_target_count);
    return std::any_of(m_targets.begin(), end, [shown_gizmos](const Target& target) { return target.is_capped() || ((shown_gizmos == Shown_gizmos::frame_gizmos) && (target.gizmos_left_out > 0)); });
}

auto Mesh_frame_overlay::get_statistics(const Shown_gizmos shown_gizmos) -> Frame_overlay_statistics
{
    update();
    Frame_overlay_statistics statistics{.list_rebuilds = m_list_rebuilds, .hover_rebuilds = m_hover_rebuilds, .corner_updates = m_corner_updates, .tip_scans = m_tip_scans, .ring_scans = m_ring_scans};
    const bool shows_gizmos = shown_gizmos == Shown_gizmos::frame_gizmos;
    const auto add_list = [&statistics](const Vector_list& list, const Frame_vector_strength strength) {
        for (const Record& record : list.records) {
            for (const Frame_vector_kind kind : c_kinds) {
                if (((record.kinds & kind_bit(kind)) != 0) && !record.is_covered) {
                    ++statistics.vectors[static_cast<std::size_t>(strength)][static_cast<std::size_t>(kind)];
                }
            }
        }
    };
    for (const Target& target : get_targets()) {
        add_list(target.selected, Frame_vector_strength::selected);
        add_list(target.others,   Frame_vector_strength::other);
        statistics.selected_left_out += target.selected.left_out;
        statistics.other_left_out    += target.others.left_out;
        statistics.gizmos            += shows_gizmos ? target.gizmos.size() : 0;
        statistics.gizmos_left_out   += shows_gizmos ? target.gizmos_left_out : 0;
    }
    add_list(m_hover_target.selected, Frame_vector_strength::hovered);
    return statistics;
}
#pragma endregion Use

} // namespace editor
