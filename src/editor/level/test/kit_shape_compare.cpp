#include "level/test/kit_shape_compare.hpp"

#include "level/kit_connector.hpp"
#include "level/kit_light.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/test/kit_shape_test_support.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <type_traits>
#include <utility>

namespace editor::kit_test {

namespace {

constexpr float c_position_tolerance = 1.0e-5f; // meters, and the axes of a frame
constexpr float c_texcoord_tolerance = 1.0e-4f; // tiles
constexpr float c_normal_tolerance   = 1.0e-4f;
constexpr float c_wind_tolerance     = 1.0e-4f; // of a weight on a branch and a leaf coordinate, both 0 to 1
constexpr std::size_t c_rounded_decimals = 2; // the fewest a check prints a length or an angle with
constexpr float c_inside_share       = 0.137f;  // of a range
constexpr int   c_series_count       = 24;      // value sets over the insides of all ranges
constexpr float c_limit_tolerance    = c_position_tolerance; // of the place where a check starts to fail
constexpr float c_least_step         = 1.0e-3f; // m a point moves between neighbouring floats where a formula rounds
constexpr int   c_check_steps        = 16;      // intervals of a range searched for such places
constexpr std::array c_default_multiples{0.25f, 0.5f, 0.75f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};

[[nodiscard]] auto to_text(const std::string& v) -> std::string { return fmt::format("'{}'", v); }
[[nodiscard]] auto to_text(const char* const v) -> std::string { return fmt::format("'{}'", v); }
[[nodiscard]] auto to_text(const std::vector<std::string>& v) -> std::string { return fmt::format("[{}]", fmt::join(v, ", ")); }
[[nodiscard]] auto to_text(const bool v) -> std::string { return v ? "yes" : "no"; }
template <typename T> requires std::is_arithmetic_v<T>
[[nodiscard]] auto to_text(const T v) -> std::string { return fmt::format("{}", v); }
template <typename T> requires std::is_enum_v<T>
[[nodiscard]] auto to_text(const T v) -> std::string
{
    if constexpr (requires { c_str(v); }) {
        return c_str(v);
    } else {
        return fmt::format("{}", static_cast<unsigned int>(v));
    }
}
[[nodiscard]] auto to_text(const glm::vec3& v) -> std::string { return fmt::format("({}, {}, {})", v.x, v.y, v.z); }
[[nodiscard]] auto to_text(const glm::vec2& v) -> std::string { return fmt::format("({}, {})", v.x, v.y); }
[[nodiscard]] auto to_text(const Kit_connector_types& v) -> std::string { return connector_types_text(v); }

template <typename T>
[[nodiscard]] auto to_texts(const std::vector<T>& values) -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const T& value : values) {
        texts.push_back(to_text(value));
    }
    return texts;
}

[[nodiscard]] auto is_near(const float a, const float b, const float tolerance) -> bool
{
    return (a == b) || (std::abs(a - b) <= tolerance);
}
[[nodiscard]] auto is_near(const glm::vec2& a, const glm::vec2& b, const float tolerance) -> bool
{
    return is_near(a.x, b.x, tolerance) && is_near(a.y, b.y, tolerance);
}
[[nodiscard]] auto is_near(const glm::vec3& a, const glm::vec3& b, const float tolerance) -> bool
{
    return is_near(a.x, b.x, tolerance) && is_near(a.y, b.y, tolerance) && is_near(a.z, b.z, tolerance);
}

// Keeps the first difference; the checks after it do nothing.
class Comparison
{
public:
    [[nodiscard]] auto is_equal() const -> bool { return m_difference.empty(); }
    [[nodiscard]] auto get_difference() const -> const std::string& { return m_difference; }

    // The checks until end_scope() are of the named thing.
    void begin_scope(std::string&& name) { m_scope = std::move(name); }
    void end_scope() { m_scope.clear(); }

    template <typename T>
    void equal(const std::string_view what, const T& reference, const T& converted)
    {
        if (is_equal() && !(reference == converted)) {
            differ(what, to_text(reference), to_text(converted));
        }
    }

    void message(const std::string_view what, const std::string& reference, const std::string& converted)
    {
        if (is_equal() && !is_same_check_message(reference, converted)) {
            differ(what, to_text(reference), to_text(converted));
        }
    }

    template <typename T>
    void near_to(const std::string_view what, const T& reference, const T& converted, const float tolerance)
    {
        if (is_equal() && !is_near(reference, converted, tolerance)) {
            differ(what, to_text(reference), to_text(converted));
        }
    }

    void differ(const std::string_view what, const std::string_view reference, const std::string_view converted)
    {
        m_difference = fmt::format("{}{}{}: {}, not {}", m_scope, m_scope.empty() ? "" : ": ", what, converted, reference);
    }

private:
    std::string m_scope;
    std::string m_difference;
};

void compare_parameters(Comparison& comparison, const std::vector<Kit_parameter>& reference, const std::vector<Kit_parameter>& converted)
{
    const auto get_names = [](const std::vector<Kit_parameter>& parameters) {
        std::vector<std::string> names;
        for (const Kit_parameter& parameter : parameters) {
            names.push_back(parameter.name);
        }
        return names;
    };
    comparison.equal("parameters", get_names(reference), get_names(converted));
    for (std::size_t i = 0; comparison.is_equal() && (i < reference.size()); ++i) {
        const Kit_parameter& a = reference[i];
        const Kit_parameter& b = converted[i];
        comparison.begin_scope(fmt::format("parameter '{}'", a.name));
        comparison.equal("description",     a.description,       b.description);
        comparison.equal("type",            a.type,              b.type);
        comparison.equal("unit",            a.unit,              b.unit);
        comparison.equal("default scale",   a.default_scale,     b.default_scale);
        comparison.equal("default",         a.float_default,     b.float_default);
        comparison.equal("minimum",         a.float_min,         b.float_min);
        comparison.equal("maximum",         a.float_max,         b.float_max);
        comparison.equal("default",         a.int_default,       b.int_default);
        comparison.equal("minimum",         a.int_min,           b.int_min);
        comparison.equal("maximum",         a.int_max,           b.int_max);
        comparison.equal("labels",          a.enum_values,       b.enum_values);
        comparison.equal("derive",          a.derive,            b.derive);
        comparison.equal("derive minimum",  a.derive_float_min,  b.derive_float_min);
        comparison.equal("derive maximum",  a.derive_float_max,  b.derive_float_max);
        comparison.equal("derive step",     a.derive_float_step, b.derive_float_step);
        comparison.equal("derive minimum",  a.derive_int_min,    b.derive_int_min);
        comparison.equal("derive maximum",  a.derive_int_max,    b.derive_int_max);
        comparison.equal("default source",  a.default_source,    b.default_source);
        comparison.equal("text presence",   a.text_presence,     b.text_presence);
        comparison.end_scope();
    }
}

