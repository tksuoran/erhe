#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/operation_timing.hpp"
#include "erhe_geometry/facet_tag_locator.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/basic/logger.h>
#include <geogram/basic/process.h>
#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_intersection.h>
#include <geogram/mesh/mesh_surface_intersection.h>

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

namespace {

// Geogram on the calling thread alone while this lives. The count is process-wide: geogram_lock() is held.
class Single_thread_scope
{
public:
    Single_thread_scope() : m_max_threads{GEO::Process::max_threads()} { set_max_threads(1); }
    ~Single_thread_scope() noexcept { set_max_threads(m_max_threads); }
    Single_thread_scope(const Single_thread_scope&)            = delete;
    Single_thread_scope& operator=(const Single_thread_scope&) = delete;

private:
    // Geogram logs each change.
    static void set_max_threads(const GEO::index_t count)
    {
        GEO::Logger* const logger   = GEO::Logger::instance();
        const bool         is_quiet = logger->is_quiet();
        logger->set_quiet(true);
        GEO::Process::set_max_threads(count);
        logger->set_quiet(is_quiet);
    }

    const GEO::index_t m_max_threads;
};

constexpr const char* c_operand_bit_attribute = "operand_bit"; // geogram's

// Vertices by position, each facet from its least vertex, facets by their vertices.
void order_mesh_elements(GEO::Mesh& mesh)
{
    const auto get_key = [&mesh](const GEO::index_t vertex) -> std::array<float, 3> {
        const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
        return {p.x, p.y, p.z};
    };
    GEO::vector<GEO::index_t> vertex_order(mesh.vertices.nb());
    std::iota(vertex_order.begin(), vertex_order.end(), GEO::index_t{0});
    std::ranges::sort(vertex_order, {}, get_key);
    mesh.vertices.permute_elements(vertex_order);

    std::vector<std::vector<GEO::index_t>> facets(mesh.facets.nb());
    for (const GEO::index_t facet : mesh.facets) {
        std::vector<GEO::index_t>& corners = facets[facet];
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            corners.push_back(mesh.facet_corners.vertex(corner));
        }
        std::ranges::rotate(corners, std::ranges::min_element(corners));
        for (std::size_t c = 0; c < corners.size(); ++c) {
            mesh.facets.set_vertex(facet, static_cast<GEO::index_t>(c), corners[c]);
        }
    }
    GEO::vector<GEO::index_t> facet_order(mesh.facets.nb());
    std::iota(facet_order.begin(), facet_order.end(), GEO::index_t{0});
    std::ranges::sort(facet_order, {}, [&facets](const GEO::index_t facet) -> const std::vector<GEO::index_t>& { return facets[facet]; });
    mesh.facets.permute_elements(facet_order);
}

void append_boolean_operand(const GEO::Mesh& operand, const GEO::index_t operand_bit, const Facet_tag_remap& remap, GEO::Mesh& io_mesh)
{
    const GEO::index_t first_vertex = io_mesh.vertices.create_vertices(operand.vertices.nb());
    for (const GEO::index_t vertex : operand.vertices) {
        io_mesh.vertices.point(first_vertex + vertex) = operand.vertices.point(vertex);
    }
    const GEO::index_t first_facet = io_mesh.facets.nb();
    for (const GEO::index_t facet : operand.facets) {
        const GEO::index_t corner_count = operand.facets.nb_vertices(facet);
        const GEO::index_t new_facet    = io_mesh.facets.create_polygon(corner_count);
        for (GEO::index_t corner = 0; corner < corner_count; ++corner) {
            io_mesh.facets.set_vertex(new_facet, corner, first_vertex + operand.facets.vertex(facet, corner));
        }
    }
    GEO::Attribute<GEO::index_t>    operand_bits{io_mesh.facets.attributes(), c_operand_bit_attribute};
    const std::span<uint64_t>       tags         = edit_facet_tags(io_mesh);
    const std::span<const uint64_t> operand_tags = get_facet_tags(operand);
    for (const GEO::index_t facet : operand.facets) {
        operand_bits[first_facet + facet] = operand_bit;
        tags        [first_facet + facet] = operand_tags.empty() ? 0 : remap.apply(operand_tags[facet]);
    }
}

// GEO::mesh_boolean_operation() for operands with tags: the same calls, as its last one drops the attributes of flat groups.
void run_tagged_boolean(const GEO::Mesh& lhs, const GEO::Mesh& rhs, const std::string& operation, Facet_tag_names& out_names, GEO::Mesh& out_mesh, const Facet_tag_names& lhs_names, const Facet_tag_names& rhs_names)
{
    constexpr GEO::index_t lhs_bit  = 1;
    constexpr GEO::index_t rhs_bit  = 2;
    const Facet_tag_remap  lhs_tags = out_names.merge(lhs_names, ~uint64_t{0});
    const Facet_tag_remap  rhs_tags = out_names.merge(rhs_names, get_used_facet_tags(get_facet_tags(rhs)));
    const uint64_t         seam     = (operation == "A+B") ? uint64_t{0} : out_names.add(c_tag_seam);

    out_mesh.clear();
    out_mesh.vertices.set_dimension(3);
    append_boolean_operand(lhs, lhs_bit, lhs_tags, out_mesh);
    append_boolean_operand(rhs, rhs_bit, rhs_tags, out_mesh);
    GEO::MeshSurfaceIntersection intersection{out_mesh};
    intersection.set_radial_sort(true);
    intersection.set_verbose(false);
    intersection.intersect();
    intersection.classify(operation);

    // Of a facet that is in both operands geogram keeps either one.
    std::optional<Facet_tag_locator> lhs_locator;
    std::optional<Facet_tag_locator> rhs_locator;
    {
        const GEO::Attribute<GEO::index_t> operand_bits{out_mesh.facets.attributes(), c_operand_bit_attribute};
        const std::span<uint64_t>          tags = edit_facet_tags(out_mesh);
        for (const GEO::index_t facet : out_mesh.facets) {
            if (operand_bits[facet] == rhs_bit) {
                tags[facet] |= seam;
            } else if (operand_bits[facet] == (lhs_bit | rhs_bit)) {
                if (!lhs_locator.has_value()) {
                    lhs_locator.emplace(lhs);
                    rhs_locator.emplace(rhs);
                }
                const GEO::vec3 middle = get_facet_middle(out_mesh, facet);
                tags[facet] = lhs_tags.apply(lhs_locator->find(middle)) | rhs_tags.apply(rhs_locator->find(middle));
            }
        }
    }
    Coplanar_tag_carry carry;
    carry.capture(out_mesh);
    intersection.simplify_coplanar_facets();
    carry.restore(out_mesh);
}

} // anonymous namespace

