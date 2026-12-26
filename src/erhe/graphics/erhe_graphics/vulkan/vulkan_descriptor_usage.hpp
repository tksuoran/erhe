#pragma once

#include <cstdint>
#include <span>

// Which bindings of descriptor set 0 a program reads or writes, without a device
// (doc/erhe/vulkan_backend.md "Without push descriptors").

namespace erhe::graphics {

constexpr uint32_t max_set_0_binding_count = 64; // bits of a binding mask

[[nodiscard]] constexpr auto get_binding_bit(const uint32_t binding) -> uint64_t
{
    return uint64_t{1} << binding;
}

// The bindings that a function of the SPIR-V module accesses, as a mask. A declaration alone is no use.
[[nodiscard]] auto get_used_set_0_bindings(std::span<const unsigned int> spirv) -> uint64_t;

} // namespace erhe::graphics
