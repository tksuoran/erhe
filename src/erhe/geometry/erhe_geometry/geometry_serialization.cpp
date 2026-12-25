#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"

#include <geogram/basic/attributes.h>
#include <geogram/mesh/mesh.h>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace erhe::geometry {

namespace {

constexpr std::size_t c_max_attribute_dimension{256};

// Attributes handled structurally (not part of the generic dump): vertex
// positions ("point" double precision / "point_fp32" single precision) are
// carried in Geometry_flat_data::positions.
[[nodiscard]] auto is_structural_attribute(const std::string& element, const std::string& name) -> bool
{
    return (element == "vertex") && ((name == "point") || (name == "point_fp32"));
}

void dump_attributes(
    const std::string&       element,
    GEO::AttributesManager&  attributes_manager,
    Geometry_flat_data&      out
)
{
    GEO::vector<std::string> attribute_names;
    attributes_manager.list_attribute_names(attribute_names);
    for (GEO::index_t i = 0; i < attribute_names.size(); ++i) {
        const std::string& name = attribute_names[i];
        if (is_structural_attribute(element, name)) {
            continue;
        }
        GEO::AttributeStore* store = attributes_manager.find_attribute_store(name);
        if (store == nullptr) {
            continue;
        }
        if (
            !GEO::AttributeStore::element_typeid_name_is_known(store->element_typeid_name()) ||
            !GEO::AttributeStore::element_by_typeid_name_is_trivially_copyable(store->element_typeid_name())
        ) {
            log_geometry->warn("geometry_to_flat_data: skipping {} attribute '{}' (unsupported element type)", element, name);
            continue;
        }
        Geometry_attribute_record record;
        record.name         = name;
        record.element      = element;
        record.element_type = GEO::AttributeStore::element_type_name_by_element_typeid_name(store->user_element_typeid_name());
        record.element_size = store->element_size();
        record.dimension    = store->dimension();
        record.item_count   = attributes_manager.size();
        const std::size_t byte_count = record.item_count * record.dimension * record.element_size;
        const std::byte* data = static_cast<const std::byte*>(store->data());
        record.bytes.assign(data, data + byte_count);
        out.attributes.push_back(std::move(record));
    }
}

class Element_counts
{
public:
    std::size_t vertex{0};
    std::size_t facet {0};
    std::size_t corner{0};
    std::size_t edge  {0};

