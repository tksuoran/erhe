// Timing and fingerprints of the render geometry and renderable mesh builds (doc/erhe/primitive.md "Build timing").
// DISABLED_: run with --gtest_also_run_disabled_tests --gtest_filter=BuildTiming*

#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/buffer_writer.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/primitive.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/conway/gyro.hpp"
#include "erhe_geometry/operation/conway/kis.hpp"
#include "erhe_geometry/operation/conway/truncate.hpp"
#include "erhe_geometry/operation/operation_timing.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/disc.hpp"
#include "erhe_geometry/shapes/regular_polyhedron.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::dataformat::Vertex_attribute_usage;
using erhe::dataformat::Vertex_format;
using erhe::dataformat::Vertex_stream;
using erhe::geometry::Geometry;

constexpr uint64_t c_structural_flags =
    Geometry::process_flag_connect |
    Geometry::process_flag_build_edges |
    Geometry::process_flag_compute_facet_centroids;
constexpr uint64_t c_subdivide_flags =
    c_structural_flags |
    Geometry::process_flag_compute_smooth_vertex_normals |
    Geometry::process_flag_generate_facet_texture_coordinates;
constexpr uint64_t c_render_flags = c_subdivide_flags | Geometry::process_flag_generate_tangents;

class Fingerprint
{
public:
    void add(const void* const data, const std::size_t byte_count)
    {
        const uint8_t* const bytes = static_cast<const uint8_t*>(data);
        for (std::size_t i = 0; i < byte_count; ++i) {
            m_hash = (m_hash ^ bytes[i]) * 1099511628211ull;
        }
        const uint64_t size = byte_count;
        for (std::size_t i = 0; i < 8; ++i) {
            m_hash = (m_hash ^ ((size >> (8 * i)) & 0xffu)) * 1099511628211ull;
        }
    }
    template <typename T> void add_value(const T& value) { add(&value, sizeof(T)); }
    template <typename T> void add_values(const std::vector<T>& values) { add(values.data(), values.size() * sizeof(T)); }

    [[nodiscard]] auto get() const -> uint64_t { return m_hash; }

private:
    uint64_t m_hash{1469598103934665603ull};
};

void add_attributes(Fingerprint& fingerprint, const GEO::AttributesManager& attributes)
{
    GEO::vector<std::string> names;
    attributes.list_attribute_names(names);
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        const GEO::AttributeStore* const store = attributes.find_attribute_store(name);
        fingerprint.add(name.data(), name.size());
        fingerprint.add(store->data(), static_cast<std::size_t>(store->size()) * store->dimension() * store->element_size());
    }
}

[[nodiscard]] auto get_fingerprint(const Geometry& geometry) -> uint64_t
{
    Fingerprint      fingerprint;
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (const GEO::index_t vertex : mesh.vertices) {
        fingerprint.add_value(erhe::geometry::get_pointf(mesh.vertices, vertex));
    }
    for (const GEO::index_t facet : mesh.facets) {
        fingerprint.add_value(mesh.facets.corners_begin(facet));
        fingerprint.add_value(mesh.facets.corners_end(facet));
    }
    for (const GEO::index_t corner : mesh.facet_corners) {
        fingerprint.add_value(mesh.facet_corners.vertex(corner));
        fingerprint.add_value(mesh.facet_corners.adjacent_facet(corner));
    }
    for (const GEO::index_t edge : mesh.edges) {
        fingerprint.add_value(mesh.edges.vertex(edge, 0));
        fingerprint.add_value(mesh.edges.vertex(edge, 1));
    }
    add_attributes(fingerprint, mesh.vertices     .attributes());
    add_attributes(fingerprint, mesh.facets       .attributes());
    add_attributes(fingerprint, mesh.facet_corners.attributes());
    add_attributes(fingerprint, mesh.edges        .attributes());
    if (geometry.has_connectivity()) {
        for (const GEO::index_t vertex : mesh.vertices) {
            const std::span<const GEO::index_t> corners = geometry.get_vertex_corners(vertex);
            fingerprint.add(corners.data(), corners.size_bytes());
        }
        for (const GEO::index_t corner : mesh.facet_corners) {
            fingerprint.add_value(geometry.get_corner_facet(corner));
        }
    }
    if (geometry.has_edge_connectivity()) {
        for (const GEO::index_t vertex : mesh.vertices) {
            const std::span<const GEO::index_t> edges = geometry.get_vertex_edges(vertex);
            fingerprint.add(edges.data(), edges.size_bytes());
        }
        for (const GEO::index_t edge : mesh.edges) {
            const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
            fingerprint.add(facets.data(), facets.size_bytes());
        }
        for (const GEO::index_t corner : mesh.facet_corners) {
            fingerprint.add_value(geometry.get_corner_edge(corner));
        }
    }
    return fingerprint.get();
}

