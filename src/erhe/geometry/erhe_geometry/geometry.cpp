#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/operation/operation_timing.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_log/log.hpp"

// TEMPORARY diagnostic for the intermittent main-loop hang -- see
// doc/erhe/geogram.md. Set to 1 to validate each mesh's
// structural sanity right after process() (on the worker thread) via the
// public validate_mesh_structure() helper, logging + naming a mesh corrupted
// during parallel init the moment it happens, instead of waiting for that
// geometry's thumbnail to hang in build_polygon_fill(). The structural check
// itself now lives in validate_mesh_structure() (below, always compiled) so
// the geogram_soak repro harness can reuse it.
//
// NOTE: a timing "amplifier" (sleeps / a rendezvous barrier around the Geogram
// ops) was tried here to make the race reproduce more often; it instead
// SUPPRESSED it (8/8 clean on Quest, 8/8 clean on desktop even with forced
// 4-thread overlap) -- a heisenbug. Validating right after process() on the
// worker likewise perturbs the race, so this is OFF by default. REMOVE once
// the root cause is fixed.
#define ERHE_DEBUG_VALIDATE_GEOMETRY 0

// TEMPORARY diagnostic: capture the exact point set handed to
// GEO::Delaunay::set_vertices() inside make_convex_hull() as a standalone,
// compilable C++ reproducer, so a Geogram crash (the geo_assert in
// GEO::Delaunay3dThread::vertex_ptr reached from locate_inexact() during
// GEO::ParallelDelaunay3d::set_vertices) can be filed as an upstream bug report
// against Geogram alone. Each call writes one geogram_repro_NNNN.cpp into the
// working directory. Set to 0 to compile the capture out. REMOVE once the
// Geogram issue is reported / resolved.
//
// Off by default now that the reproducer has been captured and the upstream
// Geogram bug filed, and because the default convex-hull path no longer uses
// Geogram Delaunay (see ERHE_CONVEX_HULL_USE_QUICKHULL); only set to 1 again
// when re-capturing input for the Geogram path (ERHE_CONVEX_HULL_USE_QUICKHULL 0).
//
// https://github.com/BrunoLevy/geogram/issues/367
#define ERHE_CAPTURE_DELAUNAY_REPRO 0

// Convex-hull backend selector for make_convex_hull():
//   0 = Geogram sequential 3D Delaunay ("BDEL")  -- default
//   1 = erhe's own QuickHull (erhe::math::calculate_bounding_convex_hull)
// Geogram Delaunay stayed the default after the Geogram lock-free
// locate_inexact() race was fixed (that race mishandled a concurrently freed
// tetrahedron - the VERTEX_OF_DELETED_TET assert / out-of-range read in
// parallel_delaunay_3d.cpp in debug builds, plus a freed-hint livelock once
// the read was guarded - and triggered on degenerate-but-valid convex-hull
// inputs such as chamfer(ortho^4(dodecahedron)); the fix ships in the geogram
// fork pin, see the geogram CPMAddPackage GIT_TAG in the top-level
// CMakeLists.txt). The build is now SEQUENTIAL ("BDEL" instead of "PDEL"):
// PDEL requires that no other geogram threads are running, which erhe cannot
// guarantee (see doc/erhe/geogram.md). The QuickHull path is kept behind this
// define as an alternative / fallback.
//
// https://github.com/BrunoLevy/geogram/issues/367
#define ERHE_CONVEX_HULL_USE_QUICKHULL 0

#include "erhe_geometry/geogram_format.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_math/math_util.hpp"

#include <geogram/basic/command_line.h>
#include <geogram/basic/geometry.h>
#include <geogram/basic/matrix.h>
#include <geogram/delaunay/delaunay.h>
#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <geogram/mesh/mesh_reorder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace erhe::geometry {

auto geogram_lock() -> std::recursive_mutex&
{
    static std::recursive_mutex mutex;
    return mutex;
}

void set_point(GEO::MeshVertices& mesh_vertices, GEO::index_t vertex, GEO::vec3 p)
{
    //if (mesh_vertices.single_precision()) {
    mesh_vertices.point(vertex) = p;
    //}
}

void set_pointf(GEO::MeshVertices& mesh_vertices, GEO::index_t vertex, GEO::vec3f p)
{
    float* ptr = mesh_vertices.single_precision_point_ptr(vertex);
    ptr[0] = p.x;
    ptr[1] = p.y;
    ptr[2] = p.z;
}

auto get_point(const GEO::MeshVertices& mesh_vertices, GEO::index_t vertex) -> GEO::vec3
{
    return mesh_vertices.point(vertex);
}

auto get_pointf(const GEO::MeshVertices& mesh_vertices, GEO::index_t vertex) -> GEO::vec3f
{
    const float* const p = mesh_vertices.single_precision_point_ptr(vertex);
    return GEO::vec3f{p[0], p[1], p[2]};
}

const GEO::vec3f& mesh_vertexf(const GEO::Mesh& M, GEO::index_t v) {
    geo_debug_assert(M.vertices.dimension() >= 3);
    return *(const GEO::vec3f*) (M.vertices.single_precision_point_ptr(v));
}

const GEO::vec3f& mesh_corner_vertex(const GEO::Mesh& M, GEO::index_t c) {
    return mesh_vertexf(M, M.facet_corners.vertex(c));
}

auto mesh_facet_normalf(const GEO::Mesh& M, GEO::index_t f) -> GEO::vec3f
{
    GEO::vec3f result(0.0f, 0.0f, 0.0f);
    GEO::index_t c1 = M.facets.corners_begin(f);
    GEO::index_t v1 = M.facet_corners.vertex(c1);
    const GEO::vec3f& p1 = mesh_vertexf(M, v1);
    for(GEO::index_t c2=c1+1; c2<M.facets.corners_end(f); ++c2) {
        GEO::index_t c3 = M.facets.next_corner_around_facet(f,c2);
        GEO::index_t v2 = M.facet_corners.vertex(c2);
        GEO::index_t v3 = M.facet_corners.vertex(c3);
        const GEO::vec3f& p2 = mesh_vertexf(M, v2);
        const GEO::vec3f& p3 = mesh_vertexf(M, v3);
        result += GEO::cross(p2 - p1, p3 - p1);
    }
    return result;
}

auto mesh_facet_centerf(const GEO::Mesh& M, GEO::index_t f) -> GEO::vec3f
{
    GEO::vec3f result(0.0f, 0.0f, 0.0f);
    float count = 0.0f;
    for(GEO::index_t c = M.facets.corners_begin(f);
        c < M.facets.corners_end(f); ++c) {
        result += mesh_corner_vertex(M, c);
        count += 1.0f;
    }
    return (1.0f / count) * result;
}

Attribute_descriptor::Attribute_descriptor(
    int                usage_index,
    const std::string& name,
    Transform_mode     transform_mode,
    Interpolation_mode interpolation_mode
)
    : usage_index       {usage_index}
    , name              {name}
    , transform_mode    {transform_mode}
    , interpolation_mode{interpolation_mode}
    , present_name      {fmt::format("present_{}", name)}
{
}

void Attribute_descriptors::insert(const Attribute_descriptor& descriptor)
{
    s_descriptors.push_back(descriptor);
}

std::vector<Attribute_descriptor> Attribute_descriptors::s_descriptors{};

void Attribute_descriptors::init()
{
    insert(s_normal         );
    insert(s_tangent        );
    insert(s_bitangent      );
    insert(s_texcoord_0     );
    insert(s_texcoord_1     );
    insert(s_texcoord_2     );
    insert(s_color_0        );
    insert(s_color_1        );
    insert(s_joint_indices_0);
    insert(s_joint_indices_1);
    insert(s_joint_weights_0);
    insert(s_joint_weights_1);

    insert(s_valency_edge_count);
    insert(s_id                );
    insert(s_normal_smooth     );
    insert(s_centroid          );
    insert(s_aniso_control     );
    insert(s_edge_sharpness    );
    insert(s_wind_branch_origin);
    insert(s_wind_branch_axis  );
    insert(s_wind_leaf         );
}

auto Attribute_descriptors::get(int usage_index, const char* name) -> const Attribute_descriptor*
{
    for (const Attribute_descriptor& descriptor : s_descriptors) {
        if ((descriptor.usage_index == usage_index) && (descriptor.name == name)) {
            return &descriptor;
        }
    }
    return nullptr;
}

Mesh_attributes::Mesh_attributes(const GEO::Mesh& mesh)
    : m_mesh{mesh}
    , facet_id                 {mesh.facets       .attributes(), Attribute_descriptors::s_id                }
    , facet_centroid           {mesh.facets       .attributes(), Attribute_descriptors::s_centroid          }
    , facet_normal             {mesh.facets       .attributes(), Attribute_descriptors::s_normal            }
    , facet_tangent            {mesh.facets       .attributes(), Attribute_descriptors::s_tangent           }
    , facet_bitangent          {mesh.facets       .attributes(), Attribute_descriptors::s_bitangent         }
    , facet_color_0            {mesh.facets       .attributes(), Attribute_descriptors::s_color_0           }
    , facet_color_1            {mesh.facets       .attributes(), Attribute_descriptors::s_color_1           }
    , facet_aniso_control      {mesh.facets       .attributes(), Attribute_descriptors::s_aniso_control     }
    , vertex_normal            {mesh.vertices     .attributes(), Attribute_descriptors::s_normal            }
    , vertex_normal_smooth     {mesh.vertices     .attributes(), Attribute_descriptors::s_normal_smooth     }
    , vertex_texcoord_0        {mesh.vertices     .attributes(), Attribute_descriptors::s_texcoord_0        }
    , vertex_texcoord_1        {mesh.vertices     .attributes(), Attribute_descriptors::s_texcoord_1        }
    , vertex_texcoord_2        {mesh.vertices     .attributes(), Attribute_descriptors::s_texcoord_2        }
    , vertex_tangent           {mesh.vertices     .attributes(), Attribute_descriptors::s_tangent           }
    , vertex_bitangent         {mesh.vertices     .attributes(), Attribute_descriptors::s_bitangent         }
    , vertex_color_0           {mesh.vertices     .attributes(), Attribute_descriptors::s_color_0           }
    , vertex_color_1           {mesh.vertices     .attributes(), Attribute_descriptors::s_color_1           }
    , vertex_joint_indices_0   {mesh.vertices     .attributes(), Attribute_descriptors::s_joint_indices_0   }
    , vertex_joint_indices_1   {mesh.vertices     .attributes(), Attribute_descriptors::s_joint_indices_1   }
    , vertex_joint_weights_0   {mesh.vertices     .attributes(), Attribute_descriptors::s_joint_weights_0   }
    , vertex_joint_weights_1   {mesh.vertices     .attributes(), Attribute_descriptors::s_joint_weights_1   }
    , vertex_aniso_control     {mesh.vertices     .attributes(), Attribute_descriptors::s_aniso_control     }
    , vertex_valency_edge_count{mesh.vertices     .attributes(), Attribute_descriptors::s_valency_edge_count}
    , vertex_wind_branch_origin{mesh.vertices     .attributes(), Attribute_descriptors::s_wind_branch_origin}
    , vertex_wind_branch_axis  {mesh.vertices     .attributes(), Attribute_descriptors::s_wind_branch_axis  }
    , vertex_wind_leaf         {mesh.vertices     .attributes(), Attribute_descriptors::s_wind_leaf         }
    , corner_normal            {mesh.facet_corners.attributes(), Attribute_descriptors::s_normal            }
    , corner_texcoord_0        {mesh.facet_corners.attributes(), Attribute_descriptors::s_texcoord_0        }
    , corner_texcoord_1        {mesh.facet_corners.attributes(), Attribute_descriptors::s_texcoord_1        }
    , corner_texcoord_2        {mesh.facet_corners.attributes(), Attribute_descriptors::s_texcoord_2        }
    , corner_tangent           {mesh.facet_corners.attributes(), Attribute_descriptors::s_tangent           }
    , corner_bitangent         {mesh.facet_corners.attributes(), Attribute_descriptors::s_bitangent         }
    , corner_color_0           {mesh.facet_corners.attributes(), Attribute_descriptors::s_color_0           }
    , corner_color_1           {mesh.facet_corners.attributes(), Attribute_descriptors::s_color_1           }
    , corner_aniso_control     {mesh.facet_corners.attributes(), Attribute_descriptors::s_aniso_control     }
    , edge_sharpness           {mesh.edges        .attributes(), Attribute_descriptors::s_edge_sharpness    }
{
}

void Mesh_attributes::unbind()
{
    facet_id                 .unbind();
    facet_centroid           .unbind();
    facet_normal             .unbind();
    facet_tangent            .unbind();
    facet_bitangent          .unbind();
    facet_color_0            .unbind();
    facet_color_1            .unbind();
    facet_aniso_control      .unbind();
    vertex_normal            .unbind();
    vertex_normal_smooth     .unbind();
    vertex_texcoord_0        .unbind();
    vertex_texcoord_1        .unbind();
    vertex_texcoord_2        .unbind();
    vertex_tangent           .unbind();
    vertex_bitangent         .unbind();
    vertex_color_0           .unbind();
    vertex_color_1           .unbind();
    vertex_joint_indices_0   .unbind();
    vertex_joint_indices_1   .unbind();
    vertex_joint_weights_0   .unbind();
    vertex_joint_weights_1   .unbind();
    vertex_aniso_control     .unbind();
    vertex_valency_edge_count.unbind();
    vertex_wind_branch_origin.unbind();
    vertex_wind_branch_axis  .unbind();
    vertex_wind_leaf         .unbind();
    corner_normal            .unbind();
    corner_texcoord_0        .unbind();
    corner_texcoord_1        .unbind();
    corner_texcoord_2        .unbind();
    corner_tangent           .unbind();
    corner_bitangent         .unbind();
    corner_color_0           .unbind();
    corner_color_1           .unbind();
    corner_aniso_control     .unbind();
    edge_sharpness           .unbind();
}

