// Grid::from_function: rasterize an erhe::sdf function into a level set (doc/erhe/voxel.md).

#include "erhe_voxel/voxel.hpp"
#include "erhe_voxel/grid_impl.hpp"

#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <openvdb/openvdb.h>
#include <openvdb/tools/LevelSetRebuild.h>
#include <openvdb/tools/Prune.h>
#include <openvdb/tools/SignedFloodFill.h>

#include <tbb/blocked_range.h>
#include <tbb/enumerable_thread_specific.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace erhe::voxel {

namespace {

constexpr int         block_size        = 32;
constexpr int         leaf_size         = 8;
constexpr int         leaves_per_axis   = block_size / leaf_size;
constexpr std::size_t leaves_per_block  = static_cast<std::size_t>(leaves_per_axis * leaves_per_axis * leaves_per_axis);
constexpr std::size_t voxels_per_leaf   = static_cast<std::size_t>(leaf_size * leaf_size * leaf_size);
constexpr std::size_t blocks_per_task   = 8;

static_assert(openvdb::FloatTree::LeafNodeType::DIM == leaf_size);

[[nodiscard]] auto floor_div(const int a, const int b) -> int
{
    const int q = a / b;
    return (((a % b) != 0) && ((a < 0) != (b < 0))) ? (q - 1) : q;
}

[[nodiscard]] auto index_to_world(const openvdb::Coord& coord, const float voxel_size) -> glm::vec3
{
    return glm::vec3{static_cast<float>(coord.x()), static_cast<float>(coord.y()), static_cast<float>(coord.z())} * voxel_size;
}

// Exact signed distance to an axis-aligned box; half extents may be negative (an empty box).
class Box_distance
{
public:
    Box_distance(const erhe::math::Aabb& box, const float shrink)
        : m_center      {box.center()}
        , m_half_extents{(0.5f * box.diagonal()) - glm::vec3{shrink}}
    {
    }

