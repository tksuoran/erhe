#include "transform/live_vertex_writer.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <optional>

namespace editor {

using erhe::geometry::Frame_carry;
using erhe::geometry::Geometry;
using erhe::primitive::Buffer_range;
using erhe::primitive::Edge_line_facet;

namespace {

constexpr std::size_t c_no_value = std::numeric_limits<std::size_t>::max();

void sort_unique(std::vector<GEO::index_t>& indices)
{
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
}

[[nodiscard]] auto make_edge_line_facet(const GEO::Mesh& mesh, const GEO::index_t edge, const GEO::index_t facet) -> Edge_line_facet
{
    const GEO::index_t a = mesh.edges.vertex(edge, 0);
    const GEO::index_t b = mesh.edges.vertex(edge, 1);
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const GEO::index_t from = mesh.facet_corners.vertex(corner);
        const GEO::index_t to   = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(facet, corner));
        if (((from == a) && (to == b)) || ((from == b) && (to == a))) {
            return Edge_line_facet{.facet = facet, .walks_a_to_b = (from == a)};
        }
    }
    return Edge_line_facet{};
}

} // anonymous namespace

auto Live_vertex_writer::make_streams(
    const erhe::dataformat::Vertex_format& vertex_format,
    const std::span<const Buffer_range>    ranges,
    const Written_values                   written_values
) -> std::vector<Stream_target>
{
    using erhe::dataformat::Format;
    using erhe::dataformat::Vertex_attribute;
    using erhe::dataformat::Vertex_attribute_usage;

    const bool                 has_positions = written_values == Written_values::positions_and_frames;
    std::vector<Stream_target> streams;
    for (std::size_t i = 0, end = std::min(ranges.size(), vertex_format.streams.size()); i < end; ++i) {
        Stream_target target{.range = ranges[i], .attributes = {}};
        const auto add = [&target](const Vertex_attribute& attribute, const Source source) {
            // Original builds store these as floats (Mesh_memory's content formats).
            const std::size_t component_count = (source == Source::tangent) ? 4 : 3;
            ERHE_VERIFY(attribute.format == ((component_count == 4) ? Format::format_32_vec4_float : Format::format_32_vec3_float));
            target.attributes.push_back(Attribute_target{.source = source, .offset = attribute.offset, .component_count = component_count});
        };
        for (const Vertex_attribute& attribute : vertex_format.streams[i].attributes) {
            if ((attribute.usage_type == Vertex_attribute_usage::position) && (attribute.usage_index == 0)) {
                if (has_positions) {
                    add(attribute, Source::position);
                }
            } else if ((attribute.usage_type == Vertex_attribute_usage::normal) && (attribute.usage_index == erhe::dataformat::normal_attribute)) {
                add(attribute, Source::normal);
            } else if ((attribute.usage_type == Vertex_attribute_usage::normal) && (attribute.usage_index == erhe::dataformat::normal_attribute_smooth)) {
                if (has_positions) {
                    add(attribute, Source::smooth_normal);
                }
            } else if ((attribute.usage_type == Vertex_attribute_usage::tangent) && (attribute.usage_index == 0)) {
                add(attribute, Source::tangent);
            }
        }
        if (!target.attributes.empty()) {
            streams.push_back(std::move(target));
        }
    }
    return streams;
}

void Live_vertex_writer::begin(
    erhe::scene_renderer::Mesh_memory&             mesh_memory,
    const Geometry&                                geometry,
    const erhe::primitive::Primitive_render_shape& render_shape,
    const Frame_carry&                             frames,
    const std::span<const GEO::index_t>            moved_vertices
)
{
    ERHE_PROFILE_FUNCTION();

    m_values.clear();
    m_centroid_facets.clear();
    m_edges.clear();
    for (const Frame_carry::Element& element : frames.get_corners()) {
        m_values.push_back(Corner_value{.corner = element.index});
    }
    find_vertices(mesh_memory, geometry, render_shape, Written_values::positions_and_frames);

    const erhe::primitive::Buffer_mesh& buffer_mesh = render_shape.get_renderable_mesh();
    // The centroid vertices follow the corner vertices, one per facet.
    if (buffer_mesh.polygon_centroid_indices.index_count > 0) {
        for (const Frame_carry::Element& element : frames.get_facets()) {
            m_centroid_facets.push_back(element.index);
        }
    }

    m_edge_range = buffer_mesh.edge_line_vertex_buffer_range;
    if (m_edge_range.count > 0) {
        find_edges(geometry, frames, moved_vertices);
    }
}

