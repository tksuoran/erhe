// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_verify/verify.hpp"
#include "mikktspace/mikktspace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace erhe::geometry {

namespace {

[[nodiscard]] auto get_texcoord_descriptor(const std::size_t usage_index) -> const Attribute_descriptor&
{
    switch (usage_index) {
        case 0:  return Attribute_descriptors::s_texcoord_0;
        case 1:  return Attribute_descriptors::s_texcoord_1;
        default: return Attribute_descriptors::s_texcoord_2;
    }
}

// The attributes tangent generation reads and writes, bound once per call.
class Tangent_attributes
{
public:
    Tangent_attributes(GEO::Mesh& mesh, const std::size_t texcoord_usage_index)
        : corner_normal   {mesh.facet_corners.attributes(), Attribute_descriptors::s_normal}
        , vertex_normal   {mesh.vertices     .attributes(), Attribute_descriptors::s_normal}
        , corner_texcoord {mesh.facet_corners.attributes(), get_texcoord_descriptor(texcoord_usage_index)}
        , vertex_texcoord {mesh.vertices     .attributes(), get_texcoord_descriptor(texcoord_usage_index)}
        , corner_tangent  {mesh.facet_corners.attributes(), Attribute_descriptors::s_tangent}
        , corner_bitangent{mesh.facet_corners.attributes(), Attribute_descriptors::s_bitangent}
        , facet_tangent   {mesh.facets       .attributes(), Attribute_descriptors::s_tangent}
        , facet_bitangent {mesh.facets       .attributes(), Attribute_descriptors::s_bitangent}
    {
    }

    // The corner's texture coordinate, the corner value first; false when it has none.
    [[nodiscard]] auto get_texcoord(const GEO::Mesh& mesh, const GEO::index_t corner, GEO::vec2f& out_texcoord) const -> bool
    {
        if (corner_texcoord.has(corner)) {
            out_texcoord = corner_texcoord.get(corner);
            return true;
        }
        const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
        if (vertex_texcoord.has(vertex)) {
            out_texcoord = vertex_texcoord.get(vertex);
            return true;
        }
        return false;
    }

    // The corner normal, else the vertex normal, else the given unit facet normal.
    [[nodiscard]] auto get_normal(const GEO::Mesh& mesh, const GEO::index_t corner, const GEO::vec3f facet_normal) const -> GEO::vec3f
    {
        if (corner_normal.has(corner)) {
            return corner_normal.get(corner);
        }
        const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
        if (vertex_normal.has(vertex)) {
            return vertex_normal.get(vertex);
        }
        return facet_normal;
    }

    Attribute_present<GEO::vec3f> corner_normal;
    Attribute_present<GEO::vec3f> vertex_normal;
    Attribute_present<GEO::vec2f> corner_texcoord;
    Attribute_present<GEO::vec2f> vertex_texcoord;
    Attribute_present<GEO::vec4f> corner_tangent;
    Attribute_present<GEO::vec3f> corner_bitangent;
    Attribute_present<GEO::vec4f> facet_tangent;
    Attribute_present<GEO::vec3f> facet_bitangent;
};

[[nodiscard]] auto get_unit_facet_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> GEO::vec3f
{
    const GEO::vec3f n      = mesh_facet_normalf(mesh, facet);
    const float      length = GEO::length(n);
    return (length > 0.0f) ? (n / length) : n;
}

// What MikkTSpace reads of one vertex of one of its faces, gathered once before the run.
class Face_vertex
{
public:
    GEO::vec3f   position;
    GEO::vec3f   normal;
    GEO::vec2f   texcoord;
    GEO::index_t corner; // GEO::NO_INDEX at the center of a facet of more than four corners
};

// MikkTSpace takes triangles and quads: a facet of more than four corners is presented as a fan of triangles around
// its center, (center, corner i, corner i + 1).
class Mikktspace_context
{
public:
    Mikktspace_context(GEO::Mesh& mesh, Tangent_attributes& attributes, const bool orthonormalize)
        : mesh          {mesh}
        , attributes    {attributes}
        , orthonormalize{orthonormalize}
    {
    }