    [[nodiscard]] auto find(const std::string_view element) const -> std::optional<std::size_t>
    {
        if (element == "vertex") { return vertex; }
        if (element == "facet")  { return facet;  }
        if (element == "corner") { return corner; }
        if (element == "edge")   { return edge;   }
        return std::nullopt;
    }
};

[[nodiscard]] auto make_store(const Geometry_attribute_record& record) -> std::unique_ptr<GEO::AttributeStore>
{
    return std::unique_ptr<GEO::AttributeStore>{
        GEO::AttributeStore::create_attribute_store_by_element_type_name(record.element_type, static_cast<GEO::index_t>(record.dimension))
    };
}

// Whether the store of the record is one the Mesh_attributes member of its name can use; true for a name none has.
[[nodiscard]] auto fits_mesh_attribute(const Mesh_attributes& mesh_attributes, const Geometry_attribute_record& record, const GEO::AttributeStore& store) -> bool
{
    bool fits = true;
    const auto compare = [&fits, &record, &store]<typename T>(const char*, const Attribute_present<T>& attribute) {
        if (record.name == attribute.descriptor.name) {
            fits = (record.dimension == 1) && store.elements_type_matches(typeid(T).name());
        } else if (record.name == attribute.descriptor.present_name) {
            fits = (record.dimension == 1) && store.elements_type_matches(typeid(bool).name());
        }
    };
    if (record.element == "vertex") {
        mesh_attributes.for_each_vertex_attribute(compare);
    } else if (record.element == "facet") {
        mesh_attributes.for_each_facet_attribute(compare);
    } else if (record.element == "corner") {
        mesh_attributes.for_each_corner_attribute(compare);
    } else {
        mesh_attributes.for_each_edge_attribute(compare);
    }
    return fits;
}

// Empty when restore_attributes() can store the record. A type this program does not know is no problem: it is skipped.
[[nodiscard]] auto find_attribute_problem(
    const Mesh_attributes&           mesh_attributes,
    const Geometry_attribute_record& record,
    const Element_counts&            counts
) -> std::string
{
    const std::optional<std::size_t> element_count = counts.find(record.element);
    if (!element_count.has_value()) {
        return "is of no known element";
    }
    if (is_structural_attribute(record.element, record.name)) {
        return "has the name of the vertex positions";
    }
    if (record.item_count != element_count.value()) {
        return fmt::format("has {} items for {} elements", record.item_count, element_count.value());
    }
    if (!GEO::AttributeStore::element_type_name_is_known(record.element_type)) {
        return {};
    }
    if ((record.dimension == 0) || (record.dimension > c_max_attribute_dimension)) {
        return fmt::format("has dimension {}", record.dimension);
    }
    const std::unique_ptr<GEO::AttributeStore> store = make_store(record);
    if (store->element_size() != record.element_size) {
        return fmt::format("has elements of {} bytes, {} has {}", record.element_size, record.element_type, store->element_size());
    }
    // Item counts fit GEO::index_t and the other two are small: no overflow.
    if (record.bytes.size() != (record.item_count * record.dimension * record.element_size)) {
        return fmt::format("has {} bytes for {} items", record.bytes.size(), record.item_count);
    }
    if (!fits_mesh_attribute(mesh_attributes, record, *store)) {
        return fmt::format("has type {} and dimension {}, which is not the type of that attribute", record.element_type, record.dimension);
    }
    return {};
}

// Empty when the geometry can be built from the data.
[[nodiscard]] auto find_flat_data_problem(const Geometry_flat_data& data, const Mesh_attributes& mesh_attributes) -> std::string
{
    constexpr std::size_t max_count = std::numeric_limits<GEO::index_t>::max() / 4;
    if ((data.vertex_count > max_count) || (data.facet_count > max_count) || (data.corner_count > max_count) || (data.edge_count > max_count)) {
        return "too many elements";
    }
    if (data.positions.size() != data.vertex_count * 3) {
        return "position count mismatch";
    }
    if (data.facet_vertex_counts.size() != data.facet_count) {
        return "facet count mismatch";
    }
    if (data.facet_vertex_indices.size() != data.corner_count) {
        return "corner count mismatch";
    }
    if (data.edge_vertex_indices.size() != data.edge_count * 2) {
        return "edge count mismatch";
    }
    if (!std::all_of(data.positions.begin(), data.positions.end(), [](const float value) -> bool { return std::isfinite(value); })) {
        return "position that is not a finite number";
    }
    // The last facet that used each vertex: facet adjacency needs the corners of a facet to be different vertices.
    std::vector<std::size_t> last_facets(data.vertex_count, data.facet_count);
    std::size_t              corner_offset = 0;
    for (std::size_t facet = 0; facet < data.facet_count; ++facet) {
        const uint32_t corner_count = data.facet_vertex_counts[facet];
        if (corner_count < 3) {
            return "facet with fewer than 3 corners";
        }
        if (corner_count > (data.corner_count - corner_offset)) {
            return "facet corner sum does not match corner count";
        }
        for (uint32_t local = 0; local < corner_count; ++local) {
            const uint32_t vertex = data.facet_vertex_indices[corner_offset + local];
            if (vertex >= data.vertex_count) {
                return "corner vertex index out of range";
            }
            if (last_facets[vertex] == facet) {
                return "facet with the same vertex at two corners";
            }
            last_facets[vertex] = facet;
        }
        corner_offset += corner_count;
    }
    if (corner_offset != data.corner_count) {
        return "facet corner sum does not match corner count";
    }
    for (std::size_t edge = 0; edge < data.edge_count; ++edge) {
        const uint32_t a = data.edge_vertex_indices[(edge * 2) + 0];
        const uint32_t b = data.edge_vertex_indices[(edge * 2) + 1];
        if ((a >= data.vertex_count) || (b >= data.vertex_count)) {
            return "edge vertex index out of range";
        }
        if (a == b) {
            return "edge with the same vertex at both ends";
        }
    }
    const Element_counts counts{.vertex = data.vertex_count, .facet = data.facet_count, .corner = data.corner_count, .edge = data.edge_count};
    std::set<std::pair<std::string_view, std::string_view>> names;
    for (const Geometry_attribute_record& record : data.attributes) {
        const std::string problem = names.emplace(record.element, record.name).second
            ? find_attribute_problem(mesh_attributes, record, counts)
            : std::string{"is there twice"};
        if (!problem.empty()) {
            return fmt::format("{} attribute '{}' {}", record.element, record.name, problem);
        }
    }
    return {};
}

void restore_attributes(
    const std::string&        element,
    GEO::AttributesManager&   attributes_manager,
    const Geometry_flat_data& data
)
{
    for (const Geometry_attribute_record& record : data.attributes) {
        if (record.element != element) {
            continue;
        }
        if (!GEO::AttributeStore::element_type_name_is_known(record.element_type)) {
            log_geometry->warn("geometry_from_flat_data: skipping {} attribute '{}' (unknown element type '{}')", element, record.name, record.element_type);
            continue;
        }
        GEO::AttributeStore* const store = make_store(record).release(); // the manager owns it
        attributes_manager.bind_attribute_store(record.name, store);
        if (!record.bytes.empty()) {
            std::memcpy(store->data(), record.bytes.data(), record.bytes.size());
        }
    }
}

} // anonymous namespace

