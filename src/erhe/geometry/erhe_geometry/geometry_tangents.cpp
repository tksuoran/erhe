// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_verify/verify.hpp"
#include "mikktspace/mikktspace.hpp"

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

// Per facet, dP/du and dP/dv of its fan triangle (from corner 0) with the largest texture-space area; false when the
// facet has none.
[[nodiscard]] auto get_facet_uv_gradient(
    const GEO::Mesh&          mesh,
    const Tangent_attributes& attributes,
    const GEO::index_t        facet,
    GEO::vec3f&               out_pu,
    GEO::vec3f&               out_pv
) -> bool
{
    const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
    const GEO::index_t c0           = mesh.facets.corner(facet, 0);
    const GEO::vec3f   p0           = get_pointf(mesh.vertices, mesh.facet_corners.vertex(c0));
    GEO::vec2f         t0{0.0f, 0.0f};
    static_cast<void>(attributes.get_texcoord(mesh, c0, t0));
    float best = 0.0f;
    for (GEO::index_t local_corner = 1; (local_corner + 1) < corner_count; ++local_corner) {
        const GEO::index_t c1 = mesh.facets.corner(facet, local_corner);
        const GEO::index_t c2 = mesh.facets.corner(facet, local_corner + 1);
        GEO::vec2f t1{0.0f, 0.0f};
        GEO::vec2f t2{0.0f, 0.0f};
        static_cast<void>(attributes.get_texcoord(mesh, c1, t1));
        static_cast<void>(attributes.get_texcoord(mesh, c2, t2));
        const GEO::vec3f e1  = get_pointf(mesh.vertices, mesh.facet_corners.vertex(c1)) - p0;
        const GEO::vec3f e2  = get_pointf(mesh.vertices, mesh.facet_corners.vertex(c2)) - p0;
        const GEO::vec2f d1  = t1 - t0;
        const GEO::vec2f d2  = t2 - t0;
        const float      det = (d1.x * d2.y) - (d1.y * d2.x);
        if (std::abs(det) <= best) {
            continue;
        }
        best = std::abs(det);
        // [Pu Pv] = [e1 e2] * inverse([d1 d2])
        out_pu = ((e1 * d2.y) - (e2 * d1.y)) / det;
        out_pv = ((e2 * d1.x) - (e1 * d2.x)) / det;
    }
    return best > 0.0f;
}

void compute_facet_tangents(GEO::Mesh& mesh, Tangent_attributes& attributes)
{
    for (const GEO::index_t facet : mesh.facets) {
        if ((mesh.facets.nb_vertices(facet) < 3) || !has_texcoords(mesh, attributes, facet)) {
            continue;
        }
        GEO::vec3f pu{0.0f, 0.0f, 0.0f};
        GEO::vec3f pv{0.0f, 0.0f, 0.0f};
        if (!get_facet_uv_gradient(mesh, attributes, facet, pu, pv)) {
            continue;
        }
        // The bitangent points at the image's top, -v (MikkTSpace fed (u, -v)).
        const GEO::vec3f facet_normal = get_unit_facet_normal(mesh, facet);
        const GEO::vec3f up           = -1.0f * pv;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::vec3f N  = attributes.get_normal(mesh, corner, facet_normal);
            const GEO::vec3f t  = pu - GEO::dot(pu, N) * N;
            const GEO::vec3f b  = up - GEO::dot(up, N) * N;
            const float      tl = GEO::length(t);
            const float      bl = GEO::length(b);
            if ((tl <= 0.0f) || (bl <= 0.0f)) {
                continue;
            }
            const GEO::vec3f T = t / tl;
            const float      w = (GEO::dot(GEO::cross(N, T), up) < 0.0f) ? -1.0f : 1.0f;
            const GEO::vec4f tangent4{T, w};
            attributes.corner_tangent  .set(corner, tangent4);
            attributes.corner_bitangent.set(corner, b / bl);
            attributes.facet_tangent   .set(facet,  tangent4);
            attributes.facet_bitangent .set(facet,  b / bl);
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
    if (parameters.method == Tangent_method::facet) {
        compute_facet_tangents(mesh, attributes);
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
