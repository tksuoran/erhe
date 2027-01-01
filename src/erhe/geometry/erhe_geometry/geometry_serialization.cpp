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
    if ((record.element == "facet") && (record.name == c_facet_tags_attribute)) {
        fits = (record.dimension == 1) && store.elements_type_matches(typeid(uint64_t).name());
    }
    return fits;
}

// What this program does not know, for example of a newer one, is skipped.
[[nodiscard]] auto is_known(const Geometry_attribute_record& record) -> bool
{
    return Element_counts{}.find(record.element).has_value() && GEO::AttributeStore::element_type_name_is_known(record.element_type);
}

// Empty when restore_attributes() can store the record, which is_known().
[[nodiscard]] auto find_attribute_problem(
    const Mesh_attributes&           mesh_attributes,
    const Geometry_attribute_record& record,
    const Element_counts&            counts
) -> std::string
{
    const std::size_t element_count = counts.find(record.element).value();
    if (is_structural_attribute(record.element, record.name)) {
        return "has the name of the vertex positions";
    }
    if (record.item_count != element_count) {
        return fmt::format("has {} items for {} elements", record.item_count, element_count);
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

// Empty when the names are those of the bits. The attributes have no problem.
[[nodiscard]] auto find_facet_tag_problem(const Geometry_flat_data& data) -> std::string
{
    Facet_tag_names names;
    for (const std::string& name : data.facet_tag_names) {
        if (const std::string problem = check_facet_tag_name(name); !problem.empty()) {
            return problem;
        }
        if (names.get_mask(name) != 0) {
            return fmt::format("facet tag '{}' is there twice", name);
        }
        if (names.add(name) == 0) {
            return fmt::format("more than {} facet tags", max_facet_tag_count);
        }
    }
    const uint64_t named_bits = (data.facet_tag_names.size() >= max_facet_tag_count) ? ~uint64_t{0} : ((uint64_t{1} << data.facet_tag_names.size()) - 1);
    for (const Geometry_attribute_record& record : data.attributes) {
        if ((record.element != "facet") || (record.name != c_facet_tags_attribute)) {
            continue;
        }
        for (std::size_t offset = 0; offset < record.bytes.size(); offset += sizeof(uint64_t)) {
            uint64_t tags = 0;
            std::memcpy(&tags, record.bytes.data() + offset, sizeof(uint64_t));
            if ((tags & ~named_bits) != 0) {
                return "a facet has a tag without a name";
            }
        }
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
    std::size_t corner_offset = 0;
    for (std::size_t facet = 0; facet < data.facet_count; ++facet) {
        const uint32_t corner_count = data.facet_vertex_counts[facet];
        if (corner_count < 3) {
            return "facet with fewer than 3 corners";
        }
        if (corner_count > (data.corner_count - corner_offset)) {
            return "facet corner sum does not match corner count";
        }
        for (uint32_t local = 0; local < corner_count; ++local) {
            if (data.facet_vertex_indices[corner_offset + local] >= data.vertex_count) {
                return "corner vertex index out of range";
            }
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
    }
    const Element_counts counts{.vertex = data.vertex_count, .facet = data.facet_count, .corner = data.corner_count, .edge = data.edge_count};
    std::set<std::pair<std::string_view, std::string_view>> names;
    for (const Geometry_attribute_record& record : data.attributes) {
        if (!is_known(record)) {
            continue;
        }
        const std::string problem = names.emplace(record.element, record.name).second
            ? find_attribute_problem(mesh_attributes, record, counts)
            : std::string{"is there twice"};
        if (!problem.empty()) {
            return fmt::format("{} attribute '{}' {}", record.element, record.name, problem);
        }
    }
    return find_facet_tag_problem(data);
}

// Which elements of a geometry have a length or an area: build_edges() needs two different vertices at the ends of an edge.
class Usable_elements
{
public:
    explicit Usable_elements(const Geometry_flat_data& data)
        : corners(data.corner_count, uint8_t{0})
        , facets (data.facet_count,  uint8_t{0})
        , edges  (data.edge_count,   uint8_t{0})
    {
        std::vector<std::size_t> kept; // corners of one facet that differ from the one before them, also over the end
        std::size_t              corner_offset = 0;
        for (std::size_t facet = 0; facet < data.facet_count; ++facet) {
            kept.clear();
            const std::size_t corner_end = corner_offset + data.facet_vertex_counts[facet];
            for (std::size_t corner = corner_offset; corner < corner_end; ++corner) {
                if (kept.empty() || (data.facet_vertex_indices[corner] != data.facet_vertex_indices[kept.back()])) {
                    kept.push_back(corner);
                }
            }
            while ((kept.size() > 1) && (data.facet_vertex_indices[kept.back()] == data.facet_vertex_indices[kept.front()])) {
                kept.pop_back();
            }
            corner_offset = corner_end;
            if (kept.size() < 3) {
                continue;
            }
            facets[facet] = 1;
            ++facet_count;
            corner_count += kept.size();
            for (const std::size_t corner : kept) {
                corners[corner] = 1;
            }
        }
        for (std::size_t edge = 0; edge < data.edge_count; ++edge) {
            if (data.edge_vertex_indices[(edge * 2) + 0] != data.edge_vertex_indices[(edge * 2) + 1]) {
                edges[edge] = 1;
                ++edge_count;
            }
        }
    }

    std::vector<uint8_t> corners;
    std::vector<uint8_t> facets;
    std::vector<uint8_t> edges;
    std::size_t          corner_count{0};
    std::size_t          facet_count {0};
    std::size_t          edge_count  {0};
};

// Keeps the items of `values`, each `item_size` long, that `usable` has.
template <typename T>
void keep_usable(std::vector<T>& values, const std::vector<uint8_t>& usable, const std::size_t item_size)
{
    std::size_t end = 0;
    for (std::size_t item = 0; item < usable.size(); ++item) {
        if (usable[item] == 0) {
            continue;
        }
        for (std::size_t i = 0; i < item_size; ++i) {
            values[end++] = values[(item * item_size) + i];
        }
    }
    values.resize(end);
}

// The data without the elements that are not usable, and without the attributes this program does not know.
[[nodiscard]] auto make_usable_data(const Geometry_flat_data& data, const Usable_elements& usable) -> Geometry_flat_data
{
    Geometry_flat_data out;
    out.vertex_count         = data.vertex_count;
    out.facet_count          = usable.facet_count;
    out.corner_count         = usable.corner_count;
    out.edge_count           = usable.edge_count;
    out.positions            = data.positions;
    out.facet_tag_names      = data.facet_tag_names;
    out.facet_vertex_indices = data.facet_vertex_indices;
    out.edge_vertex_indices  = data.edge_vertex_indices;
    keep_usable(out.facet_vertex_indices, usable.corners, 1);
    keep_usable(out.edge_vertex_indices,  usable.edges,   2);
    std::size_t corner = 0;
    for (std::size_t facet = 0; facet < data.facet_count; ++facet) {
        uint32_t corner_count = 0;
        for (const std::size_t corner_end = corner + data.facet_vertex_counts[facet]; corner < corner_end; ++corner) {
            corner_count += usable.corners[corner];
        }
        if (usable.facets[facet] != 0) {
            out.facet_vertex_counts.push_back(corner_count);
        }
    }
    for (const Geometry_attribute_record& record : data.attributes) {
        if (!is_known(record)) {
            continue;
        }
        Geometry_attribute_record& kept      = out.attributes.emplace_back(record);
        const std::size_t          item_size = record.dimension * record.element_size;
        if (record.element == "facet") {
            keep_usable(kept.bytes, usable.facets, item_size);
            kept.item_count = usable.facet_count;
        } else if (record.element == "corner") {
            keep_usable(kept.bytes, usable.corners, item_size);
            kept.item_count = usable.corner_count;
        } else if (record.element == "edge") {
            keep_usable(kept.bytes, usable.edges, item_size);
            kept.item_count = usable.edge_count;
        }
    }
    return out;
}

void warn_of_unknown_attributes(const Geometry_flat_data& data)
{
    for (const Geometry_attribute_record& record : data.attributes) {
        if (!is_known(record)) {
            log_geometry->warn(
                "geometry_from_flat_data: skipping {} attribute '{}' (unknown element or element type '{}')", record.element, record.name, record.element_type
            );
        }
    }
}

void restore_attributes(
    const std::string&        element,
    GEO::AttributesManager&   attributes_manager,
    const Geometry_flat_data& data
)
{
    for (const Geometry_attribute_record& record : data.attributes) {
        if ((record.element != element) || !is_known(record)) {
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
    GEO::geo_register_attribute_type<uint64_t>("uint64");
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
    if (geometry.has_facet_tags()) {
        const std::span<const std::string> names = geometry.get_facet_tag_names().get_names();
        data.facet_tag_names.assign(names.begin(), names.end());
    }
    return data;
}

namespace {

// data has no problem, and usable elements only
void make_geometry(const Geometry_flat_data& data, Geometry& geometry)
{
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
    connect_facets(mesh);

    geometry.get_facet_tag_names().clear();
    for (const std::string& name : data.facet_tag_names) {
        static_cast<void>(geometry.get_facet_tag_names().add(name));
    }
    geometry.get_attributes().bind();
}

} // anonymous namespace

auto geometry_from_flat_data(const Geometry_flat_data& data, Geometry& geometry) -> bool
{
    const std::string problem = find_flat_data_problem(data, geometry.get_attributes());
    if (!problem.empty()) {
        log_geometry->warn("geometry_from_flat_data: {}", problem);
        return false;
    }
    const Usable_elements usable{data};
    if ((usable.facet_count == 0) && (data.facet_count > 0)) {
        log_geometry->warn("geometry_from_flat_data: no facet has 3 corners at different vertices");
        return false;
    }
    warn_of_unknown_attributes(data);
    if ((usable.corner_count == data.corner_count) && (usable.edge_count == data.edge_count)) {
        make_geometry(data, geometry);
        return true;
    }
    log_geometry->warn(
        "geometry_from_flat_data: {} of {} corners, {} of {} facets and {} of {} edges are left out: a corner at the vertex of the one before it, "
        "a facet that has fewer than 3 others, an edge with the same vertex at both ends",
        data.corner_count - usable.corner_count, data.corner_count,
        data.facet_count  - usable.facet_count,  data.facet_count,
        data.edge_count   - usable.edge_count,   data.edge_count
    );
    make_geometry(make_usable_data(data, usable), geometry);
    return true;
}

}