void Mesh_attributes::bind()
{
    facet_id                 .bind(m_mesh.facets       .attributes());
    facet_centroid           .bind(m_mesh.facets       .attributes());
    facet_normal             .bind(m_mesh.facets       .attributes());
    facet_tangent            .bind(m_mesh.facets       .attributes());
    facet_bitangent          .bind(m_mesh.facets       .attributes());
    facet_color_0            .bind(m_mesh.facets       .attributes());
    facet_color_1            .bind(m_mesh.facets       .attributes());
    facet_aniso_control      .bind(m_mesh.facets       .attributes());
    vertex_normal            .bind(m_mesh.vertices     .attributes());
    vertex_normal_smooth     .bind(m_mesh.vertices     .attributes());
    vertex_texcoord_0        .bind(m_mesh.vertices     .attributes());
    vertex_texcoord_1        .bind(m_mesh.vertices     .attributes());
    vertex_texcoord_2        .bind(m_mesh.vertices     .attributes());
    vertex_tangent           .bind(m_mesh.vertices     .attributes());
    vertex_bitangent         .bind(m_mesh.vertices     .attributes());
    vertex_color_0           .bind(m_mesh.vertices     .attributes());
    vertex_color_1           .bind(m_mesh.vertices     .attributes());
    vertex_joint_indices_0   .bind(m_mesh.vertices     .attributes());
    vertex_joint_indices_1   .bind(m_mesh.vertices     .attributes());
    vertex_joint_weights_0   .bind(m_mesh.vertices     .attributes());
    vertex_joint_weights_1   .bind(m_mesh.vertices     .attributes());
    vertex_aniso_control     .bind(m_mesh.vertices     .attributes());
    vertex_valency_edge_count.bind(m_mesh.vertices     .attributes());
    vertex_wind_branch_origin.bind(m_mesh.vertices     .attributes());
    vertex_wind_branch_axis  .bind(m_mesh.vertices     .attributes());
    vertex_wind_leaf         .bind(m_mesh.vertices     .attributes());
    corner_normal            .bind(m_mesh.facet_corners.attributes());
    corner_texcoord_0        .bind(m_mesh.facet_corners.attributes());
    corner_texcoord_1        .bind(m_mesh.facet_corners.attributes());
    corner_texcoord_2        .bind(m_mesh.facet_corners.attributes());
    corner_tangent           .bind(m_mesh.facet_corners.attributes());
    corner_bitangent         .bind(m_mesh.facet_corners.attributes());
    corner_color_0           .bind(m_mesh.facet_corners.attributes());
    corner_color_1           .bind(m_mesh.facet_corners.attributes());
    corner_aniso_control     .bind(m_mesh.facet_corners.attributes());
    edge_sharpness           .bind(m_mesh.edges        .attributes());
}

Mesh_attributes::~Mesh_attributes() noexcept = default;

auto count_mesh_facet_triangles(const GEO::Mesh& mesh) -> std::size_t
{
    std::size_t triangle_count = 0;
    for (GEO::index_t facet : mesh.facets) {
        GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        if (corner_count < 3) {
            continue;
        }
        triangle_count += static_cast<std::size_t>(corner_count - 2);
    }
    return triangle_count;
}

auto get_mesh_info(const GEO::Mesh& mesh) -> Mesh_info
{
    const GEO::index_t facet_count    = mesh.facets.nb();
    const GEO::index_t corner_count   = mesh.facet_corners.nb();
    const std::size_t  triangle_count = count_mesh_facet_triangles(mesh);
    const GEO::index_t edge_count     = mesh.edges.nb();
    return Mesh_info{
        .facet_count    = facet_count,
        .corner_count   = corner_count,
        .triangle_count = triangle_count,
        .edge_count     = edge_count,

        // Additional vertices needed for centroids
        // 3 indices per triangle after triangulation, 2 indices per edge, 1 per corner, 1 index per centroid
        .vertex_count_corners        = corner_count,
        .vertex_count_centroids      = facet_count,
        .index_count_fill_triangles  = 3 * triangle_count,
        .index_count_edge_lines      = 2 * edge_count,
        .index_count_corner_points   = corner_count,
        .index_count_centroid_points = facet_count
    };
}

auto c_str(Mesh_structure_error error) -> const char*
{
    switch (error) {
        case Mesh_structure_error::none:                   return "none";
        case Mesh_structure_error::absurd_counts:          return "absurd_counts";
        case Mesh_structure_error::bad_facet_corner_count: return "bad_facet_corner_count";
        case Mesh_structure_error::corner_sum_mismatch:    return "corner_sum_mismatch";
        default:                                           return "?";
    }
}

auto validate_mesh_structure(const GEO::Mesh& mesh) -> Mesh_structure_check
{
    Mesh_structure_check result;
    result.facet_count  = mesh.facets.nb();
    result.vertex_count = mesh.vertices.nb();
    result.corner_count = mesh.facet_corners.nb();

    // Bound check FIRST: an absurd facet count must not make the per-facet walk
    // below spin, since the whole point is to be safe to run on a corrupt mesh.
    constexpr GEO::index_t sane_bound = 50u * 1000u * 1000u; // 50M
    if ((result.facet_count  >= sane_bound) ||
        (result.vertex_count >= sane_bound) ||
        (result.corner_count >= sane_bound)) {
        result.error = Mesh_structure_error::absurd_counts;
        return result;
    }

    std::uint64_t corner_sum = 0;
    for (GEO::index_t facet = 0; facet < result.facet_count; ++facet) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        if ((corner_count < 3u) || (corner_count > 100000u)) {
            result.error                  = Mesh_structure_error::bad_facet_corner_count;
            result.bad_facet              = facet;
            result.bad_facet_corner_count = corner_count;
            return result;
        }
        corner_sum += corner_count;
    }
    if (corner_sum != static_cast<std::uint64_t>(result.corner_count)) {
        result.error      = Mesh_structure_error::corner_sum_mismatch;
        result.corner_sum = corner_sum;
        return result;
    }
    return result;
}

void compute_facet_normals(GEO::Mesh& mesh, Mesh_attributes& attributes)
{
    Attribute_present<GEO::vec3f>& facet_normal_attribute = attributes.facet_normal;
    for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
        const GEO::vec3f facet_normal = GEO::normalize(mesh_facet_normalf(mesh, facet));
        facet_normal_attribute.set(facet, facet_normal);
    }
}

void compute_facet_centroids(GEO::Mesh& mesh, Mesh_attributes& attributes)
{
    Attribute_present<GEO::vec3f>& facet_centroid = attributes.facet_centroid;
    for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
        const GEO::vec3f centroid = mesh_facet_centerf(mesh, facet);
        facet_centroid.set(facet, centroid);
    }
}

void compute_mesh_vertex_normal_smooth(GEO::Mesh& mesh, Mesh_attributes& attributes)
{
    Attribute_present<GEO::vec3f>& vertex_normal_smooth = attributes.vertex_normal_smooth;
    vertex_normal_smooth.fill(GEO::vec3f{0.0f, 0.0f, 0.0f});
    for (GEO::index_t facet : mesh.facets) {
        GEO::vec3f facet_normal = GEO::normalize(mesh_facet_normalf(mesh, facet));
        for (GEO::index_t corner : mesh.facets.corners(facet)) {
            GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            const GEO::vec3f old_sum = vertex_normal_smooth.get(vertex);
            const GEO::vec3f new_sum = old_sum + facet_normal;
            vertex_normal_smooth.set(vertex, new_sum);
        }
    }
    for (GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f sum = vertex_normal_smooth.get(vertex);
        const GEO::vec3f normalized = GEO::normalize(sum);
        vertex_normal_smooth.set(vertex, normalized);
    }
}

#if 0
void Mesh_info::trace(const std::shared_ptr<spdlog::logger>& log) const
{
    log->trace("{} vertex corners vertices", vertex_count_corners);
    log->trace("{} centroid vertices",       vertex_count_centroids);
    log->trace("{} fill triangles indices",  index_count_fill_triangles);
    log->trace("{} edge lines indices",      index_count_edge_lines);
    log->trace("{} corner points indices",   index_count_corner_points);
    log->trace("{} centroid points indices", index_count_centroid_points);
}

void Geometry::generate_texture_coordinates_spherical()
{
    ERHE_PROFILE_FUNCTION();

    log_geometry->trace("{} for {}", __func__, name);

    compute_polygon_normals();
    compute_point_normals(c_point_normals);
    const auto* const polygon_normals      = polygon_attributes().find          <vec3>(c_polygon_normals     );
    const auto* const corner_normals       = corner_attributes ().find          <vec3>(c_corner_normals      );
    const auto* const point_normals        = point_attributes  ().find          <vec3>(c_point_normals       );
    const auto* const point_normals_smooth = point_attributes  ().find          <vec3>(c_point_normals_smooth);
          auto* const corner_texcoords     = corner_attributes ().find_or_create<vec2>(c_corner_texcoords    );
    const auto* const point_locations      = point_attributes  ().find          <vec3>(c_point_locations     );

    for (Polygon_id polygon_id = 0; polygon_id < m_next_polygon_id; ++polygon_id) {
        Polygon& polygon = polygons[polygon_id];
        for (
            Polygon_corner_id polygon_corner_id = polygon.first_polygon_corner_id,
            end = polygon.first_polygon_corner_id + polygon.corner_count;
            polygon_corner_id < end;
            ++polygon_corner_id
        ) {
            const Corner_id corner_id = polygon_corners[polygon_corner_id];
            const Corner&   corner    = corners[corner_id];
            const Point_id  point_id  = corner.point_id;

            glm::vec3 normal{0.0f, 1.0f, 0.0f};
            if ((point_locations != nullptr) && point_locations->has(point_id)) {
                normal = glm::normalize(point_locations->get(point_id));
            } else if ((corner_normals != nullptr) && corner_normals->has(corner_id)) {
                normal = corner_normals->get(corner_id);
            } else if ((point_normals != nullptr) && point_normals->has(point_id)) {
                normal = point_normals->get(point_id);
            } else if ((point_normals_smooth != nullptr) && point_normals_smooth->has(point_id)) {
                normal = point_normals_smooth->get(point_id);
            } else if ((polygon_normals != nullptr) && polygon_normals->has(polygon_id)) {
                normal = polygon_normals->get(polygon_id);
            } else {
                ERHE_FATAL("No normal sources");
            }

            float u;
            float v;
            //if (std::abs(normal.x) >= std::abs(normal.y) && std::abs(normal.x) >= normal.z)
            {
                u = (-normal.z / std::abs(normal.x) + 1.0f) / 2.0f;
                v = (-normal.y / std::abs(normal.x) + 1.0f) / 2.0f;
            }
            //else if (std::abs(normal.y) >= std::abs(normal.x) && std::abs(normal.y) >= normal.z) {
            //    u = (-normal.z / std::abs(normal.y) + 1.0f) / 2.0f;
            //    v = (-normal.x / std::abs(normal.y) + 1.0f) / 2.0f;
            //} else {
            //    u = (-normal.x / std::abs(normal.z) + 1.0f) / 2.0f;
            //    v = (-normal.y / std::abs(normal.z) + 1.0f) / 2.0f;
            //}
            corner_texcoords->put(corner_id, glm::vec2{u, v});
        }
    }
}

auto Geometry::has_polygon_texture_coordinates() const -> bool
{
    return m_serial_polygon_texture_coordinates == m_serial;
}
#endif

void generate_mesh_facet_texture_coordinates(GEO::Mesh& mesh, GEO::index_t facet, Mesh_attributes& attributes, const std::size_t usage_index)
{
    // TODO Should cached normals centroids from attributes be used?
    const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
    if (corner_count < 3) {
        return;
    }
    //const GEO::vec3 facet_normal = GEO::Geom::mesh_facet_normal(facet); //attributes.facet_normal.get(facet);
    //const double length = GEO::length(facet_normal);
    //const double length2 = GEO::length2(facet_normal);
    //if (length < 0.9) {
    //    return;
    //}
    //static_cast<void>(length);
    //static_cast<void>(length2);

    const GEO::MeshFacets& mesh_facets = mesh.facets;
    const auto& mesh_vertices = mesh.vertices;

    //const GEO::index_t p0_corner   = mesh_facets.corner(facet, 0);
    const GEO::index_t p0_vertex   = mesh_facets.vertex(facet, 0);
    const GEO::vec3f   p0_position = get_pointf(mesh_vertices, p0_vertex);
    const GEO::vec3f   centroid    = mesh_facet_centerf(mesh, facet); // GEO::vec3{attributes.facet_centroid.get(facet)};
    const GEO::vec3f   normal      = GEO::normalize(mesh_facet_normalf(mesh, facet));
    const GEO::vec3f   view        = normal;
    const GEO::vec3f   edge        = GEO::normalize(p0_position - centroid);
    const GEO::vec3f   side        = GEO::normalize(GEO::cross(view, edge));
    const double view_length2 = GEO::length2(view);
    const double edge_length2 = GEO::length2(edge);
    const double side_length2 = GEO::length2(side);
    if (
        (view_length2 < 0.9) ||
        (edge_length2 < 0.9) ||
        (side_length2 < 0.9)
    )
    {
        // Degenerate polygon
        for (GEO::index_t corner : mesh.facets.corners(facet)) {
            attributes.corner_texcoord(usage_index).set(corner, GEO::vec2f{0.0f, 0.0f});
        }
        return;
    }

    GEO::mat4f transform;
    transform(0, 0) = edge[0]; // X+ axis is column 0
    transform(1, 0) = edge[1];
    transform(2, 0) = edge[2];
    transform(3, 0) = 0.0f;
    transform(0, 1) = side[0]; // Y+ axis is column 1
    transform(1, 1) = side[1];
    transform(2, 1) = side[2];
    transform(3, 1) = 0.0f;
    transform(0, 2) = view[0]; // Z+ axis is column 2
    transform(1, 2) = view[1];
    transform(2, 2) = view[2];
    transform(3, 2) = 0.0f;
    transform(0, 3) = centroid[0]; // Translation is column 3
    transform(1, 3) = centroid[1];
    transform(2, 3) = centroid[2];
    transform(3, 3) = 1.0f;

    const GEO::mat4f inverse_transform = transform.inverse();

    // First pass - for scale
    float max_distance = 0.0f;
    std::vector<std::pair<GEO::index_t, GEO::vec2f>> unscaled_uvs;
    for (GEO::index_t i = 0; i < corner_count; ++i) {
        const GEO::index_t corner          = mesh_facets.corner(facet, i);
        const GEO::index_t vertex          = mesh_facets.vertex(facet, i);
        const GEO::vec3f   p               = get_pointf(mesh_vertices, vertex);
        const GEO::vec4f   p_              = inverse_transform * GEO::vec4f{p.x, p.y, p.z, 1.0f};
        const GEO::vec3f   planar_position = GEO::vec3f{p_.x / p_.w, p_.y / p_.w, p_.z / p_.w};
        const GEO::vec2f   uv              = GEO::vec2f{planar_position.x, planar_position.y};
        unscaled_uvs.emplace_back(corner, uv);
        const float distance = GEO::length(uv);
        max_distance = std::max(distance, max_distance);
    }
    const float scale = 1.0f / max_distance;

    // Second pass - generate texture coordinates
    for (const auto& unscaled_uv : unscaled_uvs) {
        attributes.corner_texcoord(usage_index).set(unscaled_uv.first, scale * unscaled_uv.second);
    }
}

