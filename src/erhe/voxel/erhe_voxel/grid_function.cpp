#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_verify/verify.hpp"

#include <tbb/task_arena.h>

#include <array>
#include <cmath>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace erhe::voxel {

// The value type of the preview grid buffers (D5 of doc/plans/geometry_graph/nanovdb_preview.md).
constexpr Nanovdb_value_type c_preview_value_type = Nanovdb_value_type::float32;

namespace {

constexpr std::size_t c_value_type_count = 4;
constexpr const char* c_library_name_prefix = "sdf_grid_nanovdb_";

// The converted buffer of one grid and value type; the strong references are held by the
// Grid_function objects and the emitted programs.
class Nanovdb_conversion
{
public:
    std::mutex                                         mutex; // held across the conversion of this grid and type only
    std::weak_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data;  // guarded by mutex
};

class Nanovdb_cache_entry
{
public:
    std::weak_ptr<const Grid>                                          grid;
    std::array<std::shared_ptr<Nanovdb_conversion>, c_value_type_count> conversions;
};

class Nanovdb_cache
{
public:
    std::mutex                       mutex;   // never held across a conversion
    std::vector<Nanovdb_cache_entry> entries; // guarded by mutex
};

[[nodiscard]] auto get_nanovdb_cache() -> Nanovdb_cache&
{
    static Nanovdb_cache cache;
    return cache;
}

[[nodiscard]] auto is_same_owner(const std::weak_ptr<const Grid>& lhs, const std::shared_ptr<const Grid>& rhs) -> bool
{
    return !lhs.owner_before(rhs) && !rhs.owner_before(lhs);
}

[[nodiscard]] auto get_conversion(const std::shared_ptr<const Grid>& grid, const std::size_t type_index) -> std::shared_ptr<Nanovdb_conversion>
{
    Nanovdb_cache& cache = get_nanovdb_cache();
    const std::lock_guard<std::mutex> lock{cache.mutex};
    Nanovdb_cache_entry* found = nullptr;
    for (Nanovdb_cache_entry& entry : cache.entries) {
        if (is_same_owner(entry.grid, grid)) {
            found = &entry;
            break;
        }
    }
    if (found == nullptr) {
        std::erase_if(
            cache.entries,
            [](const Nanovdb_cache_entry& entry) -> bool { return entry.grid.expired(); }
        );
        found = &cache.entries.emplace_back(Nanovdb_cache_entry{.grid = grid, .conversions = {}});
    }
    std::shared_ptr<Nanovdb_conversion>& conversion = found->conversions[type_index];
    if (!conversion) {
        conversion = std::make_shared<Nanovdb_conversion>();
    }
    return conversion;
}

// Converts once per grid and value type (doc/erhe/voxel.md "Grid function"); runs on the evaluation worker.
[[nodiscard]] auto get_cached_nanovdb_data(
    const std::shared_ptr<const Grid>& grid,
    const Nanovdb_value_type           value_type
) -> std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>
{
    const std::size_t type_index = static_cast<std::size_t>(value_type);
    ERHE_VERIFY(type_index < c_value_type_count);

    const std::shared_ptr<Nanovdb_conversion> conversion = get_conversion(grid, type_index);
    const std::lock_guard<std::mutex> lock{conversion->mutex};
    std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data = conversion->data.lock();
    if (!data) {
        // Isolated: a thread waiting inside the conversion's parallel loops takes no outside
        // task, so it cannot re-enter this conversion while holding its mutex.
        data = tbb::this_task_arena::isolate(
            [&grid, value_type]() -> std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> {
                return erhe::sdf::make_sdf_glsl_buffer_data(grid->to_nanovdb(value_type));
            }
        );
        conversion->data = data;
    }
    return data;
}

[[nodiscard]] auto make_bounds(const Grid& grid) -> erhe::math::Aabb
{
    const erhe::math::Aabb aabb = grid.get_aabb();
    if (!aabb.is_valid_3d()) {
        // No active voxel: no negative region. A zero-size box, since an invalid box means unbounded.
        return erhe::math::Aabb{.min = glm::vec3{0.0f}, .max = glm::vec3{0.0f}};
    }
    return erhe::sdf::bounds_grown(aabb, grid.get_background());
}

} // anonymous namespace