    [[nodiscard]] auto operator()(const glm::vec3 p) const -> float
    {
        const glm::vec3 q = glm::abs(p - m_center) - m_half_extents;
        return glm::length(glm::max(q, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
    }

private:
    glm::vec3 m_center;
    glm::vec3 m_half_extents;
};

class Thread_state
{
public:
    explicit Thread_state(const float background)
        : tree{std::make_shared<openvdb::FloatTree>(background)}
    {
    }

    openvdb::FloatTree::Ptr       tree;
    erhe::sdf::Sdf_scratch        scratch;
    std::vector<glm::vec3>        positions;
    std::vector<float>            f_values;
    std::vector<float>            radii;
    std::vector<float>            lipschitz;
    std::vector<bool>             keep;
    bool                          clipped{false};
    Function_rasterize_statistics statistics{};
};

class Rasterizer
{
public:
    Rasterizer(const Grid_create_info& create_info, const erhe::sdf::Sdf_function& function, const erhe::math::Aabb& box)
        : m_function    {function}
        , m_voxel_size  {create_info.voxel_size}
        , m_background  {create_info.voxel_size * static_cast<float>(create_info.narrow_band_width)}
        , m_trusted_band{function.get_clamp_distance()}
        , m_box_distance{box, m_background}
    {
        ERHE_VERIFY(m_trusted_band > 0.0f);
        const glm::ivec3 index_min{glm::floor(box.min / m_voxel_size)};
        const glm::ivec3 index_max{glm::ceil (box.max / m_voxel_size)};
        for (int axis = 0; axis < 3; ++axis) {
            m_block_min[axis]   = floor_div(index_min[axis], block_size);
            m_block_count[axis] = floor_div(index_max[axis], block_size) - m_block_min[axis] + 1;
        }
    }

    [[nodiscard]] auto get_total_block_count() const -> std::size_t
    {
        return static_cast<std::size_t>(m_block_count.x) * static_cast<std::size_t>(m_block_count.y) * static_cast<std::size_t>(m_block_count.z);
    }

    [[nodiscard]] auto get_background() const -> float
    {
        return m_background;
    }

    void rasterize_blocks(const std::size_t begin, const std::size_t end, Thread_state& state) const
    {
        // Step 1: block centers in one batch, bounding sphere over the voxel centers of the block.
        const std::size_t count = end - begin;
        ERHE_VERIFY(count <= blocks_per_task);
        std::array<openvdb::Coord, blocks_per_task> block_origins{};
        state.positions.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t block = begin + i;
            const int bx = static_cast<int>(block % static_cast<std::size_t>(m_block_count.x));
            const int by = static_cast<int>((block / static_cast<std::size_t>(m_block_count.x)) % static_cast<std::size_t>(m_block_count.y));
            const int bz = static_cast<int>(block / (static_cast<std::size_t>(m_block_count.x) * static_cast<std::size_t>(m_block_count.y)));
            block_origins[i] = openvdb::Coord{
                (m_block_min.x + bx) * block_size,
                (m_block_min.y + by) * block_size,
                (m_block_min.z + bz) * block_size
            };
            state.positions[i] = index_to_world(block_origins[i], m_voxel_size) + glm::vec3{cell_center_offset(block_size)};
        }
        state.statistics.block_count += static_cast<std::int64_t>(count);
        cull(state, cell_radius(block_size));

        // Copy the keep flags: rasterize_block() reuses the batch buffers.
        std::array<bool, blocks_per_task> keep{};
        std::copy(state.keep.begin(), state.keep.end(), keep.begin());
        for (std::size_t i = 0; i < count; ++i) {
            if (keep[i]) {
                rasterize_block(block_origins[i], state);
            }
        }
    }

private:
    [[nodiscard]] auto cell_center_offset(const int size) const -> float
    {
        return 0.5f * static_cast<float>(size - 1) * m_voxel_size;
    }
    [[nodiscard]] auto cell_radius(const int size) const -> float
    {
        return std::sqrt(3.0f) * cell_center_offset(size);
    }

    // Evaluates g at state.positions, sets state.lipschitz to the bound L of g over each sphere
    // and state.keep where the sphere may hold a band voxel (abs(g) < L * background).
    void cull(Thread_state& state, const float radius) const
    {
        const std::size_t count = state.positions.size();
        state.f_values.resize(count);
        state.radii.assign(count, radius);
        state.lipschitz.resize(count);
        state.keep.resize(count);
        m_function.evaluate(state.positions, state.f_values, {}, state.scratch);
        m_function.get_lipschitz(state.positions, state.radii, state.lipschitz, state.scratch);
        state.statistics.evaluated_point_count += static_cast<std::int64_t>(count);
        for (std::size_t i = 0; i < count; ++i) {
            const float g = std::max(state.f_values[i], m_box_distance(state.positions[i]));
            const float l = std::max(state.lipschitz[i], 1.0f); // the box distance has bound 1
            state.lipschitz[i] = l;
            state.keep[i] = (std::abs(g) <= (l * (radius + m_background)));
        }
    }

    void rasterize_block(const openvdb::Coord& block_origin, Thread_state& state) const
    {
        ++state.statistics.kept_block_count;

        // Step 2: the 64 leaves of the block.
        state.positions.resize(leaves_per_block);
        std::array<openvdb::Coord, leaves_per_block> leaf_origins{};
        std::size_t n = 0;
        for (int lx = 0; lx < leaves_per_axis; ++lx) {
            for (int ly = 0; ly < leaves_per_axis; ++ly) {
                for (int lz = 0; lz < leaves_per_axis; ++lz) {
                    leaf_origins[n] = block_origin + openvdb::Coord{lx * leaf_size, ly * leaf_size, lz * leaf_size};
                    state.positions[n] = index_to_world(leaf_origins[n], m_voxel_size) + glm::vec3{cell_center_offset(leaf_size)};
                    ++n;
                }
            }
        }
        cull(state, cell_radius(leaf_size));

        // Copy the keep flags and bounds: rasterize_leaf() reuses the batch buffers.
        std::array<bool, leaves_per_block>  keep{};
        std::array<float, leaves_per_block> lipschitz{};
        std::copy(state.keep.begin(), state.keep.end(), keep.begin());
        std::copy(state.lipschitz.begin(), state.lipschitz.end(), lipschitz.begin());
        for (std::size_t i = 0; i < leaves_per_block; ++i) {
            if (keep[i]) {
                rasterize_leaf(leaf_origins[i], lipschitz[i], state);
            }
        }
    }

    // Step 3: the 512 voxels of one leaf in one batch. The band is abs(g) < L * background, L the
    // leaf's bound (>= 1): where the gradient exceeds 1, a voxel next to the surface has abs(g) > background.
    // A voxel where f lies beyond the trusted band stays out of the band when no voxel next to a zero
    // crossing can lie there (L * voxel size below the band): the clamp plateau of a grid function.
    void rasterize_leaf(const openvdb::Coord& leaf_origin, const float lipschitz, Thread_state& state) const
    {
        using Leaf = openvdb::FloatTree::LeafNodeType;
        ++state.statistics.kept_leaf_count;

        state.positions.resize(voxels_per_leaf);
        state.f_values .resize(voxels_per_leaf);
        for (openvdb::Index offset = 0; offset < voxels_per_leaf; ++offset) {
            state.positions[offset] = index_to_world(leaf_origin + Leaf::offsetToLocalCoord(offset), m_voxel_size);
        }
        m_function.evaluate(state.positions, state.f_values, {}, state.scratch);
        state.statistics.evaluated_point_count += static_cast<std::int64_t>(voxels_per_leaf);

        const float band           = lipschitz * m_background; // infinity: every voxel of the leaf is active
        const bool  plateau_culled = (lipschitz * m_voxel_size) < m_trusted_band;
        std::array<bool, voxels_per_leaf> active{};
        bool in_band = false;
        for (std::size_t i = 0; i < voxels_per_leaf; ++i) {
            const float f = state.f_values[i];
            const float b = m_box_distance(state.positions[i]);
            const float g = std::max(f, b);
            // g takes f outside the shape, and inside it unless the box cuts there.
            const bool on_plateau = plateau_culled && ((f >= m_trusted_band) || ((f <= -m_trusted_band) && (b <= f)));
            active[i] = !on_plateau && (std::abs(g) < band);
            in_band   = in_band || active[i];
            if ((f < 0.0f) && (b > f) && (std::abs(g) <= m_voxel_size)) {
                state.clipped = true;
            }
            state.f_values[i] = g;
        }
        if (!in_band) {
            return;
        }

        ++state.statistics.written_leaf_count;
        // Stored as g / L, a lower bound of the distance that keeps the zero crossings of the leaf;
        // clamped to +/- background (an infinite L stores g clamped).
        const float scale = std::isinf(lipschitz) ? 1.0f : (1.0f / lipschitz);
        Leaf* leaf = state.tree->touchLeaf(leaf_origin);
        ERHE_VERIFY(leaf != nullptr);
        for (openvdb::Index offset = 0; offset < voxels_per_leaf; ++offset) {
            const float value = std::clamp(state.f_values[offset] * scale, -m_background, m_background);
            if (active[offset]) {
                leaf->setValueOn(offset, value);
            } else {
                leaf->setValueOff(offset, value);
            }
        }
    }

    const erhe::sdf::Sdf_function& m_function;
    float                          m_voxel_size;
    float                          m_background;
    float                          m_trusted_band; // get_clamp_distance() of the function
    Box_distance                   m_box_distance;
    glm::ivec3                     m_block_min  {0};
    glm::ivec3                     m_block_count{0};
};

void accumulate(Function_rasterize_statistics& sum, const Function_rasterize_statistics& part)
{
    sum.block_count           += part.block_count;
    sum.kept_block_count      += part.kept_block_count;
    sum.kept_leaf_count       += part.kept_leaf_count;
    sum.written_leaf_count    += part.written_leaf_count;
    sum.evaluated_point_count += part.evaluated_point_count;
}

} // anonymous namespace

auto Grid::from_function(
    const Grid_create_info&        create_info,
    const erhe::sdf::Sdf_function& function,
    const erhe::math::Aabb&        box
) -> Function_rasterize_result
{
    ensure_openvdb_initialized();
    ERHE_VERIFY(create_info.voxel_size > 0.0f);
    ERHE_VERIFY(create_info.narrow_band_width > 0);

    Grid result_grid{create_info};
    if (!box.is_valid_3d()) {
        return Function_rasterize_result{.grid = std::move(result_grid)};
    }

    const Rasterizer rasterizer{create_info, function, box};
    tbb::enumerable_thread_specific<Thread_state> thread_states{
        [&rasterizer]() { return Thread_state{rasterizer.get_background()}; }
    };

    // Step 4: blocks in parallel, each thread filling its own tree.
    tbb::parallel_for(
        tbb::blocked_range<std::size_t>{0, rasterizer.get_total_block_count(), blocks_per_task},
        [&rasterizer, &thread_states](const tbb::blocked_range<std::size_t>& range) {
            rasterizer.rasterize_blocks(range.begin(), range.end(), thread_states.local());
        },
        tbb::simple_partitioner{}
    );

    openvdb::FloatGrid::Ptr grid = result_grid.m_impl->grid();
    openvdb::FloatTree&     tree = grid->tree();
    bool                          clipped = false;
    Function_rasterize_statistics statistics{};
    for (Thread_state& state : thread_states) {
        tree.merge(*state.tree); // leaves are disjoint: each block belongs to one task
        clipped = clipped || state.clipped;
        accumulate(statistics, state.statistics);
    }

    // Step 5: signs of the tiles and inactive voxels, then a true distance for an inexact function
    // or a clipped result (max(f, box_distance) is not a distance outside).
    openvdb::tools::signedFloodFill(tree);
    openvdb::tools::pruneLevelSet(tree);
    if ((!function.is_exact() || clipped) && !tree.empty()) {
        openvdb::FloatGrid::Ptr rebuilt = openvdb::tools::levelSetRebuild(
            *grid,
            0.0f,
            static_cast<float>(create_info.narrow_band_width)
        );
        result_grid = Grid{std::make_unique<Grid_impl>(rebuilt, create_info.narrow_band_width)};
    }

    return Function_rasterize_result{
        .grid       = std::move(result_grid),
        .clipped    = clipped,
        .statistics = statistics
    };
}

} // namespace erhe::voxel