void Geometry_operation::run_mesh_boolean_operation(const char* operation, const Boolean_mode mode)
{
    ERHE_VERIFY(rhs_mesh != nullptr);
    check_geogram_input(source_mesh, "the first mesh");
    check_geogram_input(*rhs_mesh,   "the second mesh");
    // Geogram drops such a triangle, and its tessellation of a larger facet reads outside of its arrays
    check_no_repeated_vertices(source_mesh, 4, "the first mesh");
    check_no_repeated_vertices(*rhs_mesh,   4, "the second mesh");

    // Geogram algorithm (mesh_boolean_operation) - see geogram_lock().
    const std::lock_guard<std::recursive_mutex> geogram_guard{geogram_lock()};

    GEO::Mesh lhs_double;
    lhs_double.copy(source_mesh, true);
    lhs_double.vertices.set_double_precision();
    GEO::Mesh rhs_double;
    rhs_double.copy(*rhs_mesh, true);
    rhs_double.vertices.set_double_precision();

    destination.get_attributes().unbind();
    destination_mesh.vertices.set_double_precision();
    std::optional<Single_thread_scope> single_thread_scope;
    if (mode == Boolean_mode::repeatable) {
        single_thread_scope.emplace(); // geogram's workers number and triangulate the mesh differently each run
    }
    if (source.has_facet_tags() || rhs->has_facet_tags()) {
        run_tagged_boolean(lhs_double, rhs_double, operation, destination.get_facet_tag_names(), destination_mesh, source.get_facet_tag_names(), rhs->get_facet_tag_names());
    } else {
        GEO::mesh_boolean_operation(destination_mesh, lhs_double, rhs_double, operation, false);
    }
    destination_mesh.vertices.set_single_precision();
    if (mode == Boolean_mode::repeatable) {
        order_mesh_elements(destination_mesh);
    }
    destination.get_attributes().bind();
}

void Source_table::add(GEO::index_t dst_index, float weight, GEO::index_t src_index)
{
    const std::size_t i = static_cast<std::size_t>(dst_index);
    if (m_entries.size() <= i) {
        std::size_t new_size = (m_entries.empty()) ? 20 : m_entries.size();
        while (new_size <= i) {
            new_size += new_size / 2 + new_size / 4;
        }
        m_entries.resize(new_size);
    }
    m_entries[i].emplace_back(weight, src_index);
}

void Source_table::resize(std::size_t count)
{
    m_entries.resize(count);
}

auto Source_table::get(GEO::index_t dst_index) const -> const std::vector<std::pair<float, GEO::index_t>>&
{
    return m_entries[static_cast<std::size_t>(dst_index)];
}

auto Source_table::size() const -> std::size_t
{
    return m_entries.size();
}

auto Source_table::data() -> std::vector<std::vector<std::pair<float, GEO::index_t>>>&
{
    return m_entries;
}

auto Geometry_operation::get_size_to_include(std::size_t size, std::size_t i) -> size_t
{
    if (size == 0) {
        size = 20;
    }
    for (;;) {
        if (i < size) {
            return size;
        }
        size += size / 2 + size / 4;
    }
}

void Geometry_operation::make_dst_vertices_from_src_vertices()
{
    GEO::index_t src_vertex_count = source_mesh.vertices.nb();
    m_vertex_src_to_dst.reserve(src_vertex_count);

    for (GEO::index_t src_vertex = 0; src_vertex < src_vertex_count; ++src_vertex) {
        make_new_dst_vertex_from_src_vertex(src_vertex);
    }
}

void Geometry_operation::make_facet_centroids()
{
    GEO::index_t src_facet_count = source_mesh.facets.nb();
    m_src_facet_centroid_to_dst_vertex.reserve(src_facet_count);
    for (GEO::index_t src_facet : source_mesh.facets) {
        make_new_dst_vertex_from_src_facet_centroid(src_facet);
    }
}

void Geometry_operation::make_edge_midpoints(const std::initializer_list<float> relative_positions)
{
    geo_assert(relative_positions.size() != 0);
    GEO::MeshVertices& dst_vertices = destination_mesh.vertices;
    const GEO::index_t split_count  = static_cast<GEO::index_t>(relative_positions.size());
    ERHE_VERIFY(m_src_edge_to_dst_vertex.empty());
    const GEO::index_t new_dst_vertex_count = split_count * source_mesh.edges.nb();
    const GEO::index_t new_dst_vertex_start = dst_vertices.create_vertices(new_dst_vertex_count);
    const GEO::index_t new_dst_vertex_end   = new_dst_vertex_start + new_dst_vertex_count;
    GEO::index_t new_dst_vertex = new_dst_vertex_start;
    for (GEO::index_t src_edge : source_mesh.edges) {
        const std::span<const GEO::index_t>            src_edge_facets = source.get_edge_facets(src_edge);
        const GEO::index_t                          src_vertex_a    = source_mesh.edges.vertex(src_edge, 0);
        const GEO::index_t                          src_vertex_b    = source_mesh.edges.vertex(src_edge, 1);
        const std::pair<GEO::index_t, GEO::index_t> src_edge_key    = std::make_pair(src_vertex_a, src_vertex_b);
        ERHE_VERIFY(src_vertex_a < src_vertex_b);
        GEO::index_t split_slot = 0;
        for (auto t : relative_positions) {
            const float weight_a = t;
            const float weight_b = 1.0f - t;
            log_operation->trace(
                "creating edge midpoint: src edge {} slot {}: w0 = {}, v0 = {}, w1 = {} v1 = {}, new dst vertex = {}",
                src_edge, split_slot, weight_a, src_vertex_a, weight_b, src_vertex_b, new_dst_vertex
            );
            m_src_edge_to_dst_vertex[src_edge_key].push_back(new_dst_vertex);
            for (const GEO::index_t src_facet : src_edge_facets) {
                const GEO::index_t local_src_corner_a = source_mesh.facets.find_vertex(src_facet, src_vertex_a);
                const GEO::index_t local_src_corner_b = source_mesh.facets.find_vertex(src_facet, src_vertex_b);
                const GEO::index_t src_corner_a       = source_mesh.facets.corner(src_facet, local_src_corner_a);
                const GEO::index_t src_corner_b       = source_mesh.facets.corner(src_facet, local_src_corner_b);
                add_vertex_source       (new_dst_vertex, weight_a, src_vertex_a);
                add_vertex_source       (new_dst_vertex, weight_b, src_vertex_b);
                add_vertex_corner_source(new_dst_vertex, weight_a, src_corner_a);
                add_vertex_corner_source(new_dst_vertex, weight_b, src_corner_b);
            }
            ++new_dst_vertex;
            ++split_slot;
        }
    }
    ERHE_VERIFY(new_dst_vertex == new_dst_vertex_end);
}

