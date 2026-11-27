// get_shadow_caster_class(): what each material is to a shadow pass, with
// and without the shadow tint maps (doc/erhe/shadows.md "Transparent
// shadows").

#include "erhe_scene_renderer/shadow_caster_class.hpp"

#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/material.hpp"

#include <gtest/gtest.h>

#include <memory>

namespace {

using erhe::primitive::Bxdf_model;
using erhe::primitive::Material;
using erhe::primitive::Material_blending_mode;
using erhe::scene_renderer::Shadow_caster_class;
using erhe::scene_renderer::Shadow_tint;
using erhe::scene_renderer::get_shadow_caster_class;

[[nodiscard]] auto make_material(const Material_blending_mode blending_mode, const Bxdf_model bxdf_model, const float diffuse_transmission = 0.0f) -> std::shared_ptr<Material>
{
    erhe::primitive::Material_create_info create_info{};
    create_info.name                        = "caster class test";
    create_info.values.blending_mode        = blending_mode;
    create_info.values.bxdf_model           = bxdf_model;
    create_info.values.diffuse_transmission = diffuse_transmission;
    return std::make_shared<Material>(create_info);
}

} // namespace

TEST(Shadow_caster_class, without_tint_maps_only_opaque_materials_cast)
{
    EXPECT_EQ(get_shadow_caster_class(nullptr, Shadow_tint::disabled), Shadow_caster_class::occluder);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque,      Bxdf_model::isotropic_brdf).get(), Shadow_tint::disabled), Shadow_caster_class::occluder);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque,      Bxdf_model::leaf, 0.5f).get(),     Shadow_tint::disabled), Shadow_caster_class::occluder);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::alpha_test,  Bxdf_model::isotropic_brdf).get(), Shadow_tint::disabled), Shadow_caster_class::none);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::screen_door, Bxdf_model::isotropic_brdf).get(), Shadow_tint::disabled), Shadow_caster_class::none);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::alpha_blend, Bxdf_model::isotropic_brdf).get(), Shadow_tint::disabled), Shadow_caster_class::none);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::multiply,    Bxdf_model::isotropic_brdf).get(), Shadow_tint::disabled), Shadow_caster_class::none);
}

TEST(Shadow_caster_class, with_tint_maps_opaque_materials_stay_occluders)
{
    EXPECT_EQ(get_shadow_caster_class(nullptr, Shadow_tint::enabled), Shadow_caster_class::occluder);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque, Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::occluder);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque, Bxdf_model::unlit).get(),          Shadow_tint::enabled), Shadow_caster_class::occluder);
}

// Every leaf material, whatever its transmission: the class follows no
// material value.
TEST(Shadow_caster_class, with_tint_maps_leaf_materials_are_tint_casters)
{
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque,     Bxdf_model::leaf, 0.5f).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::opaque,     Bxdf_model::leaf, 0.0f).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::alpha_test, Bxdf_model::leaf, 0.5f).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
}

TEST(Shadow_caster_class, with_tint_maps_cutouts_and_light_filters_are_tint_casters)
{
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::alpha_test,  Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::screen_door, Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::alpha_blend, Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::multiply,    Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::tint);
}

// Additive and subtractive surfaces add or remove light of their own; they
// filter none.
TEST(Shadow_caster_class, with_tint_maps_add_and_subtract_cast_nothing)
{
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::add,      Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::none);
    EXPECT_EQ(get_shadow_caster_class(make_material(Material_blending_mode::subtract, Bxdf_model::isotropic_brdf).get(), Shadow_tint::enabled), Shadow_caster_class::none);
}