void Live_vertex_writer::begin(
    erhe::scene_renderer::Mesh_memory&             mesh_memory,
    const Geometry&                                geometry,
    const erhe::primitive::Primitive_render_shape& render_shape,
    const std::span<const GEO::index_t>            corners
)
{
    ERHE_PROFILE_FUNCTION();

    m_values.clear();
    m_centroid_facets.clear();
    m_edges.clear();
    m_edge_range = {};
    for (const GEO::index_t corner : corners) {
        m_values.push_back(Corner_value{.corner = corner});
    }
    find_vertices(mesh_memory, geometry, render_shape, Written_values::frames);
}

void Live_vertex_writer::find_vertices(
    erhe::scene_renderer::Mesh_memory&             mesh_memory,
    const Geometry&                                geometry,
    const erhe::primitive::Primitive_render_shape& render_shape,
    const Written_values                           written_values
)
{
    const GEO::Mesh&                         geo_mesh         = geometry.get_mesh();
    const erhe::primitive::Buffer_mesh&      buffer_mesh      = render_shape.get_renderable_mesh();
    const erhe::primitive::Element_mappings& element_mappings = render_shape.get_element_mappings();

    m_fill.vertices.clear();
    m_expanded.vertices.clear();
    m_fill.streams = make_streams(mesh_memory.get_vertex_input(buffer_mesh.vertex_input_key).vertex_format, buffer_mesh.vertex_buffer_ranges, written_values);
    std::erase_if(m_values, [&element_mappings](const Corner_value& value) {
        return value.corner >= element_mappings.mesh_corner_to_vertex_buffer_index.size();
    });
    std::vector<std::size_t> corner_to_value(geo_mesh.facet_corners.nb(), c_no_value);
    for (std::size_t i = 0, end = m_values.size(); i < end; ++i) {
        const GEO::index_t corner = m_values[i].corner;
        corner_to_value[corner] = i;
        m_fill.vertices.push_back(Vertex{.vertex = element_mappings.mesh_corner_to_vertex_buffer_index[corner], .value = i});
    }
    // The regions of one upload must not overlap: corners that share a GPU vertex write it once.
    std::sort(m_fill.vertices.begin(), m_fill.vertices.end(), [](const Vertex& lhs, const Vertex& rhs) { return lhs.vertex < rhs.vertex; });
    m_fill.vertices.erase(
        std::unique(m_fill.vertices.begin(), m_fill.vertices.end(), [](const Vertex& lhs, const Vertex& rhs) { return lhs.vertex == rhs.vertex; }),
        m_fill.vertices.end()
    );

    if (!buffer_mesh.expanded_vertex_buffer_ranges.empty()) {
        m_expanded.streams = make_streams(
            mesh_memory.get_vertex_input(buffer_mesh.expanded_vertex_input_key).vertex_format,
            buffer_mesh.expanded_vertex_buffer_ranges,
            written_values
        );
        // The triangle fans of Build_context::build_expanded_polygon_fill().
        std::size_t expanded_vertex = 0;
        for (const GEO::index_t facet : geo_mesh.facets) {
            const GEO::index_t first        = geo_mesh.facets.corners_begin(facet);
            const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
            for (GEO::index_t k = 2; k < corner_count; ++k) {
                for (const GEO::index_t corner : {first, first + k - 1, first + k}) {
                    if (corner_to_value[corner] != c_no_value) {
                        m_expanded.vertices.push_back(Vertex{.vertex = expanded_vertex, .value = corner_to_value[corner]});
                    }
                    ++expanded_vertex;
                }
            }
        }
        ERHE_VERIFY(expanded_vertex == buffer_mesh.expanded_vertex_buffer_ranges.front().count);
    }
}