    [[nodiscard]] auto get_vertex(const int face, const int vertex) const -> const Face_vertex&
    {
        return vertices[face_first[static_cast<std::size_t>(face)] + static_cast<std::size_t>(vertex)];
    }

    GEO::Mesh&                mesh;
    Tangent_attributes&       attributes;
    bool                      orthonormalize{false};
    std::vector<GEO::index_t> face_facet;
    std::vector<uint32_t>     face_first;
    std::vector<uint8_t>      face_vertex_count;
    std::vector<Face_vertex>  vertices;
};

void set_tangent_space(
    Mikktspace_context& context,
    const int           face,
    const int           vertex,
    const GEO::vec3f    tangent,
    const float         sign,
    const GEO::vec3f    bitangent
)
{
    const Face_vertex& face_vertex = context.get_vertex(face, vertex);
    if (face_vertex.corner == GEO::NO_INDEX) {
        return;
    }
    const GEO::index_t facet    = context.face_facet[static_cast<std::size_t>(face)];
    const GEO::vec4f   tangent4 = GEO::vec4f{tangent, sign};
    context.attributes.facet_tangent   .set(facet, tangent4);
    context.attributes.corner_tangent  .set(face_vertex.corner, tangent4);
    context.attributes.facet_bitangent .set(facet, bitangent);
    context.attributes.corner_bitangent.set(face_vertex.corner, bitangent);
}

// Every corner of the facet has a texture coordinate of the set.
[[nodiscard]] auto has_texcoords(const GEO::Mesh& mesh, const Tangent_attributes& attributes, const GEO::index_t facet) -> bool
{
    GEO::vec2f texcoord{0.0f, 0.0f};
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        if (!attributes.get_texcoord(mesh, corner, texcoord)) {
            return false;
        }
    }
    return true;
}

