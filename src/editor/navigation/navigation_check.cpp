#include "navigation/navigation_check.hpp"
#include "navigation/navigation_build_settings.hpp"

#include <DetourNavMesh.h>

#include <fmt/format.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace editor {

namespace {

constexpr float   c_max_coordinate  = 1.0e7f;   // meters
constexpr float   c_max_length      = 1.0e6f;   // meters
constexpr float   c_min_cell        = 0.001f;   // meters; a length in cells fits an int
constexpr float   c_max_region_side = 32767.0f; // cells; its square fits an int
constexpr int32_t c_max_tiles       = 1 << 14;
constexpr int     c_polygon_id_bits = 22;       // tile and polygon bits of a dtPolyRef; Detour keeps 10 for the salt

[[nodiscard]] auto is_coordinate(const float value) -> bool
{
    return std::isfinite(value) && (std::abs(value) <= c_max_coordinate);
}

[[nodiscard]] auto is_length(const float value) -> bool
{
    return std::isfinite(value) && (value >= 0.0f) && (value <= c_max_length);
}

[[nodiscard]] auto get_bit_count(const int32_t value) -> int
{
    return std::bit_width(static_cast<uint32_t>(value) - 1u);
}

// The arrays of a tile, in the order Detour has them; each starts at a multiple of 4 bytes.
class Tile_arrays
{
public:
    explicit Tile_arrays(const std::span<const uint8_t> tile) : m_tile{tile} {}

    template <typename T>
    [[nodiscard]] auto add(const int32_t count) -> uint64_t
    {
        const uint64_t offset = m_size;
        m_size += ((static_cast<uint64_t>(count) * sizeof(T)) + 3) & ~uint64_t{3};
        return offset;
    }

    [[nodiscard]] auto get_size() const -> uint64_t
    {
        return m_size;
    }