void Live_vertex_writer::find_edges(const Geometry& geometry, const Frame_carry& frames, const std::span<const GEO::index_t> moved_vertices)
{
    const GEO::Mesh&          geo_mesh = geometry.get_mesh();
    std::vector<GEO::index_t> edges;
    for (const Frame_carry::Element& element : frames.get_facets()) {
        for (const GEO::index_t corner : geo_mesh.facets.corners(element.index)) {
            const GEO::index_t edge = geometry.get_corner_edge(corner);
            if (edge != GEO::NO_INDEX) {
                edges.push_back(edge);
            }
        }
    }
    for (const GEO::index_t vertex : moved_vertices) {
        const std::span<const GEO::index_t> vertex_edges = geometry.get_vertex_edges(vertex);
        edges.insert(edges.end(), vertex_edges.begin(), vertex_edges.end());
    }
    // An edge without a facet carries the smooth normals of its vertices.
    for (const Frame_carry::Element& element : frames.get_vertices()) {
        for (const GEO::index_t edge : geometry.get_vertex_edges(element.index)) {
            if (geometry.get_edge_facets(edge).empty()) {
                edges.push_back(edge);
            }
        }
    }
    sort_unique(edges);

    for (const GEO::index_t edge : edges) {
        Edge& entry = m_edges.emplace_back();
        entry.edge = edge;
        for (const GEO::index_t facet : geometry.get_edge_facets(edge)) {
            if (entry.facet_a.facet == GEO::NO_INDEX) {
                entry.facet_a = make_edge_line_facet(geo_mesh, edge, facet);
            } else if (facet != entry.facet_a.facet) {
                entry.facet_b = make_edge_line_facet(geo_mesh, edge, facet);
                break;
            }
        }
    }
}

void Live_vertex_writer::write(
    erhe::scene_renderer::Mesh_memory&             mesh_memory,
    const Geometry&                                geometry,
    const erhe::primitive::Primitive_render_shape& render_shape
)
{
    ERHE_PROFILE_FUNCTION();

    const GEO::Mesh&                       geo_mesh     = geometry.get_mesh();
    const erhe::geometry::Mesh_attributes& attributes   = geometry.get_attributes();
    const erhe::primitive::Normal_style    normal_style = render_shape.get_normal_style();
    for (Corner_value& value : m_values) {
        const GEO::index_t                     vertex = geo_mesh.facet_corners.vertex(value.corner);
        const erhe::geometry::Raw_corner_frame frame  = erhe::geometry::resolve_raw_corner_frame(
            geo_mesh, attributes, geometry.get_corner_facet(value.corner), value.corner, normal_style
        );
        value.position      = erhe::geometry::get_pointf(geo_mesh.vertices, vertex);
        value.normal        = frame.normal;
        value.tangent       = frame.tangent;
        value.smooth_normal = attributes.vertex_normal_smooth.try_get(vertex).value_or(GEO::vec3f{0.0f, 1.0f, 0.0f});
    }
    write_copy     (mesh_memory, m_fill);
    write_copy     (mesh_memory, m_expanded);
    write_centroids(mesh_memory, geometry);
    write_edges    (mesh_memory, geometry);
}

void Live_vertex_writer::write_copy(erhe::scene_renderer::Mesh_memory& mesh_memory, const Vertex_copy& copy)
{
    for (const Stream_target& stream : copy.streams) {
        for (const Vertex& vertex : copy.vertices) {
            ERHE_VERIFY(vertex.vertex < stream.range.count);
            const Corner_value& value         = m_values[vertex.value];
            const std::size_t   vertex_offset = stream.range.byte_offset + (vertex.vertex * stream.range.element_size);
            for (const Attribute_target& attribute : stream.attributes) {
                const float* const data =
                    (attribute.source == Source::position) ? value.position.data() :
                    (attribute.source == Source::normal)   ? value.normal.data()   :
                    (attribute.source == Source::tangent)  ? value.tangent.data()  :
                                                             value.smooth_normal.data();
                add_bytes(vertex_offset + attribute.offset, data, attribute.component_count);
            }
        }
        enqueue(mesh_memory, stream.range);
    }
}