auto compute_mikktspace_tangents(GEO::Mesh& mesh, Tangent_attributes& attributes, const bool orthonormalize) -> bool
{
    Mikktspace_context context{mesh, attributes, orthonormalize};

    std::size_t face_count   = 0;
    std::size_t vertex_count = 0;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        if ((corner_count < 3) || !has_texcoords(mesh, attributes, facet)) {
            continue;
        }
        face_count   += (corner_count <= 4) ? 1 : corner_count;
        vertex_count += (corner_count <= 4) ? corner_count : (3 * corner_count);
    }
    // A facet without texture coordinates gets no tangent; with none left there is nothing to make.
    if (face_count == 0) {
        return true;
    }
    context.face_facet       .reserve(face_count);
    context.face_first       .reserve(face_count);
    context.face_vertex_count.reserve(face_count);
    context.vertices         .reserve(vertex_count);

    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        if ((corner_count < 3) || !has_texcoords(mesh, attributes, facet)) {
            continue;
        }
        const GEO::vec3f facet_normal = get_unit_facet_normal(mesh, facet);
        const auto corner_vertex = [&mesh, &attributes, facet, facet_normal](const GEO::index_t local_corner) -> Face_vertex {
            const GEO::index_t corner = mesh.facets.corner(facet, local_corner);
            GEO::vec2f texcoord{0.0f, 0.0f};
            static_cast<void>(attributes.get_texcoord(mesh, corner, texcoord));
            return Face_vertex{
                .position = get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)),
                .normal   = attributes.get_normal(mesh, corner, facet_normal),
                .texcoord = texcoord,
                .corner   = corner
            };
        };
        if (corner_count <= 4) {
            context.face_facet       .push_back(facet);
            context.face_first       .push_back(static_cast<uint32_t>(context.vertices.size()));
            context.face_vertex_count.push_back(static_cast<uint8_t>(corner_count));
            for (GEO::index_t local_corner = 0; local_corner < corner_count; ++local_corner) {
                context.vertices.push_back(corner_vertex(local_corner));
            }
            continue;
        }
        GEO::vec2f texcoord_sum{0.0f, 0.0f};
        for (GEO::index_t local_corner = 0; local_corner < corner_count; ++local_corner) {
            GEO::vec2f texcoord{0.0f, 0.0f};
            static_cast<void>(attributes.get_texcoord(mesh, mesh.facets.corner(facet, local_corner), texcoord));
            texcoord_sum += texcoord;
        }
        const Face_vertex center{
            .position = mesh_facet_centerf(mesh, facet),
            .normal   = facet_normal,
            .texcoord = texcoord_sum / static_cast<float>(corner_count),
            .corner   = GEO::NO_INDEX
        };
        for (GEO::index_t local_corner = 0; local_corner < corner_count; ++local_corner) {
            context.face_facet       .push_back(facet);
            context.face_first       .push_back(static_cast<uint32_t>(context.vertices.size()));
            context.face_vertex_count.push_back(3);
            context.vertices.push_back(center);
            context.vertices.push_back(corner_vertex(local_corner));
            context.vertices.push_back(corner_vertex((local_corner + 1) % corner_count));
        }
    }

    SMikkTSpaceInterface mikktspace{
        .m_getNumFaces = [](const SMikkTSpaceContext* pContext) -> int {
            const Mikktspace_context* c = static_cast<const Mikktspace_context*>(pContext->m_pUserData);
            return static_cast<int>(c->face_facet.size());
        },
        .m_getNumVerticesOfFace = [](const SMikkTSpaceContext* pContext, const int32_t iFace) -> int {
            const Mikktspace_context* c = static_cast<const Mikktspace_context*>(pContext->m_pUserData);
            return static_cast<int>(c->face_vertex_count[static_cast<std::size_t>(iFace)]);
        },
        .m_getPosition = [](const SMikkTSpaceContext* pContext, float fvPosOut[], const int32_t iFace, const int32_t iVert) {
            const Mikktspace_context* c = static_cast<const Mikktspace_context*>(pContext->m_pUserData);
            const GEO::vec3f&         p = c->get_vertex(iFace, iVert).position;
            fvPosOut[0] = p.x;
            fvPosOut[1] = p.y;
            fvPosOut[2] = p.z;
        },
        .m_getNormal = [](const SMikkTSpaceContext* pContext, float fvNormOut[], const int32_t iFace, const int32_t iVert) {
            const Mikktspace_context* c = static_cast<const Mikktspace_context*>(pContext->m_pUserData);
            const GEO::vec3f&         n = c->get_vertex(iFace, iVert).normal;
            fvNormOut[0] = n.x;
            fvNormOut[1] = n.y;
            fvNormOut[2] = n.z;
        },
        .m_getTexCoord = [](const SMikkTSpaceContext* pContext, float fvTexcOut[], const int32_t iFace, const int32_t iVert) {
            const Mikktspace_context* c  = static_cast<const Mikktspace_context*>(pContext->m_pUserData);
            const GEO::vec2f&         uv = c->get_vertex(iFace, iVert).texcoord;
            // MikkTSpace's bitangent follows +t; with t = -v it points at the
            // image's top (row 0 at v = 0), glTF's convention for B = cross(N, T) * w.
            fvTexcOut[0] = uv.x;
            fvTexcOut[1] = -uv.y;
        },
        .m_setTSpaceBasic = nullptr,
        .m_setTSpace = [](
            const SMikkTSpaceContext* pContext,
            const float               fvTangent[],
            const float               fvBiTangent[],
            const float               fMagS,
            const float               fMagT,
            const tbool               bIsOrientationPreserving,
            const int                 iFace,
            const int                 iVert
        )
        {
            static_cast<void>(fMagS);
            static_cast<void>(fMagT);
            Mikktspace_context* c  = static_cast<Mikktspace_context*>(pContext->m_pUserData);
            const GEO::vec3f    T0 = GEO::vec3f{fvTangent  [0], fvTangent  [1], fvTangent  [2]};
            const GEO::vec3f    B0 = GEO::vec3f{fvBiTangent[0], fvBiTangent[1], fvBiTangent[2]};
            if (c->orthonormalize) {
                const GEO::vec3f N        = c->get_vertex(iFace, iVert).normal;
                const float      N_dot_T0 = GEO::dot(N, T0);
                const float      N_dot_B0 = GEO::dot(N, B0);
                const GEO::vec3f T        = GEO::normalize(T0 - N_dot_T0 * N);
                const float      t_w      = (GEO::dot(GEO::cross(N, T0), B0) < 0.0f) ? -1.0f : 1.0f;
                const GEO::vec3f B        = GEO::normalize(B0 - N_dot_B0 * N);
                set_tangent_space(*c, iFace, iVert, T, t_w, B);
            } else {
                set_tangent_space(*c, iFace, iVert, T0, bIsOrientationPreserving ? 1.0f : -1.0f, B0);
            }
        }
    };

    SMikkTSpaceContext mikktspace_context{
        .m_pInterface = &mikktspace,
        .m_pUserData  = &context
    };
    if (genTangSpaceDefault(&mikktspace_context) == 0) {
        erhe::geometry::log_tangent_gen->error("genTangSpaceDefault() returned 0");
        return false;
    }
    return true;
}