void register_geogram_attribute_types()
{
    static bool registered = false;
    if (registered) {
        return;
    }
    registered = true;
    GEO::geo_register_attribute_type<GEO::vec2f>("vec2f");
    GEO::geo_register_attribute_type<GEO::vec3f>("vec3f");
    GEO::geo_register_attribute_type<GEO::vec4f>("vec4f");
    GEO::geo_register_attribute_type<GEO::vec2i>("vec2i");
    GEO::geo_register_attribute_type<GEO::vec3i>("vec3i");
    GEO::geo_register_attribute_type<GEO::vec4i>("vec4i");
    GEO::geo_register_attribute_type<GEO::vec2u>("vec2u");
    GEO::geo_register_attribute_type<GEO::vec3u>("vec3u");
    GEO::geo_register_attribute_type<GEO::vec4u>("vec4u");
}

auto geometry_to_flat_data(const Geometry& geometry) -> Geometry_flat_data
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Geometry_flat_data data;
    data.vertex_count = mesh.vertices.nb();
    data.facet_count  = mesh.facets.nb();
    data.corner_count = mesh.facet_corners.nb();
    data.edge_count   = mesh.edges.nb();

    // Positions, single precision (erhe geometry uses single precision;
    // convert defensively when the mesh is double precision).
    data.positions.resize(data.vertex_count * 3);
    if (mesh.vertices.single_precision()) {
        for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
            const float* p = mesh.vertices.single_precision_point_ptr(v);
            data.positions[(v * 3) + 0] = p[0];
            data.positions[(v * 3) + 1] = p[1];
            data.positions[(v * 3) + 2] = p[2];
        }
    } else {
        for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
            const double* p = mesh.vertices.point_ptr(v);
            data.positions[(v * 3) + 0] = static_cast<float>(p[0]);
            data.positions[(v * 3) + 1] = static_cast<float>(p[1]);
            data.positions[(v * 3) + 2] = static_cast<float>(p[2]);
        }
    }

    // Rings + fan triangulation over geogram vertex ids.
    data.facet_vertex_counts .reserve(data.facet_count);
    data.facet_vertex_indices.reserve(data.corner_count);
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(f);
        data.facet_vertex_counts.push_back(corner_count);
        for (GEO::index_t lv = 0; lv < corner_count; ++lv) {
            data.facet_vertex_indices.push_back(mesh.facets.vertex(f, lv));
        }
        for (GEO::index_t lv = 1; (lv + 1) < corner_count; ++lv) {
            data.triangle_indices.push_back(mesh.facets.vertex(f, 0));
            data.triangle_indices.push_back(mesh.facets.vertex(f, lv));
            data.triangle_indices.push_back(mesh.facets.vertex(f, lv + 1));
        }
    }

    data.edge_vertex_indices.resize(data.edge_count * 2);
    for (GEO::index_t e = 0; e < mesh.edges.nb(); ++e) {
        data.edge_vertex_indices[(e * 2) + 0] = mesh.edges.vertex(e, 0);
        data.edge_vertex_indices[(e * 2) + 1] = mesh.edges.vertex(e, 1);
    }

    dump_attributes("vertex", mesh.vertices     .attributes(), data);
    dump_attributes("facet",  mesh.facets       .attributes(), data);
    dump_attributes("corner", mesh.facet_corners.attributes(), data);
    dump_attributes("edge",   mesh.edges        .attributes(), data);
    return data;
}