void compare_handles(Comparison& comparison, const std::vector<Kit_parameter_handle>& reference, const std::vector<Kit_parameter_handle>& converted)
{
    comparison.equal("handle count", reference.size(), converted.size());
    for (std::size_t i = 0; comparison.is_equal() && (i < reference.size()); ++i) {
        const Kit_parameter_handle& a = reference[i];
        const Kit_parameter_handle& b = converted[i];
        comparison.begin_scope(fmt::format("handle {} of '{}'", i, a.parameter));
        comparison.equal("parameter",           a.parameter,           b.parameter);
        comparison.equal("kind",                a.kind,                b.kind);
        comparison.equal("side",                a.side,                b.side);
        comparison.equal("span",                a.span,                b.span);
        comparison.equal("start parameter",     a.start_parameter,     b.start_parameter);
        comparison.equal("condition parameter", a.condition.parameter, b.condition.parameter);
        comparison.equal("condition values",    a.condition.values,    b.condition.values);
        for (int axis = 0; axis < 3; ++axis) {
            if (axis == get_kit_side_axis(a.side)) {
                continue; // not read
            }
            const std::size_t k = static_cast<std::size_t>(axis);
            comparison.equal  (fmt::format("place {} unit",      axis), a.at[k].unit,      b.at[k].unit);
            comparison.near_to(fmt::format("place {} value",     axis), a.at[k].value,     b.at[k].value, c_position_tolerance);
            comparison.equal  (fmt::format("place {} parameter", axis), a.at[k].parameter, b.at[k].parameter);
        }
        comparison.end_scope();
    }
}

[[nodiscard]] auto get_mapping_texts(const Kit_shape_definition& shape) -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Kit_property_mapping& mapping : shape.property_mappings) {
        texts.push_back(fmt::format("{} onto {}", c_str(mapping.property), mapping.target));
    }
    std::ranges::sort(texts); // one target per property: their order tells nothing
    return texts;
}

[[nodiscard]] auto get_detail_count_texts(const Kit_shape_definition& shape) -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Kit_detail_count& count : shape.detail_counts) {
        texts.push_back(fmt::format("{} by {} step {} least {}", count.parameter, count.dimensions, count.step, count.least));
    }
    std::ranges::sort(texts); // one count per parameter: their order tells nothing
    return texts;
}

void compare_wind(Comparison& comparison, const std::optional<Kit_wind>& reference, const std::optional<Kit_wind>& converted)
{
    comparison.equal("wind", reference.has_value(), converted.has_value());
    if (!comparison.is_equal() || !reference.has_value()) {
        return;
    }
    comparison.equal("wind flexibility",         reference->flexibility,        converted->flexibility);
    comparison.equal("wind c4 share",            reference->c4_share,           converted->c4_share);
    comparison.equal("wind level 1 flexibility", reference->level1_flexibility, converted->level1_flexibility);
    comparison.equal("wind level 1 c4 share",    reference->level1_c4_share,    converted->level1_c4_share);
    comparison.equal("wind leaf amplitude",      reference->leaf_amplitude,     converted->leaf_amplitude);
    comparison.equal("wind data",                reference->data,               converted->data);
}

void compare_connectors(Comparison& comparison, const std::vector<Kit_connector>& reference, const std::vector<Kit_connector>& converted)
{
    comparison.equal("connectors", connector_names_text(reference), connector_names_text(converted));
    for (std::size_t i = 0; comparison.is_equal() && (i < reference.size()); ++i) {
        const Kit_connector& a = reference[i];
        const Kit_connector& b = converted[i];
        comparison.begin_scope(fmt::format("connector '{}'", a.name));
        comparison.equal  ("types",    Kit_connector_types{.bits = a.types.bits}, Kit_connector_types{.bits = b.types.bits});
        comparison.equal  ("rail end", a.types.rail_end, b.types.rail_end);
        comparison.near_to("position", a.position,       b.position, c_position_tolerance);
        comparison.near_to("outward",  a.outward,        b.outward,  c_position_tolerance);
        comparison.near_to("up",       a.up,             b.up,       c_position_tolerance);
        comparison.end_scope();
    }
}

void compare_supply(
    Comparison&                       comparison,
    const Kit_shape_definition&       reference,
    const Kit_shape_definition&       converted,
    const Kit_parameter_values&       reference_values,
    const Kit_parameter_values&       converted_values,
    const std::vector<Kit_connector>& connectors
)
{
    comparison.equal("supply", static_cast<bool>(reference.get_supply), static_cast<bool>(converted.get_supply));
    if (!comparison.is_equal() || !reference.get_supply) {
        return;
    }
    // Each slot has its own name as its material, so a wrong slot shows.
    const std::vector<std::string_view> materials{reference.material_slots.begin(), reference.material_slots.end()};
    for (const Kit_connector& connector : connectors) {
        Kit_supply_list a;
        Kit_supply_list b;
        reference.get_supply(Kit_piece_view{.values = &reference_values, .slot_materials = materials}, connector.name, a);
        converted.get_supply(Kit_piece_view{.values = &converted_values, .slot_materials = materials}, connector.name, b);
        for (std::size_t i = 0; comparison.is_equal() && (i < c_standard_property_count); ++i) {
            const Kit_standard_property     property = static_cast<Kit_standard_property>(i);
            const Kit_supplied_value* const x        = a.find(property);
            const Kit_supplied_value* const y        = b.find(property);
            comparison.begin_scope(fmt::format("supply over '{}' of {}", connector.name, c_str(property)));
            comparison.equal("present", x != nullptr, y != nullptr);
            if (comparison.is_equal() && (x != nullptr)) {
                comparison.equal  ("priority", x->priority, y->priority);
                comparison.near_to("length",   x->length,   y->length, c_position_tolerance);
                comparison.equal  ("material", std::string{x->material}, std::string{y->material});
            }
            comparison.end_scope();
        }
    }
}