// Accumulated tangents: adapted (altered) from MANGO, source/mango/import3d/mesh.cpp, Mesh::computeTangents() and
// IndexedMesh::computeTangents(), upstream commit 471f50b; Copyright (c) 2012-2026 Twilight Finland 3D Oy Ltd, zlib
// license. Altered: per GEO corner, bins keyed by vertex index, sums weighted as MikkTSpace's (doc/erhe/geometry.md).

// dP/ds and dP/dt of a triangle, (s, t) = (u, -v), by Cramer's rule; false when its texture-space area is zero.
[[nodiscard]] auto get_triangle_uv_gradient(
    const GEO::vec3f p0, const GEO::vec3f p1, const GEO::vec3f p2,
    const GEO::vec2f t0, const GEO::vec2f t1, const GEO::vec2f t2,
    const float      min_abs_det,
    GEO::vec3f&      out_sdir,
    GEO::vec3f&      out_tdir
) -> bool
{
    const GEO::vec3f e1  = p1 - p0;
    const GEO::vec3f e2  = p2 - p0;
    const GEO::vec2f d1  = t1 - t0;
    const GEO::vec2f d2  = t2 - t0;
    const float      det = (d1.x * d2.y) - (d1.y * d2.x);
    if (std::abs(det) <= min_abs_det) {
        return false;
    }
    out_sdir = ((e1 * d2.y) - (e2 * d1.y)) / det;
    out_tdir = ((e2 * d1.x) - (e1 * d2.x)) / det;
    return true;
}

// The summed gradients of the corners of one vertex with equal normal, texture coordinate and texture-space
// orientation (side), so a mirrored shell keeps its own bin.
class Tangent_bin
{
public:
    GEO::vec3f   normal;
    GEO::vec2f   texcoord;
    GEO::vec3f   sdir;
    GEO::vec3f   tdir;
    GEO::index_t next; // next bin of the same vertex
    uint32_t     side;
};

// Reused between calls so a drag step does not reallocate.
class Accumulated_tangents_scratch
{
public:
    std::vector<GEO::index_t> vertex_first_bin;
    std::vector<GEO::index_t> corner_bin;
    std::vector<Tangent_bin>  bins;
    std::vector<GEO::vec3f>   facet_positions;
    std::vector<GEO::vec2f>   facet_texcoords;
};

