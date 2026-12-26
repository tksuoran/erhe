#include "erhe_graphics/vulkan/vulkan_descriptor_usage.hpp"
#include "erhe_verify/verify.hpp"

#include <SPIRV/spirv.hpp11>

#include <cstddef>
#include <vector>

namespace erhe::graphics {

namespace {

constexpr std::size_t c_header_word_count = 5;
constexpr std::size_t c_id_bound_word     = 3;

class Descriptor_variable
{
public:
    uint32_t set        {0};
    uint32_t binding    {0};
    bool     has_binding{false};
};

// The operands of an instruction that are pointers: words first .. last - 1.
class Pointer_operands
{
public:
    std::size_t first{0};
    std::size_t last {0};
};

[[nodiscard]] auto get_pointer_operands(const spv::Op op, const std::size_t word_count) -> Pointer_operands
{
    switch (op) {
        case spv::Op::OpStore:                 return {1, 2};
        case spv::Op::OpCopyMemory:            return {1, 3};
        case spv::Op::OpLoad:
        case spv::Op::OpAccessChain:
        case spv::Op::OpInBoundsAccessChain:
        case spv::Op::OpPtrAccessChain:
        case spv::Op::OpInBoundsPtrAccessChain:
        case spv::Op::OpArrayLength:
        case spv::Op::OpImageTexelPointer:
        case spv::Op::OpCopyObject:            return {3, 4};
        case spv::Op::OpFunctionCall:          return {4, word_count};
        default:                               return {0, 0};
    }
}

} // anonymous namespace

auto get_used_set_0_bindings(const std::span<const unsigned int> spirv) -> uint64_t
{
    if (spirv.size() < c_header_word_count) {
        return 0;
    }

    // Decorations come before every function in a module.
    std::vector<Descriptor_variable> variables(spirv[c_id_bound_word]);
    uint64_t                         used_bindings = 0;
    std::size_t                      word_count    = 0;
    for (std::size_t offset = c_header_word_count; offset < spirv.size(); offset += word_count) {
        const spv::Op op = static_cast<spv::Op>(spirv[offset] & 0xffffu);
        word_count = spirv[offset] >> 16u;
        ERHE_VERIFY((word_count > 0) && (offset + word_count <= spirv.size()));

        if ((op == spv::Op::OpDecorate) && (word_count == 4)) {
            Descriptor_variable&  variable   = variables.at(spirv[offset + 1]);
            const spv::Decoration decoration = static_cast<spv::Decoration>(spirv[offset + 2]);
            if (decoration == spv::Decoration::DescriptorSet) {
                variable.set = spirv[offset + 3];
            } else if (decoration == spv::Decoration::Binding) {
                variable.binding     = spirv[offset + 3];
                variable.has_binding = true;
            }
            continue;
        }

        const Pointer_operands operands = get_pointer_operands(op, word_count);
        for (std::size_t i = operands.first; i < operands.last; ++i) {
            const Descriptor_variable& variable = variables.at(spirv[offset + i]);
            if (variable.has_binding && (variable.set == 0)) {
                ERHE_VERIFY(variable.binding < max_set_0_binding_count);
                used_bindings = used_bindings | get_binding_bit(variable.binding);
            }
        }
    }
    return used_bindings;
}

} // namespace erhe::graphics