enum class Content : unsigned int { plain, skinned, wind };

// The formats of erhe::scene_renderer::Mesh_memory, which this library cannot link.
class Editor_formats
{
public:
    explicit Editor_formats(const Content content)
        : base     {make_base(content, false)}
        , expanded {make_expanded(content)}
        , optimized{make_base(content, true)}
        , edge_line{
            Vertex_stream{0, {
                {Format::format_32_vec4_float, Vertex_attribute_usage::position, 0},
                {Format::format_32_vec4_float, Vertex_attribute_usage::normal,   erhe::dataformat::normal_attribute_smooth}
            }}
        }
        , edge_line_joints{
            Vertex_stream{0, {
                {Format::format_32_vec4_uint,  Vertex_attribute_usage::joint_indices, 0},
                {Format::format_32_vec4_float, Vertex_attribute_usage::joint_weights, 0}
            }}
        }
        , edge_line_wind{
            Vertex_stream{0, {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_leaf}
            }}
        }
    {
    }

    Vertex_format base;
    Vertex_format expanded;
    Vertex_format optimized;
    Vertex_format edge_line;
    Vertex_format edge_line_joints;
    Vertex_format edge_line_wind;

private:
    [[nodiscard]] static auto make_base(const Content content, const bool optimized_encoding) -> Vertex_format
    {
        const Format position_format = optimized_encoding ? Format::format_16_vec3_snorm : Format::format_32_vec3_float;
        const Format tangent_format  = optimized_encoding ? Format::format_16_vec4_sint  : Format::format_32_vec4_float;
        const Format texcoord_format = optimized_encoding ? Format::format_16_vec2_unorm : Format::format_32_vec2_float;
        const Format color_format    = optimized_encoding ? Format::format_8_vec4_unorm  : Format::format_32_vec4_float;
        std::vector<Vertex_stream> streams;
        if (content == Content::skinned) {
            streams.push_back(
                Vertex_stream{0, {
                    {position_format,             Vertex_attribute_usage::position,      0},
                    {Format::format_8_vec4_uint,  Vertex_attribute_usage::joint_indices, 0},
                    {Format::format_8_vec4_unorm, Vertex_attribute_usage::joint_weights, 0}
                }}
            );
        } else {
            streams.push_back(Vertex_stream{0, {{position_format, Vertex_attribute_usage::position, 0}}});
        }
        if (optimized_encoding) {
            streams.push_back(
                Vertex_stream{1, {
                    {tangent_format,  Vertex_attribute_usage::tangent,   0},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 0},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 1},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 2},
                    {color_format,    Vertex_attribute_usage::color,     0}
                }}
            );
            streams.push_back(
                Vertex_stream{2, {{Format::format_8_vec2_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_aniso_control}}}
            );
        } else {
            streams.push_back(
                Vertex_stream{1, {
                    {Format::format_32_vec3_float, Vertex_attribute_usage::normal, erhe::dataformat::normal_attribute},
                    {tangent_format,  Vertex_attribute_usage::tangent,   0},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 0},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 1},
                    {texcoord_format, Vertex_attribute_usage::tex_coord, 2},
                    {color_format,    Vertex_attribute_usage::color,     0}
                }}
            );
            streams.push_back(
                Vertex_stream{2, {
                    {Format::format_32_vec3_float, Vertex_attribute_usage::normal, erhe::dataformat::normal_attribute_smooth},
                    {Format::format_8_vec2_unorm,  Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_aniso_control},
                    {Format::format_16_vec2_uint,  Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_valency_edge_count},
                    {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_id}
                }}
            );
        }
        if (content == Content::wind) {
            streams.push_back(
                Vertex_stream{3, {
                    {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin},
                    {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis},
                    {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_leaf}
                }}
            );
        }
        Vertex_format format;
        format.streams = std::move(streams);
        return format;
    }

    [[nodiscard]] static auto make_expanded(const Content content) -> Vertex_format
    {
        Vertex_format format = make_base(content, false);
        format.streams.push_back(
            Vertex_stream{format.streams.size(), {{Format::format_32_scalar_uint, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wireframe}}}
        );
        return format;
    }
};

