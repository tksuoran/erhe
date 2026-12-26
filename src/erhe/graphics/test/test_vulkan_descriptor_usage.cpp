// The set 0 bindings that a SPIR-V module accesses, and the size of a descriptor pool; no graphics device involved.

#include "erhe_graphics/vulkan/vulkan_descriptor_set_allocator.hpp"
#include "erhe_graphics/vulkan/vulkan_descriptor_usage.hpp"

#include <SPIRV/spirv.hpp11>

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace {

using namespace erhe::graphics;

class Module
{
public:
    void add(const spv::Op op, const std::initializer_list<unsigned int> operands)
    {
        m_words.push_back((static_cast<unsigned int>(operands.size() + 1) << 16u) | static_cast<unsigned int>(op));
        m_words.insert(m_words.end(), operands);
    }

    void decorate(const unsigned int id, const unsigned int set, const unsigned int binding)
    {
        add(spv::Op::OpDecorate, {id, static_cast<unsigned int>(spv::Decoration::DescriptorSet), set});
        add(spv::Op::OpDecorate, {id, static_cast<unsigned int>(spv::Decoration::Binding),       binding});
    }

    [[nodiscard]] auto get_used_bindings() const -> uint64_t
    {
        return get_used_set_0_bindings(m_words);
    }

private:
    std::vector<unsigned int> m_words{0x07230203u, 0x00010300u, 0u, 100u, 0u};
};

TEST(Vulkan_descriptor_usage, a_declaration_is_no_use)
{
    Module module;
    module.decorate(10, 0, 3);
    module.add(spv::Op::OpVariable, {1, 10, 2});
    EXPECT_EQ(module.get_used_bindings(), 0u);
}

TEST(Vulkan_descriptor_usage, every_kind_of_access)
{
    Module module;
    for (unsigned int i = 0; i < 9; ++i) {
        module.decorate(10 + i, 0, i * 7);
    }
    module.add(spv::Op::OpAccessChain,         {1, 50, 10, 2});
    module.add(spv::Op::OpInBoundsAccessChain, {1, 51, 11, 2});
    module.add(spv::Op::OpLoad,                {1, 52, 12});
    module.add(spv::Op::OpStore,               {13, 52});
    module.add(spv::Op::OpArrayLength,         {1, 53, 14, 0});
    module.add(spv::Op::OpImageTexelPointer,   {1, 54, 15, 2, 2});
    module.add(spv::Op::OpCopyMemory,          {16, 17});
    module.add(spv::Op::OpFunctionCall,        {1, 55, 56, 2, 18});
    uint64_t expected = 0;
    for (unsigned int i = 0; i < 9; ++i) {
        expected = expected | get_binding_bit(i * 7);
    }
    EXPECT_EQ(module.get_used_bindings(), expected);
}

TEST(Vulkan_descriptor_usage, another_set_and_a_literal_are_no_use)
{
    Module module;
    module.decorate(10, 1, 0); // the texture heap
    module.decorate(11, 0, 1);
    module.add(spv::Op::OpLoad,             {1, 50, 10});
    module.add(spv::Op::OpCompositeExtract, {1, 51, 50, 11}); // 11 is an index here
    EXPECT_EQ(module.get_used_bindings(), 0u);
}

TEST(Vulkan_descriptor_usage, no_module)
{
    EXPECT_EQ(get_used_set_0_bindings({}), 0u);
}

TEST(Vulkan_descriptor_pool, a_new_pool_holds_a_set_of_any_layout)
{
    const std::size_t             image_index = get_set_0_descriptor_type_index(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    Set_0_descriptor_counts       layout_counts{};
    const Set_0_descriptor_counts usual = choose_descriptor_pool_counts(layout_counts);
    layout_counts[image_index] = usual[image_index] + 1;
    const Set_0_descriptor_counts counts = choose_descriptor_pool_counts(layout_counts);
    for (std::size_t i = 0; i < counts.size(); ++i) {
        EXPECT_GT(usual[i], 0u);
        EXPECT_EQ(counts[i], (i == image_index) ? layout_counts[i] : usual[i]);
        EXPECT_EQ(get_set_0_descriptor_type_index(get_set_0_descriptor_type(i)), i);
    }
}

TEST(Vulkan_descriptor_pool, budget)
{
    Set_0_descriptor_counts pool_counts{};
    pool_counts[0] = 3;
    pool_counts[1] = descriptor_pool_set_count + 1;
    Descriptor_pool_budget        budget{pool_counts};
    const Set_0_descriptor_counts both{2, 1};
    const Set_0_descriptor_counts second{0, 1};
    const Set_0_descriptor_counts third{0, 0, 1};
    for (int round = 0; round < 2; ++round) {
        EXPECT_TRUE (budget.take(both));
        EXPECT_FALSE(budget.take(both)); // one of the first type is left
        EXPECT_FALSE(budget.take(third));
        for (uint32_t i = 1; i < descriptor_pool_set_count; ++i) {
            EXPECT_TRUE(budget.take(second));
        }
        EXPECT_FALSE(budget.take(second)); // the pool has all its sets
        budget.reset();
    }
}

} // anonymous namespace