void compare_light_frames(Comparison& comparison, const Kit_parameter_values& reference, const Kit_parameter_values& converted)
{
    std::vector<Kit_light_frame> a_frames;
    std::vector<Kit_light_frame> b_frames;
    get_shape_light_frames(reference, a_frames);
    get_shape_light_frames(converted, b_frames);
    comparison.equal("light frame count", a_frames.size(), b_frames.size());
    for (std::size_t i = 0; comparison.is_equal() && (i < a_frames.size()); ++i) {
        const Kit_light_frame& a = a_frames[i];
        const Kit_light_frame& b = b_frames[i];
        comparison.begin_scope(fmt::format("light frame '{}'", a.name));
        comparison.equal  ("name",             std::string{a.name},      std::string{b.name});
        comparison.near_to("position",         a.position,               b.position,  c_position_tolerance);
        comparison.near_to("direction",        a.direction,              b.direction, c_position_tolerance);
        comparison.equal  ("type",             a.start.type,             b.start.type);
        comparison.equal  ("color",            a.start.color,            b.start.color);
        comparison.equal  ("intensity",        a.start.intensity,        b.start.intensity);
        comparison.equal  ("range",            a.start.range,            b.start.range);
        comparison.equal  ("inner spot angle", a.start.inner_spot_angle, b.start.inner_spot_angle);
        comparison.equal  ("outer spot angle", a.start.outer_spot_angle, b.start.outer_spot_angle);
        comparison.end_scope();
    }
}

[[nodiscard]] auto get_attribute_names(GEO::AttributesManager& manager) -> std::vector<std::string>
{
    GEO::vector<std::string> names;
    manager.list_attribute_names(names);
    std::vector<std::string> sorted{names.begin(), names.end()};
    std::ranges::sort(sorted);
    return sorted;
}

template <typename Geo_vector, typename Glm_vector>
void compare_corner(
    Comparison&                                                comparison,
    const std::string_view                                     what,
    const erhe::geometry::Attribute_present<Geo_vector>&       reference,
    const erhe::geometry::Attribute_present<Geo_vector>&       converted,
    const GEO::index_t                                         corner,
    const float                                                tolerance
)
{
    const std::optional<Geo_vector> a = reference.try_get(corner);
    const std::optional<Geo_vector> b = converted.try_get(corner);
    if (a.has_value() != b.has_value()) {
        comparison.equal(fmt::format("{} present", what), a.has_value(), b.has_value());
        return;
    }
    if (!a.has_value()) {
        return;
    }
    Glm_vector x{};
    Glm_vector y{};
    for (glm::length_t i = 0; i < Glm_vector::length(); ++i) {
        x[i] = a.value()[static_cast<GEO::index_t>(i)];
        y[i] = b.value()[static_cast<GEO::index_t>(i)];
    }
    comparison.near_to(what, x, y, tolerance);
}

// The wind attributes of each vertex (doc/erhe/geometry.md "Wind attributes"); nothing where neither mesh has them.
void compare_wind_attributes(Comparison& comparison, GEO::Mesh& reference, GEO::Mesh& converted)
{
    using erhe::geometry::Attribute_descriptors;
    const std::array<const erhe::geometry::Attribute_descriptor*, 3> descriptors{
        &Attribute_descriptors::s_wind_branch_origin, &Attribute_descriptors::s_wind_branch_axis, &Attribute_descriptors::s_wind_leaf
    };
    for (std::size_t i = 0; comparison.is_equal() && (i < descriptors.size()); ++i) {
        const bool is_stated = reference.vertices.attributes().is_defined(descriptors[i]->present_name);
        comparison.equal("wind attributes", is_stated, converted.vertices.attributes().is_defined(descriptors[i]->present_name));
        if (!comparison.is_equal() || !is_stated) {
            return;
        }
        const erhe::geometry::Attribute_present<GEO::vec4f> a{reference.vertices.attributes(), *descriptors[i]};
        const erhe::geometry::Attribute_present<GEO::vec4f> b{converted.vertices.attributes(), *descriptors[i]};
        for (GEO::index_t vertex = 0; comparison.is_equal() && (vertex < reference.vertices.nb()); ++vertex) {
            const GEO::vec4f p = a.try_get(vertex).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
            const GEO::vec4f q = b.try_get(vertex).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
            const glm::vec3  x{p.x, p.y, p.z};
            const glm::vec3  y{q.x, q.y, q.z};
            comparison.begin_scope(fmt::format("vertex {}", vertex));
            if (i == 0) {
                comparison.near_to("wind branch root",   x,   y,   c_position_tolerance);
                comparison.near_to("wind branch weight", p.w, q.w, c_wind_tolerance);
            } else if (i == 1) {
                comparison.near_to("wind branch axis",   x,   y,   c_position_tolerance);
                comparison.equal  ("wind branch phase",  p.w, q.w);
            } else {
                comparison.near_to("leaf coordinate",         p.x, q.x, c_wind_tolerance);
                comparison.equal  ("wind branch flexibility", p.z, q.z);
            }
            comparison.end_scope();
        }
    }
}