void Geometry_operation::make_selected_edge_midpoints(const std::initializer_list<float> relative_positions)
{
    geo_assert(relative_positions.size() != 0);
    ERHE_VERIFY(m_src_edge_to_dst_vertex.empty());
    for (GEO::index_t src_edge : source_mesh.edges) {
        const std::span<const GEO::index_t> src_edge_facets = source.get_edge_facets(src_edge);
        bool any_selected = false;
        for (const GEO::index_t src_facet : src_edge_facets) {
            if (is_facet_selected(src_facet)) {
                any_selected = true;
                break;
            }
        }
        if (!any_selected) {
            continue; // Edge not touched by the selection: no midpoint.
        }
        const GEO::index_t                          src_vertex_a = source_mesh.edges.vertex(src_edge, 0);
        const GEO::index_t                          src_vertex_b = source_mesh.edges.vertex(src_edge, 1);
        const std::pair<GEO::index_t, GEO::index_t> src_edge_key = std::make_pair(src_vertex_a, src_vertex_b);
        ERHE_VERIFY(src_vertex_a < src_vertex_b);
        GEO::index_t split_slot = 0;
        for (const float t : relative_positions) {
            const float        weight_a       = t;
            const float        weight_b       = 1.0f - t;
            const GEO::index_t new_dst_vertex = destination_mesh.vertices.create_vertices(1);
            log_operation->trace(
                "creating selected edge midpoint: src edge {} slot {}: w0 = {}, v0 = {}, w1 = {} v1 = {}, new dst vertex = {}",
                src_edge, split_slot, weight_a, src_vertex_a, weight_b, src_vertex_b, new_dst_vertex
            );
            m_src_edge_to_dst_vertex[src_edge_key].push_back(new_dst_vertex);
            for (const GEO::index_t src_facet : src_edge_facets) {
                const GEO::index_t local_src_corner_a = source_mesh.facets.find_vertex(src_facet, src_vertex_a);
                const GEO::index_t local_src_corner_b = source_mesh.facets.find_vertex(src_facet, src_vertex_b);
                const GEO::index_t src_corner_a       = source_mesh.facets.corner(src_facet, local_src_corner_a);
                const GEO::index_t src_corner_b       = source_mesh.facets.corner(src_facet, local_src_corner_b);
                add_vertex_source       (new_dst_vertex, weight_a, src_vertex_a);
                add_vertex_source       (new_dst_vertex, weight_b, src_vertex_b);
                add_vertex_corner_source(new_dst_vertex, weight_a, src_corner_a);
                add_vertex_corner_source(new_dst_vertex, weight_b, src_corner_b);
            }
            ++split_slot;
        }
    }
}

auto Geometry_operation::get_src_edge_new_vertex(GEO::index_t src_vertex_a, GEO::index_t src_vertex_b, GEO::index_t vertex_split_position) const -> GEO::index_t
{
    const bool swapped = src_vertex_a > src_vertex_b;
    if (swapped) {
        std::swap(src_vertex_a, src_vertex_b);
    }

    const std::pair<GEO::index_t, GEO::index_t> src_edge_key = std::make_pair(src_vertex_a, src_vertex_b);
    const auto i = m_src_edge_to_dst_vertex.find(src_edge_key);
    if (i == m_src_edge_to_dst_vertex.end()) {
        return GEO::NO_VERTEX;
    }
    const std::vector<GEO::index_t>& dst_vertices = i->second;
    if (vertex_split_position >= dst_vertices.size()) {
        return GEO::NO_VERTEX;
    }
    return dst_vertices[!swapped ? dst_vertices.size() - vertex_split_position - 1 : vertex_split_position];
}

auto Geometry_operation::make_new_dst_vertex_from_src_vertex(const float vertex_weight, const GEO::index_t src_vertex) -> GEO::index_t
{
    const GEO::index_t new_dst_vertex = destination_mesh.vertices.create_vertices(1);
    map_dst_vertex_from_src_vertex(new_dst_vertex, vertex_weight, src_vertex);
    return new_dst_vertex;
}

void Geometry_operation::map_dst_vertex_from_src_vertex(const GEO::index_t dst_vertex, const float vertex_weight, const GEO::index_t src_vertex)
{
    add_vertex_source(dst_vertex, vertex_weight, src_vertex);
    const std::size_t i = static_cast<std::size_t>(src_vertex);
    const std::size_t old_size = m_vertex_src_to_dst.size();
    if (old_size <= i) {
        m_vertex_src_to_dst.resize(get_size_to_include(old_size, i));
    }
    m_vertex_src_to_dst[i] = dst_vertex;
}

auto Geometry_operation::make_new_dst_vertex_from_src_vertex(const GEO::index_t src_vertex) -> GEO::index_t
{
    const GEO::index_t new_dst_vertex = destination_mesh.vertices.create_vertices(1);

    add_vertex_source(new_dst_vertex, 1.0f, src_vertex);
    const std::size_t i = static_cast<std::size_t>(src_vertex);
    const std::size_t old_size = m_vertex_src_to_dst.size();
    if (old_size <= i) {
        m_vertex_src_to_dst.resize(get_size_to_include(old_size, i));
    }
    m_vertex_src_to_dst[i] = new_dst_vertex;
    return new_dst_vertex;
}