void generate_mesh_facet_texture_coordinates(GEO::Mesh& mesh, Mesh_attributes& attributes, const std::size_t usage_index)
{
    //compute_facet_normals(mesh, attributes);
    //compute_facet_centroids(mesh, attributes);
    for (GEO::index_t facet : mesh.facets) {
        generate_mesh_facet_texture_coordinates(mesh, facet, attributes, usage_index);
    }
}

void scale_mesh_texture_coordinates(const GEO::Mesh& mesh, Mesh_attributes& attributes, const std::size_t usage_index, const glm::vec2 scale)
{
    Attribute_present<GEO::vec2f>& vertex_texcoord = attributes.vertex_texcoord(usage_index);
    Attribute_present<GEO::vec2f>& corner_texcoord = attributes.corner_texcoord(usage_index);
    for (GEO::index_t vertex : mesh.vertices) {
        const std::optional<GEO::vec2f> texcoord = vertex_texcoord.try_get(vertex);
        if (texcoord.has_value()) {
            vertex_texcoord.set(vertex, GEO::vec2f{texcoord.value().x * scale.x, texcoord.value().y * scale.y});
        }
    }
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        const std::optional<GEO::vec2f> texcoord = corner_texcoord.try_get(corner);
        if (texcoord.has_value()) {
            corner_texcoord.set(corner, GEO::vec2f{texcoord.value().x * scale.x, texcoord.value().y * scale.y});
        }
    }
}

#if 0
auto Geometry::get_mass_properties() -> Mass_properties
{
    ERHE_PROFILE_FUNCTION();

    if (!compute_polygon_centroids()) {
        return Mass_properties{
            0.0f,
            glm::vec3{0.0f},
            glm::mat3{1.0f}
        };
    }

#if !defined(ERHE_USE_GEOMETRIC_TOOLS)
    const auto* const point_locations   = point_attributes  ().find<vec3>(c_point_locations);
    const auto* const polygon_centroids = polygon_attributes().find<vec3>(c_polygon_centroids);

    float sum{0.0f};
    for_each_polygon_const([&](auto& i) {
        if (i.polygon.corner_count < 3) {
            return;
        }
        const vec3 p0 = polygon_centroids->get(i.polygon_id);
        i.polygon.for_each_corner_neighborhood_const(*this, [&](auto& j) {
            const vec3 p1 = point_locations->get(j.corner.point_id);
            const vec3 p2 = point_locations->get(j.next_corner.point_id);
            const mat3 m{p0, p1, p2};

            //float a = dot(cross(p0, p1), p2);
            const float b = glm::determinant(m);
            sum += std::fabs(b);
        });
    });

    const float mass = sum / 6.0f;
    return Mass_properties{
        .volume            = mass,
        .center_of_gravity = glm::vec3{0.0f},
        .inertial          = glm::mat3{1.0f}
    };
#else
    // Copy vertex data in gt format
    std::vector<gte::Vector3<float>> vertex_data;
    vertex_data.reserve(point_count());
    for_each_point_const([&](auto& i)
    {
        glm::vec3 position = point_locations->get(i.point_id);
        vertex_data.push_back(
            gte::Vector3<float>{position.x, position.y, position.z}
        );
    });

    const int triangle_count = static_cast<int>(count_polygon_triangles());

    std::vector<int> triangles;
    triangles.reserve(triangle_count * 3);
    for_each_polygon([&](auto& i) {
        const Corner_id first_corner_id = i.polygon.first_polygon_corner_id;
        const Point_id  first_point_id  = corners[first_corner_id].point_id;
        i.polygon.for_each_corner_neighborhood(*this, [&](auto& j) {
            const Corner_id corner_id      = j.corner_id;
            const Corner_id next_corner_id = j.next_corner_id;
            const Point_id  point_id       = corners[corner_id].point_id;
            const Point_id  next_point_id  = corners[next_corner_id].point_id;
            if (first_point_id == point_id) {
                return;
            }
            if (first_point_id == next_point_id) {
                return;
            }
            triangles.push_back(first_point_id);
            triangles.push_back(point_id);
            triangles.push_back(next_point_id);
        });
    });

    ERHE_VERIFY(triangles.size() == triangle_count * 3);

    //auto vertex_data = reinterpret_cast<gte::Vector3<float> const*>(point_locations->values.data());
    float mass{0.0f};
    gte::Vector3<float> center_of_mass{0.0f, 0.0f, 0.0f};
    gte::Matrix3x3<float> inertia{};
    gte::ComputeMassProperties<float>(
        vertex_data.data(),
        triangle_count,
        triangles.data(),
        true, // inertia relative to center of mass
        mass,
        center_of_mass,
        inertia
    );

    return Mass_properties{
        std::abs(mass),
        glm::vec3{
            center_of_mass[0],
            center_of_mass[1],
            center_of_mass[2]
        },
        glm::mat3{
            inertia(0, 0), inertia(1, 0), inertia(2, 0),
            inertia(0, 1), inertia(1, 1), inertia(2, 1),
            inertia(0, 2), inertia(1, 2), inertia(2, 2)
        }
    };
#endif
}
#endif

#if ERHE_CAPTURE_DELAUNAY_REPRO
namespace {

// Write a self-contained reproducer for the exact input passed to
// GEO::Delaunay::set_vertices() below. Point coordinates are emitted as C99/C++
// hex float literals (exact bit-for-bit; the inexact point-location walk that
// asserts is floating-point sensitive) with the %.17g decimal value in a
// trailing comment for readability. The generated program initializes Geogram
// and issues the identical create("PDEL") / set_keeps_infinite / set_vertices
// sequence the editor uses, so it crashes standalone.
//
// make_convex_hull() runs on taskflow worker threads, so the file index is
// guarded by a mutex (no atomics, per project policy) and each input lands in
// its own file -- the input that crashes is whichever file was being written
// when the process aborted.
void write_geogram_delaunay_repro(GEO::index_t dim, GEO::index_t nb_pts, const GEO::vector<double>& points)
{
    static std::mutex  repro_mutex;
    static unsigned int repro_index = 0;
    unsigned int index = 0;
    {
        std::lock_guard<std::mutex> lock{repro_mutex};
        index = repro_index++;
    }

    char filename[64];
    std::snprintf(filename, sizeof(filename), "geogram_repro_%04u.cpp", index);
    std::FILE* file = std::fopen(filename, "wb");
    if (file == nullptr) {
        log_geogram->warn("make_convex_hull: could not open {} for Delaunay repro capture", filename);
        return;
    }

    std::fprintf(
        file,
        "// Auto-generated standalone reproducer for a GEO::Delaunay crash,\n"
        "// captured from erhe::geometry::make_convex_hull() immediately before\n"
        "// GEO::Delaunay::set_vertices(). The crash observed in the editor is a\n"
        "// geo_assert failure in GEO::Delaunay3dThread::vertex_ptr(), reached from\n"
        "// locate_inexact() during GEO::ParallelDelaunay3d::set_vertices().\n"
        "//\n"
        "// Build against the same geogram the editor links, e.g.:\n"
        "//   c++ -std=c++17 %s -I<geogram>/src -L<geogram-build>/lib -lgeogram -o repro\n"
        "// then run ./repro\n"
        "//\n"
        "// NOTE: geogram must be built with -ffp-contract=off to match the editor\n"
        "// (FMA contraction breaks its exact predicates); see the geogram section of\n"
        "// erhe's top-level CMakeLists.txt.\n"
        "\n"
        "#include <geogram/basic/assert.h>\n"
        "#include <geogram/basic/common.h>\n"
        "#include <geogram/basic/command_line.h>\n"
        "#include <geogram/basic/command_line_args.h>\n"
        "#include <geogram/delaunay/delaunay.h>\n"
        "\n"
        "static const GEO::index_t dim    = %u;\n"
        "static const GEO::index_t nb_pts = %u;\n"
        "\n"
        "// nb_pts * dim doubles, row-major (one point per line). Hex float literals\n"
        "// are exact; the trailing comment shows the %%.17g decimal value.\n"
        "static const double points[%u] = {\n",
        filename,
        static_cast<unsigned int>(dim),
        static_cast<unsigned int>(nb_pts),
        static_cast<unsigned int>(nb_pts * dim)
    );

    for (GEO::index_t v = 0; v < nb_pts; ++v) {
        std::fprintf(file, "    ");
        for (GEO::index_t c = 0; c < dim; ++c) {
            std::fprintf(file, "%a, ", points[(v * dim) + c]);
        }
        std::fprintf(file, "//");
        for (GEO::index_t c = 0; c < dim; ++c) {
            std::fprintf(file, " %.17g", points[(v * dim) + c]);
        }
        std::fprintf(file, "\n");
    }

    std::fprintf(
        file,
        "};\n"
        "\n"
        "int main()\n"
        "{\n"
        "    GEO::initialize(GEO::GEOGRAM_INSTALL_NONE);\n"
        "    // Abort (not throw) on geo_assert: the failing assert fires on geogram's\n"
        "    // own worker threads, where the default ASSERT_THROW is swallowed by the\n"
        "    // thread pool and the process would otherwise exit 0.\n"
        "    GEO::set_assert_mode(GEO::ASSERT_ABORT);\n"
        "    GEO::CmdLine::import_arg_group(\"algo\");\n"
        "    GEO::CmdLine::set_arg(\"sys:multithread\", \"true\");\n"
        "\n"
        "    GEO::Delaunay_var delaunay = GEO::Delaunay::create(GEO::coord_index_t(dim), \"PDEL\");\n"
        "    delaunay->set_keeps_infinite(true);\n"
        "    delaunay->set_vertices(nb_pts, points);\n"
        "    return 0;\n"
        "}\n"
    );

    std::fclose(file);
    log_geogram->info(
        "make_convex_hull: wrote Geogram Delaunay repro {} (nb_pts={}, dim={})",
        filename, nb_pts, dim
    );
}

} // namespace
#endif // ERHE_CAPTURE_DELAUNAY_REPRO

