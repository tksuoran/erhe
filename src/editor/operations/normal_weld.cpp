#include "operations/normal_weld.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/geometry_edit_mode.hpp"
#include "operations/compound_operation.hpp"
#include "operations/corner_frame_edit.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Weld_action;
using erhe::geometry::Weld_elements;

namespace {

// The selected elements of one Geometry; without a fork, those of all its instances together.
class Weld_target
{
public:
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::size_t                               primitive_index{0};
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    bool                                      is_forked      {false};
    std::vector<GEO::index_t>                 elements;
};

[[nodiscard]] auto get_weld_elements(const Mesh_component_mode mode) -> Weld_elements
{
    switch (mode) {
        case Mesh_component_mode::corner: return Weld_elements::corners;
        case Mesh_component_mode::edge:   return Weld_elements::edges;
        case Mesh_component_mode::face:   return Weld_elements::facets;
        default:                          return Weld_elements::vertices;
    }
}

void append_elements(const Mesh_component_entry& entry, const Mesh_component_mode mode, const erhe::geometry::Geometry& geometry, std::vector<GEO::index_t>& out_elements)
{
    switch (mode) {
        case Mesh_component_mode::vertex: out_elements.insert(out_elements.end(), entry.vertices.begin(), entry.vertices.end()); break;
        case Mesh_component_mode::corner: out_elements.insert(out_elements.end(), entry.corners .begin(), entry.corners .end()); break;
        case Mesh_component_mode::face:   out_elements.insert(out_elements.end(), entry.facets  .begin(), entry.facets  .end()); break;
        case Mesh_component_mode::edge: {
            for (const Mesh_edge_key& key : entry.edges) {
                const GEO::index_t edge = geometry.get_edge(key.first, key.second);
                if (edge != GEO::NO_EDGE) {
                    out_elements.push_back(edge);
                }
            }
            break;
        }
        default: break;
    }
}

[[nodiscard]] auto get_unchanged_message(const Weld_action action, const Mesh_component_mode mode) -> const char*
{
    if (action == Weld_action::weld) {
        switch (mode) {
            case Mesh_component_mode::corner: return "nothing to change: the selected corners of each point share their smooth normal, or are alone at their point";
            case Mesh_component_mode::edge:   return "nothing to change: the two sides of the selected edges are welded";
            case Mesh_component_mode::face:   return "nothing to change: no hard edge lies between two selected faces";
            default:                          return "nothing to change: the corners of the selected points share their smooth normal";
        }
    }
    switch (mode) {
        case Mesh_component_mode::edge: return "nothing to change: a hard edge that ends inside a smooth surface does not split its end point; select a chain of edges";
        case Mesh_component_mode::face: return "nothing to change: the selected faces are separate from the faces around them";
        default:                        return "nothing to change: every selected corner has the normal of its own face";
    }
}

} // anonymous namespace

auto c_str(const Weld_action action) -> const char*
{
    return (action == Weld_action::weld) ? "Weld Normals" : "Unweld Normals";
}

auto get_normal_weld_tooltip(const Weld_action action, const Mesh_component_mode mode) -> const char*
{
    if (action == Weld_action::weld) {
        switch (mode) {
            case Mesh_component_mode::vertex: return "Weld normals: all corners of each selected point get their common smooth normal";
            case Mesh_component_mode::corner: return "Weld normals: the selected corners of each point get their common smooth normal";
            case Mesh_component_mode::edge:   return "Weld normals: the two sides of each selected edge share their normals (soft edge)";
            case Mesh_component_mode::face:   return "Weld normals: smooth between the selected faces";
            default:                          return "Weld normals: needs a selection in Point, Corner, Edge or Face mode";
        }
    }
    switch (mode) {
        case Mesh_component_mode::vertex: return "Unweld normals: each corner of the selected points gets the normal of its own face";
        case Mesh_component_mode::corner: return "Unweld normals: each selected corner gets the normal of its own face";
        case Mesh_component_mode::edge:   return "Unweld normals: separate the two sides of the selected edges (hard edge). An edge that ends inside a smooth surface stays joined at that end: select a chain";
        case Mesh_component_mode::face:   return "Unweld normals: separate the selected faces from the faces around them; they stay smooth among themselves";
        default:                          return "Unweld normals: needs a selection in Point, Corner, Edge or Face mode";
    }
}