auto Geometry_operation::make_new_dst_vertex_from_src_facet_centroid(const GEO::index_t src_facet) -> GEO::index_t
{
    const GEO::index_t new_dst_vertex = destination_mesh.vertices.create_vertices(1);
    map_dst_vertex_from_src_facet_centroid(new_dst_vertex, src_facet);
    return new_dst_vertex;
}

void Geometry_operation::map_dst_vertex_from_src_facet_centroid(const GEO::index_t dst_vertex, const GEO::index_t src_facet)
{
    const std::size_t i = static_cast<size_t>(src_facet);
    const std::size_t old_size = m_src_facet_centroid_to_dst_vertex.size();
    if (old_size <= i) {
        m_src_facet_centroid_to_dst_vertex.resize(get_size_to_include(old_size, i));
    }
    m_src_facet_centroid_to_dst_vertex[i] = dst_vertex;
    add_facet_centroid(dst_vertex, 1.0f, src_facet);
}

void Geometry_operation::add_facet_centroid(const GEO::index_t dst_vertex, const float facet_weight, const GEO::index_t src_facet)
{
    log_operation->trace(
        "add_facet_centroid(dst_vertex = {}, facet_weight = {}, src_facet = {})",
        dst_vertex, facet_weight, src_facet
    );
    for (GEO::index_t src_corner : source_mesh.facets.corners(src_facet)) {
        const GEO::index_t src_vertex = source_mesh.facet_corners.vertex(src_corner);
        add_vertex_corner_source(dst_vertex, facet_weight, src_corner);
        add_vertex_source(dst_vertex, facet_weight, src_vertex);
    }
}

void Geometry_operation::add_vertex_ring(const GEO::index_t dst_vertex, const float vertex_weight, const GEO::index_t src_vertex)
{
    for (GEO::index_t src_corner : source.get_vertex_corners(src_vertex)) {
        const GEO::index_t src_facet       = source.get_corner_facet(src_corner);
        const GEO::index_t next_src_corner = source_mesh.facets.next_corner_around_facet(src_facet, src_corner);
        const GEO::index_t next_src_vertex = source_mesh.facet_corners.vertex(next_src_corner);
        add_vertex_source(dst_vertex, vertex_weight, next_src_vertex);
    }
}

auto Geometry_operation::make_new_dst_facet_from_src_facet(const GEO::index_t src_facet, const GEO::index_t corner_count) -> GEO::index_t
{
    const GEO::index_t new_dst_facet = destination_mesh.facets.create_polygon(corner_count);
    map_dst_facet_from_src_facet(new_dst_facet, src_facet);
    return new_dst_facet;
}

void Geometry_operation::map_dst_facet_from_src_facet(const GEO::index_t dst_facet, const GEO::index_t src_facet)
{
    add_facet_source(dst_facet, 1.0f, src_facet);
    const std::size_t i = static_cast<std::size_t>(src_facet);
    const std::size_t old_size = m_facet_src_to_dst.size();
    if (old_size <= i) {
        m_facet_src_to_dst.resize(get_size_to_include(old_size, i));
    }
    m_facet_src_to_dst[i] = dst_facet;
}

auto Geometry_operation::make_new_dst_corner_from_src_facet_centroid(
    const GEO::index_t dst_facet,
    const GEO::index_t dst_local_facet_corner,
    const GEO::index_t src_facet
) -> GEO::index_t
{
    geo_assert(m_src_facet_centroid_to_dst_vertex.size() >= source_mesh.facets.nb());
    const GEO::index_t dst_vertex = m_src_facet_centroid_to_dst_vertex[src_facet];
    destination_mesh.facets.set_vertex(dst_facet, dst_local_facet_corner, dst_vertex);
    const GEO::index_t new_dst_corner = destination_mesh.facets.corner(dst_facet, dst_local_facet_corner);
    distribute_corner_sources(new_dst_corner, 1.0f, dst_vertex);
    return new_dst_corner;
}

auto Geometry_operation::make_new_dst_corner_from_dst_vertex(
    const GEO::index_t dst_facet,
    const GEO::index_t dst_local_facet_corner,
    const GEO::index_t dst_vertex
) -> GEO::index_t
{
    destination_mesh.facets.set_vertex(dst_facet, dst_local_facet_corner, dst_vertex);
    const GEO::index_t dst_corner = destination_mesh.facets.corner(dst_facet, dst_local_facet_corner);
    distribute_corner_sources(dst_corner, 1.0f, dst_vertex);
    return dst_corner;
}

auto Geometry_operation::make_new_dst_corner_from_dst_vertex_linear(
    const GEO::index_t dst_facet,
    const GEO::index_t dst_local_facet_corner,
    const GEO::index_t dst_vertex,
    const GEO::index_t src_corner_a,
    const GEO::index_t src_corner_b
) -> GEO::index_t
{
    destination_mesh.facets.set_vertex(dst_facet, dst_local_facet_corner, dst_vertex);
    const GEO::index_t dst_corner = destination_mesh.facets.corner(dst_facet, dst_local_facet_corner);
    add_corner_source(dst_corner, 0.5f, src_corner_a);
    add_corner_source(dst_corner, 0.5f, src_corner_b);
    return dst_corner;
}

auto Geometry_operation::make_new_dst_corner_from_dst_vertex_facet_local(
    const GEO::index_t dst_facet,
    const GEO::index_t dst_local_facet_corner,
    const GEO::index_t dst_vertex,
    const GEO::index_t src_facet
) -> GEO::index_t
{
    destination_mesh.facets.set_vertex(dst_facet, dst_local_facet_corner, dst_vertex);
    const GEO::index_t dst_corner = destination_mesh.facets.corner(dst_facet, dst_local_facet_corner);
    const std::vector<std::pair<float, GEO::index_t>>& vertex_corner_sources = m_dst_vertex_corner_sources.get(dst_vertex);
    bool any_facet_local = false;
    for (const std::pair<float, GEO::index_t>& vertex_corner_source : vertex_corner_sources) {
        if (source.get_corner_facet(vertex_corner_source.second) == src_facet) {
            add_corner_source(dst_corner, vertex_corner_source.first, vertex_corner_source.second);
            any_facet_local = true;
        }
    }
    if (!any_facet_local) {
        distribute_corner_sources(dst_corner, 1.0f, dst_vertex);
    }
    return dst_corner;
}