auto make_convex_hull(const GEO::Mesh& source, GEO::Mesh& destination) -> bool
{
    // See geogram_lock(): the (non-default) Delaunay branch below must not
    // run concurrently with other geogram algorithm invocations; the default
    // QuickHull branch is erhe code and the lock costs nothing measurable.
    const std::lock_guard<std::recursive_mutex> geogram_guard{geogram_lock()};

    try {
        const GEO::index_t nb_pts = source.vertices.nb();

        const GEO::index_t non_finite_vertex = find_non_finite_vertex(source);
        if (non_finite_vertex != GEO::NO_INDEX) {
            log_geometry->warn("make_convex_hull: refusing a point that is not finite (vertex {} of {})", non_finite_vertex, nb_pts);
            return false;
        }

        // make_convex_hull() always emits a 3D triangle mesh, so the source
        // points are read as vec3 and the hull is built in single precision.
        std::vector<glm::vec3> in_points;
        in_points.reserve(nb_pts);
        for (GEO::index_t v : source.vertices) {
            const float* p = source.vertices.single_precision_point_ptr(v);
            in_points.push_back(glm::vec3{p[0], p[1], p[2]});
        }

        // A point set with no volume has no convex hull, and geogram's
        // Delaunay has no usable answer for one: the sequential "BDEL" used
        // below warns and returns a triangulation that is not a hull, the
        // parallel "PDEL" never returns from set_vertices() (measured; see
        // doc/erhe/geogram.md). Refuse such input here, before geogram is reached.
        const erhe::math::Affine_span affine_span = erhe::math::classify_affine_span(std::span<const glm::vec3>{in_points});
        if (affine_span != erhe::math::Affine_span::volumetric) {
            log_geometry->warn(
                "make_convex_hull: refusing degenerate input ({} points, {})",
                nb_pts, erhe::math::c_str(affine_span)
            );
            return false;
        }

#if ERHE_CONVEX_HULL_USE_QUICKHULL
        // erhe QuickHull path (see ERHE_CONVEX_HULL_USE_QUICKHULL).
        erhe::math::Convex_hull hull;
        erhe::math::calculate_bounding_convex_hull(std::span<const glm::vec3>{in_points}, hull);
        if (hull.triangle_indices.empty()) {
            return false;
        }

        // QuickHull returns only the hull vertices (a subset of the input) and
        // triangles indexing into them, wound counter-clockwise viewed from
        // outside (cross(p1 - p0, p2 - p0) points outward). Hand them to Geogram
        // as a triangle mesh.
        GEO::vector<double> hull_points;
        hull_points.reserve(hull.points.size() * 3);
        for (const glm::vec3& p : hull.points) {
            hull_points.push_back(static_cast<double>(p.x));
            hull_points.push_back(static_cast<double>(p.y));
            hull_points.push_back(static_cast<double>(p.z));
        }
        GEO::vector<GEO::index_t> triangles_indices;
        triangles_indices.reserve(hull.triangle_indices.size() * 3);
        for (const std::array<size_t, 3>& tri : hull.triangle_indices) {
            triangles_indices.push_back(static_cast<GEO::index_t>(tri[0]));
            triangles_indices.push_back(static_cast<GEO::index_t>(tri[1]));
            triangles_indices.push_back(static_cast<GEO::index_t>(tri[2]));
        }
        destination.vertices.set_dimension(3);
        destination.vertices.set_double_precision();
        destination.facets.assign_triangle_mesh(3, hull_points, triangles_indices, true);
        destination.vertices.remove_isolated();
        destination.vertices.set_single_precision();
        return true;
#else
        const GEO::index_t dim = source.vertices.dimension();
        GEO::vector<double> points;
        points.reserve(nb_pts * dim);
        for (GEO::index_t v : source.vertices) {
            const float* p = source.vertices.single_precision_point_ptr(v);
            for (GEO::index_t c = 0; c < dim; ++c) {
                points.push_back(static_cast<double>(p[c]));
            }
        }
        // Sequential 3D Delaunay ("BDEL"). Passing the algorithm to create()
        // avoids mutating the process-global "algo:delaunay" CmdLine state.
        // Sequential on purpose: the parallel variant ("PDEL") requires that no
        // other geogram threads are running (CellStatusArray::resize asserts
        // !Process::is_running_threads()), which cannot be guaranteed here -
        // convex hulls are built both on the main thread (brush previews) and
        // on async operation workers while other geogram work (parallel_for in
        // mesh builds) may be in flight (see doc/erhe/geogram.md). Hull inputs are
        // small, so the parallel build bought nothing anyway.
        // NOTE: geogram MUST be built with -ffp-contract=off (see the geogram
        // section of the top-level CMakeLists.txt and doc/erhe/geogram.md);
        // otherwise FMA contraction breaks its exact predicates and this call
        // spins forever in locate_inexact() on degenerate input such as a cone's
        // coplanar base ring (ARM-only, intermittent).
        GEO::Delaunay_var delaunay = GEO::Delaunay::create(GEO::coord_index_t(dim), "BDEL");
        delaunay->set_keeps_infinite(true);
#if ERHE_CAPTURE_DELAUNAY_REPRO
        write_geogram_delaunay_repro(dim, nb_pts, points);
#endif
        delaunay->set_vertices(nb_pts, points.data());
        destination.vertices.set_dimension(dim);
        // assign_triangle_mesh() below hands over double precision points,
        // which a single precision destination (every erhe Geometry mesh is
        // one) refuses with a geo_assert.
        destination.vertices.set_double_precision();
        // Each infinite cell's finite triangle, wound outward by where the infinite vertex sits
        // (geogram's own compute_convex_hull_3d()).
        GEO::vector<GEO::index_t> triangles_indices;
        const auto add_triangle = [&triangles_indices](const GEO::index_t a, const GEO::index_t b, const GEO::index_t c) {
            triangles_indices.push_back(a);
            triangles_indices.push_back(b);
            triangles_indices.push_back(c);
        };
        for (GEO::index_t t = delaunay->nb_finite_cells(); t < delaunay->nb_cells(); ++t) {
            const GEO::index_t v0 = delaunay->cell_vertex(t, 0);
            const GEO::index_t v1 = delaunay->cell_vertex(t, 1);
            const GEO::index_t v2 = delaunay->cell_vertex(t, 2);
            const GEO::index_t v3 = delaunay->cell_vertex(t, 3);
            if (v0 == GEO::NO_INDEX) {
                add_triangle(v3, v2, v1);
            } else if (v1 == GEO::NO_INDEX) {
                add_triangle(v0, v2, v3);
            } else if (v2 == GEO::NO_INDEX) {
                add_triangle(v0, v3, v1);
            } else if (v3 == GEO::NO_INDEX) {
                add_triangle(v0, v1, v2);
            }
        }
        // Delaunay inserts in an order drawn from geogram's global random state; the hull of
        // equal points is one mesh: each triangle from its lowest vertex, triangles sorted.
        std::vector<std::array<GEO::index_t, 3>> triangles(triangles_indices.size() / 3);
        for (GEO::index_t i = 0, end = static_cast<GEO::index_t>(triangles.size()); i < end; ++i) {
            std::array<GEO::index_t, 3> triangle{triangles_indices[3 * i], triangles_indices[(3 * i) + 1], triangles_indices[(3 * i) + 2]};
            while ((triangle[0] > triangle[1]) || (triangle[0] > triangle[2])) {
                triangle = std::array<GEO::index_t, 3>{triangle[1], triangle[2], triangle[0]};
            }
            triangles[i] = triangle;
        }
        std::sort(triangles.begin(), triangles.end());
        for (GEO::index_t i = 0, end = static_cast<GEO::index_t>(triangles.size()); i < end; ++i) {
            for (GEO::index_t j = 0; j < 3; ++j) {
                triangles_indices[(3 * i) + j] = triangles[i][j];
            }
        }
        destination.facets.assign_triangle_mesh(3, points, triangles_indices, true);
        destination.vertices.remove_isolated();
        destination.vertices.set_single_precision();
        return true;
#endif // ERHE_CONVEX_HULL_USE_QUICKHULL
    } catch (const std::exception& e) {
        log_geometry->warn("make_convex_hull: failed: {}", e.what());
        return false;
    } catch (...) {
        log_geometry->warn("make_convex_hull: failed");
        return false;
    }
}

void merge_attributes(GEO::AttributesManager& dst, GEO::AttributesManager& src, GEO::index_t dst_base_element)
{
    const GEO::index_t src_element_count = src.size();
    GEO::vector<std::string> attribute_names;
    src.list_attribute_names(attribute_names);
    for (std::string& attribute_name : attribute_names) {
        GEO::AttributeStore* src_attribute_store = src.find_attribute_store(attribute_name);
        GEO::AttributeStore* dst_attribute_store = dst.find_attribute_store(attribute_name);
        if (dst_attribute_store == nullptr) {
            // A clone has the source's element type, also one geogram has no registered name for.
            dst_attribute_store = src_attribute_store->clone();
            dst_attribute_store->clear();
            dst.bind_attribute_store(attribute_name, dst_attribute_store);
        }
        const GEO::index_t new_size = dst_base_element + src_element_count;
        dst_attribute_store->resize(new_size);
        const std::size_t  element_size = src_attribute_store->element_size();
        const std::size_t  item_size    = element_size * src_attribute_store->dimension();
        const std::byte*   src_data     = static_cast<const std::byte*>(src_attribute_store->data());
              std::byte*   dst_data     = static_cast<      std::byte*>(dst_attribute_store->data());
        const std::size_t  dst_offset   = dst_base_element  * item_size;
        const std::size_t  byte_count   = src_element_count * item_size;
        if (byte_count > 0) { // the data of an empty store is null
            memcpy(dst_data + dst_offset, src_data, byte_count);
        }
    }
}

auto get_facet_tags(const GEO::Mesh& mesh) -> std::span<const uint64_t>
{
    const GEO::AttributesManager&    attributes = mesh.facets.attributes();
    const GEO::AttributeStore* const store      = attributes.find_attribute_store(c_facet_tags_attribute);
    if ((store == nullptr) || !store->elements_type_matches(typeid(uint64_t).name()) || (store->dimension() != 1) || (store->data() == nullptr)) {
        return {};
    }
    return std::span<const uint64_t>{static_cast<const uint64_t*>(store->data()), mesh.facets.nb()};
}

auto edit_facet_tags(GEO::Mesh& mesh) -> std::span<uint64_t>
{
    const GEO::Attribute<uint64_t> attribute{mesh.facets.attributes(), c_facet_tags_attribute}; // the store stays
    GEO::AttributeStore* const     store = mesh.facets.attributes().find_attribute_store(c_facet_tags_attribute);
    return std::span<uint64_t>{static_cast<uint64_t*>(store->data()), mesh.facets.nb()};
}

auto get_used_facet_tags(const std::span<const uint64_t> facet_tags) -> uint64_t
{
    uint64_t used = 0;
    for (const uint64_t tags : facet_tags) {
        used |= tags;
    }
    return used;
}

namespace {

[[nodiscard]] auto is_reflection(const GEO::mat4f& transform) -> bool
{
    return GEO::det(transform) < 0.0f;
}

// Transforms the vertices and facets of the ranges, with their attributes, in place; corners are those of the facets.
void transform_elements(
    GEO::Mesh&           mesh,
    Mesh_attributes&     attributes,
    const GEO::mat4f&    transform,
    const Element_range& vertices,
    const Element_range& facets,
    const Element_range& corners
)
{
    if (transform.is_identity()) {
        return;
    }

    for (GEO::index_t vertex = vertices.first; vertex < vertices.end; ++vertex) {
        const GEO::vec3f p           = get_pointf(mesh.vertices, vertex);
        const GEO::vec4f p_          = transform * GEO::vec4f{p.x, p.y, p.z, 1.0f};
        const GEO::vec3f transformed = GEO::vec3f{p_.x / p_.w, p_.y / p_.w, p_.z / p_.w};
        set_pointf(mesh.vertices, vertex, transformed);
    }

    // Each attribute by its Transform_mode; edge attributes do not depend on the transform.
    attributes.for_each_facet_attribute ([&](const char*, auto& attribute) { transform_attribute(attribute, transform, facets);   });
    attributes.for_each_vertex_attribute([&](const char*, auto& attribute) { transform_attribute(attribute, transform, vertices); });
    attributes.for_each_corner_attribute([&](const char*, auto& attribute) { transform_attribute(attribute, transform, corners);  });

    if (is_reflection(transform)) {
        for (GEO::index_t facet = facets.first; facet < facets.end; ++facet) {
            mesh.facets.flip(facet);
        }
        // A reflection reverses cross(N, T), so bitangent = cross(N, T) * w needs w negated.
        const auto negate_handedness = [](Attribute_present<GEO::vec4f>& tangent, const Element_range& range) {
            for (GEO::index_t key = range.first; key < range.end; ++key) {
                const std::optional<GEO::vec4f> value = tangent.try_get(key);
                if (value.has_value()) {
                    tangent.set(key, GEO::vec4f{value.value().x, value.value().y, value.value().z, -value.value().w});
                }
            }
        };
        negate_handedness(attributes.facet_tangent,  facets);
        negate_handedness(attributes.vertex_tangent, vertices);
        negate_handedness(attributes.corner_tangent, corners);
    }
}

} // anonymous namespace

void transform_mesh(
    const GEO::Mesh&  source_mesh,
    GEO::Mesh&        destination_mesh,
    Mesh_attributes&  destination_attributes,
    const GEO::mat4f& transform
)
{
    if (&source_mesh != &destination_mesh) {
        // Every attribute, custom ones too; the transform below writes the copy.
        destination_attributes.unbind();
        destination_mesh.copy(source_mesh, true);
        destination_attributes.bind();
    }
    transform_elements(
        destination_mesh,
        destination_attributes,
        transform,
        Element_range{.end = destination_mesh.vertices.nb()},
        Element_range{.end = destination_mesh.facets.nb()},
        Element_range{.end = destination_mesh.facet_corners.nb()}
    );
}

void transform_mesh(const GEO::Mesh& source_mesh, GEO::Mesh& destination_mesh, const GEO::mat4f& transform)
{
    Mesh_attributes destination_attributes{destination_mesh};
    transform_mesh(source_mesh, destination_mesh, destination_attributes, transform);
}

void transform_mesh(GEO::Mesh& mesh, const GEO::mat4f& transform)
{
    Mesh_attributes attributes{mesh};
    transform_mesh(mesh, mesh, attributes, transform);
}

namespace {

[[nodiscard]] auto has_facet_with_repeated_vertex(const GEO::Mesh& mesh) -> bool
{
    std::vector<GEO::index_t> last_facets(mesh.vertices.nb(), GEO::NO_FACET);
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            GEO::index_t& last_facet = last_facets[mesh.facet_corners.vertex(corner)];
            if (last_facet == facet) {
                return true;
            }
            last_facet = facet;
        }
    }
    return false;
}

} // anonymous namespace

