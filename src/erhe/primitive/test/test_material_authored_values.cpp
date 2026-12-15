// A Material's local values are its AUTHORED values (doc/erhe/property_system.md
// D32): a Material_values snapshot at the defaults leaves every property at
// Value_source::default_value, and the generic elision pass takes back what
// a field-by-field importer fill made local.

#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_object.hpp"

#include <gtest/gtest.h>

#include <memory>

using erhe::primitive::Material;
using erhe::primitive::Material_create_info;
using erhe::primitive::Material_values;
using namespace erhe::property;

TEST(Material_authored_values, a_create_info_at_the_defaults_authors_nothing)
{
    const Material material{Material_create_info{.name = "Default"}};

    EXPECT_EQ(material.get_value_source(Material::base_color_property.get()),   Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::opacity_property.get()),      Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::roughness_property.get()),    Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::metallic_property.get()),     Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::reflectance_property.get()),  Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::emissive_property.get()),     Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::ior_property.get()),          Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::transmission_property.get()), Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::bxdf_model_property.get()),   Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::blending_mode_property.get()),Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::double_sided_property.get()), Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::alpha_cutoff_property.get()), Value_source::default_value);

    // The effective values are the ones the snapshot asked for.
    EXPECT_EQ(material.get_values(), Material_values{});
}

TEST(Material_authored_values, a_create_info_authors_the_fields_that_differ)
{
    Material_values values{};
    values.metallic = 1.0f;
    values.ior      = 1.5f; // the default
    const Material material{Material_create_info{.name = "Metal", .values = values}};

    EXPECT_EQ(material.get_value_source(Material::metallic_property.get()), Value_source::local);
    EXPECT_EQ(material.get_value_source(Material::ior_property.get()),      Value_source::default_value);
    EXPECT_EQ(material.get_metallic(), 1.0f);
    EXPECT_EQ(material.get_ior(),      1.5f);
}

// What an importer that writes every field one by one leaves behind, and
// what the generic pass makes of it.
TEST(Material_authored_values, the_elision_pass_takes_back_default_valued_locals)
{
    Material material{std::string_view{"Imported"}};
    material.set_base_color(glm::vec3{1.0f, 1.0f, 1.0f}); // the default
    material.set_metallic(0.25f);                         // authored
    ASSERT_EQ(material.get_value_source(Material::base_color_property.get()), Value_source::local);

    clear_default_valued_local_properties(material);

    EXPECT_EQ(material.get_value_source(Material::base_color_property.get()), Value_source::default_value);
    EXPECT_EQ(material.get_value_source(Material::metallic_property.get()),   Value_source::local);
    EXPECT_EQ(material.get_metallic(), 0.25f);
}

// What a save writes while an animation shows its pose.
TEST(Material_authored_values, the_authored_values_leave_the_animated_layer_out)
{
    Material material{std::string_view{"Posed"}};
    material.set_metallic(0.25f);
    const Material_values authored = material.get_values();
    ASSERT_TRUE(material.set_animated_value(Material::metallic_property, 0.75f));
    ASSERT_TRUE(material.set_animated_value(Material::emissive_property, glm::vec3{1.0f, 2.0f, 3.0f}));

    EXPECT_EQ(material.get_values().metallic, 0.75f);
    EXPECT_EQ(material.get_authored_values(), authored);
}

// A copy takes the authored values (doc/erhe/property_system.md D10): nothing would ever take the pose off it.
TEST(Material_authored_values, a_copied_material_holds_the_authored_values)
{
    Material material{std::string_view{"Posed"}};
    material.set_metallic(0.25f);
    const Material_values authored = material.get_values();
    ASSERT_TRUE(material.set_animated_value(Material::metallic_property, 0.75f));
    ASSERT_TRUE(material.set_animated_value(Material::emissive_property, glm::vec3{1.0f, 2.0f, 3.0f}));
    const Material_values posed = material.get_values();

    const Material copy{material};
    EXPECT_EQ(copy.get_values(), authored);
    EXPECT_FALSE(copy.has_animated_value(Material::metallic_property.get()));
    EXPECT_EQ(copy.get_value_source(Material::emissive_property.get()), Value_source::default_value);

    const std::shared_ptr<Material> assigned = std::make_shared<Material>(std::string_view{"Other"});
    ASSERT_TRUE(assigned->set_animated_value(Material::ior_property, 2.0f));
    *assigned = material;
    EXPECT_EQ(assigned->get_values(), authored);
    EXPECT_EQ(material.get_values(), posed);
}