// Keeps the bytes of each allocation, numbered by pool_id; every range starts at 0, so the streams are in lockstep.
class Recording_sink
    : public erhe::primitive::Vertex_buffer_sink
    , public erhe::primitive::Index_buffer_sink
{
public:
    auto allocate_vertex_buffer_range(const Vertex_stream& vertex_stream, const std::size_t vertex_count) -> erhe::primitive::Buffer_sink_allocation override
    {
        return allocate(vertex_count, vertex_stream.stride);
    }
    auto allocate_index_buffer_range(const Format index_format, const std::size_t index_count) -> erhe::primitive::Buffer_sink_allocation override
    {
        return allocate(index_count, erhe::dataformat::get_format_size_bytes(index_format));
    }
    void enqueue_vertex_data(const erhe::primitive::Buffer_range& range, std::vector<uint8_t>&& data) override { allocations.at(range.pool_id) = std::move(data); }
    void enqueue_index_data (const erhe::primitive::Buffer_range& range, std::vector<uint8_t>&& data) override { allocations.at(range.pool_id) = std::move(data); }
    void vertex_writer_ready(erhe::primitive::Vertex_buffer_writer& writer) override { allocations.at(writer.buffer_range.pool_id) = std::move(writer.vertex_data); }
    void index_writer_ready (erhe::primitive::Index_buffer_writer&  writer) override { allocations.at(writer.buffer_range.pool_id) = std::move(writer.index_data); }

    std::vector<std::vector<uint8_t>> allocations;

private:
    [[nodiscard]] auto allocate(const std::size_t count, const std::size_t element_size) -> erhe::primitive::Buffer_sink_allocation
    {
        erhe::primitive::Buffer_sink_allocation result;
        result.range.count        = count;
        result.range.element_size = element_size;
        result.range.byte_offset  = 0;
        result.range.buffer_id    = 0;
        // Stream sets must agree on buffer_id only; pool_id names the allocation.
        result.range.pool_id      = static_cast<decltype(result.range.pool_id)>(allocations.size());
        allocations.emplace_back();
        return result;
    }
};

enum class Mesh_role : unsigned int { product, preview };

// Builds what geometry_output_node.cpp (product) and Geometry_graph_node::build_preview_primitive() (preview) build.
[[nodiscard]] auto build_mesh(
    const std::shared_ptr<Geometry>&    geometry,
    const Content                       content,
    const Mesh_role                     role,
    const erhe::primitive::Normal_style normal_style,
    uint64_t* const                     out_fingerprint
) -> double
{
    const Editor_formats                    formats{content};
    Recording_sink                          sink;
    const bool                              is_product = (role == Mesh_role::product);
    const erhe::primitive::Build_info build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = is_product,
            .corner_points           = is_product,
            .centroid_points         = is_product
        },
        .buffer_info = {
            .index_type                 = Format::format_32_scalar_uint,
            .vertex_format              = formats.base,
            .vertex_buffer_sink         = sink,
            .index_buffer_sink          = sink,
            .edge_line_vertex_stream    = &formats.edge_line.streams.front(),
            .edge_line_joint_stream     = &formats.edge_line_joints.streams.front(),
            .edge_line_wind_stream      = (content == Content::wind) ? &formats.edge_line_wind.streams.front() : nullptr,
            .expanded_vertex_format     = &formats.expanded,
            .optimize_meshes            = is_product,
            .optimized_vertex_format    = &formats.optimized,
            .optimized_vertex_input_key = 1
        }
    };

    erhe::primitive::Primitive primitive{geometry};
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    EXPECT_TRUE(primitive.make_renderable_mesh(build_info, normal_style));
    const double milliseconds = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - start_time}.count();

    if (out_fingerprint != nullptr) {
        Fingerprint fingerprint;
        for (const std::vector<uint8_t>& allocation : sink.allocations) {
            fingerprint.add_values(allocation);
        }
        const auto add_shape = [&fingerprint](const erhe::primitive::Primitive_render_shape& shape) {
            const erhe::primitive::Element_mappings& mappings = shape.get_element_mappings();
            fingerprint.add_values(mappings.triangle_to_mesh_facet);
            fingerprint.add_values(mappings.mesh_corner_to_vertex_buffer_index);
            fingerprint.add_values(mappings.mesh_vertex_to_vertex_buffer_index);
            const erhe::primitive::Buffer_mesh& mesh = shape.get_renderable_mesh();
            fingerprint.add_value(mesh.bounding_box);
            fingerprint.add_value(mesh.bounding_sphere);
            fingerprint.add_values(mesh.joint_bounding_boxes);
            fingerprint.add_value(mesh.wind_extent);
        };
        add_shape(*primitive.render_shape);
        EXPECT_EQ(static_cast<bool>(primitive.optimized_render_shape), is_product);
        if (primitive.optimized_render_shape) {
            add_shape(*primitive.optimized_render_shape);
        }
        fingerprint.add_value(get_fingerprint(*geometry)); // the build writes facet_id
        *out_fingerprint = fingerprint.get();
    }
    return milliseconds;
}

