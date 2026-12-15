// The first tier material values are animatable: an animated write reaches Material::get_values(), the authored value
// returns with clear_applied(), an overshooting curve is clamped without a log line, and no value changes the draw list
// class or the shader key (doc/erhe/property_inventory.md, doc/plans/animation.md N3, N5, A2).

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shadow_caster_class.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace {

using erhe::primitive::Bxdf_model;
using erhe::primitive::Material;
using erhe::primitive::Material_blending_mode;
using erhe::primitive::Material_values;
using erhe::property::Dependency_property;
using Floats = std::vector<float>;

constexpr float c_float_max = std::numeric_limits<float>::max();

auto floats(const float v) -> Floats { return Floats{v}; }
auto floats(const glm::vec2& v) -> Floats { return Floats{v.x, v.y}; }
auto floats(const glm::vec3& v) -> Floats { return Floats{v.x, v.y, v.z}; }

class Material_case
{
public:
    const Dependency_property&                     property;
    std::function<Floats(const Material_values&)>  read;
    // What a curve far below and far above the range reads; unclamped ends keep the curve's value.
    float                                          low;
    float                                          high;
};

const std::vector<Material_case>& material_cases()
{
    static const std::vector<Material_case> cases{
        {Material::base_color_property.get(),                 [](const Material_values& v) { return floats(v.base_color); },                 0.0f, c_float_max},
        {Material::opacity_property.get(),                    [](const Material_values& v) { return floats(v.opacity); },                    0.0f, 1.0f},
        {Material::roughness_property.get(),                  [](const Material_values& v) { return floats(v.roughness); },                  0.0f, c_float_max},
        {Material::metallic_property.get(),                   [](const Material_values& v) { return floats(v.metallic); },                   0.0f, 1.0f},
        {Material::emissive_property.get(),                   [](const Material_values& v) { return floats(v.emissive); },                   0.0f, c_float_max},
        {Material::reflectance_property.get(),                [](const Material_values& v) { return floats(v.reflectance); },                0.0f, 2.5f},
        {Material::ior_property.get(),                        [](const Material_values& v) { return floats(v.ior); },                        -c_float_max, c_float_max},
        {Material::transmission_property.get(),               [](const Material_values& v) { return floats(v.transmission); },               0.0f, 1.0f},
        {Material::thickness_property.get(),                  [](const Material_values& v) { return floats(v.thickness); },                  0.0f, c_float_max},
        {Material::diffuse_transmission_property.get(),       [](const Material_values& v) { return floats(v.diffuse_transmission); },       0.0f, 1.0f},
        {Material::diffuse_transmission_color_property.get(), [](const Material_values& v) { return floats(v.diffuse_transmission_color); }, 0.0f, c_float_max},
        {Material::back_base_color_property.get(),            [](const Material_values& v) { return floats(v.back_base_color); },            0.0f, c_float_max},
        {Material::back_roughness_property.get(),             [](const Material_values& v) { return floats(v.back_roughness); },             0.0f, c_float_max},
        {Material::back_reflectance_property.get(),           [](const Material_values& v) { return floats(v.back_reflectance); },           0.0f, 1.0f},
        {Material::normal_texture_scale_property.get(),       [](const Material_values& v) { return floats(v.normal_texture_scale); },       -c_float_max, c_float_max},
        {Material::occlusion_texture_strength_property.get(), [](const Material_values& v) { return floats(v.occlusion_texture_strength); }, 0.0f, 1.0f},
        {Material::occlusion_direct_strength_property.get(),  [](const Material_values& v) { return floats(v.occlusion_direct_strength); },  0.0f, 1.0f},
        {Material::alpha_cutoff_property.get(),               [](const Material_values& v) { return floats(v.alpha_cutoff); },               0.0f, 1.0f},
    };
    return cases;
}

// One channel on `property`, every component from `from` at t=0 to `to` at t=1.
void make_channel(erhe::scene::Animation& animation, const std::shared_ptr<Material>& material, const Dependency_property& property, const float from, const float to)
{
    const std::size_t component_count = erhe::scene::get_component_count(property);
    Floats data(component_count, from);
    data.insert(data.end(), component_count, to);
    erhe::scene::Animation_sampler sampler{erhe::scene::Animation_interpolation_mode::LINEAR};
    sampler.set(Floats{0.0f, 1.0f}, std::move(data));
    animation.samplers.push_back(std::move(sampler));

    erhe::scene::Animation_channel channel{};
    channel.property      = &property;
    channel.sampler_index = animation.samplers.size() - 1;
    channel.target        = material;
    animation.channels.push_back(channel);
}

void expect_all(const Floats& values, const float expected, const std::string_view what)
{
    for (const float value : values) {
        EXPECT_FLOAT_EQ(value, expected) << what;
    }
}

} // anonymous namespace

