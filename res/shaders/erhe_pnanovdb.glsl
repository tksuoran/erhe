// NanoVDB grids in the read-only storage block sdf_buffer { uint words[]; }, read through
// PNanoVDB.h (doc/erhe/voxel.md "NanoVDB"). The includer defines ERHE_PNANOVDB_VALUE_TYPE.

#ifndef ERHE_PNANOVDB_GLSL_INCLUDED
#define ERHE_PNANOVDB_GLSL_INCLUDED

#if !defined(ERHE_PNANOVDB_VALUE_TYPE)
#error "ERHE_PNANOVDB_VALUE_TYPE (an erhe::voxel::Nanovdb_value_type value) is not defined"
#endif

#define PNANOVDB_GLSL
#define pnanovdb_buf_data sdf_buffer.words
#include "pnanovdb/PNanoVDB.h"

// erhe::voxel::Nanovdb_value_type: float32 = 0, half16 = 1, fp8 = 2, fp16 = 3
#if ERHE_PNANOVDB_VALUE_TYPE == 0
#   define ERHE_PNANOVDB_GRID_TYPE PNANOVDB_GRID_TYPE_FLOAT
#elif ERHE_PNANOVDB_VALUE_TYPE == 1
#   define ERHE_PNANOVDB_GRID_TYPE PNANOVDB_GRID_TYPE_HALF
#elif ERHE_PNANOVDB_VALUE_TYPE == 2
#   define ERHE_PNANOVDB_GRID_TYPE PNANOVDB_GRID_TYPE_FP8
#elif ERHE_PNANOVDB_VALUE_TYPE == 3
#   define ERHE_PNANOVDB_GRID_TYPE PNANOVDB_GRID_TYPE_FP16
#else
#   error "ERHE_PNANOVDB_VALUE_TYPE is not 0, 1, 2 or 3"
#endif

// The stored value at ijk, active or not; level is where the accessor found it (0 = leaf).
float erhe_pnanovdb_read_value(inout pnanovdb_readaccessor_t accessor, ivec3 ijk, out uint level)
{
    pnanovdb_buf_t buf = pnanovdb_buf_t(0u);
    level = 0u;
    pnanovdb_address_t address = pnanovdb_readaccessor_get_value_address_and_level(
        ERHE_PNANOVDB_GRID_TYPE, buf, accessor, ijk, level
    );
#if ERHE_PNANOVDB_VALUE_TYPE == 0
    return pnanovdb_read_float(buf, address);
#elif ERHE_PNANOVDB_VALUE_TYPE == 1
    return pnanovdb_read_half(buf, address);
#elif ERHE_PNANOVDB_VALUE_TYPE == 2
    return pnanovdb_root_fp8_read_float(buf, address, ijk, level);
#else
    return pnanovdb_root_fp16_read_float(buf, address, ijk, level);
#endif
}

float erhe_pnanovdb_lerp(float a, float b, float t)
{
    return a + (t * (b - a)); // the operation order of openvdb::tools::BoxSampler
}

// Trilinear sample of the grid starting at grid_byte_offset; index_position = world position / voxel size.
float erhe_pnanovdb_sample(int grid_byte_offset, vec3 index_position)
{
    pnanovdb_buf_t          buf  = pnanovdb_buf_t(0u);
    pnanovdb_grid_handle_t  grid = pnanovdb_grid_handle_t(pnanovdb_address_t(uint(grid_byte_offset)));
    pnanovdb_root_handle_t  root = pnanovdb_tree_get_root(buf, pnanovdb_grid_get_tree(buf, grid));
    pnanovdb_readaccessor_t accessor;
    pnanovdb_readaccessor_init(accessor, root);

    vec3  base_position = floor(index_position);
    vec3  t             = index_position - base_position;
    ivec3 base          = ivec3(base_position);

    uint  level = 0u;
    float v000  = erhe_pnanovdb_read_value(accessor, base, level);

    // A tile (level 1: 8^3, 2: 128^3, 3: 4096^3) or the background (4: no root tile in the
    // 4096^3 block) that also holds the other 7 corners gives v000 at all 8.
    if (level > 0u) {
        int dim_log2 = (level == 1u) ? 3 : ((level == 2u) ? 7 : 12);
        ivec3 last = ivec3((1 << dim_log2) - 1);
        if (all(notEqual(base & last, last))) {
            return v000;
        }
    }

    uint  unused_level = 0u;
    float v001 = erhe_pnanovdb_read_value(accessor, base + ivec3(0, 0, 1), unused_level);
    float v010 = erhe_pnanovdb_read_value(accessor, base + ivec3(0, 1, 0), unused_level);
    float v011 = erhe_pnanovdb_read_value(accessor, base + ivec3(0, 1, 1), unused_level);
    float v100 = erhe_pnanovdb_read_value(accessor, base + ivec3(1, 0, 0), unused_level);
    float v101 = erhe_pnanovdb_read_value(accessor, base + ivec3(1, 0, 1), unused_level);
    float v110 = erhe_pnanovdb_read_value(accessor, base + ivec3(1, 1, 0), unused_level);
    float v111 = erhe_pnanovdb_read_value(accessor, base + ivec3(1, 1, 1), unused_level);

    return erhe_pnanovdb_lerp(
        erhe_pnanovdb_lerp(erhe_pnanovdb_lerp(v000, v001, t.z), erhe_pnanovdb_lerp(v010, v011, t.z), t.y),
        erhe_pnanovdb_lerp(erhe_pnanovdb_lerp(v100, v101, t.z), erhe_pnanovdb_lerp(v110, v111, t.z), t.y),
        t.x
    );
}

#endif // ERHE_PNANOVDB_GLSL_INCLUDED