void connect_facets(GEO::Mesh& mesh)
{
    if (!has_facet_with_repeated_vertex(mesh)) {
        mesh.facets.connect();
        return;
    }

    // The same connections, corner by corner: two facet edges that run in opposite directions, when each has one candidate.
    const GEO::index_t        corner_count = mesh.facet_corners.nb();
    std::vector<GEO::index_t> corner_facets       (corner_count, GEO::NO_FACET);
    std::vector<GEO::index_t> next_vertex_corners (corner_count, GEO::NO_CORNER);
    std::vector<GEO::index_t> first_vertex_corners(mesh.vertices.nb(), GEO::NO_CORNER);
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            GEO::index_t& first_corner = first_vertex_corners[mesh.facet_corners.vertex(corner)];
            corner_facets[corner]       = facet;
            next_vertex_corners[corner] = first_corner;
            first_corner                = corner;
            mesh.facet_corners.set_adjacent_facet(corner, GEO::NO_FACET);
        }
    }
    for (GEO::index_t corner = 0; corner < corner_count; ++corner) {
        if (mesh.facet_corners.adjacent_facet(corner) != GEO::NO_FACET) {
            continue;
        }
        const GEO::index_t facet           = corner_facets[corner];
        const GEO::index_t end_vertex      = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(facet, corner));
        GEO::index_t       candidate       = GEO::NO_CORNER;
        std::size_t        candidate_count = 0;
        for (GEO::index_t other = first_vertex_corners[mesh.facet_corners.vertex(corner)]; other != GEO::NO_CORNER; other = next_vertex_corners[other]) {
            if (other == corner) {
                continue;
            }
            const GEO::index_t previous = mesh.facets.prev_corner_around_facet(corner_facets[other], other);
            if ((mesh.facet_corners.vertex(previous) == end_vertex) && (mesh.facet_corners.adjacent_facet(previous) == GEO::NO_FACET)) {
                candidate = previous;
                ++candidate_count;
            }
        }
        if (candidate_count == 1) {
            mesh.facet_corners.set_adjacent_facet(corner,    corner_facets[candidate]);
            mesh.facet_corners.set_adjacent_facet(candidate, facet);
        }
    }
}

Geometry::Geometry()
    : m_mesh      {3, true}
    , m_attributes{m_mesh}
{
}

Geometry::Geometry(std::string_view name)
    : m_mesh      {3, true}
    , m_attributes{m_mesh}
    , m_name      {name}
{
}

auto Geometry::lock_content_for_edit() -> std::unique_lock<std::shared_mutex>
{
    std::unique_lock<std::shared_mutex> lock{m_content_mutex};
    ++m_content_revision;
    return lock;
}

auto Geometry::lock_content_for_read() const -> std::shared_lock<std::shared_mutex>
{
    return std::shared_lock<std::shared_mutex>{m_content_mutex};
}

auto Geometry::get_content_revision() const -> uint64_t
{
    return m_content_revision;
}

void Geometry::merge_with_transform(const Geometry& src, const GEO::mat4f& transform)
{
    const GEO::Mesh& src_mesh = src.get_mesh();
    GEO::Mesh& dst_mesh = get_mesh();
    geo_assert(src_mesh.vertices.single_precision() && dst_mesh.vertices.single_precision()); // merge_attributes() copies the positions

    // Append vertices
    const GEO::index_t src_vertex_count = src_mesh.vertices.nb();
    const GEO::index_t dst_base_vertex  = dst_mesh.vertices.create_vertices(src_vertex_count);
    log_geometry->trace("adding {} vertices - base vertex = {}", src_vertex_count, dst_base_vertex);

    get_attributes().unbind();
    //dst_mesh.vertices.unbind();
    merge_attributes(dst_mesh.vertices.attributes(), src_mesh.vertices.attributes(), dst_base_vertex);
    //dst_mesh.vertices.bind();
    get_attributes().bind();

    // Append facets
    const GEO::index_t src_facet_count = src_mesh.facets.nb();
    const GEO::index_t dst_base_corner = dst_mesh.facet_corners.nb();
    const GEO::index_t dst_base_facet  = dst_mesh.facets.nb();
    log_geometry->trace(
        "adding {} facets - base facet = {}, src facet corner count = {}, dst facet corner base = {}",
        src_facet_count, dst_base_facet, src_mesh.facet_corners.nb(), dst_base_corner
    );
    for (GEO::index_t src_facet : src_mesh.facets) {
        const GEO::index_t corner_count = src_mesh.facets.nb_corners(src_facet);
        const GEO::index_t dst_facet    = dst_mesh.facets.create_polygon(corner_count);
        log_geometry->trace("src facet {} dst_mesh facet {} with {} corners", src_facet, dst_facet, corner_count);
        for (GEO::index_t local_facet_corner = 0; local_facet_corner < corner_count; ++local_facet_corner) {
            const GEO::index_t dst_corner = dst_mesh.facets.corner(dst_facet, local_facet_corner);
            const GEO::index_t src_corner = src_mesh.facets.corner(src_facet, local_facet_corner);
            const GEO::index_t src_vertex = src_mesh.facet_corners.vertex(src_corner);
            const GEO::index_t dst_vertex = dst_base_vertex + src_vertex;
            dst_mesh.facet_corners.set_vertex(dst_corner, dst_vertex);
            log_geometry->trace(
                "    corner {} - src corner {} dst corner {} src vertex {} dst vertex {}",
                local_facet_corner,
                src_corner, dst_corner,
                src_vertex, dst_vertex
            );
        }
    }
    get_attributes().unbind();
    //dst_mesh.vertices.unbind();
    merge_attributes(dst_mesh.facets       .attributes(), src_mesh.facets       .attributes(), dst_base_facet);
    merge_attributes(dst_mesh.facet_corners.attributes(), src_mesh.facet_corners.attributes(), dst_base_corner);
    //dst_mesh.vertices.bind();
    get_attributes().bind();
    const Facet_tag_remap tag_remap = m_facet_tag_names.merge(src.m_facet_tag_names, get_used_facet_tags(src.get_facet_tags()));
    if (src.has_facet_tags()) {
        for (uint64_t& tags : edit_facet_tags(dst_mesh).subspan(dst_base_facet)) { // copied with the bits of src
            tags = tag_remap.apply(tags);
        }
    }

    // The merged elements only; before connect() below, which reads the flipped facets of a reflection.
    transform_elements(
        dst_mesh,
        get_attributes(),
        transform,
        Element_range{.first = dst_base_vertex, .end = dst_mesh.vertices.nb()},
        Element_range{.first = dst_base_facet,  .end = dst_mesh.facets.nb()},
        Element_range{.first = dst_base_corner, .end = dst_mesh.facet_corners.nb()}
    );

    // Append edges
    const GEO::index_t src_edge_count = src_mesh.edges.nb();
    const GEO::index_t dst_base_edge  = dst_mesh.edges.create_edges(src_edge_count);
    log_geometry->trace("adding {} edges - dst base edge = {}", src_edge_count, dst_base_edge);
    for (GEO::index_t src_edge : src_mesh.edges) {
        const GEO::index_t src_vertex_0 = src_mesh.edges.vertex(src_edge, 0);
        const GEO::index_t src_vertex_1 = src_mesh.edges.vertex(src_edge, 1);
        const GEO::index_t dst_vertex_0 = dst_base_vertex + src_vertex_0;
        const GEO::index_t dst_vertex_1 = dst_base_vertex + src_vertex_1;
        const GEO::index_t dst_edge     = dst_base_edge + src_edge;
        dst_mesh.edges.set_vertex(dst_edge, 0, dst_vertex_0);
        dst_mesh.edges.set_vertex(dst_edge, 1, dst_vertex_1);
        log_geometry->trace(
            "src edge {} dst edge {} vertex 0 src = {} dst = {}, vertex 1 src = {} dst = {}",
            src_edge, dst_edge,
            src_vertex_0, dst_vertex_0,
            src_vertex_1, dst_vertex_1
        );
    }
    get_attributes().unbind();
    //dst_mesh.vertices.unbind();
    merge_attributes(dst_mesh.edges.attributes(), src_mesh.edges.attributes(), dst_base_edge);
    //dst_mesh.vertices.bind();
    get_attributes().bind();

    connect_facets(dst_mesh);
}

void transform(const Geometry& source, Geometry& destination, const GEO::mat4f& transform)
{
    destination.copy_with_transform(source, transform);
}

void Geometry::copy_with_transform(const Geometry& source, const GEO::mat4f& transform)
{
    // Breadcrumb: a stall in the element-wise copy (or in the connectivity
    // copy below) must not be misattributed to the previous pipeline phase.
    erhe::log::set_breadcrumb("geometry: copy_with_transform");

    // TODO add m_mesh.clear(false, false) ?
    transform_mesh(source.get_mesh(), m_mesh, m_attributes, transform);

    if (&source != this) {
        m_name                = source.get_name();
        m_facet_tag_names     = source.m_facet_tag_names;
        m_vertex_to_corners   = source.m_vertex_to_corners;
        m_corner_to_facet     = source.m_corner_to_facet;
        m_edge_to_facets      = source.m_edge_to_facets;
        m_vertex_to_edges     = source.m_vertex_to_edges;
        m_corner_to_edge      = source.m_corner_to_edge;
    }
    if (is_reflection(transform)) {
        // The corners of each facet are reversed: the tables that name corners are rebuilt; the edges keep their numbers.
        if (has_connectivity()) {
            update_connectivity();
        }
        if (has_edge_connectivity()) {
            const bool restored = restore_edge_connectivity();
            ERHE_VERIFY(restored);
        }
    }
}

namespace {

auto get_attributes_byte_count(const GEO::AttributesManager& attributes) -> std::size_t
{
    GEO::vector<std::string> names;
    attributes.list_attribute_names(names);
    std::size_t byte_count = 0;
    for (const std::string& name : names) {
        const GEO::AttributeStore* const store = attributes.find_attribute_store(name);
        if (store != nullptr) {
            byte_count += static_cast<std::size_t>(store->capacity()) * store->element_size() * static_cast<std::size_t>(store->dimension());
        }
    }
    return byte_count;
}

} // anonymous namespace

auto Geometry::get_byte_count() const -> std::size_t
{
    constexpr std::size_t index_size = sizeof(GEO::index_t);
    std::size_t byte_count = 0;
    byte_count += get_attributes_byte_count(m_mesh.vertices.attributes());
    byte_count += get_attributes_byte_count(m_mesh.facets.attributes());
    byte_count += get_attributes_byte_count(m_mesh.facet_corners.attributes());
    byte_count += get_attributes_byte_count(m_mesh.edges.attributes());
    // Geogram keeps the index stores private: counted by element count.
    byte_count += static_cast<std::size_t>(m_mesh.facet_corners.nb()) * 2 * index_size; // corner vertex, adjacent facet
    byte_count += static_cast<std::size_t>(m_mesh.edges.nb()) * 2 * index_size;         // edge vertices
    if (!m_mesh.facets.are_simplices()) {
        byte_count += (static_cast<std::size_t>(m_mesh.facets.nb()) + 1) * index_size;  // facet start corners
    }
    byte_count += m_vertex_to_corners.get_byte_count();
    byte_count += m_edge_to_facets.get_byte_count();
    byte_count += m_vertex_to_edges.get_byte_count();
    byte_count += (m_corner_to_facet.capacity() + m_corner_to_edge.capacity()) * index_size;
    return byte_count;
}

auto Geometry::get_name() const -> const std::string&
{
    return m_name;
}

auto Geometry::get_mesh() -> GEO::Mesh&
{
    return m_mesh;
}

auto Geometry::get_mesh() const -> const GEO::Mesh&
{
    return m_mesh;
}

void Index_lists::begin_count(const std::size_t key_count)
{
    m_offsets.assign(key_count + 1, 0); // capacity kept
    m_indices.clear();
}

void Index_lists::begin_fill()
{
    // Counts become start offsets: m_offsets[k + 1] held the count of key k.
    for (std::size_t i = 1, end = m_offsets.size(); i < end; ++i) {
        m_offsets[i] += m_offsets[i - 1];
    }
    m_indices.resize(m_offsets.empty() ? 0 : m_offsets.back());
    m_cursors.assign(m_offsets.begin(), m_offsets.end());
}

void Index_lists::clear()
{
    m_offsets.clear();
    m_indices.clear();
    m_cursors.clear();
}

auto Geometry::get_vertex_corners(GEO::index_t vertex) const -> std::span<const GEO::index_t>
{
    // Out of range means the connectivity tables were never built for this
    // mesh state (process_flag_connect) - abort loudly instead of indexing
    // out of bounds (debug-STL fastfail / silent corruption in release).
    ERHE_VERIFY(vertex < m_vertex_to_corners.size());
    return m_vertex_to_corners.get(vertex);
}

auto Geometry::get_vertex_edges(GEO::index_t vertex) const -> std::span<const GEO::index_t>
{
    ERHE_VERIFY(vertex < m_vertex_to_edges.size());
    return m_vertex_to_edges.get(vertex);
}

auto Geometry::get_corner_facet(GEO::index_t corner) const -> GEO::index_t
{
    ERHE_VERIFY(corner < m_corner_to_facet.size());
    return m_corner_to_facet[corner];
}

auto Geometry::get_edge_facets(GEO::index_t edge) const -> std::span<const GEO::index_t>
{
    ERHE_VERIFY(edge < m_edge_to_facets.size());
    return m_edge_to_facets.get(edge);
}

auto Geometry::get_corner_edge(GEO::index_t corner) const -> GEO::index_t
{
    ERHE_VERIFY(corner < m_corner_to_edge.size());
    return m_corner_to_edge[corner];
}

auto Geometry::has_connectivity() const -> bool
{
    return
        (m_vertex_to_corners.size() == m_mesh.vertices.nb()) &&
        (m_corner_to_facet.size()   == m_mesh.facet_corners.nb());
}

auto Geometry::has_edge_connectivity() const -> bool
{
    return
        (m_mesh.edges.nb() > 0) &&
        (m_edge_to_facets.size()  == m_mesh.edges.nb()) &&
        (m_vertex_to_edges.size() == m_mesh.vertices.nb()) &&
        (m_corner_to_edge.size()  == m_mesh.facet_corners.nb());
}