    template <typename T>
    [[nodiscard]] auto get(const uint64_t offset, const uint64_t index) const -> T
    {
        static_assert(std::is_trivially_copyable_v<T>);
        T value{};
        std::memcpy(&value, m_tile.data() + offset + (index * sizeof(T)), sizeof(T));
        return value;
    }

private:
    std::span<const uint8_t> m_tile;
    uint64_t                 m_size{0};
};

class Detail_triangle
{
public:
    uint8_t vertices[3];
    uint8_t edge_flags;
};

[[nodiscard]] auto are_coordinates(const Tile_arrays& arrays, const uint64_t offset, const int32_t vertex_count) -> bool
{
    for (uint64_t i = 0, end = static_cast<uint64_t>(vertex_count) * 3; i < end; ++i) {
        if (!is_coordinate(arrays.get<float>(offset, i))) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto get_navigation_settings_error(const Navigation_build_settings& settings) -> std::string
{
    const auto is_cell = [](const float value) -> bool { return is_length(value) && (value >= c_min_cell); };
    if (!is_cell(settings.cell_size) || !is_cell(settings.cell_height)) {
        return fmt::format("cell_size {} and cell_height {} must be at least {}", settings.cell_size, settings.cell_height, c_min_cell);
    }
    if (!std::isfinite(settings.agent_max_slope) || (settings.agent_max_slope < 0.0f) || (settings.agent_max_slope >= 90.0f)) {
        return fmt::format("agent_max_slope {} is outside [0, 90)", settings.agent_max_slope);
    }
    if ((settings.verts_per_poly < 3) || (settings.verts_per_poly > DT_VERTS_PER_POLYGON)) {
        return fmt::format("verts_per_poly {} is outside [3, {}]", settings.verts_per_poly, DT_VERTS_PER_POLYGON);
    }
    if (!is_length(settings.agent_height) || (settings.agent_height == 0.0f) || !is_length(settings.agent_radius) || !is_length(settings.agent_max_climb)) {
        return "agent_height must be positive, agent_radius and agent_max_climb not negative";
    }
    const auto is_region_side = [&settings](const float value) -> bool { return is_length(value) && ((value / settings.cell_size) <= c_max_region_side); };
    if (!is_region_side(settings.region_min_size) || !is_region_side(settings.region_merge_size)) {
        return fmt::format("region_min_size {} or region_merge_size {} is negative or above {} cells", settings.region_min_size, settings.region_merge_size, c_max_region_side);
    }
    for (const float value : {
        settings.edge_max_length, settings.edge_max_error, settings.detail_sample_distance, settings.detail_sample_max_error,
        settings.tile_size, settings.terrain_slope_radius, settings.seed_search_radius, settings.seed_search_height
    }) {
        if (!is_length(value)) {
            return fmt::format("{} is no length: the edge, detail sample, tile, slope and seed search values are 0 .. {}", value, c_max_length);
        }
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (!is_coordinate(settings.region_min[axis]) || !is_coordinate(settings.region_max[axis])) {
            return "the region is not finite";
        }
    }
    return {};
}

auto get_detour_params_error(const dtNavMeshParams& params, const std::uint32_t tile_count) -> std::string
{
    if (!is_coordinate(params.orig[0]) || !is_coordinate(params.orig[1]) || !is_coordinate(params.orig[2])) {
        return "the origin of the tiles is not finite";
    }
    if (!is_length(params.tileWidth) || !is_length(params.tileHeight) || (params.tileWidth < c_min_cell) || (params.tileHeight < c_min_cell)) {
        return fmt::format("tiles of {} x {} m", params.tileWidth, params.tileHeight);
    }
    if ((params.maxTiles < 1) || (params.maxTiles > c_max_tiles) || (tile_count > static_cast<uint32_t>(params.maxTiles))) {
        return fmt::format("{} tiles of at most {}", tile_count, params.maxTiles);
    }
    if ((params.maxPolys < 1) || ((get_bit_count(params.maxTiles) + get_bit_count(params.maxPolys)) > c_polygon_id_bits)) {
        return fmt::format("{} polygons in each of {} tiles", params.maxPolys, params.maxTiles);
    }
    return {};
}

auto get_detour_extent_error(const std::span<const float, 3> bounds_min, const std::span<const float, 3> bounds_max, const float quantization) -> std::string
{
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float steps = ((bounds_max[axis] - bounds_min[axis]) * quantization) + 1.0f;
        if (!(steps < 65536.0f)) {
            return fmt::format("it is {} m long on axis {}, more than 65534 steps of {} m", bounds_max[axis] - bounds_min[axis], axis, 1.0f / quantization);
        }
    }
    return {};
}

auto get_detour_tile_error(const dtNavMeshParams& params, const std::span<const std::uint8_t> tile) -> std::string
{
    if (tile.size() < sizeof(dtMeshHeader)) {
        return fmt::format("{} bytes have no header", tile.size());
    }
    Tile_arrays        arrays{tile};
    const uint64_t     header_offset = arrays.add<dtMeshHeader>(1);
    const dtMeshHeader header        = arrays.get<dtMeshHeader>(header_offset, 0);
    if ((header.magic != DT_NAVMESH_MAGIC) || (header.version != DT_NAVMESH_VERSION)) {
        return fmt::format("it is no Detour tile of version {}", DT_NAVMESH_VERSION);
    }
    if ((header.x < 0) || (header.x >= params.maxTiles) || (header.y < 0) || (header.y >= params.maxTiles) || (header.layer != 0)) {
        return fmt::format("position ({}, {}) layer {} is outside the grid", header.x, header.y, header.layer);
    }
    if (
        (header.polyCount    < 1) || (header.polyCount > params.maxPolys) ||
        (header.vertCount    < 3) || (header.vertCount > 0xffff) ||
        (header.maxLinkCount < 1) || (header.detailMeshCount != header.polyCount) ||
        (header.detailVertCount < 0) || (header.detailTriCount < 1) || (header.bvNodeCount < 0) || (header.offMeshConCount != 0)
    ) {
        return fmt::format(
            "counts: {} polygons, {} vertices, {} links, {} detail meshes, {} detail vertices, {} detail triangles, {} volume nodes, {} off-mesh connections",
            header.polyCount, header.vertCount, header.maxLinkCount, header.detailMeshCount, header.detailVertCount, header.detailTriCount, header.bvNodeCount, header.offMeshConCount
        );
    }
    const uint64_t vertices         = arrays.add<float[3]>       (header.vertCount);
    const uint64_t polygons         = arrays.add<dtPoly>         (header.polyCount);
    static_cast<void>(arrays.add<dtLink>(header.maxLinkCount)); // Detour writes the links when it adds the tile
    const uint64_t detail_meshes    = arrays.add<dtPolyDetail>   (header.detailMeshCount);
    const uint64_t detail_vertices  = arrays.add<float[3]>       (header.detailVertCount);
    const uint64_t detail_triangles = arrays.add<Detail_triangle>(header.detailTriCount);
    const uint64_t volume_nodes     = arrays.add<dtBVNode>       (header.bvNodeCount);
    if (arrays.get_size() != tile.size()) {
        return fmt::format("it has {} bytes, and its counts need {}", tile.size(), arrays.get_size());
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (!is_coordinate(header.bmin[axis]) || !is_coordinate(header.bmax[axis]) || (header.bmin[axis] > header.bmax[axis])) {
            return "its bounds are not usable";
        }
    }
    if (
        !is_length(header.walkableHeight) || !is_length(header.walkableRadius) || !is_length(header.walkableClimb) ||
        !is_length(header.bvQuantFactor)
    ) {
        return "a value of its header is not usable";
    }
    if (std::string error = get_detour_extent_error(header.bmin, header.bmax, header.bvQuantFactor); !error.empty()) {
        return error;
    }
    if (!are_coordinates(arrays, vertices, header.vertCount) || !are_coordinates(arrays, detail_vertices, header.detailVertCount)) {
        return "a vertex is not finite";
    }
    for (int32_t p = 0; p < header.polyCount; ++p) {
        const dtPoly polygon = arrays.get<dtPoly>(polygons, static_cast<uint64_t>(p));
        if ((polygon.getType() != DT_POLYTYPE_GROUND) || (polygon.vertCount < 3) || (polygon.vertCount > DT_VERTS_PER_POLYGON)) {
            return fmt::format("polygon {} is of type {} with {} vertices", p, polygon.getType(), polygon.vertCount);
        }
        for (int edge = 0; edge < polygon.vertCount; ++edge) {
            if (polygon.verts[edge] >= header.vertCount) {
                return fmt::format("polygon {} names vertex {} of {}", p, polygon.verts[edge], header.vertCount);
            }
            const unsigned int neighbour = polygon.neis[edge];
            const bool         is_known  = ((neighbour & DT_EXT_LINK) != 0) ? ((neighbour & ~static_cast<unsigned int>(DT_EXT_LINK)) < 8) : (neighbour <= static_cast<unsigned int>(header.polyCount));
            if (!is_known) {
                return fmt::format("polygon {} names neighbour {} of {}", p, neighbour, header.polyCount);
            }
        }
        const dtPolyDetail detail = arrays.get<dtPolyDetail>(detail_meshes, static_cast<uint64_t>(p));
        if (
            ((static_cast<uint64_t>(detail.vertBase) + detail.vertCount) > static_cast<uint64_t>(header.detailVertCount)) ||
            ((static_cast<uint64_t>(detail.triBase)  + detail.triCount)  > static_cast<uint64_t>(header.detailTriCount))
        ) {
            return fmt::format("the detail mesh of polygon {} is outside the tile's", p);
        }
        // Detour looks for the closest point on the boundary, and takes it that there is one.
        bool has_boundary = false;
        for (uint32_t t = 0; t < detail.triCount; ++t) {
            const Detail_triangle triangle = arrays.get<Detail_triangle>(detail_triangles, static_cast<uint64_t>(detail.triBase) + t);
            for (int corner = 0; corner < 3; ++corner) {
                if (triangle.vertices[corner] >= (static_cast<uint32_t>(polygon.vertCount) + detail.vertCount)) {
                    return fmt::format("detail triangle {} of polygon {} names vertex {}", t, p, triangle.vertices[corner]);
                }
                has_boundary = has_boundary || (((triangle.edge_flags >> (corner * 2)) & DT_DETAIL_EDGE_BOUNDARY) != 0);
            }
        }
        if (!has_boundary) {
            return fmt::format("the detail mesh of polygon {} has no boundary", p);
        }
    }
    for (int32_t n = 0; n < header.bvNodeCount; ++n) {
        const int64_t value = arrays.get<dtBVNode>(volume_nodes, static_cast<uint64_t>(n)).i;
        if ((value >= header.polyCount) || ((n - value) > header.bvNodeCount)) {
            return fmt::format("volume node {} names {}", n, value);
        }
    }
    return {};
}

} // namespace editor
