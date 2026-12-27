#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graphics {

// The on-disk side of the Metal 4 pipeline archive (Pipeline_compiler,
// metal4_pipeline_compiler.hpp). The functions take no Metal objects, so
// they are tested without a device (erhe_graphics_tests).
//
// MTL::Device::newArchive crashes (SIGSEGV inside Metal) on a file that is
// not an archive, so an archive is opened only when a manifest written
// beside it names its exact size and content hash: a file that is absent,
// truncated, partially replaced or not written by erhe is ignored.

// metal4_<FNV-1a 64 of the GPU name, hex>_<OS build>: the OS build names the
// Metal compiler, so an archive of another GPU or OS is never opened.
[[nodiscard]] auto make_metal4_pipeline_archive_stem(std::string_view gpu_name, std::string_view os_build) -> std::string;

// <directory>/<stem>.<generation>.mtl4archive (doc/erhe/metal4_backend.md "Pipeline archive")
[[nodiscard]] auto make_metal4_pipeline_archive_path(
    const std::filesystem::path& directory,
    std::string_view             stem,
    uint64_t                     generation
) -> std::filesystem::path;

class Metal4_pipeline_archive_generation
{
public:
    uint64_t              generation{0};
    std::filesystem::path path;
};

// The archive files of the stem, valid or not, newest generation first.
[[nodiscard]] auto find_metal4_pipeline_archive_generations(
    const std::filesystem::path& directory,
    std::string_view             stem
) -> std::vector<Metal4_pipeline_archive_generation>;

// Removes the oldest generations above keep_count; returns the number removed.
[[nodiscard]] auto remove_old_metal4_pipeline_archive_generations(
    const std::filesystem::path& directory,
    std::string_view             stem,
    std::size_t                  keep_count
) -> std::size_t;

// <archive path>.manifest
[[nodiscard]] auto get_metal4_pipeline_archive_manifest_path(const std::filesystem::path& archive_path) -> std::filesystem::path;

// "erhe metal4 pipeline archive 1\nsize <bytes>\nfnv1a64 <16 hex digits>\n"
[[nodiscard]] auto make_metal4_pipeline_archive_manifest(std::span<const uint8_t> archive_bytes) -> std::string;

// True when the archive and its manifest exist and the manifest matches the
// archive's bytes; otherwise false with the reason in out_reason.
[[nodiscard]] auto check_metal4_pipeline_archive(
    const std::filesystem::path& archive_path,
    std::string&                 out_reason
) -> bool;

// Installs a freshly serialized archive as the next generation and returns
// its path. The archive comes before its manifest, so an interrupted install
// leaves an archive that is ignored. Empty with out_error set on failure.
// The temporary file is removed either way.
[[nodiscard]] auto install_metal4_pipeline_archive(
    const std::filesystem::path& temporary_archive_path,
    const std::filesystem::path& directory,
    std::string_view             stem,
    std::string&                 out_error
) -> std::filesystem::path;

// Removes the temporary files of the stem (<stem>.*.<pid>.tmp) whose process
// no longer runs. Returns the number removed.
[[nodiscard]] auto remove_stale_metal4_pipeline_archive_temporaries(
    const std::filesystem::path& directory,
    std::string_view             stem
) -> std::size_t;

} // namespace erhe::graphics