// The rules of Build_context::build_centroid_position() and build_centroid_normal().
void Live_vertex_writer::write_centroids(erhe::scene_renderer::Mesh_memory& mesh_memory, const Geometry& geometry)
{
    if (m_centroid_facets.empty()) {
        return;
    }
    const GEO::Mesh&                       geo_mesh   = geometry.get_mesh();
    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (const Stream_target& stream : m_fill.streams) {
        for (const GEO::index_t facet : m_centroid_facets) {
            const std::size_t vertex = static_cast<std::size_t>(geo_mesh.facet_corners.nb()) + facet;
            ERHE_VERIFY(vertex < stream.range.count);
            const std::size_t vertex_offset = stream.range.byte_offset + (vertex * stream.range.element_size);
            for (const Attribute_target& attribute : stream.attributes) {
                if (attribute.source == Source::position) {
                    const std::optional<GEO::vec3f> centroid = attributes.facet_centroid.try_get(facet);
                    const GEO::vec3f                position = centroid.has_value() ? centroid.value() : erhe::geometry::mesh_facet_centerf(geo_mesh, facet);
                    add_bytes(vertex_offset + attribute.offset, position.data(), attribute.component_count);
                } else if (attribute.source == Source::normal) {
                    const GEO::vec3f normal = attributes.facet_normal.try_get(facet).value_or(GEO::vec3f{0.0f, 1.0f, 0.0f});
                    add_bytes(vertex_offset + attribute.offset, normal.data(), attribute.component_count);
                }
            }
        }
        enqueue(mesh_memory, stream.range);
    }
}

void Live_vertex_writer::write_edges(erhe::scene_renderer::Mesh_memory& mesh_memory, const Geometry& geometry)
{
    constexpr std::size_t float_count = 2 * erhe::primitive::edge_line_vertex_float_count;
    ERHE_VERIFY(m_edges.empty() || (m_edge_range.element_size == erhe::primitive::edge_line_vertex_byte_size));
    for (const Edge& edge : m_edges) {
        float endpoints[float_count];
        erhe::primitive::write_mesh_edge_line_endpoints(geometry.get_mesh(), geometry.get_attributes(), edge.edge, edge.facet_a, edge.facet_b, endpoints);
        add_bytes(m_edge_range.byte_offset + (static_cast<std::size_t>(edge.edge) * 2 * m_edge_range.element_size), endpoints, float_count);
    }
    enqueue(mesh_memory, m_edge_range);
}

void Live_vertex_writer::add_bytes(const std::size_t target_offset, const float* const data, const std::size_t float_count)
{
    const std::size_t byte_count    = float_count * sizeof(float);
    const std::size_t source_offset = m_bytes.size();
    m_bytes.resize(source_offset + byte_count);
    std::memcpy(m_bytes.data() + source_offset, data, byte_count);
    if (!m_regions.empty() && ((m_regions.back().target_offset + m_regions.back().byte_count) == target_offset)) {
        m_regions.back().byte_count += byte_count;
        return;
    }
    m_regions.push_back(erhe::graphics::Buffer_upload_region{.source_offset = source_offset, .target_offset = target_offset, .byte_count = byte_count});
}

void Live_vertex_writer::enqueue(erhe::scene_renderer::Mesh_memory& mesh_memory, const Buffer_range& range)
{
    if (!m_regions.empty()) {
        mesh_memory.enqueue_vertex_data_regions(range, m_regions, m_bytes);
    }
    m_regions.clear();
    m_bytes.clear();
}

} // namespace editor