[[nodiscard]] auto make_sphere_levels(const int level_count) -> std::shared_ptr<Geometry>
{
    std::shared_ptr<Geometry> current = std::make_shared<Geometry>("sphere");
    erhe::geometry::shapes::make_sphere(current->get_mesh(), 1.0f, 24, 6);
    current->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    for (int level = 0; level < level_count; ++level) {
        std::shared_ptr<Geometry> next = std::make_shared<Geometry>("subdivided");
        erhe::geometry::operation::catmull_clark_subdivision(
            *current, *next, nullptr, nullptr, ((level + 1) < level_count) ? c_structural_flags : c_subdivide_flags, c_subdivide_flags
        );
        current = next;
    }
    return current;
}

[[nodiscard]] auto make_render_geometry(const Geometry& source) -> std::shared_ptr<Geometry>
{
    std::shared_ptr<Geometry> render_geometry = std::make_shared<Geometry>("render");
    GEO::mat4f identity;
    identity.load_identity();
    {
        erhe::geometry::operation::Scoped_phase_timer phase_timer{"copy"};
        render_geometry->copy_with_transform(source, identity);
    }
    erhe::geometry::operation::Scoped_phase_timer phase_timer{"process"};
    render_geometry->process({.flags = c_render_flags});
    return render_geometry;
}

// The smallest time of each phase over the rounds, in the order of first use.
class Phase_minimums
{
public:
    void add(const erhe::geometry::operation::Operation_timing& timing)
    {
        std::vector<std::string> seen;
        for (const std::pair<const char*, std::chrono::steady_clock::duration>& entry : timing.entries()) {
            const std::string name{entry.first};
            if (std::find(seen.begin(), seen.end(), name) != seen.end()) {
                continue;
            }
            seen.push_back(name);
            const double milliseconds = timing.get_milliseconds(name);
            const std::map<std::string, double>::iterator i = m_milliseconds.find(name);
            if (i == m_milliseconds.end()) {
                m_order.push_back(name);
                m_milliseconds[name] = milliseconds;
            } else {
                i->second = std::min(i->second, milliseconds);
            }
        }
    }

    void print() const
    {
        for (const std::string& name : m_order) {
            fmt::print("  {:<36} {:>8.1f} ms\n", name, m_milliseconds.at(name));
        }
    }

private:
    std::vector<std::string>      m_order;
    std::map<std::string, double> m_milliseconds;
};

constexpr int c_round_count = 5;

} // anonymous namespace

// The level 5 sphere of the geometry graph tests: copy and full process(), then the output's and a preview's mesh.
TEST(BuildTiming, DISABLED_GraphSphere)
{
    const std::shared_ptr<Geometry> source = make_sphere_levels(5);
    Phase_minimums  minimums;
    double          product_ms = 1.0e9;
    double          preview_ms = 1.0e9;
    for (int round = 0; round < c_round_count; ++round) {
        erhe::geometry::operation::Operation_timing        timing;
        erhe::geometry::operation::Operation_timing* const previous = erhe::geometry::operation::Operation_timing::install(&timing);
        const std::shared_ptr<Geometry> render_geometry = make_render_geometry(*source);
        product_ms = std::min(product_ms, build_mesh(render_geometry, Content::plain, Mesh_role::product, erhe::primitive::Normal_style::point_normals, nullptr));
        erhe::geometry::operation::Operation_timing::install(nullptr);
        preview_ms = std::min(preview_ms, build_mesh(render_geometry, Content::plain, Mesh_role::preview, erhe::primitive::Normal_style::point_normals, nullptr));
        erhe::geometry::operation::Operation_timing::install(previous);
        minimums.add(timing);
    }
    fmt::print("\n{} facets, smallest of {} rounds:\n", source->get_mesh().facets.nb(), c_round_count);
    minimums.print();
    fmt::print("  {:<36} {:>8.1f} ms\n  {:<36} {:>8.1f} ms\n", "product mesh", product_ms, "preview mesh", preview_ms);
}