auto Geometry_operation::make_new_dst_corner_from_src_corner(
    const GEO::index_t dst_facet,
    const GEO::index_t dst_local_facet_corner,
    const GEO::index_t src_corner
) -> GEO::index_t
{
    const GEO::index_t src_vertex = source_mesh.facet_corners.vertex(src_corner);
    const GEO::index_t dst_vertex = m_vertex_src_to_dst[src_vertex];
    destination_mesh.facets.set_vertex(dst_facet, dst_local_facet_corner, dst_vertex);
    const GEO::index_t new_dst_corner = destination_mesh.facets.corner(dst_facet, dst_local_facet_corner);
    add_corner_source(new_dst_corner, 1.0f, src_corner);
    return new_dst_corner;
}

void Geometry_operation::add_facet_corners(const GEO::index_t dst_facet, const GEO::index_t src_facet)
{
    const GEO::index_t local_facet_corner_count = source_mesh.facets.nb_vertices(src_facet);
    for (GEO::index_t local_facet_corner = 0; local_facet_corner < local_facet_corner_count; ++local_facet_corner) {
        const GEO::index_t src_corner = source_mesh.facets.corner(src_facet, local_facet_corner);
        const GEO::index_t src_vertex = source_mesh.facet_corners.vertex(src_corner);
        const GEO::index_t dst_vertex = m_vertex_src_to_dst[src_vertex];
        destination_mesh.facets.set_vertex(dst_facet, local_facet_corner, dst_vertex);
        const GEO::index_t new_dst_corner = destination_mesh.facets.corner(dst_facet, local_facet_corner);
        add_corner_source(new_dst_corner, 1.0f, src_corner);
    }
}

void Geometry_operation::add_vertex_source(const GEO::index_t dst_vertex, const float vertex_weight, const GEO::index_t src_vertex)
{
    m_dst_vertex_sources.add(dst_vertex, vertex_weight, src_vertex);
}

void Geometry_operation::add_vertex_corner_source(const GEO::index_t dst_vertex, const float corner_weight, const GEO::index_t src_corner)
{
    m_dst_vertex_corner_sources.add(dst_vertex, corner_weight, src_corner);
}

void Geometry_operation::add_corner_source(const GEO::index_t dst_corner, const float corner_weight, const GEO::index_t src_corner)
{
    m_dst_corner_sources.add(dst_corner, corner_weight, src_corner);
}

void Geometry_operation::distribute_corner_sources(const GEO::index_t dst_corner, const float vertex_weight, const GEO::index_t dst_vertex)
{
    const auto& vertex_corner_sources = m_dst_vertex_corner_sources.get(dst_vertex);
    for (const auto& vertex_corner_source : vertex_corner_sources) {
        const float        corner_weight = vertex_weight * vertex_corner_source.first;
        const GEO::index_t corner        = vertex_corner_source.second;
        add_corner_source(dst_corner, corner_weight, corner);
    }
}

void Geometry_operation::add_facet_source(const GEO::index_t dst_facet, const float facet_weight, const GEO::index_t src_facet)
{
    m_dst_facet_sources.add(dst_facet, facet_weight, src_facet);
}