// Catches: a material value flagged animatable whose animated value the record's source does not read.
TEST(material_animation, the_values_read_the_animated_value_and_then_the_authored_one)
{
    for (const Material_case& test_case : material_cases()) {
        const std::string_view name     = test_case.property.get_name();
        auto                   material = std::make_shared<Material>("material");
        EXPECT_EQ(erhe::scene::get_animation_refusal(*material, test_case.property), "") << name;

        const Floats before = test_case.read(material->get_values());
        erhe::scene::Animation animation{"a"};
        make_channel(animation, material, test_case.property, 0.25f, 0.5f);

        const uint64_t serial = material->get_change_serial();
        animation.apply(0.5f);
        expect_all(test_case.read(material->get_values()), 0.375f, name);
        EXPECT_GT(material->get_change_serial(), serial) << name;
        animation.clear_applied();
        EXPECT_EQ(test_case.read(material->get_values()), before) << name;
    }
}

// Catches: an overshoot the validate callback refuses: the pose freezes at the last sample in range, an error per frame.
TEST(material_animation, an_overshooting_curve_is_clamped_at_the_property)
{
    constexpr float c_overshoot = 100.0f;
    for (const Material_case& test_case : material_cases()) {
        const std::string_view name     = test_case.property.get_name();
        auto                   material = std::make_shared<Material>("material");
        erhe::scene::Animation animation{"a"};
        make_channel(animation, material, test_case.property, -c_overshoot, c_overshoot);
        animation.apply(0.0f);
        EXPECT_TRUE(material->has_animated_value(test_case.property)) << name;
        expect_all(test_case.read(material->get_values()), std::max(-c_overshoot, test_case.low), name);
        animation.apply(1.0f);
        expect_all(test_case.read(material->get_values()), std::min(c_overshoot, test_case.high), name);
        animation.clear_applied();
    }
}

// Catches: a coercion that changes a value a file or the Properties window can hold, or drops the refusal of a bad one.
TEST(material_animation, authored_values_keep_their_meaning)
{
    Material material{"material"};
    material.set_value(Material::base_color_property,           glm::vec3{0.0f, 1.0f, 3.0f});
    material.set_value(Material::emissive_property,             glm::vec3{0.0f, 10.0f, 5000.0f});
    material.set_value(Material::roughness_property,            glm::vec2{0.001f, 1.5f});
    material.set_value(Material::reflectance_property,          2.5f);
    material.set_value(Material::ior_property,                  0.0f);
    material.set_value(Material::normal_texture_scale_property, -2.0f);
    material.set_value(Material::thickness_property,            3.0f);
    EXPECT_EQ(material.get_base_color(), (glm::vec3{0.0f, 1.0f, 3.0f}));
    EXPECT_EQ(material.get_emissive(),   (glm::vec3{0.0f, 10.0f, 5000.0f}));
    EXPECT_EQ(material.get_roughness(),  (glm::vec2{0.001f, 1.5f}));
    EXPECT_EQ(material.get_reflectance(),          2.5f);
    EXPECT_EQ(material.get_ior(),                  0.0f);
    EXPECT_EQ(material.get_normal_texture_scale(), -2.0f);
    EXPECT_EQ(material.get_thickness(),            3.0f);

    for (const erhe::property::Property<float>* property : {
        &Material::opacity_property, &Material::metallic_property, &Material::transmission_property, &Material::diffuse_transmission_property,
        &Material::back_reflectance_property, &Material::occlusion_texture_strength_property, &Material::occlusion_direct_strength_property,
        &Material::alpha_cutoff_property
    }) {
        EXPECT_FALSE(material.set_value(property->get(), erhe::property::Property_value{1.5f})) << property->get().get_name();
        EXPECT_FALSE(material.has_local_value(property->get())) << property->get().get_name();
    }
    EXPECT_FALSE(material.set_value(Material::thickness_property.get(), erhe::property::Property_value{-1.0f}));
    EXPECT_EQ(material.get_thickness(), 3.0f);
}