auto geometry_from_flat_data(const Geometry_flat_data& data, Geometry& geometry) -> bool
{
    const std::string problem = find_flat_data_problem(data, geometry.get_attributes());
    if (!problem.empty()) {
        log_geometry->warn("geometry_from_flat_data: {}", problem);
        return false;
    }

    // The erhe Mesh_attributes wrapper holds GEO::Attribute bindings; drop
    // them while the stores are (re)created (GEO::Attribute bindings do not
    // survive the underlying stores being destroyed and recreated).
    geometry.get_attributes().unbind();
    GEO::Mesh& mesh = geometry.get_mesh();
    mesh.clear(false, false);
    mesh.vertices.set_single_precision();

    mesh.vertices.create_vertices(static_cast<GEO::index_t>(data.vertex_count));
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        float* p = mesh.vertices.single_precision_point_ptr(v);
        p[0] = data.positions[(v * 3) + 0];
        p[1] = data.positions[(v * 3) + 1];
        p[2] = data.positions[(v * 3) + 2];
    }

    std::size_t corner_offset = 0;
    for (std::size_t f = 0; f < data.facet_count; ++f) {
        const uint32_t     corner_count = data.facet_vertex_counts[f];
        const GEO::index_t facet        = mesh.facets.create_polygon(corner_count);
        for (uint32_t lv = 0; lv < corner_count; ++lv) {
            mesh.facets.set_vertex(facet, lv, data.facet_vertex_indices[corner_offset + lv]);
        }
        corner_offset += corner_count;
    }

    if (data.edge_count > 0) {
        mesh.edges.create_edges(static_cast<GEO::index_t>(data.edge_count));
        for (GEO::index_t e = 0; e < mesh.edges.nb(); ++e) {
            mesh.edges.set_vertex(e, 0, data.edge_vertex_indices[(e * 2) + 0]);
            mesh.edges.set_vertex(e, 1, data.edge_vertex_indices[(e * 2) + 1]);
        }
    }

    restore_attributes("vertex", mesh.vertices     .attributes(), data);
    restore_attributes("facet",  mesh.facets       .attributes(), data);
    restore_attributes("corner", mesh.facet_corners.attributes(), data);
    restore_attributes("edge",   mesh.edges        .attributes(), data);

    // Facet adjacency is structural / derived; reconnect deterministically.
    mesh.facets.connect();

    geometry.get_attributes().bind();
    return true;
}

}