auto Geometry::get_edge(const GEO::index_t v0, const GEO::index_t v1) const -> GEO::index_t
{
    ERHE_VERIFY(v0 != v1);
    const GEO::index_t lo = std::min(v0, v1);
    const GEO::index_t hi = std::max(v0, v1);
    // build_edges() lists every edge at both of its vertices, so the edge of
    // the pair is the edge of vertex lo whose other end is hi; the list holds
    // that vertex's own edges only (its valence). Before build_edges(), or
    // once the mesh has changed under the tables, there is no edge to find.
    if (!has_edge_connectivity()) {
        return GEO::NO_EDGE;
    }
    for (const GEO::index_t edge : m_vertex_to_edges.get(lo)) {
        const GEO::index_t e0 = m_mesh.edges.vertex(edge, 0);
        const GEO::index_t e1 = m_mesh.edges.vertex(edge, 1);
        if (((e0 == lo) && (e1 == hi)) || ((e0 == hi) && (e1 == lo))) {
            return edge;
        }
    }
    return GEO::NO_EDGE;
}

auto Geometry::get_attributes() -> Mesh_attributes&
{
    return m_attributes;
}

auto Geometry::get_attributes() const -> const Mesh_attributes&
{
    return m_attributes;
}

auto Geometry::has_facet_tags() const -> bool
{
    return !get_facet_tags().empty();
}

auto Geometry::get_facet_tags() const -> std::span<const uint64_t>
{
    return erhe::geometry::get_facet_tags(m_mesh);
}

auto Geometry::get_facet_tag_names() const -> const Facet_tag_names&
{
    return m_facet_tag_names;
}

auto Geometry::get_facet_tag_names() -> Facet_tag_names&
{
    return m_facet_tag_names;
}

auto Geometry::add_facet_tag(const Element_range& facets, const std::string_view name) -> uint64_t
{
    ERHE_VERIFY((facets.first <= facets.end) && (facets.end <= m_mesh.facets.nb()));
    const uint64_t mask = m_facet_tag_names.add(name);
    if ((mask != 0) && (facets.first < facets.end)) {
        for (uint64_t& tags : edit_facet_tags(m_mesh).subspan(facets.first, facets.end - facets.first)) {
            tags |= mask;
        }
    }
    return mask;
}

auto Geometry::add_facet_tag(const std::span<const GEO::index_t> facets, const std::string_view name) -> uint64_t
{
    const uint64_t mask = m_facet_tag_names.add(name);
    if (mask != 0) {
        const std::span<uint64_t> tags = edit_facet_tags(m_mesh);
        for (const GEO::index_t facet : facets) {
            tags[facet] |= mask;
        }
    }
    return mask;
}

void Geometry::clear_facet_tags()
{
    if (has_facet_tags()) {
        m_mesh.facets.attributes().delete_attribute_store(c_facet_tags_attribute);
    }
    m_facet_tag_names.clear();
}

void Geometry::set_name(std::string_view name)
{
    m_name = std::string{name};
}

auto Geometry::get_edge_sharpness(const GEO::index_t v0, const GEO::index_t v1) const -> float
{
    const GEO::index_t edge = get_edge(v0, v1);
    if (edge == GEO::NO_EDGE) {
        return 0.0f;
    }
    return m_attributes.edge_sharpness.try_get(edge).value_or(0.0f);
}

void Geometry::set_edge_sharpness(const GEO::index_t v0, const GEO::index_t v1, const float sharpness)
{
    const GEO::index_t edge = get_edge(v0, v1);
    if (edge == GEO::NO_EDGE) {
        return;
    }
    m_attributes.edge_sharpness.set(edge, sharpness);
}

void Geometry::clear_edge_sharpness(const GEO::index_t v0, const GEO::index_t v1)
{
    const GEO::index_t edge = get_edge(v0, v1);
    if (edge == GEO::NO_EDGE) {
        return;
    }
    m_attributes.edge_sharpness.unset(edge);
}

void Geometry::build_edges()
{
    ERHE_PROFILE_FUNCTION();

    // Geogram's edges.clear() keeps attribute bindings but wipes the values,
    // and the rebuild below may enumerate edges in a different order. Edge
    // identity is the canonical vertex pair (vertex indices are not touched
    // here), so snapshot present sharpness values by vertex pair and reapply
    // after the rebuild. Member scratch: no steady-state allocation once the
    // high-water capacity is reached.
    m_edge_sharpness_scratch.clear();
    for (GEO::index_t edge : m_mesh.edges) {
        const std::optional<float> sharpness = m_attributes.edge_sharpness.try_get(edge);
        if (sharpness.has_value()) {
            const GEO::index_t a = m_mesh.edges.vertex(edge, 0);
            const GEO::index_t b = m_mesh.edges.vertex(edge, 1);
            m_edge_sharpness_scratch.emplace_back(std::min(a, b), std::max(a, b), sharpness.value());
        }
    }

    m_mesh.edges.clear();

    // Edge numbering: first the shared edges - one per vertex pair that some
    // facet traverses from the lower to the higher vertex - in order of their
    // first such traversal; then the remaining pairs (traversed only from the
    // higher to the lower vertex) in order of their first traversal. Two
    // facets traversing a pair in the same direction (a winding flip between
    // them) share the one edge.
    //
    // The facet edges are enumerated once in facet / corner order, grouped by
    // their lower vertex with a stable counting sort (a vertex's bucket keeps
    // traversal order), and the equal vertex pairs of a bucket are found by a
    // scan of the bucket, which holds that vertex's facet edges only. Nothing
    // is allocated per edge and nothing is kept beyond the edge tables:
    // get_edge() searches m_vertex_to_edges.
    const GEO::index_t vertex_count = m_mesh.vertices.nb();
    const GEO::index_t corner_count = m_mesh.facet_corners.nb();
    std::vector<GEO::index_t> facet_edge_lo;      // per facet edge, in traversal order
    std::vector<GEO::index_t> facet_edge_hi;
    std::vector<GEO::index_t> facet_edge_corner;  // the corner the facet edge starts at
    std::vector<uint8_t>      facet_edge_forward; // 1 when traversed from lo to hi
    std::vector<GEO::index_t> bucket_offsets;     // vertex_count + 1
    std::vector<GEO::index_t> bucket_entries;     // facet edge indices, grouped by lo
    std::vector<GEO::index_t> facet_edge_group;   // per facet edge: its vertex pair group
    std::vector<GEO::index_t> group_lo;           // per group (unique vertex pair)
    std::vector<GEO::index_t> group_hi;
    std::vector<GEO::index_t> group_edge;
    {
        ERHE_PROFILE_SCOPE("build_edges: enumerate");
        facet_edge_lo     .reserve(corner_count);
        facet_edge_hi     .reserve(corner_count);
        facet_edge_corner .reserve(corner_count);
        facet_edge_forward.reserve(corner_count);
        for (GEO::index_t facet : m_mesh.facets) {
            const GEO::index_t facet_corner_count = m_mesh.facets.nb_corners(facet);
            for (GEO::index_t local_facet_corner = 0; local_facet_corner < facet_corner_count; ++local_facet_corner) {
                const GEO::index_t corner      = m_mesh.facets.corner(facet, local_facet_corner);
                const GEO::index_t next_corner = m_mesh.facets.corner(facet, (local_facet_corner + 1) % facet_corner_count);
                ERHE_VERIFY(next_corner == m_mesh.facets.next_corner_around_facet(facet, corner));
                const GEO::index_t a           = m_mesh.facet_corners.vertex(corner);
                const GEO::index_t b           = m_mesh.facet_corners.vertex(next_corner);
                ERHE_VERIFY(a != b);
                facet_edge_lo     .push_back(std::min(a, b));
                facet_edge_hi     .push_back(std::max(a, b));
                facet_edge_corner .push_back(corner);
                facet_edge_forward.push_back((a < b) ? uint8_t{1} : uint8_t{0});
            }
        }
    }
    const GEO::index_t facet_edge_count = static_cast<GEO::index_t>(facet_edge_lo.size());
    {
        ERHE_PROFILE_SCOPE("build_edges: group pairs");
        bucket_offsets.assign(static_cast<std::size_t>(vertex_count) + 1, 0);
        for (GEO::index_t i = 0; i < facet_edge_count; ++i) {
            ++bucket_offsets[static_cast<std::size_t>(facet_edge_lo[i]) + 1];
        }
        for (GEO::index_t v = 0; v < vertex_count; ++v) {
            bucket_offsets[static_cast<std::size_t>(v) + 1] += bucket_offsets[v];
        }
        bucket_entries.resize(facet_edge_count);
        {
            std::vector<GEO::index_t> cursors{bucket_offsets.begin(), bucket_offsets.end() - 1};
            for (GEO::index_t i = 0; i < facet_edge_count; ++i) {
                bucket_entries[cursors[facet_edge_lo[i]]++] = i;
            }
        }
        facet_edge_group.resize(facet_edge_count);
        group_lo.reserve((facet_edge_count / 2) + 1);
        group_hi.reserve((facet_edge_count / 2) + 1);
        for (GEO::index_t v = 0; v < vertex_count; ++v) {
            const GEO::index_t begin       = bucket_offsets[v];
            const GEO::index_t end         = bucket_offsets[static_cast<std::size_t>(v) + 1];
            const GEO::index_t first_group = static_cast<GEO::index_t>(group_hi.size());
            for (GEO::index_t slot = begin; slot < end; ++slot) {
                const GEO::index_t facet_edge = bucket_entries[slot];
                const GEO::index_t hi         = facet_edge_hi[facet_edge];
                GEO::index_t       group      = GEO::NO_INDEX;
                for (GEO::index_t g = first_group, g_end = static_cast<GEO::index_t>(group_hi.size()); g < g_end; ++g) {
                    if (group_hi[g] == hi) {
                        group = g;
                        break;
                    }
                }
                if (group == GEO::NO_INDEX) {
                    group = static_cast<GEO::index_t>(group_hi.size());
                    group_lo.push_back(v);
                    group_hi.push_back(hi);
                }
                facet_edge_group[facet_edge] = group;
            }
        }
    }
    const GEO::index_t edge_count = static_cast<GEO::index_t>(group_hi.size());
    {
        ERHE_PROFILE_SCOPE("build_edges: number edges");
        group_edge.assign(edge_count, GEO::NO_EDGE);
        GEO::index_t next_edge = 0;
        for (GEO::index_t i = 0; i < facet_edge_count; ++i) {
            const GEO::index_t group = facet_edge_group[i];
            if ((facet_edge_forward[i] != 0) && (group_edge[group] == GEO::NO_EDGE)) {
                group_edge[group] = next_edge++;
            }
        }
        for (GEO::index_t i = 0; i < facet_edge_count; ++i) {
            const GEO::index_t group = facet_edge_group[i];
            if (group_edge[group] == GEO::NO_EDGE) {
                group_edge[group] = next_edge++;
            }
        }
        ERHE_VERIFY(next_edge == edge_count);
        // The edges were cleared above, so the new ones start at index 0;
        // one create call resizes every edge attribute store once.
        const GEO::index_t first_edge = (edge_count > 0) ? m_mesh.edges.create_edges(edge_count) : 0;
        ERHE_VERIFY(first_edge == 0);
        for (GEO::index_t group = 0; group < edge_count; ++group) {
            m_mesh.edges.set_vertex(group_edge[group], 0, group_lo[group]);
            m_mesh.edges.set_vertex(group_edge[group], 1, group_hi[group]);
        }
    }
    {
    ERHE_PROFILE_SCOPE("build_edges: edge_to_facets");
    // Each vertex lists its edges in edge index order.
    m_vertex_to_edges.begin_count(vertex_count);
    for (GEO::index_t edge = 0; edge < edge_count; ++edge) {
        m_vertex_to_edges.count(m_mesh.edges.vertex(edge, 0));
        m_vertex_to_edges.count(m_mesh.edges.vertex(edge, 1));
    }
    m_vertex_to_edges.begin_fill();
    for (GEO::index_t edge = 0; edge < edge_count; ++edge) {
        m_vertex_to_edges.add(m_mesh.edges.vertex(edge, 0), edge);
        m_vertex_to_edges.add(m_mesh.edges.vertex(edge, 1), edge);
    }

    m_corner_to_edge.resize(corner_count); // capacity kept
    m_edge_to_facets.begin_count(edge_count);
    for (GEO::index_t i = 0; i < facet_edge_count; ++i) {
        const GEO::index_t edge = group_edge[facet_edge_group[i]];
        m_corner_to_edge[facet_edge_corner[i]] = edge;
        m_edge_to_facets.count(edge);
    }
    m_edge_to_facets.begin_fill();
    for (GEO::index_t facet : m_mesh.facets) {
        for (GEO::index_t corner : m_mesh.facets.corners(facet)) {
            m_edge_to_facets.add(m_corner_to_edge[corner], facet);
        }
    }
    }

    // Reapply snapshotted edge sharpness values (see snapshot at the top).
    // An edge whose vertex pair no longer exists (facet changes between
    // build_edges() calls) silently drops its value.
    for (const std::tuple<GEO::index_t, GEO::index_t, float>& entry : m_edge_sharpness_scratch) {
        const GEO::index_t edge = get_edge(std::get<0>(entry), std::get<1>(entry));
        if (edge != GEO::NO_EDGE) {
            m_attributes.edge_sharpness.set(edge, std::get<2>(entry));
        }
    }
}