// Catches: a first tier value that moves a primitive to another draw list or shader variant while it plays (A2).
TEST(material_animation, no_value_changes_the_draw_list_class_or_the_shader_key)
{
    using namespace erhe::scene_renderer;
    constexpr uint32_t c_rebuild_flags = erhe::property::Property_flags::affects_draw_list_partition | erhe::property::Property_flags::affects_shader_variant;
    const erhe::dataformat::Vertex_format vertex_format{
        {
            0,
            {
                {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position},
                {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::normal},
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::tangent},
                {erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::tex_coord, 0},
                {erhe::dataformat::Format::format_32_vec4_float, erhe::dataformat::Vertex_attribute_usage::color, 0}
            }
        }
    };
    for (const Material_blending_mode blending_mode : {
        Material_blending_mode::opaque, Material_blending_mode::alpha_blend, Material_blending_mode::multiply, Material_blending_mode::add,
        Material_blending_mode::subtract, Material_blending_mode::screen_door, Material_blending_mode::alpha_test
    }) {
        for (const Bxdf_model bxdf_model : {
            Bxdf_model::unlit, Bxdf_model::isotropic_brdf, Bxdf_model::anisotropic_brdf, Bxdf_model::anisotropic_slope, Bxdf_model::leaf
        }) {
            for (const Material_case& test_case : material_cases()) {
                const std::string_view name     = test_case.property.get_name();
                auto                   material = std::make_shared<Material>("material");
                material->set_blending_mode(blending_mode);
                material->set_bxdf_model(bxdf_model);
                EXPECT_EQ(test_case.property.get_metadata(Material::property_owner_type()).flags & c_rebuild_flags, 0u) << name;

                const uint64_t                        key          = Shader_key{}.derive(material.get(), &vertex_format, Vertex_space::node, Vertex_motion::rest).get_hash();
                const erhe::primitive::Blending_class blending     = erhe::primitive::get_blending_class(material.get());
                const Shadow_caster_class             caster_class = get_shadow_caster_class(material.get(), Shadow_tint::enabled);
                erhe::scene::Animation animation{"a"};
                make_channel(animation, material, test_case.property, 0.0f, 1.0f);
                for (const float time : {0.0f, 0.5f, 1.0f}) {
                    animation.apply(time);
                    EXPECT_EQ(Shader_key{}.derive(material.get(), &vertex_format, Vertex_space::node, Vertex_motion::rest).get_hash(), key) << name;
                    EXPECT_EQ(erhe::primitive::get_blending_class(material.get()), blending) << name;
                    EXPECT_EQ(get_shadow_caster_class(material.get(), Shadow_tint::enabled), caster_class) << name;
                }
                animation.clear_applied();
            }
        }
    }
}

// Catches: the flag on a material property whose write selects a draw list, a variant or a reference (N3 "excluded").
TEST(material_animation, the_other_material_properties_are_refused)
{
    const Material material{"material"};
    for (const Dependency_property* property : {
        Material::blending_mode_property.get_ptr(), Material::double_sided_property.get_ptr(), Material::bxdf_model_property.get_ptr(),
        Material::normalmap_encoding_property.get_ptr(), Material::opacity_channel_property.get_ptr(), Material::base_color_source_property.get_ptr(),
        Material::use_aniso_control_property.get_ptr(), Material::detail_blend_property.get_ptr(), Material::detail_blend_noise_amount_property.get_ptr(),
        Material::base_color_texture_property.get_ptr()
    }) {
        EXPECT_NE(erhe::scene::get_animation_refusal(material, *property), "") << property->get_name();
    }
}