namespace {

void set_vertex_attributes(Geometry& geometry, const Content content)
{
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    std::mt19937                          random{17};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        if (content == Content::skinned) {
            attributes.vertex_joint_indices_0.set(vertex, GEO::vec4u{vertex % 5, vertex % 3, 1, 0});
            attributes.vertex_joint_weights_0.set(vertex, GEO::vec4f{unit(random), unit(random), unit(random), 0.0f});
        }
        if (content == Content::wind) {
            attributes.vertex_wind_branch_origin.set(vertex, GEO::vec4f{unit(random), unit(random), unit(random), unit(random)});
            attributes.vertex_wind_branch_axis  .set(vertex, GEO::vec4f{unit(random), unit(random), unit(random), unit(random)});
            attributes.vertex_wind_leaf         .set(vertex, GEO::vec4f{unit(random), 0.0f, unit(random), 0.0f});
        }
        if ((vertex % 3) == 0) {
            attributes.vertex_color_0.set(vertex, GEO::vec4f{unit(random), unit(random), unit(random), 1.0f});
        }
        if ((vertex % 4) == 0) {
            attributes.vertex_aniso_control.set(vertex, GEO::vec2f{unit(random), 0.0f});
        }
        attributes.vertex_texcoord_0.set(vertex, GEO::vec2f{unit(random), unit(random)});
    }
}

void set_smooth_normals(Geometry& geometry)
{
    geometry.process({.flags = Geometry::process_flag_compute_smooth_vertex_normals});
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        attributes.vertex_normal.set(vertex, attributes.vertex_normal_smooth.get(vertex));
    }
}

// Facets over few vertices in random directions: edges with one, two and many facets, walked both ways.
[[nodiscard]] auto make_random_facets(const unsigned int seed, const GEO::index_t vertex_count, const GEO::index_t facet_count) -> std::shared_ptr<Geometry>
{
    std::shared_ptr<Geometry> geometry = std::make_shared<Geometry>("random");
    GEO::Mesh&                mesh     = geometry->get_mesh();
    std::mt19937                          random{seed};
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    mesh.vertices.create_vertices(vertex_count);
    for (const GEO::index_t vertex : mesh.vertices) {
        erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{unit(random), unit(random), unit(random)});
    }
    std::vector<GEO::index_t> pool(vertex_count);
    for (GEO::index_t i = 0; i < vertex_count; ++i) {
        pool[i] = i;
    }
    for (GEO::index_t i = 0; i < facet_count; ++i) {
        const GEO::index_t corner_count = 3 + (random() % 4);
        for (GEO::index_t j = 0; j < corner_count; ++j) {
            std::swap(pool[j], pool[j + (random() % (vertex_count - j))]);
        }
        const GEO::index_t facet = mesh.facets.create_polygon(corner_count);
        for (GEO::index_t j = 0; j < corner_count; ++j) {
            mesh.facets.set_vertex(facet, j, pool[j]);
        }
    }
    return geometry;
}

} // anonymous namespace