void Geometry::process(const Geometry_process_parameters& parameters)
{
    // No geogram_lock() here: every step below is mesh-local - erhe code,
    // GEO::MeshFacets::connect / delete_elements / create_polygon
    // (mesh.cpp), GEO::Geom::mesh_facet_normal (mesh_geometry.cpp) and
    // attribute access (attributes.cpp, per-store spinlocks), none of which
    // holds a parallel_for, a progress task or process-global state - except
    // the atlas step, which takes the lock itself around its Geogram branch
    // (generate_mesh_atlas_texture_coordinates). Audited at the geogram pin
    // erhe-2026-09-21; repeat the audit when a step is added or the pin
    // moves. Holding the lock for the whole function serialized the brush
    // and async mesh builds of every worker thread.

    ERHE_PROFILE_FUNCTION();

    const uint64_t flags = parameters.flags;
    //GEO::mesh_reorder(m_mesh);

    // Breadcrumbs localize which mesh-processing step a spinning thread is
    // stuck in. update_connectivity()/build_extra_connectivity() and the
    // smoothing steps walk corner rings and can loop on degenerate /
    // non-manifold geometry. See doc/erhe/geogram.md.
    erhe::log::set_breadcrumb("geometry: process");

    if (flags & process_flag_connect) {
        const operation::Scoped_phase_timer phase_timer{"process_connect"};
        ERHE_PROFILE_SCOPE("process: connect_facets");
        connect_facets(m_mesh);
    }

    if (flags & process_flag_merge_coplanar_neighbors) {
        const operation::Scoped_phase_timer phase_timer{"process_merge_coplanar"};
        ERHE_PROFILE_SCOPE("process: merge_coplanar + update_connectivity");
        merge_coplanar_neighbors();
        update_connectivity();
        build_edges();
    } else if (flags & process_flag_build_edges) {
        const operation::Scoped_phase_timer phase_timer{"process_edges"};
        ERHE_PROFILE_SCOPE("process: update_connectivity + build_edges");
        update_connectivity();
        build_edges();
    }

    if (flags & process_flag_compute_smooth_vertex_normals) {
        const operation::Scoped_phase_timer phase_timer{"process_smooth_normals"};
        ERHE_PROFILE_SCOPE("process: compute_smooth_vertex_normals");
        compute_mesh_vertex_normal_smooth(m_mesh, m_attributes);
    }
    if (flags & process_flag_compute_facet_centroids) {
        const operation::Scoped_phase_timer phase_timer{"process_facet_centroids"};
        ERHE_PROFILE_SCOPE("process: compute_facet_centroids");
        compute_facet_centroids(m_mesh, m_attributes);
    }
    if (flags & process_flag_generate_facet_texture_coordinates) {
        const operation::Scoped_phase_timer phase_timer{"process_facet_texcoords"};
        ERHE_PROFILE_SCOPE("process: generate_facet_texture_coordinates");
        generate_mesh_facet_texture_coordinates(parameters.facet_texcoord_usage_index);
    }
    if (flags & process_flag_generate_atlas_texture_coordinates) {
        const operation::Scoped_phase_timer phase_timer{"process_atlas"};
        ERHE_PROFILE_SCOPE("process: generate_atlas_texture_coordinates");
        // mesh_make_atlas() mutates attribute stores, so m_attributes must be
        // unbound across the call; the core rebinds before writing UVs back.
        // Projection keeps each flat face undistorted; xatlas packs the charts.
        m_attributes.unbind();
        erhe::geometry::operation::generate_mesh_atlas_texture_coordinates(
            m_mesh,
            m_attributes,
            parameters.atlas_texcoord_usage_index,
            static_cast<double>(parameters.atlas_hard_angle_threshold),
            erhe::geometry::operation::Atlas_parameterizer::projection,
            erhe::geometry::operation::Atlas_packer::xatlas
        );
    }
    if (flags & process_flag_generate_tangents_ortho) {
        const operation::Scoped_phase_timer phase_timer{"process_tangents"};
        ERHE_PROFILE_SCOPE("process: compute_mesh_tangents (ortho)");
        compute_mesh_tangents(m_mesh, {.orthonormalize = true, .make_facets_flat = false, .texcoord_usage_index = parameters.tangent_texcoord_usage_index});
    } else
    if (flags & process_flag_generate_tangents) {
        const operation::Scoped_phase_timer phase_timer{"process_tangents"};
        ERHE_PROFILE_SCOPE("process: compute_mesh_tangents");
        compute_mesh_tangents(m_mesh, {.orthonormalize = false, .make_facets_flat = false, .texcoord_usage_index = parameters.tangent_texcoord_usage_index});
    }
    if (flags & process_flag_debug_trace) {
        debug_trace();
    }

#if ERHE_DEBUG_VALIDATE_GEOMETRY
    // Catch + name a mesh corrupted during (concurrent) processing, the moment
    // it happens, so we do not have to wait for that geometry's thumbnail to
    // hang in build_polygon_fill(). See doc/erhe/geogram.md.
    // OFF by default: validating here on the worker perturbs the race.
    const Mesh_structure_check check = validate_mesh_structure(m_mesh);
    if (!check.ok()) {
        log_geometry->error(
            "MESH CORRUPT after process(): geometry '{}' error={} facets={} verts={} corners={} "
            "bad_facet={} bad_facet_corner_count={} corner_sum={} -- intermittent-hang culprit; "
            "see doc/erhe/geogram.md",
            m_name, c_str(check.error), check.facet_count, check.vertex_count, check.corner_count,
            check.bad_facet, check.bad_facet_corner_count, check.corner_sum
        );
    }
#endif
}

void Geometry::generate_mesh_facet_texture_coordinates(const std::size_t usage_index)
{
    erhe::geometry::generate_mesh_facet_texture_coordinates(m_mesh, m_attributes, usage_index);
}

void build_extra_connectivity(
    GEO::Mesh&                 mesh,
    Index_lists&               vertex_to_corners,
    std::vector<GEO::index_t>& corner_to_facet
)
{
    const GEO::index_t corner_count = mesh.facet_corners.nb();
    const GEO::index_t vertex_count = mesh.vertices.nb();
    corner_to_facet.resize(corner_count);
    vertex_to_corners.begin_count(vertex_count);
    for (GEO::index_t corner : mesh.facet_corners) {
        vertex_to_corners.count(mesh.facet_corners.vertex(corner));
    }
    vertex_to_corners.begin_fill();
    for (GEO::index_t corner : mesh.facet_corners) {
        vertex_to_corners.add(mesh.facet_corners.vertex(corner), corner);
        corner_to_facet[corner] = GEO::NO_INDEX;
    }
    for (GEO::index_t facet : mesh.facets) {
        for (GEO::index_t corner : mesh.facets.corners(facet)) {
            corner_to_facet[corner] = facet;
        }
    }

    // Fan order: the corners of a vertex are ordered so that consecutive
    // corners share an edge. Walking from a corner to the next one crosses
    // the corner's previous facet edge (prev vertex -> vertex): the next
    // corner is the one whose next vertex is this corner's prev vertex. A
    // closed fan (interior vertex) starts at the vertex's first corner. An
    // open fan (boundary vertex) starts at the corner that no other corner
    // of the fan leads to - the corner whose previous edge in fan order is a
    // boundary edge - so the whole fan comes out in one sweep. A vertex with
    // several fans (non-manifold) gets them one after another.
    class Vertex_corner_info
    {
    public:
        GEO::index_t corner     {GEO::NO_INDEX};
        GEO::index_t prev_vertex{GEO::NO_INDEX};
        GEO::index_t next_vertex{GEO::NO_INDEX};
        bool         placed     {false};
    };

    std::vector<Vertex_corner_info> vertex_corner_infos;
    vertex_corner_infos.reserve(20);

    for (GEO::index_t vertex : mesh.vertices) {
        const std::span<GEO::index_t> vertex_corners = vertex_to_corners.get_mutable(vertex);
        if (vertex_corners.size() < 2) {
            continue;
        }
        vertex_corner_infos.clear();

        // for each corner, find the matching facet, and record what are prev and next vertices in that facet
        for (GEO::index_t vertex_corner : vertex_corners) {
            const GEO::index_t facet              = corner_to_facet[vertex_corner];
            const GEO::index_t facet_corner_count = mesh.facets.nb_corners(facet);
            for (GEO::index_t local_facet_corner = 0; local_facet_corner < facet_corner_count; ++local_facet_corner) {
                const GEO::index_t facet_corner = mesh.facets.corner(facet, local_facet_corner);
                if (facet_corner == vertex_corner) {
                    const GEO::index_t prev_facet_corner = mesh.facets.corner(facet, (local_facet_corner + facet_corner_count - 1) % facet_corner_count);
                    const GEO::index_t next_facet_corner = mesh.facets.corner(facet, (local_facet_corner + 1) % facet_corner_count);
                    vertex_corner_infos.push_back(
                        Vertex_corner_info{
                            .corner      = vertex_corner,
                            .prev_vertex = mesh.facet_corners.vertex(prev_facet_corner),
                            .next_vertex = mesh.facet_corners.vertex(next_facet_corner),
                            .placed      = false
                        }
                    );
                    break;
                }
            }
        }

        const std::size_t info_count = vertex_corner_infos.size();
        std::size_t       out_slot   = 0;
        while (out_slot < info_count) {
            // Fan start: the first unplaced corner no unplaced corner leads to;
            // the first unplaced corner when every one is led to (closed fan).
            std::size_t start = info_count;
            std::size_t first_unplaced = info_count;
            for (std::size_t candidate = 0; candidate < info_count; ++candidate) {
                const Vertex_corner_info& candidate_info = vertex_corner_infos[candidate];
                if (candidate_info.placed) {
                    continue;
                }
                if (first_unplaced == info_count) {
                    first_unplaced = candidate;
                }
                bool led_to = false;
                for (std::size_t other = 0; other < info_count; ++other) {
                    const Vertex_corner_info& other_info = vertex_corner_infos[other];
                    if ((other != candidate) && !other_info.placed && (other_info.prev_vertex == candidate_info.next_vertex)) {
                        led_to = true;
                        break;
                    }
                }
                if (!led_to) {
                    start = candidate;
                    break;
                }
            }
            if (start == info_count) {
                start = first_unplaced;
            }

            // Sweep the fan from its start.
            std::size_t current = start;
            while (current != info_count) {
                Vertex_corner_info& current_info = vertex_corner_infos[current];
                current_info.placed = true;
                vertex_corners[out_slot++] = current_info.corner;
                std::size_t next = info_count;
                for (std::size_t candidate = 0; candidate < info_count; ++candidate) {
                    const Vertex_corner_info& candidate_info = vertex_corner_infos[candidate];
                    if (!candidate_info.placed && (candidate_info.next_vertex == current_info.prev_vertex)) {
                        next = candidate;
                        break;
                    }
                }
                current = next;
            }
        }
    }
}

auto Geometry::restore_edge_connectivity() -> bool
{
    const GEO::index_t edge_count = m_mesh.edges.nb();
    const GEO::index_t vertex_count = m_mesh.vertices.nb();
    m_vertex_to_edges.begin_count(vertex_count);
    for (const GEO::index_t edge : m_mesh.edges) {
        const GEO::index_t a = m_mesh.edges.vertex(edge, 0);
        const GEO::index_t b = m_mesh.edges.vertex(edge, 1);
        if ((a >= vertex_count) || (b >= vertex_count) || (a == b)) {
            return false;
        }
        m_vertex_to_edges.count(a);
        m_vertex_to_edges.count(b);
    }
    m_vertex_to_edges.begin_fill();
    for (const GEO::index_t edge : m_mesh.edges) {
        m_vertex_to_edges.add(m_mesh.edges.vertex(edge, 0), edge);
        m_vertex_to_edges.add(m_mesh.edges.vertex(edge, 1), edge);
    }

    m_corner_to_edge.resize(m_mesh.facet_corners.nb());
    m_edge_to_facets.begin_count(edge_count);
    for (const GEO::index_t facet : m_mesh.facets) {
        for (const GEO::index_t corner : m_mesh.facets.corners(facet)) {
            const GEO::index_t next = m_mesh.facets.next_corner_around_facet(facet, corner);
            const GEO::index_t a = m_mesh.facet_corners.vertex(corner);
            const GEO::index_t b = m_mesh.facet_corners.vertex(next);
            if ((a >= vertex_count) || (b >= vertex_count) || (a == b)) {
                return false;
            }
            const std::span<const GEO::index_t> edges = m_vertex_to_edges.get(a);
            const auto edge = std::ranges::find_if(edges, [this, b](const GEO::index_t candidate) {
                return (m_mesh.edges.vertex(candidate, 0) == b) || (m_mesh.edges.vertex(candidate, 1) == b);
            });
            if (edge == edges.end()) {
                return false;
            }
            m_corner_to_edge[corner] = *edge;
            m_edge_to_facets.count(*edge);
        }
    }
    m_edge_to_facets.begin_fill();
    for (const GEO::index_t facet : m_mesh.facets) {
        for (const GEO::index_t corner : m_mesh.facets.corners(facet)) {
            m_edge_to_facets.add(m_corner_to_edge[corner], facet);
        }
    }
    return true;
}

void Geometry::update_connectivity()
{
    ERHE_PROFILE_FUNCTION();

    build_extra_connectivity(m_mesh, m_vertex_to_corners, m_corner_to_facet);
}


void Geometry::collect_corners_from_facet(Edge_collapse_context& context, GEO::index_t facet, std::optional<GEO::index_t> trigger_vertex)
{
    context.facets_to_delete.push_back(facet);

    const GEO::index_t corner_count = m_mesh.facets.nb_corners(facet);

    GEO::index_t corner_rotation = 0;
    if (trigger_vertex.has_value()) {
        for (GEO::index_t local_facet_corner = 0; local_facet_corner < corner_count; ++local_facet_corner) {
            const GEO::index_t corner = m_mesh.facets.corner(facet, local_facet_corner);
            const GEO::index_t vertex = m_mesh.facet_corners.vertex(corner);
            if (vertex == trigger_vertex.value()) {
                // log_geometry->debug("Found trigger vertex {} from local corner {}", vertex, local_facet_corner);
                corner_rotation = local_facet_corner;
                break;
            }
        }
    }

    for (GEO::index_t local_facet_corner_ = 0; local_facet_corner_ < corner_count; ++local_facet_corner_) {
        const GEO::index_t local_facet_corner = (local_facet_corner_ + corner_rotation) % corner_count;
        const GEO::index_t local_edge         = local_facet_corner;
        const GEO::index_t corner             = m_mesh.facets.corner(facet, local_facet_corner);
        const GEO::index_t vertex             = m_mesh.facet_corners.vertex(corner);
        const GEO::index_t adjacent_facet     = m_mesh.facets.adjacent(facet, local_edge);
        if (!context.is_edge_facet(adjacent_facet)) {
            // log_geometry->trace("Add vertex {} corner {} from facet {}", vertex, corner, facet);
            context.merged_face_corners.push_back(vertex);
        } else {
            if (!context.is_started(adjacent_facet)) {
                // log_geometry->trace("Edge vertex {} corner {} from facet {} -> adjacent facet {} call", vertex, corner, facet, adjacent_facet);
                collect_corners_from_facet(context, adjacent_facet, vertex);
            }
            // else {
            //     log_geometry->trace("Edge vertex {} corner {} from facet {} -> adjacent facet {} already done", vertex, corner, facet, adjacent_facet);
            // }
        }
    }
}