void compare_meshes(Comparison& comparison, const Kit_shape_definition& shape, GEO::Mesh& reference, GEO::Mesh& converted)
{
    // Read before the attributes below are bound, which makes the ones a mesh lacks.
    std::array<std::vector<std::string>, 3> attribute_names[2];
    for (const int i : {0, 1}) {
        GEO::Mesh& mesh = (i == 0) ? reference : converted;
        attribute_names[i] = {
            get_attribute_names(mesh.vertices.attributes()), get_attribute_names(mesh.facets.attributes()), get_attribute_names(mesh.facet_corners.attributes())
        };
    }
    comparison.equal("vertex count", reference.vertices.nb(), converted.vertices.nb());
    comparison.equal("facet count",  reference.facets.nb(),   converted.facets.nb());
    if (!comparison.is_equal()) {
        return;
    }
    for (GEO::index_t vertex = 0; comparison.is_equal() && (vertex < reference.vertices.nb()); ++vertex) {
        const GEO::vec3f p = erhe::geometry::get_pointf(reference.vertices, vertex);
        const GEO::vec3f q = erhe::geometry::get_pointf(converted.vertices, vertex);
        const glm::vec3  a{p.x, p.y, p.z};
        const glm::vec3  b{q.x, q.y, q.z};
        if (!is_near(a, b, c_position_tolerance)) {
            comparison.near_to(fmt::format("vertex {} position", vertex), a, b, c_position_tolerance);
        }
    }
    std::vector<uint32_t>                  slots  [2];
    std::vector<Kit_texture_kind>          kinds  [2];
    std::vector<glm::vec2>                 periods[2];
    for (const int i : {0, 1}) {
        const GEO::Mesh& mesh = (i == 0) ? reference : converted;
        read_kit_facet_slots          (mesh, slots[i]);
        read_kit_facet_texture_kinds  (mesh, kinds[i]);
        read_kit_facet_texture_periods(mesh, periods[i]);
    }
    const auto slot_name = [&shape](const uint32_t slot) {
        return (slot < shape.material_slots.size()) ? shape.material_slots[slot] : fmt::format("{}", slot);
    };
    using erhe::geometry::Attribute_descriptors;
    const erhe::geometry::Attribute_present<GEO::vec2f> reference_texcoords{reference.facet_corners.attributes(), Attribute_descriptors::s_texcoord_0};
    const erhe::geometry::Attribute_present<GEO::vec2f> converted_texcoords{converted.facet_corners.attributes(), Attribute_descriptors::s_texcoord_0};
    const erhe::geometry::Attribute_present<GEO::vec3f> reference_normals  {reference.facet_corners.attributes(), Attribute_descriptors::s_normal};
    const erhe::geometry::Attribute_present<GEO::vec3f> converted_normals  {converted.facet_corners.attributes(), Attribute_descriptors::s_normal};
    for (GEO::index_t facet = 0; comparison.is_equal() && (facet < reference.facets.nb()); ++facet) {
        comparison.begin_scope(fmt::format("facet {}", facet));
        comparison.equal  ("corner count",   reference.facets.nb_corners(facet), converted.facets.nb_corners(facet));
        comparison.equal  ("slot",           slot_name(slots[0][facet]), slot_name(slots[1][facet]));
        comparison.equal  ("texture kind",   kinds[0][facet],   kinds[1][facet]);
        comparison.near_to("texture period", periods[0][facet], periods[1][facet], c_texcoord_tolerance);
        if (comparison.is_equal()) {
            for (GEO::index_t i = 0, end = reference.facets.nb_corners(facet); comparison.is_equal() && (i < end); ++i) {
                const GEO::index_t corner = reference.facets.corner(facet, i);
                comparison.begin_scope(fmt::format("facet {} corner {}", facet, i));
                comparison.equal("vertex", reference.facet_corners.vertex(corner), converted.facet_corners.vertex(converted.facets.corner(facet, i)));
                if (comparison.is_equal()) {
                    compare_corner<GEO::vec2f, glm::vec2>(comparison, "texture coordinate", reference_texcoords, converted_texcoords, corner, c_texcoord_tolerance);
                }
                if (comparison.is_equal()) {
                    compare_corner<GEO::vec3f, glm::vec3>(comparison, "normal", reference_normals, converted_normals, corner, c_normal_tolerance);
                }
            }
        }
        comparison.end_scope();
    }
    if (comparison.is_equal()) {
        compare_wind_attributes(comparison, reference, converted);
    }
    // What else a mesh has is at least there.
    comparison.equal("vertex attributes", attribute_names[0][0], attribute_names[1][0]);
    comparison.equal("facet attributes",  attribute_names[0][1], attribute_names[1][1]);
    comparison.equal("corner attributes", attribute_names[0][2], attribute_names[1][2]);
}

[[nodiscard]] auto get_sorted_sides(const Kit_shape_definition& shape, const Kit_parameter_values& values) -> std::vector<std::string>
{
    std::vector<Kit_side> sides = shape.get_seam_sides ? shape.get_seam_sides(values) : std::vector<Kit_side>{};
    std::ranges::sort(sides);
    return to_texts(sides);
}