Grid_function::Grid_function(std::shared_ptr<const Grid> grid)
    : Grid_function{std::move(grid), c_preview_value_type}
{
}

Grid_function::Grid_function(std::shared_ptr<const Grid> grid, const Nanovdb_value_type value_type)
    : m_grid      {std::move(grid)}
    , m_value_type{value_type}
{
    ERHE_VERIFY(m_grid);
    m_bounds = make_bounds(*m_grid);
}

void Grid_function::evaluate(
    const std::span<const glm::vec3> positions,
    const std::span<float>           distances,
    const std::span<float>           ids,
    erhe::sdf::Sdf_scratch&
) const
{
    m_grid->sample(positions, distances);
    for (float& id : ids) {
        id = 0.0f;
    }
}

void Grid_function::get_lipschitz(
    std::span<const glm::vec3>,
    std::span<const float>,
    const std::span<float> bounds,
    erhe::sdf::Sdf_scratch&
) const
{
    // Each partial derivative of a trilinear sample interpolates edge differences of at most one voxel
    // (doc/erhe/voxel.md "Grid function"), so the gradient length is at most sqrt(3), reached at a corner.
    const float sqrt_3 = std::sqrt(3.0f);
    for (float& bound : bounds) {
        bound = sqrt_3;
    }
}

auto Grid_function::get_bounds() const -> erhe::math::Aabb
{
    return m_bounds;
}

auto Grid_function::is_exact() const -> bool
{
    return false;
}

auto Grid_function::get_clamp_distance() const -> float
{
    return m_grid->get_background();
}

auto Grid_function::get_nanovdb_data() const -> std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>
{
    {
        const std::lock_guard<std::mutex> lock{m_nanovdb_mutex};
        if (m_nanovdb_data) {
            return m_nanovdb_data;
        }
    }
    // Outside m_nanovdb_mutex; the cache gives a concurrent emit of this function the same object.
    std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data = get_cached_nanovdb_data(m_grid, m_value_type);
    const std::lock_guard<std::mutex> lock{m_nanovdb_mutex};
    if (!m_nanovdb_data) {
        m_nanovdb_data = std::move(data);
    }
    return m_nanovdb_data;
}

void Grid_function::emit_glsl(erhe::sdf::Sdf_glsl_emitter& emitter) const
{
    // One value type per program: erhe_pnanovdb.glsl is included once (doc/erhe/voxel.md "Grid function").
    const std::string value_type   = std::to_string(static_cast<unsigned int>(m_value_type));
    const std::string library_name = std::string{c_library_name_prefix} + value_type;
    const std::string_view added = emitter.find_library_function(c_library_name_prefix);
    if (!added.empty() && (added != library_name)) {
        emitter.set_unsupported("grids of different NanoVDB value types");
        emitter.set_body("    return vec2(0.0, 0.0);\n");
        return;
    }
    emitter.add_library_function(
        library_name,
        "#define ERHE_PNANOVDB_VALUE_TYPE " + value_type + "\n"
        "#include \"erhe_pnanovdb.glsl\""
    );
    const std::string grid_byte_offset   = emitter.add_buffer_data(get_nanovdb_data());
    const std::string inverse_voxel_size = emitter.add_float_parameter(1.0f / m_grid->get_voxel_size());
    // The index position of the grid's linear transform; the stored values are clamped to the band.
    emitter.set_body(
        "    return vec2(erhe_pnanovdb_sample(" + grid_byte_offset + ", p * " + inverse_voxel_size + "), 0.0);\n"
    );
}

auto Grid_function::get_grid() const -> const std::shared_ptr<const Grid>&
{
    return m_grid;
}

auto Grid_function::get_value_type() const -> Nanovdb_value_type
{
    return m_value_type;
}

} // namespace erhe::voxel
