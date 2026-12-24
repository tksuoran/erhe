#include "operations/corner_frame_edit.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/geometry_edit_mode.hpp"
#include "operations/compound_operation.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "prefabs/instance_structure.hpp"
#include "tools/mesh_component_selection.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <cmath>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto make_value(const GEO::vec3f& v) -> Geometry_attribute_value
{
    return Geometry_attribute_value{.components = {v.x, v.y, v.z, 0.0}, .present = true};
}

[[nodiscard]] auto make_value(const GEO::vec3f& v, const float w) -> Geometry_attribute_value
{
    return Geometry_attribute_value{.components = {v.x, v.y, v.z, w}, .present = true};
}

void add_value(Geometry_attribute_change& change, const GEO::index_t corner, const Geometry_attribute_value& after)
{
    change.elements    .push_back(corner);
    change.after_values.push_back(after);
}

class Set_corner_frames_operation : public Set_geometry_attribute_operation
{
public:
    Set_corner_frames_operation(Parameters&& parameters, std::vector<Corner_frame_edit>&& edits)
        : Set_geometry_attribute_operation{std::move(parameters)}
        , m_edits                         {std::move(edits)}
    {
    }

protected:
    void complete_changes(
        const erhe::geometry::Geometry&         geometry,
        const erhe::primitive::Normal_style     normal_style_before,
        std::vector<Geometry_attribute_change>& changes
    ) const override
    {
        const GEO::Mesh&                       geo_mesh   = geometry.get_mesh();
        const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();

        changes.assign(3, Geometry_attribute_change{});
        Geometry_attribute_change& normals    = changes[0];
        Geometry_attribute_change& tangents   = changes[1];
        Geometry_attribute_change& bitangents = changes[2];
        normals   .attribute = "corner_normal";
        tangents  .attribute = "corner_tangent";
        bitangents.attribute = "corner_bitangent";

        std::vector<bool> is_edited(geo_mesh.facet_corners.nb(), false);
        for (const Corner_frame_edit& edit : m_edits) {
            // A corner that no longer exists is left for the operation's range check to refuse.
            if (edit.corner >= geo_mesh.facet_corners.nb()) {
                add_value(normals, edit.corner, make_value(edit.normal));
                continue;
            }
            is_edited[edit.corner] = true;
            const erhe::geometry::Corner_frame frame = edit.frame.has_value()
                ? edit.frame.value()
                : erhe::geometry::set_normal(erhe::geometry::resolve_corner_frame(geometry, edit.corner, normal_style_before), edit.normal);
            add_value(normals,    edit.corner, make_value(frame.normal));
            add_value(tangents,   edit.corner, make_value(frame.tangent, frame.handedness));
            add_value(bitangents, edit.corner, make_value(frame.get_bitangent()));
        }

        // Corner values show only under corner_normals. Under another style every other corner stores the normal it
        // shows now; tangent and bitangent resolve the same under both styles, so they stay as they are.
        if (normal_style_before == erhe::primitive::Normal_style::corner_normals) {
            return;
        }
        for (const GEO::index_t facet : geo_mesh.facets) {
            for (const GEO::index_t corner : geo_mesh.facets.corners(facet)) {
                if (!is_edited[corner]) {
                    const erhe::geometry::Raw_corner_frame raw = erhe::geometry::resolve_raw_corner_frame(geo_mesh, attributes, facet, corner, normal_style_before);
                    add_value(normals, corner, make_value(raw.normal));
                }
            }
        }
    }

private:
    std::vector<Corner_frame_edit> m_edits;
};

} // anonymous namespace

auto make_corner_frame(const GEO::vec3f& normal, const GEO::vec3f& tangent, const float handedness) -> std::optional<erhe::geometry::Corner_frame>
{
    const float normal_length  = GEO::length(normal);
    const float tangent_length = GEO::length(tangent);
    if (!(normal_length > 0.0f) || !std::isfinite(normal_length) || !(tangent_length > 0.0f) || !std::isfinite(tangent_length)) {
        return {};
    }
    if ((handedness != 1.0f) && (handedness != -1.0f)) {
        return {};
    }
    const float sine = GEO::length(GEO::cross((1.0f / normal_length) * normal, (1.0f / tangent_length) * tangent));
    if (sine < erhe::geometry::c_min_tangent_sine) {
        return {};
    }
    return erhe::geometry::orthonormalize(
        erhe::geometry::Raw_corner_frame{.normal = normal, .tangent = GEO::vec4f{tangent, handedness}}
    );
}