void compare_at_values(
    Comparison&                 comparison,
    const Kit_shape_definition& reference,
    const Kit_shape_definition& converted,
    const Kit_parameter_values& reference_values,
    const Kit_parameter_values& converted_values
)
{
    const std::string reference_refusal = reference_values.validate();
    comparison.message("check message", reference_refusal, converted_values.validate());
    if (!comparison.is_equal() || !reference_refusal.empty()) {
        return; // neither gives a mesh
    }
    const auto get_walkability = [](const Kit_shape_definition& shape, const Kit_parameter_values& values, const Kit_agent& agent) {
        return shape.check_walkability ? shape.check_walkability(values, agent) : std::string{"none stated"};
    };
    const auto get_collision_kind = [](const Kit_shape_definition& shape, const Kit_parameter_values& values) {
        return shape.get_collision ? shape.get_collision(values) : shape.collision;
    };
    const auto get_ceiling = [](const Kit_shape_definition& shape, const Kit_parameter_values& values) {
        return shape.get_ceiling_scale ? shape.get_ceiling_scale(values) : 1.0f;
    };
    // One field stricter than the default at a time: a check that reads another field than its original shows.
    class Agent_case
    {
    public:
        const char* what;
        Kit_agent   agent;
    };
    for (const Agent_case& agent_case : {
        Agent_case{"walkability",                         Kit_agent{}},
        Agent_case{"walkability for a high agent",        Kit_agent{.height            = 3.0f}},
        Agent_case{"walkability for a wide agent",        Kit_agent{.radius            = 0.8f}},
        Agent_case{"walkability for an agent of a low climb",  Kit_agent{.max_climb         = 0.1f}},
        Agent_case{"walkability for an agent of a flat slope", Kit_agent{.max_slope_degrees = 15.0f}}
    }) {
        comparison.message(
            agent_case.what, get_walkability(reference, reference_values, agent_case.agent), get_walkability(converted, converted_values, agent_case.agent)
        );
    }
    comparison.equal  ("stated collision", reference.collision,                     converted.collision);
    comparison.equal  ("collision",     get_collision_kind(reference, reference_values), get_collision_kind(converted, converted_values));
    comparison.near_to("ceiling scale", get_ceiling(reference, reference_values),        get_ceiling(converted, converted_values), c_position_tolerance);
    comparison.equal  ("seam sides",    get_sorted_sides(reference, reference_values),   get_sorted_sides(converted, converted_values));

    std::vector<Kit_connector> reference_connectors;
    std::vector<Kit_connector> converted_connectors;
    get_shape_connectors(reference_values, reference_connectors);
    get_shape_connectors(converted_values, converted_connectors);
    if (comparison.is_equal()) {
        compare_connectors(comparison, reference_connectors, converted_connectors);
    }
    if (comparison.is_equal()) {
        compare_supply(comparison, reference, converted, reference_values, converted_values, reference_connectors);
    }
    if (comparison.is_equal()) {
        compare_light_frames(comparison, reference_values, converted_values);
    }
    if (comparison.is_equal()) {
        GEO::Mesh reference_mesh{3, true};
        GEO::Mesh converted_mesh{3, true};
        reference.generator(reference_values, reference_mesh);
        converted.generator(converted_values, converted_mesh);
        compare_meshes(comparison, reference, reference_mesh, converted_mesh);
    }
}

// The values for a shape with the same parameters.
[[nodiscard]] auto convert_values(const Kit_shape_definition& shape, const Kit_parameter_values& values) -> Kit_parameter_values
{
    Kit_parameter_values converted{shape};
    for (std::size_t i = 0, end = shape.parameters.size(); i < end; ++i) {
        converted.set_value       (i, values.get_values()[i]);
        converted.set_value_source(i, values.get_value_source(i));
    }
    return converted;
}

// A number at the start of the text, in units of its last digit.
class Printed_number
{
public:
    std::size_t length  {0}; // 0: the text starts with no number
    std::size_t decimals{0};
    long long   units   {0};
};

[[nodiscard]] auto read_number(const std::string_view text) -> Printed_number
{
    const auto        is_digit = [&text](const std::size_t i) { return (i < text.size()) && (text[i] >= '0') && (text[i] <= '9'); };
    const std::size_t first    = text.starts_with('-') ? 1 : 0;
    Printed_number    number;
    std::size_t       i = first;
    for (; is_digit(i); ++i) {
        number.units = (10 * number.units) + (text[i] - '0');
    }
    if (i == first) {
        return {};
    }
    if ((i < text.size()) && (text[i] == '.') && is_digit(i + 1)) {
        for (++i; is_digit(i); ++i) {
            number.units = (10 * number.units) + (text[i] - '0');
            ++number.decimals;
        }
    }
    number.length = i;
    number.units  = (first == 1) ? -number.units : number.units;
    return number;
}

[[nodiscard]] auto is_same_number(const Printed_number& a, const Printed_number& b) -> bool
{
    const long long tolerance = (a.decimals >= c_rounded_decimals) ? 1 : 0;
    return (a.decimals == b.decimals) && (std::abs(a.units - b.units) <= tolerance);
}

} // anonymous namespace

auto is_same_check_message(std::string_view reference, std::string_view converted) -> bool
{
    while (!reference.empty() && !converted.empty()) {
        const Printed_number a = read_number(reference);
        const Printed_number b = read_number(converted);
        if ((a.length > 0) && (b.length > 0)) {
            if (!is_same_number(a, b)) {
                return false;
            }
            reference.remove_prefix(a.length);
            converted.remove_prefix(b.length);
            continue;
        }
        if (reference.front() != converted.front()) {
            return false;
        }
        reference.remove_prefix(1);
        converted.remove_prefix(1);
    }
    return reference.empty() && converted.empty();
}