void compute_accumulated_tangents(GEO::Mesh& mesh, Tangent_attributes& attributes)
{
    static thread_local Accumulated_tangents_scratch scratch;
    scratch.vertex_first_bin.assign(mesh.vertices.nb(), GEO::NO_INDEX);
    scratch.corner_bin      .assign(mesh.facet_corners.nb(), GEO::NO_INDEX);
    scratch.bins            .clear();

    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        if (corner_count < 3) {
            continue;
        }
        scratch.facet_positions.clear();
        scratch.facet_texcoords.clear();
        bool all_texcoords = true;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            GEO::vec2f texcoord{0.0f, 0.0f};
            if (!attributes.get_texcoord(mesh, corner, texcoord)) {
                all_texcoords = false;
                break;
            }
            scratch.facet_positions.push_back(get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)));
            scratch.facet_texcoords.push_back(GEO::vec2f{texcoord.x, -texcoord.y});
        }
        if (!all_texcoords) {
            continue;
        }

        // Side from the signed texture-space area of the whole facet, so a concave corner does not flip it.
        float twice_area = 0.0f;
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::vec2f a = scratch.facet_texcoords[i];
            const GEO::vec2f b = scratch.facet_texcoords[(i + 1) % corner_count];
            twice_area += (a.x * b.y) - (b.x * a.y);
        }
        if (twice_area == 0.0f) {
            continue;
        }
        const uint32_t side = (twice_area < 0.0f) ? 1u : 0u;

        // The facet's fallback gradient: its fan triangle from corner 0 with the largest texture-space area.
        GEO::vec3f facet_sdir{0.0f, 0.0f, 0.0f};
        GEO::vec3f facet_tdir{0.0f, 0.0f, 0.0f};
        bool       has_facet_gradient = false;
        const auto get_facet_gradient = [&]() -> bool {
            if (!has_facet_gradient) {
                float best = 0.0f;
                for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
                    const GEO::vec2f d1  = scratch.facet_texcoords[i]     - scratch.facet_texcoords[0];
                    const GEO::vec2f d2  = scratch.facet_texcoords[i + 1] - scratch.facet_texcoords[0];
                    const float      det = std::abs((d1.x * d2.y) - (d1.y * d2.x));
                    if (det <= best) {
                        continue;
                    }
                    best = det;
                    static_cast<void>(get_triangle_uv_gradient(
                        scratch.facet_positions[0], scratch.facet_positions[i], scratch.facet_positions[i + 1],
                        scratch.facet_texcoords[0], scratch.facet_texcoords[i], scratch.facet_texcoords[i + 1],
                        0.0f, facet_sdir, facet_tdir
                    ));
                }
                has_facet_gradient = (best > 0.0f);
            }
            return has_facet_gradient;
        };

        // Each corner adds the gradient of its corner triangle (previous, corner, next); a (near) degenerate one
        // adds the facet's.
        const float      min_abs_det  = 1.0e-4f * std::abs(twice_area);
        const GEO::vec3f facet_normal = get_unit_facet_normal(mesh, facet);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t prev = (i + corner_count - 1) % corner_count;
            const GEO::index_t next = (i + 1) % corner_count;
            GEO::vec3f sdir{0.0f, 0.0f, 0.0f};
            GEO::vec3f tdir{0.0f, 0.0f, 0.0f};
            if (!get_triangle_uv_gradient(
                scratch.facet_positions[prev], scratch.facet_positions[i], scratch.facet_positions[next],
                scratch.facet_texcoords[prev], scratch.facet_texcoords[i], scratch.facet_texcoords[next],
                min_abs_det, sdir, tdir
            )) {
                if (!get_facet_gradient()) {
                    continue;
                }
                sdir = facet_sdir;
                tdir = facet_tdir;
            }
            const GEO::index_t corner   = mesh.facets.corner(facet, i);
            const GEO::index_t vertex   = mesh.facet_corners.vertex(corner);
            const GEO::vec3f   normal   = attributes.get_normal(mesh, corner, facet_normal);
            const GEO::vec2f   texcoord{scratch.facet_texcoords[i].x, -scratch.facet_texcoords[i].y};
            GEO::index_t bin = scratch.vertex_first_bin[vertex];
            while (bin != GEO::NO_INDEX) {
                const Tangent_bin& b = scratch.bins[bin];
                if (
                    (b.side == side) &&
                    (b.normal.x == normal.x) && (b.normal.y == normal.y) && (b.normal.z == normal.z) &&
                    (b.texcoord.x == texcoord.x) && (b.texcoord.y == texcoord.y)
                ) {
                    break;
                }
                bin = b.next;
            }
            if (bin == GEO::NO_INDEX) {
                bin = static_cast<GEO::index_t>(scratch.bins.size());
                scratch.bins.push_back(
                    Tangent_bin{
                        .normal   = normal,
                        .texcoord = texcoord,
                        .sdir     = GEO::vec3f{0.0f, 0.0f, 0.0f},
                        .tdir     = GEO::vec3f{0.0f, 0.0f, 0.0f},
                        .next     = scratch.vertex_first_bin[vertex],
                        .side     = side
                    }
                );
                scratch.vertex_first_bin[vertex] = bin;
            }
            // As MikkTSpace: unit gradients square to the normal, weighted by the corner angle.
            const GEO::vec3f to_prev      = scratch.facet_positions[prev] - scratch.facet_positions[i];
            const GEO::vec3f to_next      = scratch.facet_positions[next] - scratch.facet_positions[i];
            const float      prev_length  = GEO::length(to_prev);
            const float      next_length  = GEO::length(to_next);
            const float      corner_angle = ((prev_length > 0.0f) && (next_length > 0.0f))
                ? std::acos(std::clamp(GEO::dot(to_prev, to_next) / (prev_length * next_length), -1.0f, 1.0f))
                : 0.0f;
            const GEO::vec3f s_square = sdir - GEO::dot(sdir, normal) * normal;
            const GEO::vec3f t_square = tdir - GEO::dot(tdir, normal) * normal;
            const float      s_length = GEO::length(s_square);
            const float      t_length = GEO::length(t_square);
            if (s_length > 0.0f) {
                scratch.bins[bin].sdir += (corner_angle / s_length) * s_square;
            }
            if (t_length > 0.0f) {
                scratch.bins[bin].tdir += (corner_angle / t_length) * t_square;
            }
            scratch.corner_bin[corner] = bin;
        }
    }

    // T is the summed dP/ds made square to N, w = sign(dot(cross(N, T), dP/dt)), B = cross(N, T) * w.
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t bin_index = scratch.corner_bin[corner];
            if (bin_index == GEO::NO_INDEX) {
                continue;
            }
            const Tangent_bin& bin = scratch.bins[bin_index];
            const GEO::vec3f   N   = bin.normal;
            const GEO::vec3f   t   = bin.sdir - GEO::dot(bin.sdir, N) * N;
            const float        tl  = GEO::length(t);
            if (!(tl > 1.0e-12f)) {
                continue;
            }
            const GEO::vec3f T = t / tl;
            const GEO::vec3f C = GEO::cross(N, T);
            const float      w = (GEO::dot(C, bin.tdir) < 0.0f) ? -1.0f : 1.0f;
            const GEO::vec4f tangent4{T, w};
            const GEO::vec3f bitangent = w * C;
            attributes.corner_tangent  .set(corner, tangent4);
            attributes.corner_bitangent.set(corner, bitangent);
            attributes.facet_tangent   .set(facet,  tangent4);
            attributes.facet_bitangent .set(facet,  bitangent);
        }
    }
}