auto can_edit_selected_normals(const App_context& context) -> bool
{
    return
        (context.mesh_component_selection != nullptr) &&
        context.mesh_component_selection->has_live_mode_selection() &&
        ((context.mesh_component_selection_tool == nullptr) || !context.mesh_component_selection_tool->is_modal_active()) &&
        ((context.transform_tool == nullptr) || !context.transform_tool->is_component_edit_active());
}

auto make_normal_weld_operation(App_context& context, const Weld_action action) -> Normal_weld_result
{
    Normal_weld_result result{};
    if (!can_edit_selected_normals(context)) {
        result.message = "needs a live selection in Point, Corner, Edge or Face mode, and no running component edit";
        return result;
    }
    const Mesh_component_selection& selection = *context.mesh_component_selection;
    const Mesh_component_mode       mode      = selection.get_mode();
    const bool                      is_fork   = context.editor_settings->geometry_edit_mode == Geometry_edit_mode::fork;

    std::vector<Weld_target> targets;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh      = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry  = entry.geometry.lock();
        const bool                                      is_forked = is_fork && is_geometry_shared(context, *mesh, *geometry);
        if (!geometry->has_connectivity() || !geometry->has_edge_connectivity()) {
            result.message = fmt::format("mesh '{}' primitive {} has no connectivity", mesh->get_name(), entry.primitive_index);
            return result;
        }
        std::vector<Weld_target>::iterator i = std::find_if(targets.begin(), targets.end(), [&geometry, is_forked](const Weld_target& target) {
            return !is_forked && !target.is_forked && (target.geometry == geometry);
        });
        if (i == targets.end()) {
            i = targets.insert(targets.end(), Weld_target{.mesh = mesh, .primitive_index = entry.primitive_index, .geometry = geometry, .is_forked = is_forked, .elements = {}});
        }
        append_elements(entry, mode, *geometry, i->elements);
    }

    // The entries are not read below: a fork adds one.
    std::vector<std::shared_ptr<Operation>>    operations;
    std::vector<erhe::geometry::Corner_normal> normals;
    std::vector<Corner_frame_edit>             edits;
    for (const Weld_target& target : targets) {
        const erhe::primitive::Normal_style normal_style = target.mesh->get_primitives()[target.primitive_index].primitive->render_shape->get_normal_style();
        erhe::geometry::compute_weld_normals(*target.geometry, normal_style, action, get_weld_elements(mode), target.elements, normals);
        if (normals.empty()) {
            continue;
        }
        edits.clear();
        for (const erhe::geometry::Corner_normal& entry : normals) {
            edits.push_back(Corner_frame_edit{.corner = entry.corner, .frame = {}, .normal = entry.normal});
        }
        std::shared_ptr<Operation> operation = make_set_corner_frames_operation(
            context, target.mesh, target.primitive_index, edits, Shared_geometry_edit::geometry_edit_mode, c_str(action), result.message
        );
        if (!operation) {
            return result;
        }
        operations.push_back(std::move(operation));
        result.changed_corners += normals.size();
    }
    result.changed_meshes = operations.size();
    if (operations.empty()) {
        result.status  = Normal_weld_status::unchanged;
        result.message = get_unchanged_message(action, mode);
        return result;
    }
    result.status    = Normal_weld_status::queued;
    result.operation = (operations.size() == 1)
        ? operations.front()
        : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations), .description = c_str(action)});
    return result;
}

} // namespace editor