void Geometry::merge_coplanar_neighbors()
{
    constexpr float epsilon = 0.99f;

    std::vector<GEO::index_t> edges_to_merge;
    for (GEO::index_t edge : m_mesh.edges) {
        std::optional<GEO::vec3f> reference_normal;
        bool can_merge = true;
        for (GEO::index_t facet : m_edge_to_facets.get(edge)) {
            GEO::vec3f facet_normal = mesh_facet_normalf(m_mesh, facet);
            if (!reference_normal.has_value()) {
                reference_normal = facet_normal;
                continue;
            }
            float dp = GEO::dot(reference_normal.value(), facet_normal);
            if (dp < epsilon) {
                can_merge = false;
                break;
            }
        }

        if (can_merge) {
            edges_to_merge.push_back(edge);
        }
    }

    // {
    //     std::stringstream ss;
    //     ss << fmt::format("Found {} mergable edges:", edges_to_merge.size());
    //     for (GEO::index_t edge : edges_to_merge) {
    //         ss << " " << edge;
    //     }
    //     log_geometry->debug(ss.str());
    // }

    GEO::vector<GEO::index_t> facets_to_delete;
    std::vector<std::vector<GEO::index_t>> new_facets;
    for (GEO::index_t edge : edges_to_merge) {
        Edge_collapse_context context{
            .edge             = edge,
            .v0               = m_mesh.edges.vertex(edge, 0),
            .v1               = m_mesh.edges.vertex(edge, 1),
            .facets_to_delete = facets_to_delete,
            .edge_facets      = m_edge_to_facets.get(edge)
        };
        ERHE_VERIFY(context.edge_facets.size() == 2);

        // log_geometry->debug("  Mergable edge {} vertex {} to {}", edge, context.v0, context.v1);

        collect_corners_from_facet(context, context.edge_facets.front(), {});

        // std::stringstream ss;
        // ss << "    Original facets";
        // for (GEO::index_t facet : context.facets_to_delete) {
        //     ss << " " << facet;
        // }
        // ss << " - combined corners:";
        // for (GEO::index_t corner : context. merged_face_corners) {
        //     ss << " " << corner;
        // }
        // log_geometry->debug("{}", ss.str());

        new_facets.push_back(std::move(context.merged_face_corners));
    }
    m_mesh.facets.delete_elements(facets_to_delete);
    for (const auto& new_facet_corners : new_facets) {
        GEO::index_t corner_count = static_cast<GEO::index_t>(new_facet_corners.size());
        GEO::index_t new_facet = m_mesh.facets.create_polygon(corner_count);
        for (GEO::index_t local_corner = 0; local_corner < corner_count; ++local_corner) {
            m_mesh.facets.set_vertex(new_facet, local_corner, new_facet_corners[local_corner]);
        }
    }
    connect_facets(m_mesh);
}

auto Geometry::get_aabb(const glm::mat4& transform) const -> erhe::math::Aabb
{
    erhe::math::Aabb aabb{};
    const GEO::mat4f geo_transform = to_geo_mat4f(transform);
    for (GEO::index_t vertex : m_mesh.vertices) {
        const GEO::vec3f p = get_pointf(m_mesh.vertices, vertex);
        const GEO::vec4f q = geo_transform * GEO::vec4f{p.x, p.y, p.z, 1.0f};
        aabb.include(glm::vec3{q.x, q.y, q.z});
    }
    return aabb;
}

auto Geometry::get_aabb() const -> erhe::math::Aabb
{
    // TODO: Cache aabb
    erhe::math::Aabb aabb{};
    for (GEO::index_t vertex : m_mesh.vertices) {
        const GEO::vec3f p = get_pointf(m_mesh.vertices, vertex);
        aabb.include(glm::vec3{p.x, p.y, p.z});
    }
    return aabb;
}

auto Geometry::validate() const -> std::string
{
    const GEO::index_t vertex_count = m_mesh.vertices.nb();
    const GEO::index_t facet_count  = m_mesh.facets.nb();
    const GEO::index_t corner_count = m_mesh.facet_corners.nb();

    // Check vertex positions for NaN/Inf
    const bool single = m_mesh.vertices.single_precision();
    for (GEO::index_t v = 0; v < vertex_count; ++v) {
        if (single) {
            const float* p = m_mesh.vertices.single_precision_point_ptr(v);
            for (int d = 0; d < 3; ++d) {
                if (std::isnan(p[d]) || std::isinf(p[d])) {
                    return fmt::format("Vertex {} has NaN/Inf at component {}", v, d);
                }
            }
        } else {
            const double* p = m_mesh.vertices.point_ptr(v);
            for (int d = 0; d < 3; ++d) {
                if (std::isnan(p[d]) || std::isinf(p[d])) {
                    return fmt::format("Vertex {} has NaN/Inf at component {}", v, d);
                }
            }
        }
    }

    // Check facets
    for (GEO::index_t f = 0; f < facet_count; ++f) {
        const GEO::index_t corners_begin = m_mesh.facets.corners_begin(f);
        const GEO::index_t corners_end   = m_mesh.facets.corners_end(f);
        const GEO::index_t nb_corners    = corners_end - corners_begin;

        if (nb_corners < 3) {
            return fmt::format("Facet {} has {} corners (need >= 3)", f, nb_corners);
        }
        if (corners_begin >= corner_count || corners_end > corner_count) {
            return fmt::format("Facet {} corner range [{}, {}) out of bounds (corner_count={})", f, corners_begin, corners_end, corner_count);
        }

        // A facet may come back to a vertex (the seam of a polygon with a hole), but not from a corner to the next.
        for (GEO::index_t c = corners_begin; c < corners_end; ++c) {
            const GEO::index_t v = m_mesh.facet_corners.vertex(c);
            if (v >= vertex_count) {
                return fmt::format("Facet {} corner {} references vertex {} (vertex_count={})", f, c, v, vertex_count);
            }
            if (m_mesh.facet_corners.vertex(((c + 1) == corners_end) ? corners_begin : (c + 1)) == v) {
                return fmt::format("Facet {} has vertex {} at two corners in a row", f, v);
            }
        }
    }

    return {};
}

auto Geometry::sanitize() -> std::vector<std::string>
{
    std::vector<std::string> warnings;

    const GEO::index_t vertex_count = m_mesh.vertices.nb();
    const GEO::index_t corner_count = m_mesh.facet_corners.nb();

    // Fix NaN/Inf vertex positions by clamping to zero
    const bool single = m_mesh.vertices.single_precision();
    int nan_count = 0;
    for (GEO::index_t v = 0; v < vertex_count; ++v) {
        if (single) {
            float* p = m_mesh.vertices.single_precision_point_ptr(v);
            for (int d = 0; d < 3; ++d) {
                if (std::isnan(p[d]) || std::isinf(p[d])) {
                    p[d] = 0.0f;
                    ++nan_count;
                }
            }
        } else {
            double* p = m_mesh.vertices.point_ptr(v);
            for (int d = 0; d < 3; ++d) {
                if (std::isnan(p[d]) || std::isinf(p[d])) {
                    p[d] = 0.0;
                    ++nan_count;
                }
            }
        }
    }
    if (nan_count > 0) {
        warnings.push_back(fmt::format("Fixed {} NaN/Inf vertex components (set to 0)", nan_count));
    }

    // Mark degenerate facets for removal
    const GEO::index_t facet_count = m_mesh.facets.nb();
    GEO::vector<GEO::index_t> facets_to_delete(facet_count, 0);
    int degenerate_count = 0;
    for (GEO::index_t f = 0; f < facet_count; ++f) {
        const GEO::index_t cb = m_mesh.facets.corners_begin(f);
        const GEO::index_t ce = m_mesh.facets.corners_end(f);
        const GEO::index_t nb = ce - cb;

        bool bad = false;
        if (nb < 3) {
            bad = true;
        } else if (cb >= corner_count || ce > corner_count) {
            bad = true;
        } else {
            // The rule of validate(): a facet that comes back to a vertex later is a polygon with a hole, not degenerate.
            for (GEO::index_t c = cb; c < ce; ++c) {
                const GEO::index_t v = m_mesh.facet_corners.vertex(c);
                if ((v >= vertex_count) || (m_mesh.facet_corners.vertex(((c + 1) == ce) ? cb : (c + 1)) == v)) {
                    bad = true;
                    break;
                }
            }
        }
        if (bad) {
            facets_to_delete[f] = 1;
            ++degenerate_count;
        }
    }
    if (degenerate_count > 0) {
        m_mesh.facets.delete_elements(facets_to_delete);
        warnings.push_back(fmt::format("Removed {} degenerate facets (of {})", degenerate_count, facet_count));
    }

    return warnings;
}

void Geometry::debug_trace() const
{
    for (GEO::index_t corner : m_mesh.facet_corners) {
        std::stringstream ss;
        ss << fmt::format("corner {:2} = vertex {:2}", corner, m_mesh.facet_corners.vertex(corner));
        if (corner < m_corner_to_facet.size()) {
            ss << fmt::format(" facet {:2}", m_corner_to_facet.at(corner));
        }
        log_geometry->info(ss.str());
    }

    for (GEO::index_t vertex : m_mesh.vertices) {
        GEO::vec3f position = get_pointf(m_mesh.vertices, vertex);
        log_geometry->info("vertex {:2} position = {}", vertex, position);
        if (vertex < m_vertex_to_corners.size()) {
            std::stringstream corners_ss;
            std::stringstream facets_ss;
            corners_ss << fmt::format("vertex {:2} corners = ", vertex);
            facets_ss  << fmt::format("vertex {:2} facets = ", vertex);
            bool first = true;
            bool have_facets = true;
            for (GEO::index_t corner : m_vertex_to_corners.get(vertex)) {
                if (!first) {
                    corners_ss << ", ";
                    facets_ss << ", ";
                }
                corners_ss << fmt::format("{:2}", corner);
                if (corner < m_corner_to_facet.size()) {
                    facets_ss << fmt::format("{:2}", m_corner_to_facet.at(corner));
                } else {
                    have_facets = false;
                }
                first = false;
            }
            log_geometry->info("{}", corners_ss.str());
            if (have_facets) {
                log_geometry->info("{}", facets_ss.str());
            }
        }
    }

    for (GEO::index_t facet : m_mesh.facets) {
        std::stringstream corners_ss;
        std::stringstream vertices_ss;
        corners_ss  << fmt::format("facet {:2} corners = ", facet);
        vertices_ss << fmt::format("facet {:2} vertices = ", facet);
        bool first = true;
        for (GEO::index_t corner : m_mesh.facets.corners(facet)) {
            if (!first) {
                corners_ss  << ", ";
                vertices_ss <<", ";
            }
            corners_ss  << fmt::format("{:2}", corner);
            vertices_ss << fmt::format("{:2}", m_mesh.facet_corners.vertex(corner));
            first = false;
        };
        log_geometry->info("{}", corners_ss.str());
        log_geometry->info("{}", vertices_ss.str());
    }

    for (GEO::index_t edge : m_mesh.edges) {
        std::stringstream ss;
        const GEO::index_t vertex_0 = m_mesh.edges.vertex(edge, 0);
        const GEO::index_t vertex_1 = m_mesh.edges.vertex(edge, 1);
        ss << fmt::format("edge {:2} = {:2} .. {:2}", edge, vertex_0, vertex_1);
        if (edge < m_edge_to_facets.size()) {
            ss << " : ";
            for (GEO::index_t facet : m_edge_to_facets.get(edge)) {
                ss << fmt::format("{:2} ", facet);
            }
        }
        log_geometry->info("{}", ss.str());
    }
}

void Geometry::clear_debug()
{
    m_debug_texts.clear();
    m_debug_lines.clear();
}

void Geometry::add_debug_text(GEO::index_t reference_vertex, GEO::index_t reference_facet, glm::vec3 position, uint32_t color, std::string_view text) const
{
    m_debug_texts.push_back(
        Debug_text{
            .reference_vertex = reference_vertex,
            .reference_facet  = reference_facet,
            .position         = position,
            .color            = color,
            .text             = std::string{text}
        }
    );
}

void Geometry::add_debug_line(GEO::index_t reference_vertex, GEO::index_t reference_facet, glm::vec3 p0, glm::vec3 p1, glm::vec4 color, float width) const
{
    m_debug_lines.push_back(
        Debug_line{
            reference_vertex,
            reference_facet,
            {
                Debug_vertex{ .position = p0, .color = color, .width = width},
                Debug_vertex{ .position = p1, .color = color, .width = width}
            }
        }
    );
}

void Geometry::access_debug_entries(std::function<void(std::vector<Debug_text>& debug_texts, std::vector<Debug_line>& debug_lines)> op)
{
    op(m_debug_texts, m_debug_lines);
}

} // namespace erhe::geometry