auto compare_kit_shape_declarations(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string
{
    Comparison comparison;
    comparison.equal("id",               reference.id,             converted.id);
    comparison.equal("kit",              reference.kit,            converted.kit);
    comparison.equal("display name",     reference.display_name,   converted.display_name);
    comparison.equal("description",      reference.description,    converted.description);
    comparison.equal("tags",             reference.tags,           converted.tags);
    compare_parameters(comparison, reference.parameters, converted.parameters);
    comparison.equal("material slots",   reference.material_slots,          converted.material_slots);
    comparison.equal("normal style",     reference.normal_style,            converted.normal_style);
    comparison.equal("hard edge angle",  reference.hard_edge_angle_degrees, converted.hard_edge_angle_degrees);
    comparison.equal("default shading",  reference.default_shading,         converted.default_shading);
    comparison.equal("mesh kind",        reference.mesh_kind,               converted.mesh_kind);
    comparison.equal("origin rule",      reference.origin_rule,             converted.origin_rule);
    comparison.equal("mirror planes",    to_texts(reference.mirror_planes), to_texts(converted.mirror_planes));
    comparison.equal("random numbers",   reference.randomness == Kit_randomness::seeded, converted.randomness == Kit_randomness::seeded);
    comparison.equal("property mappings", get_mapping_texts(reference),     get_mapping_texts(converted));
    comparison.equal("detail counts",    get_detail_count_texts(reference), get_detail_count_texts(converted));
    comparison.equal("follows detail",   reference.detail_response == Kit_detail_response::scaled, converted.detail_response == Kit_detail_response::scaled);
    comparison.equal("foliage radius",   reference.foliage_radius.value_or(0.0f), converted.foliage_radius.value_or(0.0f));
    compare_wind(comparison, reference.wind, converted.wind);
    // A C++ shape states a budget, a graph shape has what it takes.
    if (comparison.is_equal() && (converted.triangle_budget > reference.triangle_budget)) {
        comparison.differ("triangle budget", fmt::format("at most {}", reference.triangle_budget), fmt::format("{}", converted.triangle_budget));
    }
    compare_handles(comparison, reference.handles, converted.handles);
    return comparison.get_difference();
}

auto compare_kit_shapes(const Kit_shape_definition& reference, const Kit_shape_definition& converted, const Kit_parameter_values& values) -> std::string
{
    if (std::string difference = compare_kit_shape_declarations(reference, converted); !difference.empty()) {
        return difference;
    }
    Comparison comparison;
    compare_at_values(comparison, reference, converted, values, convert_values(converted, values));
    return comparison.is_equal() ? std::string{} : fmt::format("{} (at {})", comparison.get_difference(), values.to_canonical_text());
}

namespace {

// The message of the first check that fails at the values, for the agent if they give a shape.
[[nodiscard]] auto get_check_message(const Kit_parameter_values& values, const Kit_agent& agent) -> std::string
{
    std::string                 refusal = values.validate();
    const Kit_shape_definition& shape   = *values.get_shape();
    return (refusal.empty() && shape.check_walkability) ? shape.check_walkability(values, agent) : refusal;
}

// The neighbouring floats between which the predicate ends to hold; it holds at first and not at last.
template <typename Predicate>
[[nodiscard]] auto bisect(float first, float last, const Predicate& holds) -> std::pair<float, float>
{
    for (float middle = std::midpoint(first, last); (middle != first) && (middle != last); middle = std::midpoint(first, last)) {
        (holds(middle) ? first : last) = middle;
    }
    return {first, last};
}

// Compares at one set of values after another until a difference is found.
class Sweep
{
public:
    Sweep(const Kit_shape_definition& reference, const Kit_shape_definition& converted)
        : m_reference{reference}
        , m_converted{converted}
        , m_defaults {make_default_values(reference, default_module, default_wall_height)}
    {
        for (const Kit_parameter& parameter : reference.parameters) {
            if ((parameter.type != Kit_parameter_type::enum_value) && (parameter.name != "seed")) {
                m_ranged.push_back(parameter.name);
            }
        }
    }

    [[nodiscard]] auto run(const Kit_sweep_part& part) -> std::string
    {
        switch (part.kind) {
            case Kit_sweep_part_kind::defaults: {
                run_ranges(m_defaults);
                break;
            }
            case Kit_sweep_part_kind::label: {
                Kit_parameter_values values = m_defaults;
                values.set_enum(part.parameter, part.label);
                run_ranges(values);
                break;
            }
            case Kit_sweep_part_kind::label_pairs: {
                run_label_pairs();
                break;
            }
            case Kit_sweep_part_kind::seeds: {
                run_seeds();
                break;
            }
        }
        return m_difference;
    }

private:
    // Whether the places where the shape steps or a check starts to fail are looked for beside each value set of a series.
    enum class Steps : unsigned int { left_out = 0, searched };

    class Check_case
    {
    public:
        Kit_parameter_values values;
        Kit_agent            agent;
    };

    [[nodiscard]] static auto with_float(const Kit_parameter_values& base, const std::string& name, const float value) -> Kit_parameter_values
    {
        Kit_parameter_values values = base;
        values.set_float(name, value);
        return values;
    }

    void compare(const Kit_parameter_values& values)
    {
        if (m_difference.empty()) {
            m_difference = compare_kit_shapes(m_reference, m_converted, values);
        }
    }

    [[nodiscard]] auto get_parameter(const std::string& name) const -> const Kit_parameter&
    {
        return m_reference.parameters[m_reference.find_parameter(name).value()];
    }

    void set_share(Kit_parameter_values& values, const std::string& name, const float share) const
    {
        const Kit_parameter& parameter = get_parameter(name);
        if (parameter.type == Kit_parameter_type::float_value) {
            values.set_float(name, std::lerp(parameter.float_min, parameter.float_max, share));
        } else {
            values.set_int(name, parameter.int_min + static_cast<int>(static_cast<float>(parameter.int_max - parameter.int_min) * share));
        }
    }

    // All that the ranges have, with the labels and the seed of the base.
    void run_ranges(const Kit_parameter_values& base)
    {
        compare(base);
        run_insides(base);
        run_steps  (base);
        run_series (base, Steps::searched);
        if (m_reference.find_parameter(c_kit_detail_parameter).has_value()) {
            for (const float detail : {c_kit_detail_min, 0.5f, 1.0f}) { // of the default counts, which the corners do not have
                Kit_parameter_values values = base;
                values.set_float(c_kit_detail_parameter, detail);
                compare(values);
            }
        }
        for_each_corner(base, m_ranged, [this](const Kit_parameter_values& corner) { compare(corner); });
    }

    void run_seeds()
    {
        for (const int seed : {1, 3, 17}) {
            Kit_parameter_values values = m_defaults;
            values.set_int("seed", seed);
            values.resolve_derived(default_module, default_wall_height);
            if (values == m_defaults) {
                continue; // the part of the defaults has these values and their series
            }
            compare(values);
            run_series(values);
        }
    }

    // Two labels beside those of the defaults: what one of them changes may be missing under the other alone.
    void run_label_pairs()
    {
        for (auto first = m_reference.parameters.begin(); first != m_reference.parameters.end(); ++first) {
            for (auto second = std::next(first); second != m_reference.parameters.end(); ++second) {
                for (const std::string& first_label : first->enum_values) {
                    for (const std::string& second_label : second->enum_values) {
                        if ((first_label == m_defaults.get_enum(first->name)) || (second_label == m_defaults.get_enum(second->name))) {
                            continue; // one label alone
                        }
                        Kit_parameter_values values = m_defaults;
                        values.set_enum(first ->name, first_label);
                        values.set_enum(second->name, second_label);
                        compare(values);
                        run_insides(values);
                        run_series (values);
                    }
                }
            }
        }
    }

    // Within the range, one parameter at a time and all at once: a count of steps shows between the corners.
    void run_insides(const Kit_parameter_values& base)
    {
        Kit_parameter_values all_inside = base;
        for (const std::string& name : m_ranged) {
            Kit_parameter_values inside = base;
            set_share(inside,     name, c_inside_share);
            set_share(all_inside, name, c_inside_share);
            compare(inside);
            const Kit_parameter& parameter = get_parameter(name);
            for (const float multiple : c_default_multiples) {
                if (parameter.type == Kit_parameter_type::float_value) {
                    compare_in_range(base, parameter, multiple * base.get_float(name));
                    continue;
                }
                const int value = static_cast<int>(multiple * static_cast<float>(base.get_int(name)));
                if ((value >= parameter.int_min) && (value <= parameter.int_max)) {
                    Kit_parameter_values values = base;
                    values.set_int(name, value);
                    compare(values);
                }
            }
        }
        compare(all_inside);
    }

    void compare_in_range(const Kit_parameter_values& base, const Kit_parameter& parameter, const float value)
    {
        if ((value >= parameter.float_min) && (value <= parameter.float_max)) {
            Kit_parameter_values values = base;
            values.set_float(parameter.name, value);
            compare(values);
        }
    }

    // A count takes its next step where a length is a whole number of another one: there, and one bit beside it.
    void run_steps(const Kit_parameter_values& base)
    {
        for (const std::string& name : m_ranged) {
            for (const std::string& unit_name : m_ranged) {
                const Kit_parameter& parameter = get_parameter(name);
                if ((name == unit_name) || (parameter.unit != Kit_unit::meters) || (get_parameter(unit_name).unit != Kit_unit::meters)) {
                    continue;
                }
                for (const float count : {2.0f, 3.0f, 5.0f, 8.0f}) {
                    const float whole = count * base.get_float(unit_name);
                    for (const float value : {std::nextafter(whole, 0.0f), whole, std::nextafter(whole, 2.0f * whole)}) {
                        compare_in_range(base, parameter, value);
                    }
                }
            }
        }
    }

    // Which check fails, without the numbers of its message; empty: none.
    [[nodiscard]] static auto get_failed_check(const Kit_parameter_values& values, const Kit_agent& agent) -> std::string
    {
        std::string message = get_check_message(values, agent);
        std::erase_if(message, [](const char c) { return (c == '-') || (c == '.') || ((c >= '0') && (c <= '9')); });
        return message;
    }

    // The points of the generator's mesh and its count of facets; none where the shape refuses the values.
    class Mesh_form
    {
    public:
        std::vector<GEO::vec3f> points;
        GEO::index_t            facets{0};
    };
    [[nodiscard]] auto get_form(const Kit_parameter_values& values) const -> std::optional<Mesh_form>
    {
        if (!values.validate().empty()) {
            return {};
        }
        GEO::Mesh mesh{3, true};
        m_reference.generator(values, mesh);
        Mesh_form form{.points = {}, .facets = mesh.facets.nb()};
        for (const GEO::index_t vertex : mesh.vertices) {
            form.points.push_back(erhe::geometry::get_pointf(mesh.vertices, vertex));
        }
        return form;
    }

    // The most a point moves along an axis from one form to the other; infinite where their counts differ.
    [[nodiscard]] static auto get_move(const std::optional<Mesh_form>& a, const std::optional<Mesh_form>& b) -> float
    {
        if ((a.has_value() != b.has_value()) || (a.has_value() && ((a->points.size() != b->points.size()) || (a->facets != b->facets)))) {
            return std::numeric_limits<float>::infinity();
        }
        float move = 0.0f;
        for (std::size_t i = 0; a.has_value() && (i < a->points.size()); ++i) {
            const GEO::vec3f d = b->points[i] - a->points[i];
            move = std::max({move, std::abs(d.x), std::abs(d.y), std::abs(d.z)});
        }
        return move;
    }

    // Where a formula rounds, a count or a place steps between two neighbouring floats of the generator, whatever the formula
    // is: the values on both sides of the largest step on the way.
    void run_steps_toward(const Kit_parameter_values& base, const std::optional<Mesh_form>& base_form, const Kit_parameter& parameter, const float bound)
    {
        const auto               at     = [&](const float value) { return with_float(base, parameter.name, value); };
        float                    first  = base.get_float(parameter.name);
        float                    last   = std::lerp(first, bound, 0.25f);
        std::optional<Mesh_form> before = base_form;
        std::optional<Mesh_form> after  = get_form(at(last));
        for (float middle = std::midpoint(first, last); (middle != first) && (middle != last); middle = std::midpoint(first, last)) {
            if (get_move(before, after) < c_least_step) {
                return;
            }
            std::optional<Mesh_form> form = get_form(at(middle));
            if (get_move(before, form) >= get_move(form, after)) {
                last  = middle;
                after = std::move(form);
            } else {
                first  = middle;
                before = std::move(form);
            }
        }
        if (before.has_value() && after.has_value() && m_difference.empty()) { // else a check decides: run_check_limits()
            compare(at(first));
            compare(at(last));
            if (!m_difference.empty()) {
                m_difference = fmt::format("at '{}' {}, where the shape steps: {}", parameter.name, last, m_difference);
            }
        }
    }

    // A check starts to fail at the same place in both shapes, within the tolerance of a position.
    void run_check_limits(const Kit_parameter_values& base)
    {
        for (const std::string& name : m_ranged) {
            const Kit_parameter& parameter = get_parameter(name);
            if (parameter.type == Kit_parameter_type::float_value) {
                run_check_limits(parameter.float_min, parameter.float_max, fmt::format("'{}'", name), [&](const float value) {
                    return Check_case{with_float(base, name, value), Kit_agent{}};
                });
            }
        }
        class Agent_field
        {
        public:
            const char*        name;
            float Kit_agent::* field;
            float              highest;
        };
        for (const Agent_field& row : {
            Agent_field{"height",    &Kit_agent::height,            20.0f},
            Agent_field{"radius",    &Kit_agent::radius,            10.0f},
            Agent_field{"max climb", &Kit_agent::max_climb,          4.0f},
            Agent_field{"max slope", &Kit_agent::max_slope_degrees, 89.0f}
        }) {
            run_check_limits(0.0f, row.highest, fmt::format("the agent's {}", row.name), [&](const float value) {
                Kit_agent agent;
                agent.*(row.field) = value;
                return Check_case{base, agent};
            });
        }
    }

    template <typename Make_case>
    void run_check_limits(const float low, const float high, const std::string& what, const Make_case& make_case)
    {
        const auto get_failed = [&](const float value) {
            const Check_case at = make_case(value);
            return get_failed_check(at.values, at.agent);
        };
        float       from        = low;
        std::string failed_from = get_failed(from);
        for (int i = 1; m_difference.empty() && (i <= c_check_steps); ++i) {
            const float share     = static_cast<float>(i) / static_cast<float>(c_check_steps);
            const float to        = std::lerp(low, high, share * share); // closer where the values are small
            std::string failed_to = get_failed(to);
            if (failed_to != failed_from) {
                const auto [before, after] = bisect(from, to, [&](const float value) { return get_failed(value) == failed_from; });
                for (const float value : {std::max(low, before - c_limit_tolerance), std::min(high, after + c_limit_tolerance)}) {
                    const Check_case  at        = make_case(value);
                    const std::string reference = get_check_message(at.values, at.agent);
                    const std::string converted = get_check_message(convert_values(m_converted, at.values), at.agent);
                    if (m_difference.empty() && !is_same_check_message(reference, converted)) {
                        m_difference = fmt::format(
                            "limit of a check at {} {}: at {} '{}', not '{}' (at {})", what, after, value, converted, reference, at.values.to_canonical_text()
                        );
                    }
                }
            }
            from        = to;
            failed_from = std::move(failed_to);
        }
    }

    // Every parameter runs through its range at its own pace, so that their ratios vary.
    void run_series(const Kit_parameter_values& base, const Steps steps = Steps::left_out)
    {
        for (int i = 1; i <= c_series_count; ++i) {
            Kit_parameter_values values = base;
            for (std::size_t k = 0; k < m_ranged.size(); ++k) {
                const float turns = static_cast<float>(i) * static_cast<float>(k + 1) * 0.618034f; // of the golden ratio: an even spread
                set_share(values, m_ranged[k], turns - std::floor(turns));
            }
            compare(values);
            if ((steps == Steps::searched) && !m_ranged.empty()) {
                run_check_limits(values);
                const Kit_parameter& parameter = get_parameter(m_ranged[static_cast<std::size_t>(i) % m_ranged.size()]);
                if (parameter.type == Kit_parameter_type::float_value) {
                    const std::optional<Mesh_form> form = get_form(values);
                    run_steps_toward(values, form, parameter, parameter.float_min);
                    run_steps_toward(values, form, parameter, parameter.float_max);
                }
            }
        }
    }

    const Kit_shape_definition& m_reference;
    const Kit_shape_definition& m_converted;
    Kit_parameter_values        m_defaults;
    std::vector<std::string>    m_ranged; // the names of the parameters that have a range, without the seed
    std::string                 m_difference;
};

} // anonymous namespace

auto get_kit_sweep_parts(const Kit_shape_definition& reference) -> std::vector<Kit_sweep_part>
{
    const Kit_parameter_values  defaults = make_default_values(reference, default_module, default_wall_height);
    std::vector<Kit_sweep_part> parts{{.name = "defaults", .kind = Kit_sweep_part_kind::defaults}};
    std::size_t                 other_label_parameters = 0;
    for (const Kit_parameter& parameter : reference.parameters) {
        const std::size_t before = parts.size();
        for (const std::string& label : parameter.enum_values) {
            if (label != defaults.get_enum(parameter.name)) {
                parts.push_back({.name = fmt::format("{}_{}", parameter.name, label), .kind = Kit_sweep_part_kind::label, .parameter = parameter.name, .label = label});
            }
        }
        other_label_parameters += (parts.size() > before) ? 1 : 0;
    }
    if (other_label_parameters >= 2) {
        parts.push_back({.name = "label_pairs", .kind = Kit_sweep_part_kind::label_pairs});
    }
    parts.push_back({.name = "seeds", .kind = Kit_sweep_part_kind::seeds});
    return parts;
}

auto compare_kit_shapes_over_sweep_part(const Kit_shape_definition& reference, const Kit_shape_definition& converted, const Kit_sweep_part& part) -> std::string
{
    return Sweep{reference, converted}.run(part);
}

auto compare_kit_shapes_over_sweep(const Kit_shape_definition& reference, const Kit_shape_definition& converted) -> std::string
{
    for (const Kit_sweep_part& part : get_kit_sweep_parts(reference)) {
        if (std::string difference = compare_kit_shapes_over_sweep_part(reference, converted, part); !difference.empty()) {
            return difference;
        }
    }
    return {};
}

} // namespace editor::kit_test