// One tangent per facet, put to all its corners.
void make_facets_flat(GEO::Mesh& mesh, Tangent_attributes& attributes)
{
    std::vector<std::optional<GEO::vec4f>> tangents;
    std::vector<std::optional<GEO::vec3f>> bitangents;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        if ((corner_count < 3) || !has_texcoords(mesh, attributes, facet)) {
            continue;
        }
        tangents  .clear();
        bitangents.clear();

        std::optional<GEO::index_t> selected_tangent_corner_index;
        std::optional<GEO::index_t> selected_bitangent_corner_index;
        std::optional<GEO::index_t> selected_fallback_corner_index;
        for (GEO::index_t local_facet_corner = 0; local_facet_corner < corner_count; ++local_facet_corner) {
            const GEO::index_t        corner    = mesh.facets.corner(facet, local_facet_corner);
            std::optional<GEO::vec4f> tangent   = attributes.corner_tangent  .try_get(corner);
            std::optional<GEO::vec3f> bitangent = attributes.corner_bitangent.try_get(corner);
            if (tangent.has_value()) {
                const GEO::vec3f tangent3{tangent.value().x, tangent.value().y, tangent.value().z};
                for (const std::optional<GEO::vec4f>& other : tangents) {
                    if (other.has_value()) {
                        const GEO::vec3f other3{other.value().x, other.value().y, other.value().z};
                        if (GEO::dot(tangent3, other3) > 0.99f) {
                            selected_tangent_corner_index = local_facet_corner;
                        }
                    }
                }
            }
            if (bitangent.has_value()) {
                for (const std::optional<GEO::vec3f>& other : bitangents) {
                    if (other.has_value() && (GEO::dot(bitangent.value(), other.value()) > 0.99f)) {
                        selected_bitangent_corner_index = local_facet_corner;
                    }
                }
            }
            if (tangent.has_value() && bitangent.has_value()) {
                selected_fallback_corner_index = local_facet_corner;
            }
            tangents  .push_back(tangent);
            bitangents.push_back(bitangent);
        }

        std::optional<GEO::vec4f> tangent;
        std::optional<GEO::vec3f> bitangent;
        if (
            selected_tangent_corner_index.has_value() &&
            selected_bitangent_corner_index.has_value() &&
            (selected_tangent_corner_index.value() == selected_bitangent_corner_index.value())
        ) {
            tangent   = tangents.  at(selected_tangent_corner_index.value());
            bitangent = bitangents.at(selected_tangent_corner_index.value());
        } else if (selected_tangent_corner_index.has_value() && bitangents.at(selected_tangent_corner_index.value()).has_value()) {
            tangent   = tangents.  at(selected_tangent_corner_index.value());
            bitangent = bitangents.at(selected_tangent_corner_index.value());
        } else if (selected_bitangent_corner_index.has_value() && tangents.at(selected_bitangent_corner_index.value()).has_value()) {
            tangent   = tangents.  at(selected_bitangent_corner_index.value());
            bitangent = bitangents.at(selected_bitangent_corner_index.value());
        } else if (selected_fallback_corner_index.has_value()) {
            tangent   = tangents.  at(selected_fallback_corner_index.value());
            bitangent = bitangents.at(selected_fallback_corner_index.value());
        }

        const GEO::vec4f T = tangent.  has_value() ? tangent.  value() : GEO::vec4f{1.0f, 0.0f, 0.0f, 1.0f};
        const GEO::vec3f B = bitangent.has_value() ? bitangent.value() : GEO::vec3f{0.0f, 0.0f, 1.0f};
        attributes.facet_tangent  .set(facet, T);
        attributes.facet_bitangent.set(facet, B);
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            attributes.corner_tangent  .set(corner, T);
            attributes.corner_bitangent.set(corner, B);
        }
    }
}

} // anonymous namespace

auto compute_mesh_tangents(GEO::Mesh& mesh, const Compute_tangents_parameters& parameters) -> bool
{
    Tangent_attributes attributes{mesh, parameters.texcoord_usage_index};
    if (parameters.method == Tangent_method::accumulated) {
        compute_accumulated_tangents(mesh, attributes);
        return true;
    }
    if (!compute_mikktspace_tangents(mesh, attributes, parameters.orthonormalize)) {
        return false;
    }
    if (parameters.make_facets_flat) {
        make_facets_flat(mesh, attributes);
    }
    return true;
}

} // namespace erhe::geometry
