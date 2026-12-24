#include "geometry_graph/nodes/subdivide_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"
#include "erhe_geometry/operation/subdivision/sqrt3_subdivision.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace editor {

namespace {
constexpr erhe::property::Enum_entry c_subdivide_mode_entries[] = {
    {"Catmull-Clark", static_cast<int32_t>(Subdivide_node::Mode::catmull_clark)},
    {"Sqrt3",         static_cast<int32_t>(Subdivide_node::Mode::sqrt3)},
};
const erhe::property::Enum_info c_subdivide_mode_enum_info{"Subdivide_mode", c_subdivide_mode_entries};
} // anonymous namespace

auto Subdivide_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Subdivide_node");
    return s_id;
}

auto Subdivide_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<Subdivide_node::Mode> Subdivide_node::mode_property =
    erhe::property::Property<Subdivide_node::Mode>::register_member(
        "mode", Subdivide_node::property_owner_type(),
        c_subdivide_mode_enum_info, &Subdivide_node::m_mode,
        erhe::property::Property_metadata{
            .flags  = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui     = erhe::property::Property_ui{.group = "Parameters", .label = "Mode"}
        },
        mark_node_dirty
    );

const erhe::property::Property<int> Subdivide_node::iterations_property =
    erhe::property::Property<int>::register_member(
        "iterations", Subdivide_node::property_owner_type(), &Subdivide_node::m_iterations,
        erhe::property::Property_metadata{
            .default_value = 1,
            .flags         = erhe::property::Property_flags::none,
            .ui            = erhe::property::Property_ui{.min = 0.0f, .max = 6.0f, .group = "Parameters", .label = "Iterations"}
        },
        mark_node_dirty
    );

Subdivide_node::Subdivide_node()
    : Geometry_graph_node{"Subdivide"}
{
    make_input_pin(Geometry_pin_key::geometry,  "in");
    make_input_pin(Geometry_pin_key::int_value, "iterations");
    make_output_pin(Geometry_pin_key::geometry, "out");
}

void Subdivide_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(0).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }

    const int iterations = get_iterations();

    std::shared_ptr<erhe::geometry::Geometry> current = source;
    for (int i = 0; i < iterations; ++i) {
        std::shared_ptr<erhe::geometry::Geometry> next = std::make_shared<erhe::geometry::Geometry>("subdivided");
        // Intermediate iterations only need structure (connect + build_edges +
        // centroids): their normals / texture coordinates would be discarded
        // and re-derived from positions by the next iteration. The final
        // iteration also regenerates smooth normals and facet texture
        // coordinates so the output payload carries them; passing the final
        // flag set as regeneration_flags throughout keeps the intermediates
        // from interpolating those throwaway channels.
        constexpr uint64_t structural_flags =
            erhe::geometry::Geometry::process_flag_connect |
            erhe::geometry::Geometry::process_flag_build_edges |
            erhe::geometry::Geometry::process_flag_compute_facet_centroids;
        constexpr uint64_t full_flags =
            structural_flags |
            erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
            erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;
        const uint64_t post_process_flags = ((i + 1) < iterations) ? structural_flags : full_flags;
        // No process_for_graph() here: both subdivision operations post-process
        // internally with at least connect + build_edges, so re-running them
        // would be pure redundancy.
        switch (m_mode) {
            case Mode::catmull_clark: erhe::geometry::operation::catmull_clark_subdivision(*current.get(), *next.get(), nullptr, nullptr, post_process_flags, full_flags); break;
            case Mode::sqrt3:         erhe::geometry::operation::sqrt3_subdivision        (*current.get(), *next.get(), nullptr, nullptr, post_process_flags, full_flags); break;
        }
        current = next;
    }
    set_output(0, Geometry_payload{.value = current});
}

auto Subdivide_node::get_iterations() const -> int
{
    return std::clamp(get_input(1).get_int(m_iterations), 0, c_max_iterations);
}

auto Subdivide_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {iterations_property, 1, get_iterations()}
    });
}

void Subdivide_node::imgui()
{
    const char* mode_names[] = { "Catmull-Clark", "Sqrt3" };
    int mode = static_cast<int>(m_mode);
    graph_parameter_row("Mode");
    if (imgui_enum_combo("mode", mode, mode_names, IM_ARRAYSIZE(mode_names), content_scale())) {
        m_mode = static_cast<Mode>(mode);
        mark_dirty();
    }
    if (graph_input_row(get_input_pins()[1], "Iterations", m_iterations, get_iterations(), Graph_drag{.speed = 0.1f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_iterations)})) { mark_dirty(); }

    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

void Subdivide_node::write_parameters(nlohmann::json& out) const
{
    out["mode"]       = static_cast<int>(m_mode);
    out["iterations"] = m_iterations;
}

void Subdivide_node::read_parameters(const nlohmann::json& in)
{
    m_mode       = read_enum_index(in, "mode", m_mode, Mode::sqrt3);
    m_iterations = read_json_number(in, "iterations", m_iterations);
    mark_dirty();
}

}
