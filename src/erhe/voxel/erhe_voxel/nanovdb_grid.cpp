#include "erhe_voxel/voxel.hpp"
#include "erhe_voxel/grid_impl.hpp"

#include "erhe_verify/verify.hpp"

#ifdef _MSC_VER
#   pragma warning(push)
#   pragma warning(disable : 4146) // unary minus on unsigned (nanovdb/tools/GridChecksum.h)
#endif
#include <nanovdb/NanoVDB.h>
#include <nanovdb/tools/CreateNanoGrid.h>
#ifdef _MSC_VER
#   pragma warning(pop)
#endif

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace erhe::voxel {

namespace {

template<typename Build_type>
[[nodiscard]] auto convert(const openvdb::FloatGrid& grid) -> std::vector<std::uint32_t>
{
    nanovdb::GridHandle<nanovdb::HostBuffer> handle =
        nanovdb::tools::createNanoGrid<openvdb::FloatGrid, Build_type>(
            grid,
            nanovdb::tools::StatsMode::Default,
            nanovdb::CheckMode::Disable
        );
    const std::size_t byte_count = static_cast<std::size_t>(handle.bufferSize());
    ERHE_VERIFY((byte_count % 4) == 0);
    std::vector<std::uint32_t> words(byte_count / 4);
    if (byte_count > 0) {
        std::memcpy(words.data(), handle.data(), byte_count);
    }
    return words;
}

} // namespace

auto Grid::to_nanovdb(const Nanovdb_value_type value_type) const -> std::vector<std::uint32_t>
{
    const openvdb::FloatGrid& grid = *m_impl->grid();
    switch (value_type) {
        case Nanovdb_value_type::float32: return convert<float        >(grid);
        case Nanovdb_value_type::half16:  return convert<nanovdb::Half>(grid);
        case Nanovdb_value_type::fp8:     return convert<nanovdb::Fp8 >(grid);
        case Nanovdb_value_type::fp16:    return convert<nanovdb::Fp16>(grid);
    }
    ERHE_FATAL("Invalid Nanovdb_value_type");
}

} // namespace erhe::voxel