// Prints one hash per mesh of every attribute, table and buffer byte: run before and after a change that must not
// change results, and compare the output.
TEST(BuildTiming, DISABLED_Fingerprints)
{
    using erhe::primitive::Normal_style;
    const auto report = [](const std::string& name, const Geometry& source, const Content content, const Normal_style normal_style) {
        const std::shared_ptr<Geometry> render_geometry = make_render_geometry(source);
        const uint64_t geometry_hash = get_fingerprint(*render_geometry);
        uint64_t       product_hash  = 0;
        uint64_t       preview_hash  = 0;
        static_cast<void>(build_mesh(render_geometry, content, Mesh_role::product, normal_style, &product_hash));
        static_cast<void>(build_mesh(render_geometry, content, Mesh_role::preview, normal_style, &preview_hash));
        fmt::print("FP {:<34} source={:016x} render={:016x} product={:016x} preview={:016x}\n", name, get_fingerprint(source), geometry_hash, product_hash, preview_hash);
    };
    const auto subdivide = [](const Geometry& source, const std::set<GEO::index_t>* const selected, const uint64_t flags) -> std::shared_ptr<Geometry> {
        std::shared_ptr<Geometry> result = std::make_shared<Geometry>("subdivided");
        erhe::geometry::operation::catmull_clark_subdivision(source, *result, selected, nullptr, flags, flags);
        return result;
    };

    std::vector<std::pair<std::string, std::shared_ptr<Geometry>>> shapes;
    const auto add_shape = [&shapes](const std::string& name) -> GEO::Mesh& {
        shapes.emplace_back(name, std::make_shared<Geometry>(name));
        return shapes.back().second->get_mesh();
    };
    erhe::geometry::shapes::make_cube        (add_shape("cube"), 1.0f);
    erhe::geometry::shapes::make_dodecahedron(add_shape("dodecahedron"), 1.0f);
    erhe::geometry::shapes::make_sphere      (add_shape("sphere"), 1.0f, 24, 6);
    erhe::geometry::shapes::make_torus       (add_shape("torus"), 1.0f, 0.3f, 20, 11);
    erhe::geometry::shapes::make_disc        (add_shape("disc"), 1.0f, 0.4f, 13, 4);
    erhe::geometry::shapes::make_box         (add_shape("box"), GEO::vec3f{1.0f, 2.0f, 3.0f}, GEO::vec3i{3, 4, 5}, 1.0f);
    for (unsigned int seed = 1; seed <= 6; ++seed) {
        shapes.emplace_back(fmt::format("random_{}", seed), make_random_facets(seed, 12 + (10 * seed), 60 * seed));
    }

    for (const std::pair<std::string, std::shared_ptr<Geometry>>& entry : shapes) {
        const std::string& name  = entry.first;
        Geometry&          shape = *entry.second;
        shape.process({.flags = c_subdivide_flags});
        report(name, shape, Content::plain, Normal_style::point_normals);
        report(name + " again", *make_render_geometry(shape), Content::plain, Normal_style::polygon_normals);

        const std::shared_ptr<Geometry> level_1 = subdivide(shape, nullptr, c_structural_flags);
        const std::shared_ptr<Geometry> level_2 = subdivide(*level_1, nullptr, c_subdivide_flags);
        report(name + " cc2", *level_2, Content::plain, Normal_style::point_normals);

        // Half of the facets, and creases.
        std::set<GEO::index_t> selected;
        for (const GEO::index_t facet : shape.get_mesh().facets) {
            if ((facet % 3) != 1) {
                selected.insert(facet);
            }
        }
        report(name + " cc selected", *subdivide(shape, &selected, c_subdivide_flags), Content::plain, Normal_style::corner_normals);
        for (const GEO::index_t edge : shape.get_mesh().edges) {
            if ((edge % 5) == 0) {
                shape.get_attributes().edge_sharpness.set(edge, 0.5f * static_cast<float>(edge % 7));
            }
        }
        const std::shared_ptr<Geometry> creased = subdivide(*subdivide(shape, nullptr, c_structural_flags), nullptr, c_subdivide_flags);
        report(name + " cc2 creased", *creased, Content::plain, Normal_style::corner_normals);

        for (const Content content : {Content::plain, Content::skinned, Content::wind}) {
            Geometry with_attributes{"attributes"};
            GEO::mat4f identity;
            identity.load_identity();
            with_attributes.copy_with_transform(shape, identity);
            set_vertex_attributes(with_attributes, content);
            set_smooth_normals(with_attributes);
            const std::shared_ptr<Geometry> level = subdivide(with_attributes, nullptr, c_subdivide_flags);
            report(fmt::format("{} attributes {}", name, static_cast<unsigned int>(content)), with_attributes, content, Normal_style::point_normals);
            report(fmt::format("{} attributes cc {}", name, static_cast<unsigned int>(content)), *level, content, Normal_style::corner_normals);
        }

        if (name.starts_with("random")) {
            continue; // the Conway operators need a manifold
        }
        Geometry conway{"conway"};
        erhe::geometry::operation::truncate(shape, conway);
        report(name + " truncate", conway, Content::plain, Normal_style::point_normals);
        Geometry conway_2{"conway_2"};
        erhe::geometry::operation::gyro(shape, conway_2);
        report(name + " gyro", conway_2, Content::plain, Normal_style::point_normals);
        Geometry conway_3{"conway_3"};
        erhe::geometry::operation::kis(shape, conway_3, 0.1f);
        report(name + " kis", conway_3, Content::plain, Normal_style::point_normals);
        Geometry mirrored{"mirrored"};
        GEO::mat4f transform;
        transform.load_identity();
        transform(0, 0) = -1.5f;
        transform(1, 3) = 0.25f;
        mirrored.copy_with_transform(shape, transform);
        report(name + " mirrored", mirrored, Content::plain, Normal_style::point_normals);
    }
    report("sphere level 3", *make_sphere_levels(3), Content::plain, Normal_style::point_normals);
}