auto make_set_corner_frames_operation(
    App_context&                                        context,
    const std::shared_ptr<erhe::scene::Mesh>&           mesh,
    const std::size_t                                   primitive_index,
    const std::span<const Corner_frame_edit>            edits,
    const Shared_geometry_edit                          shared_geometry_edit,
    std::string                                         description,
    std::string&                                        out_error
) -> std::shared_ptr<Operation>
{
    if (!mesh) {
        out_error = "no mesh";
        return {};
    }
    switch (get_component_edit_block(*mesh)) {
        case Component_edit_block::skinned: {
            out_error = fmt::format("mesh '{}' is skinned; its frames cannot be edited", mesh->get_name());
            return {};
        }
        case Component_edit_block::edit_locked: {
            out_error = fmt::format("mesh '{}' is locked against edits", mesh->get_name());
            return {};
        }
        case Component_edit_block::locked_layout: // read_only_part_refusal() words it
        case Component_edit_block::none: {
            break;
        }
    }
    if (const std::optional<std::string> refusal = read_only_part_refusal(*mesh); refusal.has_value()) {
        out_error = refusal.value();
        return {};
    }
    if ((mesh->get_flag_bits() & erhe::Item_flags::content) == 0) {
        out_error = fmt::format("mesh '{}' is not scene content", mesh->get_name());
        return {};
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if ((primitive_index >= primitives.size()) || !primitives[primitive_index].primitive || !primitives[primitive_index].primitive->render_shape) {
        out_error = fmt::format("mesh '{}' has no primitive {}", mesh->get_name(), primitive_index);
        return {};
    }
    const erhe::primitive::Primitive&                primitive = *primitives[primitive_index].primitive.get();
    const std::shared_ptr<erhe::geometry::Geometry>& geometry  = primitive.render_shape->get_geometry_const();
    if (!geometry || !geometry->has_connectivity()) {
        out_error = fmt::format("mesh '{}' primitive {} has no geometry", mesh->get_name(), primitive_index);
        return {};
    }
    if (edits.empty()) {
        out_error = "no corners";
        return {};
    }

    const GEO::index_t corner_count = geometry->get_mesh().facet_corners.nb();
    std::vector<bool> is_edited(corner_count, false);
    for (const Corner_frame_edit& edit : edits) {
        if (edit.corner >= corner_count) {
            out_error = fmt::format("corner {} out of range (corner count {})", edit.corner, corner_count);
            return {};
        }
        if (is_edited[edit.corner]) {
            out_error = fmt::format("corner {} given twice", edit.corner);
            return {};
        }
        is_edited[edit.corner] = true;
        const float length = GEO::length(edit.normal);
        if (!edit.frame.has_value() && (!(length > 0.0f) || !std::isfinite(length))) {
            out_error = "normal must be a finite, non-zero vector";
            return {};
        }
    }

    if (description.empty()) {
        description = fmt::format("Set corner frames on {} corners", edits.size());
    }
    const bool is_forked =
        (shared_geometry_edit == Shared_geometry_edit::geometry_edit_mode) &&
        (context.editor_settings->geometry_edit_mode == Geometry_edit_mode::fork) &&
        is_geometry_shared(*mesh, *geometry);
    Geometry_fork fork = is_forked ? make_geometry_fork(context, mesh, primitive_index) : Geometry_fork{};

    std::shared_ptr<Operation> edit_operation = std::make_shared<Set_corner_frames_operation>(
        Set_geometry_attribute_operation::Parameters{
            .mesh            = mesh,
            .primitive_index = primitive_index,
            .geometry        = is_forked ? fork.geometry : geometry,
            .changes         = {},
            .build_info      = make_geometry_edit_build_info(context, *mesh),
            .normal_style    = erhe::primitive::Normal_style::corner_normals,
            .description     = description
        },
        std::vector<Corner_frame_edit>{edits.begin(), edits.end()}
    );
    if (!is_forked) {
        return edit_operation;
    }
    std::shared_ptr<Operation> fork_operation = std::make_shared<Fork_geometry_operation>(
        Fork_geometry_operation::Parameters{
            .mesh            = mesh,
            .primitive_index = primitive_index,
            .before          = std::move(fork.before),
            .after           = std::move(fork.after)
        }
    );
    return std::make_shared<Compound_operation>(
        Compound_operation::Parameters{
            .operations  = {std::move(fork_operation), std::move(edit_operation)},
            .description = std::move(description)
        }
    );
}

} // namespace editor
