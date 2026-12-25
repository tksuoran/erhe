#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace fastgltf { class Asset; }

namespace erhe::gltf {

// Nodes nested deeper than this are refused: the importer and the scene walk the node tree recursively.
constexpr std::size_t c_max_node_depth{256};

// The most elements of an accessor that has no bytes in the file (no bufferView: all zeros).
constexpr std::size_t c_max_element_count_without_bytes{std::size_t{1} << 20};

// (mesh index, primitive index)
using Gltf_primitive_key = std::pair<std::size_t, std::size_t>;

class Gltf_check_arguments
{
public:
    // How many bytes each buffer has, nullopt for one without bytes; empty when the caller reads no buffer.
    std::span<const std::optional<std::uint64_t>>    buffer_sizes;
    // The ERHE_geometry JSON of the primitives that have it; null for none.
    const std::map<Gltf_primitive_key, std::string>* geometry_extensions{nullptr};
};

class Gltf_check_result
{
public:
    std::vector<std::string>     errors;             // why the file is refused; empty when it can be read
    std::vector<std::string>     warnings;           // one per element that was left out
    std::set<Gltf_primitive_key> refused_geometries; // primitives whose ERHE_geometry is not to be read
    std::set<std::size_t>        geometry_accessors; // what the accepted ERHE_geometry payloads read
    std::set<std::size_t>        geometry_views;
};

// Checks a parsed document before the importer reads it, and takes out of `asset` the references that cannot be
// followed. What is refused and what is left out: doc/erhe/gltf.md "Checking a file".
[[nodiscard]] auto check_gltf(fastgltf::Asset& asset, const Gltf_check_arguments& arguments) -> Gltf_check_result;

} // namespace erhe::gltf