void Geometry_operation::interpolate_mesh_attributes(const uint64_t regeneration_flags)
{
    m_dst_vertex_sources.resize(destination_mesh.vertices.nb());
    m_dst_facet_sources .resize(destination_mesh.facets.nb());
    m_dst_corner_sources.resize(destination_mesh.facet_corners.nb());

    // Channels that will be regenerated from positions + topology before the
    // result is consumed (see post_processing()); interpolating them would be
    // wasted work, the regeneration overwrites every element.
    const bool skip_smooth_vertex_normals =
        (regeneration_flags & erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals) != 0;
    const bool skip_facet_texture_coordinates =
        (regeneration_flags & erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates) != 0;

    const Mesh_attributes& s = source.get_attributes();
    Mesh_attributes&       d = destination.get_attributes();

    // Per-destination-element weight sums, computed once per Source_table
    // (positions plus every fully-present channel share them) instead of
    // once per channel. Same additions in the same order as the per-channel
    // loops they replace, so the sums are bit-identical.
    const auto compute_sum_weights = [](Source_table& table, std::vector<float>& sums) {
        const std::vector<std::vector<std::pair<float, GEO::index_t>>>& entries = table.data();
        sums.clear();
        sums.resize(entries.size(), 0.0f);
        for (std::size_t i = 0, end = entries.size(); i < end; ++i) {
            float sum_weights{0.0f};
            for (const std::pair<float, GEO::index_t>& entry : entries[i]) {
                sum_weights += entry.first;
            }
            sums[i] = sum_weights;
        }
    };
    compute_sum_weights(m_dst_vertex_sources, m_dst_vertex_sum_weights);
    compute_sum_weights(m_dst_corner_sources, m_dst_corner_sum_weights);
    compute_sum_weights(m_dst_facet_sources,  m_dst_facet_sum_weights);

    for (GEO::index_t vertex : destination_mesh.vertices) {
        const std::vector<std::pair<float, GEO::index_t>>& src_keys = m_dst_vertex_sources.get(vertex);
        const float sum_weights = m_dst_vertex_sum_weights[vertex];
        if (sum_weights == 0.0f) {
            continue;
        }

        GEO::vec3f dst_value{0.0f, 0.0f, 0.0f};
        for (auto j : src_keys) {
            const GEO::index_t src_key = j.second;

            const float      weight    = j.first;
            const GEO::vec3f src_value = get_pointf(source_mesh.vertices, src_key);
            dst_value += static_cast<GEO::vec3f>((weight / sum_weights) * src_value);
        }

        set_pointf(destination_mesh.vertices, vertex, dst_value);
    }

    // Recompute facet_id, facet_centroid, facet_normal
    interpolate_attribute<GEO::vec4f>(s.facet_color_0,          d.facet_color_0,          m_dst_facet_sources.data(),  &m_dst_facet_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.facet_color_1,          d.facet_color_1,          m_dst_facet_sources.data(),  &m_dst_facet_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.facet_aniso_control,    d.facet_aniso_control,    m_dst_facet_sources.data(),  &m_dst_facet_sum_weights);
    interpolate_attribute<GEO::vec3f>(s.vertex_normal,          d.vertex_normal,          m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    if (!skip_smooth_vertex_normals) {
        interpolate_attribute<GEO::vec3f>(s.vertex_normal_smooth, d.vertex_normal_smooth, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    }
    interpolate_attribute<GEO::vec2f>(s.vertex_texcoord_0,      d.vertex_texcoord_0,      m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.vertex_texcoord_1,      d.vertex_texcoord_1,      m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.vertex_texcoord_2,      d.vertex_texcoord_2,      m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_tangent,         d.vertex_tangent,         m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec3f>(s.vertex_bitangent,       d.vertex_bitangent,       m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_color_0,         d.vertex_color_0,         m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_color_1,         d.vertex_color_1,         m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_joint_weights_0, d.vertex_joint_weights_0, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_joint_weights_1, d.vertex_joint_weights_1, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4u>(s.vertex_joint_indices_0, d.vertex_joint_indices_0, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4u>(s.vertex_joint_indices_1, d.vertex_joint_indices_1, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.vertex_aniso_control,   d.vertex_aniso_control,   m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_wind_branch_origin, d.vertex_wind_branch_origin, m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_wind_branch_axis,   d.vertex_wind_branch_axis,   m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.vertex_wind_leaf,          d.vertex_wind_leaf,          m_dst_vertex_sources.data(), &m_dst_vertex_sum_weights);
    interpolate_attribute<GEO::vec3f>(s.corner_normal,          d.corner_normal,          m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.corner_texcoord_0,      d.corner_texcoord_0,      m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    if (!skip_facet_texture_coordinates) {
        // corner_texcoord_1 is the slot process_flag_generate_facet_texture_coordinates
        // writes (Geometry_process_parameters::facet_texcoord_usage_index default).
        interpolate_attribute<GEO::vec2f>(s.corner_texcoord_1,  d.corner_texcoord_1,      m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    }
    // Lightmap UVs (channel 2) interpolate like any other texcoord; a topology
    // change invalidates the bake and its atlas anyway (the UVs get regenerated).
    interpolate_attribute<GEO::vec2f>(s.corner_texcoord_2,      d.corner_texcoord_2,      m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.corner_tangent,         d.corner_tangent,         m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec3f>(s.corner_bitangent,       d.corner_bitangent,       m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.corner_color_0,         d.corner_color_0,         m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec4f>(s.corner_color_1,         d.corner_color_1,         m_dst_corner_sources.data(), &m_dst_corner_sum_weights);
    interpolate_attribute<GEO::vec2f>(s.corner_aniso_control,   d.corner_aniso_control,   m_dst_corner_sources.data(), &m_dst_corner_sum_weights);

    carry_facet_tags();

    // TODO edge attributes
}

namespace {

// Not atomic: each thread counts its own scopes.
thread_local int t_tag_new_facets_scope_count = 0;

} // anonymous namespace

Tag_new_facets_scope::Tag_new_facets_scope()
{
    ++t_tag_new_facets_scope_count;
}

Tag_new_facets_scope::~Tag_new_facets_scope() noexcept
{
    --t_tag_new_facets_scope_count;
}

auto tags_new_facets(const Geometry& source) -> bool
{
    return source.has_facet_tags() || (t_tag_new_facets_scope_count > 0);
}

void Geometry_operation::add_facet_tag_source(const GEO::index_t dst_facet, const GEO::index_t src_facet)
{
    if (source.has_facet_tags()) {
        m_facet_tag_sources.emplace_back(dst_facet, src_facet);
    }
}

void Geometry_operation::tag_new_facet(const GEO::index_t dst_facet, const std::string_view tag, const Facet_tag_carry carry)
{
    if (tags_new_facets(source)) {
        m_new_facet_tags.push_back(New_facet_tag{.dst_facet = dst_facet, .mask = destination.get_facet_tag_names().add(tag), .carry = carry});
    }
}

void Geometry_operation::carry_facet_tags()
{
    const std::span<const uint64_t> src_tags = source.get_facet_tags();
    if ((src_tags.empty() && m_new_facet_tags.empty()) || (rhs != nullptr)) { // run_mesh_boolean_operation() carries those of two sources
        return;
    }
    const std::span<uint64_t> dst_tags = edit_facet_tags(destination_mesh); // a copy of the source mesh has them already
    for (std::size_t dst_facet = 0, end = src_tags.empty() ? 0 : std::min(dst_tags.size(), m_dst_facet_sources.size()); dst_facet < end; ++dst_facet) {
        const std::vector<std::pair<float, GEO::index_t>>& facet_sources = m_dst_facet_sources.get(static_cast<GEO::index_t>(dst_facet));
        for (const std::pair<float, GEO::index_t>& facet_source : facet_sources) {
            dst_tags[dst_facet] |= src_tags[facet_source.second];
        }
    }
    for (const auto& [dst_facet, src_facet] : m_facet_tag_sources) {
        dst_tags[dst_facet] |= src_tags[src_facet];
    }
    for (const New_facet_tag& new_facet : m_new_facet_tags) {
        uint64_t& tags = dst_tags[new_facet.dst_facet];
        tags = ((new_facet.carry == Facet_tag_carry::from_sources) ? tags : uint64_t{0}) | new_facet.mask;
    }
}

void Geometry_operation::copy_mesh_attributes()
{
    const Mesh_attributes& s = source.get_attributes();
    Mesh_attributes&       d = destination.get_attributes();

    copy_attribute<GEO::vec4f>(s.facet_color_0,          d.facet_color_0          );
    copy_attribute<GEO::vec4f>(s.facet_color_1,          d.facet_color_1          );
    copy_attribute<GEO::vec2f>(s.facet_aniso_control,    d.facet_aniso_control    );
    copy_attribute<GEO::vec3f>(s.vertex_normal,          d.vertex_normal          );
    copy_attribute<GEO::vec3f>(s.vertex_normal_smooth,   d.vertex_normal_smooth   );
    copy_attribute<GEO::vec2f>(s.vertex_texcoord_0,      d.vertex_texcoord_0      );
    copy_attribute<GEO::vec2f>(s.vertex_texcoord_1,      d.vertex_texcoord_1      );
    copy_attribute<GEO::vec2f>(s.vertex_texcoord_2,      d.vertex_texcoord_2      );
    copy_attribute<GEO::vec4f>(s.vertex_tangent,         d.vertex_tangent         );
    copy_attribute<GEO::vec3f>(s.vertex_bitangent,       d.vertex_bitangent       );
    copy_attribute<GEO::vec4f>(s.vertex_color_0,         d.vertex_color_0         );
    copy_attribute<GEO::vec4f>(s.vertex_color_1,         d.vertex_color_1         );
    copy_attribute<GEO::vec4f>(s.vertex_joint_weights_0, d.vertex_joint_weights_0 );
    copy_attribute<GEO::vec4f>(s.vertex_joint_weights_1, d.vertex_joint_weights_1 );
    copy_attribute<GEO::vec4u>(s.vertex_joint_indices_0, d.vertex_joint_indices_0 );
    copy_attribute<GEO::vec4u>(s.vertex_joint_indices_1, d.vertex_joint_indices_1 );
    copy_attribute<GEO::vec2f>(s.vertex_aniso_control,   d.vertex_aniso_control   );
    copy_attribute<GEO::vec4f>(s.vertex_wind_branch_origin, d.vertex_wind_branch_origin);
    copy_attribute<GEO::vec4f>(s.vertex_wind_branch_axis,   d.vertex_wind_branch_axis  );
    copy_attribute<GEO::vec4f>(s.vertex_wind_leaf,          d.vertex_wind_leaf         );
    copy_attribute<GEO::vec3f>(s.corner_normal,          d.corner_normal          );
    copy_attribute<GEO::vec2f>(s.corner_texcoord_0,      d.corner_texcoord_0      );
    copy_attribute<GEO::vec2f>(s.corner_texcoord_1,      d.corner_texcoord_1      );
    copy_attribute<GEO::vec2f>(s.corner_texcoord_2,      d.corner_texcoord_2      );
    copy_attribute<GEO::vec4f>(s.corner_tangent,         d.corner_tangent         );
    copy_attribute<GEO::vec3f>(s.corner_bitangent,       d.corner_bitangent       );
    copy_attribute<GEO::vec4f>(s.corner_color_0,         d.corner_color_0         );
    copy_attribute<GEO::vec4f>(s.corner_color_1,         d.corner_color_1         );
    copy_attribute<GEO::vec2f>(s.corner_aniso_control,   d.corner_aniso_control   );
}

auto Geometry_operation::is_facet_selected(const GEO::index_t facet) const -> bool
{
    return (m_selected_facets == nullptr) || (m_selected_facets->find(facet) != m_selected_facets->end());
}

void Geometry_operation::emit_unselected_facets_with_boundary_splice()
{
    if (m_selected_facets == nullptr) {
        return; // Whole-mesh operation: there are no unselected facets.
    }

    // One destination corner slot: either a copied source corner, or an interface
    // edge midpoint vertex spliced between two source corners.
    struct Splice_entry
    {
        bool         is_midpoint;
        GEO::index_t value; // src_corner when !is_midpoint, dst vertex when is_midpoint
    };
    std::vector<Splice_entry> entries;

    for (const GEO::index_t src_facet : source_mesh.facets) {
        if (is_facet_selected(src_facet)) {
            continue;
        }
        const GEO::index_t corner_count = source_mesh.facets.nb_vertices(src_facet);
        if (corner_count < 3) {
            continue;
        }
        entries.clear();
        for (GEO::index_t local_corner = 0; local_corner < corner_count; ++local_corner) {
            const GEO::index_t src_corner  = source_mesh.facets.corner(src_facet, local_corner);
            const GEO::index_t va          = source_mesh.facet_corners.vertex(src_corner);
            const GEO::index_t next_corner = source_mesh.facets.corner(src_facet, (local_corner + 1) % corner_count);
            const GEO::index_t vb          = source_mesh.facet_corners.vertex(next_corner);
            entries.push_back(Splice_entry{.is_midpoint = false, .value = src_corner});
            // Splice in every split slot on this edge, in va->vb traversal order, so
            // multi-split operations (gyro: two midpoints per edge) weld as cleanly
            // as single-split ones. get_src_edge_new_vertex returns the split slots in
            // traversal order and NO_VERTEX once they are exhausted.
            for (GEO::index_t split = 0; ; ++split) {
                const GEO::index_t midpoint = get_src_edge_new_vertex(va, vb, split);
                if (midpoint == GEO::NO_VERTEX) {
                    break;
                }
                entries.push_back(Splice_entry{.is_midpoint = true, .value = midpoint});
            }
        }
        const GEO::index_t new_dst_facet = make_new_dst_facet_from_src_facet(src_facet, static_cast<GEO::index_t>(entries.size()));
        for (GEO::index_t slot = 0; slot < static_cast<GEO::index_t>(entries.size()); ++slot) {
            if (entries[slot].is_midpoint) {
                // Spliced midpoint corners keep only this facet's share of the
                // midpoint vertex's corner sources so corner attributes (texcoord
                // seams, hard corner normals) are not blended across the
                // interface edge from the selected side.
                make_new_dst_corner_from_dst_vertex_facet_local(new_dst_facet, slot, entries[slot].value, src_facet);
            } else {
                make_new_dst_corner_from_src_corner(new_dst_facet, slot, entries[slot].value);
            }
        }
    }
}

void Geometry_operation::remap_component_selection(const Geometry_component_selection& src, Geometry_component_selection& dst) const
{
    dst.vertices.clear();
    dst.facets.clear();
    dst.edges.clear();

    const GEO::index_t nb_dst_vertices = destination_mesh.vertices.nb();
    const GEO::index_t nb_dst_facets   = destination_mesh.facets.nb();

    // Faces: a destination facet is a descendant when its provenance lists a
    // selected source facet. m_dst_facet_sources is sized to nb_dst_facets by
    // interpolate_mesh_attributes() (run from post_processing()); clamp to its
    // length so a sanitize()-removed degenerate facet cannot drive an out-of-range
    // read.
    if (!src.facets.empty()) {
        const GEO::index_t facet_source_count = std::min(nb_dst_facets, static_cast<GEO::index_t>(m_dst_facet_sources.size()));
        for (GEO::index_t dst_facet = 0; dst_facet < facet_source_count; ++dst_facet) {
            for (const std::pair<float, GEO::index_t>& src_entry : m_dst_facet_sources.get(dst_facet)) {
                if (src.facets.find(src_entry.second) != src.facets.end()) {
                    dst.facets.insert(dst_facet);
                    break;
                }
            }
        }
    }

    // A source vertex maps to m_vertex_src_to_dst[src_vertex]. That table is
    // value-initialized (gaps read as 0) and an operation may legitimately drop a
    // source vertex (e.g. truncate), so confirm the candidate destination vertex
    // really derives from this source vertex before accepting it.
    const auto image_of_src_vertex = [&](const GEO::index_t src_vertex) -> GEO::index_t {
        if (static_cast<std::size_t>(src_vertex) >= m_vertex_src_to_dst.size()) {
            return GEO::NO_VERTEX;
        }
        const GEO::index_t dst_vertex = m_vertex_src_to_dst[src_vertex];
        if (dst_vertex >= nb_dst_vertices) {
            return GEO::NO_VERTEX;
        }
        if (static_cast<std::size_t>(dst_vertex) < m_dst_vertex_sources.size()) {
            for (const std::pair<float, GEO::index_t>& src_entry : m_dst_vertex_sources.get(dst_vertex)) {
                if (src_entry.second == src_vertex) {
                    return dst_vertex;
                }
            }
        }
        return GEO::NO_VERTEX;
    };

    if (!src.vertices.empty()) {
        for (const GEO::index_t src_vertex : src.vertices) {
            const GEO::index_t dst_vertex = image_of_src_vertex(src_vertex);
            if (dst_vertex != GEO::NO_VERTEX) {
                dst.vertices.insert(dst_vertex);
            }
        }
    }

    // Each source edge maps to the chain of destination vertices along it: the
    // image of its first endpoint, then any inserted split midpoints in traversal
    // order, then the image of its second endpoint. Consecutive pairs are the
    // destination sub-edges (one for an unsplit edge, two or more when split).
    // When the destination has an edge table, a sub-edge is kept only when the
    // destination has that edge (a merged or dissolved edge has no image even
    // though its endpoints survive).
    if (!src.edges.empty()) {
        const bool check_edges = destination.has_edge_connectivity();
        std::vector<GEO::index_t> chain;
        for (const std::pair<GEO::index_t, GEO::index_t>& edge : src.edges) {
            const GEO::index_t a = edge.first;
            const GEO::index_t b = edge.second;
            const GEO::index_t a_image = image_of_src_vertex(a);
            const GEO::index_t b_image = image_of_src_vertex(b);
            if ((a_image == GEO::NO_VERTEX) || (b_image == GEO::NO_VERTEX)) {
                continue;
            }
            chain.clear();
            chain.push_back(a_image);
            for (GEO::index_t split = 0; ; ++split) {
                const GEO::index_t midpoint = get_src_edge_new_vertex(a, b, split);
                if (midpoint == GEO::NO_VERTEX) {
                    break;
                }
                chain.push_back(midpoint);
            }
            chain.push_back(b_image);
            for (std::size_t i = 0; (i + 1) < chain.size(); ++i) {
                const GEO::index_t u = chain[i];
                const GEO::index_t v = chain[i + 1];
                if (u == v) {
                    continue;
                }
                if (check_edges && (destination.get_edge(u, v) == GEO::NO_EDGE)) {
                    continue;
                }
                dst.edges.insert((u < v) ? std::make_pair(u, v) : std::make_pair(v, u));
            }
        }
    }
}

void Geometry_operation::post_processing(const uint64_t process_flags)
{
    post_processing(process_flags, process_flags);
}

void Geometry_operation::post_processing(const uint64_t process_flags, const uint64_t regeneration_flags)
{
    {
        Scoped_phase_timer phase_timer{"interpolate"};
        interpolate_mesh_attributes(regeneration_flags);
    }

    {
        // Before process(): Geogram's connect() crashes on a degenerate facet.
        Scoped_phase_timer phase_timer{"sanitize"};
        destination.sanitize();
    }

    {
        Scoped_phase_timer phase_timer{"process"};
        destination.process({.flags = process_flags});
    }

    // Needs the destination edge store built by process() above.
    propagate_edge_sharpness_identity();
}

void Geometry_operation::propagate_edge_sharpness_identity()
{
    if (!destination.has_edge_connectivity()) {
        return; // no destination edge store (process flags without build_edges)
    }
    const Mesh_attributes& src_attributes  = source.get_attributes();
    const GEO::index_t     nb_dst_vertices = destination_mesh.vertices.nb();

    // m_vertex_src_to_dst is value-initialized (gaps read as 0) and an
    // operation may map a source vertex to a blend of sources, so accept a
    // destination vertex only when its single vertex source is this source
    // vertex.
    const auto identity_image_of_src_vertex = [&](const GEO::index_t src_vertex) -> GEO::index_t {
        if (static_cast<std::size_t>(src_vertex) >= m_vertex_src_to_dst.size()) {
            return GEO::NO_VERTEX;
        }
        const GEO::index_t dst_vertex = m_vertex_src_to_dst[src_vertex];
        if ((dst_vertex >= nb_dst_vertices) || (static_cast<std::size_t>(dst_vertex) >= m_dst_vertex_sources.size())) {
            return GEO::NO_VERTEX;
        }
        const std::vector<std::pair<float, GEO::index_t>>& sources = m_dst_vertex_sources.get(dst_vertex);
        if ((sources.size() != 1) || (sources.front().second != src_vertex) || (sources.front().first <= 0.0f)) {
            return GEO::NO_VERTEX;
        }
        return dst_vertex;
    };

    for (GEO::index_t src_edge : source_mesh.edges) {
        const std::optional<float> sharpness = src_attributes.edge_sharpness.try_get(src_edge);
        if (!sharpness.has_value()) {
            continue;
        }
        const GEO::index_t dst_vertex_a = identity_image_of_src_vertex(source_mesh.edges.vertex(src_edge, 0));
        const GEO::index_t dst_vertex_b = identity_image_of_src_vertex(source_mesh.edges.vertex(src_edge, 1));
        if ((dst_vertex_a == GEO::NO_VERTEX) || (dst_vertex_b == GEO::NO_VERTEX) || (dst_vertex_a == dst_vertex_b)) {
            continue;
        }
        destination.set_edge_sharpness(dst_vertex_a, dst_vertex_b, sharpness.value()); // no-op without such an edge
    }
}

} // namespace erhe::geometry::operation
