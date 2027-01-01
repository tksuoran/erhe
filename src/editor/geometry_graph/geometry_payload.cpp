#include "geometry_graph/geometry_payload.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <span>

#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   include "erhe_voxel/voxel.hpp"
#endif

namespace editor {

auto Geometry_payload::has_value() const -> bool
{
    return !std::holds_alternative<std::monostate>(value);
}

auto Geometry_payload::is_intermediate() const -> bool
{
    return get_geometry() || get_points() || get_instances() || get_sdf() || get_region();
}

auto Geometry_payload::get_geometry() const -> std::shared_ptr<erhe::geometry::Geometry>
{
    const std::shared_ptr<erhe::geometry::Geometry>* geometry = std::get_if<std::shared_ptr<erhe::geometry::Geometry>>(&value);
    return (geometry != nullptr) ? *geometry : std::shared_ptr<erhe::geometry::Geometry>{};
}

auto Geometry_payload::get_float(float fallback) const -> float
{
    const float* float_value = std::get_if<float>(&value);
    return (float_value != nullptr) ? *float_value : fallback;
}

auto Geometry_payload::get_int(int fallback) const -> int
{
    const int* int_value = std::get_if<int>(&value);
    return (int_value != nullptr) ? *int_value : fallback;
}

auto Geometry_payload::get_bool(bool fallback) const -> bool
{
    const bool* bool_value = std::get_if<bool>(&value);
    return (bool_value != nullptr) ? *bool_value : fallback;
}

auto Geometry_payload::get_vec3(const glm::vec3& fallback) const -> glm::vec3
{
    const glm::vec3* vec3_value = std::get_if<glm::vec3>(&value);
    return (vec3_value != nullptr) ? *vec3_value : fallback;
}

auto Geometry_payload::get_vec4(const glm::vec4& fallback) const -> glm::vec4
{
    const glm::vec4* vec4_value = std::get_if<glm::vec4>(&value);
    return (vec4_value != nullptr) ? *vec4_value : fallback;
}

auto Geometry_payload::get_mat4(const glm::mat4& fallback) const -> glm::mat4
{
    const glm::mat4* mat4_value = std::get_if<glm::mat4>(&value);
    return (mat4_value != nullptr) ? *mat4_value : fallback;
}

auto Geometry_payload::get_material() const -> std::shared_ptr<erhe::primitive::Material>
{
    const std::shared_ptr<erhe::primitive::Material>* material = std::get_if<std::shared_ptr<erhe::primitive::Material>>(&value);
    return (material != nullptr) ? *material : std::shared_ptr<erhe::primitive::Material>{};
}

auto Geometry_payload::get_points() const -> std::shared_ptr<Point_cloud>
{
    const std::shared_ptr<Point_cloud>* points = std::get_if<std::shared_ptr<Point_cloud>>(&value);
    return (points != nullptr) ? *points : std::shared_ptr<Point_cloud>{};
}

auto Geometry_payload::get_instances() const -> std::shared_ptr<Geometry_instances>
{
    const std::shared_ptr<Geometry_instances>* instances = std::get_if<std::shared_ptr<Geometry_instances>>(&value);
    return (instances != nullptr) ? *instances : std::shared_ptr<Geometry_instances>{};
}

auto Geometry_payload::get_sdf() const -> std::shared_ptr<erhe::voxel::Grid>
{
    const std::shared_ptr<erhe::voxel::Grid>* sdf = std::get_if<std::shared_ptr<erhe::voxel::Grid>>(&value);
    return (sdf != nullptr) ? *sdf : std::shared_ptr<erhe::voxel::Grid>{};
}

auto Geometry_payload::get_sdf_function() const -> std::shared_ptr<const erhe::sdf::Sdf_function>
{
    const std::shared_ptr<const erhe::sdf::Sdf_function>* function = std::get_if<std::shared_ptr<const erhe::sdf::Sdf_function>>(&value);
    return (function != nullptr) ? *function : std::shared_ptr<const erhe::sdf::Sdf_function>{};
}

auto Geometry_payload::get_part() const -> std::shared_ptr<const Kit_part_list>
{
    const std::shared_ptr<const Kit_part_list>* part = std::get_if<std::shared_ptr<const Kit_part_list>>(&value);
    return (part != nullptr) ? *part : std::shared_ptr<const Kit_part_list>{};
}

auto Geometry_payload::get_profile() const -> std::shared_ptr<const Kit_profile>
{
    const std::shared_ptr<const Kit_profile>* profile = std::get_if<std::shared_ptr<const Kit_profile>>(&value);
    return (profile != nullptr) ? *profile : std::shared_ptr<const Kit_profile>{};
}

auto Geometry_payload::get_leaf_arc() const -> std::shared_ptr<const Kit_leaf_arc>
{
    const std::shared_ptr<const Kit_leaf_arc>* arc = std::get_if<std::shared_ptr<const Kit_leaf_arc>>(&value);
    return (arc != nullptr) ? *arc : std::shared_ptr<const Kit_leaf_arc>{};
}

auto Geometry_payload::get_region() const -> std::shared_ptr<const erhe::geometry::Region_2d>
{
    const std::shared_ptr<const erhe::geometry::Region_2d>* region = std::get_if<std::shared_ptr<const erhe::geometry::Region_2d>>(&value);
    return (region != nullptr) ? *region : std::shared_ptr<const erhe::geometry::Region_2d>{};
}

auto Geometry_payload::get_selection() const -> std::shared_ptr<const erhe::geometry::Selection_rule>
{
    const erhe::geometry::Selection_rule_ptr* selection = std::get_if<erhe::geometry::Selection_rule_ptr>(&value);
    return (selection != nullptr) ? *selection : erhe::geometry::Selection_rule_ptr{};
}

auto are_geometry_pin_keys_compatible(const std::size_t source_key, const std::size_t sink_key) -> bool
{
    return
        (source_key == sink_key) ||
        ((source_key == Geometry_pin_key::int_value ) && (sink_key == Geometry_pin_key::float_value)) ||
        ((source_key == Geometry_pin_key::int_value ) && (sink_key == Geometry_pin_key::kit_seed   )) ||
        ((source_key == Geometry_pin_key::bool_value) && (sink_key == Geometry_pin_key::int_value  ));
}

auto convert_geometry_payload(const Geometry_payload& payload, const std::size_t sink_key) -> Geometry_payload
{
    if (const int* const int_value = std::get_if<int>(&payload.value); (int_value != nullptr) && (sink_key == Geometry_pin_key::float_value)) {
        return Geometry_payload{.value = static_cast<float>(*int_value)};
    }
    if (const bool* const bool_value = std::get_if<bool>(&payload.value); (bool_value != nullptr) && (sink_key == Geometry_pin_key::int_value)) {
        return Geometry_payload{.value = *bool_value ? 1 : 0};
    }
    return payload; // of the pin's type, or no value yet
}

namespace {

// Union of two function trees: the sdf3d_boolean descriptor with op Union (index 0).
[[nodiscard]] auto make_sdf_function_union(
    const std::shared_ptr<const erhe::sdf::Sdf_function>& lhs,
    const std::shared_ptr<const erhe::sdf::Sdf_function>& rhs
) -> std::shared_ptr<const erhe::sdf::Sdf_function>
{
    const erhe::sdf::Sdf_function_descriptor* boolean = erhe::sdf::find_sdf_function_descriptor("sdf3d_boolean");
    ERHE_VERIFY(boolean != nullptr);
    erhe::sdf::Sdf_parameter_values parameters{*boolean};
    parameters.set_value("op", erhe::sdf::Sdf_parameter_value{.int_value = 0});
    const std::shared_ptr<const erhe::sdf::Sdf_function> operands[2] = {lhs, rhs};
    return boolean->make(std::span<const std::shared_ptr<const erhe::sdf::Sdf_function>>{operands}, parameters);
}

} // anonymous namespace

auto Geometry_instances::instance_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const Entry& entry : entries) {
        count += entry.transforms.size();
    }
    return count;
}

