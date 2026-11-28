// Layer materials (doc/erhe/primitive.md "Layer materials"): a runtime list of up to eight materials that advances
// the change serial when it changes.

#include "erhe_primitive/material.hpp"

#include <gtest/gtest.h>

#include <memory>

using erhe::primitive::Layer_materials;
using erhe::primitive::Material;

TEST(Material_layers, a_new_material_has_none)
{
    const Material material{"layered"};
    EXPECT_FALSE(material.has_layer_materials());
    for (const std::shared_ptr<Material>& layer : material.get_layer_materials()) {
        EXPECT_EQ(layer, nullptr);
    }
}

TEST(Material_layers, a_change_advances_the_serial_and_an_equal_list_does_not)
{
    Material                        material{"layered"};
    const std::shared_ptr<Material> grass = std::make_shared<Material>("grass");
    const std::shared_ptr<Material> rock  = std::make_shared<Material>("rock");
    Layer_materials layers{};
    layers[0] = grass;
    layers[5] = rock;

    const uint64_t before = material.get_change_serial();
    material.set_layer_materials(layers);
    EXPECT_GT(material.get_change_serial(), before);
    EXPECT_TRUE(material.has_layer_materials());
    EXPECT_EQ(material.get_layer_materials()[0], grass);
    EXPECT_EQ(material.get_layer_materials()[1], nullptr);
    EXPECT_EQ(material.get_layer_materials()[5], rock);

    const uint64_t after = material.get_change_serial();
    material.set_layer_materials(layers);
    EXPECT_EQ(material.get_change_serial(), after);

    material.set_layer_materials(Layer_materials{});
    EXPECT_GT(material.get_change_serial(), after);
    EXPECT_FALSE(material.has_layer_materials());
}

TEST(Material_layers, a_copy_carries_the_list)
{
    Material                        material{"layered"};
    const std::shared_ptr<Material> grass = std::make_shared<Material>("grass");
    Layer_materials layers{};
    layers[2] = grass;
    material.set_layer_materials(layers);

    const Material copy{material};
    EXPECT_EQ(copy.get_layer_materials()[2], grass);
    EXPECT_TRUE(copy == material);
}

TEST(Material_layers, the_height_blend_switch_is_a_shader_variant_property_that_advances_the_serial)
{
    Material material{"layered"};
    EXPECT_FALSE(material.get_layer_height_blend());
    EXPECT_NE((Material::layer_height_blend_property.get().get_default_metadata().flags & erhe::property::Property_flags::affects_shader_variant), 0u);

    const uint64_t before = material.get_change_serial();
    material.set_layer_height_blend(true);
    EXPECT_TRUE(material.get_layer_height_blend());
    EXPECT_GT(material.get_change_serial(), before);
    EXPECT_TRUE(material.get_values().layer_height_blend);

    // A snapshot carries the switch.
    erhe::primitive::Material_values values{};
    values.layer_height_blend = true;
    Material from_values{"from values"};
    from_values.set_values(values);
    EXPECT_TRUE(from_values.get_layer_height_blend());
}