auto Geometry_payload::operator+=(const Geometry_payload& rhs) -> Geometry_payload&
{
    if (!rhs.has_value()) {
        return *this;
    }
    if (!has_value()) {
        *this = rhs;
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<erhe::geometry::Geometry>>(value) &&
        std::holds_alternative<std::shared_ptr<erhe::geometry::Geometry>>(rhs.value)
    ) {
        // Merge into a new geometry; neither input is modified, so upstream
        // nodes sharing these geometries are unaffected.
        const std::shared_ptr<erhe::geometry::Geometry> lhs_geometry = get_geometry();
        const std::shared_ptr<erhe::geometry::Geometry> rhs_geometry = rhs.get_geometry();
        if (!lhs_geometry) {
            *this = rhs;
            return *this;
        }
        if (!rhs_geometry) {
            return *this;
        }
        std::shared_ptr<erhe::geometry::Geometry> merged = std::make_shared<erhe::geometry::Geometry>("merged");
        GEO::mat4f identity;
        identity.load_identity();
        merged->merge_with_transform(*lhs_geometry.get(), identity);
        merged->merge_with_transform(*rhs_geometry.get(), identity);
        // merge_with_transform appends raw mesh data only; every payload
        // geometry must be graph-processed (connectivity + edges present),
        // or downstream operations reading e.g. get_vertex_corners() index
        // empty tables and abort.
        process_for_graph(*merged.get());
        value = merged;
        if (rhs.normal_style != normal_style) {
            normal_style = erhe::primitive::Normal_style::point_normals;
        }
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<Point_cloud>>(value) &&
        std::holds_alternative<std::shared_ptr<Point_cloud>>(rhs.value)
    ) {
        // Concatenate into a new point cloud; neither input is modified.
        const std::shared_ptr<Point_cloud> lhs_points = get_points();
        const std::shared_ptr<Point_cloud> rhs_points = rhs.get_points();
        if (!lhs_points) {
            value = rhs.value;
            return *this;
        }
        if (!rhs_points) {
            return *this;
        }
        std::shared_ptr<Point_cloud> combined = std::make_shared<Point_cloud>();
        combined->positions = lhs_points->positions;
        combined->positions.insert(combined->positions.end(), rhs_points->positions.begin(), rhs_points->positions.end());
        // Normals stay parallel to positions only when both sides carry them.
        if (!lhs_points->normals.empty() && !rhs_points->normals.empty()) {
            combined->normals = lhs_points->normals;
            combined->normals.insert(combined->normals.end(), rhs_points->normals.begin(), rhs_points->normals.end());
        }
        value = combined;
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<Geometry_instances>>(value) &&
        std::holds_alternative<std::shared_ptr<Geometry_instances>>(rhs.value)
    ) {
        // Concatenate entry lists into a new instance set; neither input
        // is modified. The referenced geometries stay shared.
        const std::shared_ptr<Geometry_instances> lhs_instances = get_instances();
        const std::shared_ptr<Geometry_instances> rhs_instances = rhs.get_instances();
        if (!lhs_instances) {
            value = rhs.value;
            return *this;
        }
        if (!rhs_instances) {
            return *this;
        }
        std::shared_ptr<Geometry_instances> combined = std::make_shared<Geometry_instances>();
        combined->entries = lhs_instances->entries;
        combined->entries.insert(combined->entries.end(), rhs_instances->entries.begin(), rhs_instances->entries.end());
        value = combined;
        return *this;
    }

    if (std::holds_alternative<float>(value) && std::holds_alternative<float>(rhs.value)) {
        value = std::get<float>(value) + std::get<float>(rhs.value);
        return *this;
    }
    if (std::holds_alternative<int>(value) && std::holds_alternative<int>(rhs.value)) {
        value = std::get<int>(value) + std::get<int>(rhs.value);
        return *this;
    }
    if (std::holds_alternative<glm::vec3>(value) && std::holds_alternative<glm::vec3>(rhs.value)) {
        value = std::get<glm::vec3>(value) + std::get<glm::vec3>(rhs.value);
        return *this;
    }
    if (std::holds_alternative<glm::vec4>(value) && std::holds_alternative<glm::vec4>(rhs.value)) {
        value = std::get<glm::vec4>(value) + std::get<glm::vec4>(rhs.value);
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<const erhe::sdf::Sdf_function>>(value) &&
        std::holds_alternative<std::shared_ptr<const erhe::sdf::Sdf_function>>(rhs.value)
    ) {
        // Union into a new tree node; both trees stay shared and unmodified.
        const std::shared_ptr<const erhe::sdf::Sdf_function> lhs_function = get_sdf_function();
        const std::shared_ptr<const erhe::sdf::Sdf_function> rhs_function = rhs.get_sdf_function();
        if (!lhs_function) {
            value = rhs.value;
            return *this;
        }
        if (!rhs_function) {
            return *this;
        }
        // D6: a 2D + 3D mix is refused and the 3D operands are kept, independent of link order; the consumer warns.
        const int lhs_dimension = lhs_function->get_dimension();
        const int rhs_dimension = rhs_function->get_dimension();
        if (lhs_dimension != rhs_dimension) {
            if (rhs_dimension > lhs_dimension) {
                value = rhs.value;
            }
            return *this;
        }
        value = make_sdf_function_union(lhs_function, rhs_function);
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<const Kit_part_list>>(value) &&
        std::holds_alternative<std::shared_ptr<const Kit_part_list>>(rhs.value)
    ) {
        const std::shared_ptr<const Kit_part_list> lhs_part = get_part();
        const std::shared_ptr<const Kit_part_list> rhs_part = rhs.get_part();
        if (!lhs_part) {
            value = rhs.value;
            return *this;
        }
        if (rhs_part) {
            value = join_kit_parts(lhs_part, rhs_part);
        }
        return *this;
    }

    if (std::holds_alternative<std::shared_ptr<const erhe::geometry::Region_2d>>(value) &&
        std::holds_alternative<std::shared_ptr<const erhe::geometry::Region_2d>>(rhs.value)
    ) {
        if (region_status != erhe::geometry::Region_status::ok) {
            return *this;
        }
        const std::shared_ptr<const erhe::geometry::Region_2d> lhs_region = get_region();
        const std::shared_ptr<const erhe::geometry::Region_2d> rhs_region = rhs.get_region();
        if (!lhs_region || (rhs.region_status != erhe::geometry::Region_status::ok)) {
            *this = rhs;
            return *this;
        }
        if (!rhs_region) {
            return *this;
        }
        const std::shared_ptr<erhe::geometry::Region_2d> combined = std::make_shared<erhe::geometry::Region_2d>();
        region_status = erhe::geometry::region_boolean(erhe::geometry::Region_operation::union_, *lhs_region, *rhs_region, *combined);
        value = (region_status == erhe::geometry::Region_status::ok) ? std::shared_ptr<const erhe::geometry::Region_2d>{combined} : std::shared_ptr<const erhe::geometry::Region_2d>{};
        return *this;
    }

    if (std::holds_alternative<erhe::geometry::Selection_rule_ptr>(value) && std::holds_alternative<erhe::geometry::Selection_rule_ptr>(rhs.value)) {
        const erhe::geometry::Selection_rule_ptr lhs_rule = get_selection();
        const erhe::geometry::Selection_rule_ptr rhs_rule = rhs.get_selection();
        value = (lhs_rule && rhs_rule) ? erhe::geometry::select_either(lhs_rule, rhs_rule) : (lhs_rule ? lhs_rule : rhs_rule);
        return *this;
    }

#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
    if (std::holds_alternative<std::shared_ptr<erhe::voxel::Grid>>(value) &&
        std::holds_alternative<std::shared_ptr<erhe::voxel::Grid>>(rhs.value)
    ) {
        // Union into a new grid; neither input is modified. Grids with
        // mismatched voxel sizes cannot be combined - keep the first.
        const std::shared_ptr<erhe::voxel::Grid> lhs_sdf = get_sdf();
        const std::shared_ptr<erhe::voxel::Grid> rhs_sdf = rhs.get_sdf();
        if (!lhs_sdf) {
            value = rhs.value;
            return *this;
        }
        if (!rhs_sdf || (lhs_sdf->get_voxel_size() != rhs_sdf->get_voxel_size())) {
            return *this;
        }
        std::shared_ptr<erhe::voxel::Grid> combined = std::make_shared<erhe::voxel::Grid>(*lhs_sdf.get());
        combined->union_with(*rhs_sdf.get());
        value = combined;
        return *this;
    }
#endif

    // Other types (bool, mat4, material; SDF grids without voxel support):
    // keep the first connected value.
    return *this;
}

}
