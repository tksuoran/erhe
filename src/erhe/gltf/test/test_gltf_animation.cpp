// Animation channels in a glTF file (doc/gltf_extensions/ERHE_animation.md):
// transform channels as core channels, every other one in ERHE_animation.

#include "gltf_test_util.hpp"

#include "erhe_gltf/gltf_animation.hpp"
#include "erhe_gltf/gltf_log.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_log/log.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_log.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <fmt/format.h>
#include <simdjson.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using erhe::property::Dependency_property;
using erhe::scene::Animation;
using erhe::scene::Animation_channel;
using erhe::scene::Animation_interpolation_mode;
using erhe::scene::Animation_path;
using erhe::scene::Animation_sampler;
using erhe_gltf_test::parse_file;
using erhe_gltf_test::split_glb;
using erhe_gltf_test::write_temporary_file;

void make_content(erhe::Item_base& item)
{
    item.enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
}

// Values no decimal form or double arithmetic would keep by accident.
[[nodiscard]] auto make_values(const std::size_t count) -> std::vector<float>
{
    std::vector<float> values;
    for (std::size_t i = 0; i < count; ++i) {
        switch (i % 4) {
            case 0:  values.push_back(std::nextafter(0.1f + static_cast<float>(i), 1000.0f));     break;
            case 1:  values.push_back(-0.0f);                                                     break;
            case 2:  values.push_back(std::numeric_limits<float>::denorm_min() * static_cast<float>(i)); break;
            default: values.push_back(-1.0f / (3.0f + static_cast<float>(i)));                    break;
        }
    }
    return values;
}

const std::vector<float> c_times{std::nextafter(0.1f, 1.0f), 1.0f / 3.0f, 0.7f};

// The index of a new sampler with keys at c_times.
auto add_sampler(Animation& animation, const Animation_interpolation_mode mode, const std::size_t component_count) -> std::size_t
{
    const std::size_t  values_per_key = (mode == Animation_interpolation_mode::CUBICSPLINE) ? 3 : 1;
    std::vector<float> times          = c_times;
    std::vector<float> values         = make_values(times.size() * component_count * values_per_key);
    animation.samplers.emplace_back(mode).set(std::move(times), std::move(values));
    return animation.samplers.size() - 1;
}

void add_channel(Animation& animation, const std::shared_ptr<erhe::Item_base>& target, const Dependency_property* property, const std::size_t sampler_index)
{
    const bool cubic = (animation.samplers.at(sampler_index).interpolation_mode == Animation_interpolation_mode::CUBICSPLINE);
    animation.channels.push_back(
        Animation_channel{
            .property      = property,
            .sampler_index = sampler_index,
            .target        = target,
            .value_offset  = cubic ? erhe::scene::get_component_count(*property) : std::size_t{0}
        }
    );
}

void expect_same_bits(const std::vector<float>& lhs, const std::vector<float>& rhs, const std::string_view what)
{
    ASSERT_EQ(lhs.size(), rhs.size()) << what;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        EXPECT_EQ(std::bit_cast<std::uint32_t>(lhs[i]), std::bit_cast<std::uint32_t>(rhs[i])) << what << " value " << i;
    }
}

// By uid, the identity that survives the file: two items can share a name.
[[nodiscard]] auto find_channel(const Animation& animation, const std::string_view target_uid, const Dependency_property* property) -> const Animation_channel*
{
    for (const Animation_channel& channel : animation.channels) {
        if (channel.target && (channel.target->get_gltf_uid() == target_uid) && (channel.property == property)) {
            return &channel;
        }
    }
    return nullptr;
}

// Every channel of `source` is in `loaded`, on the item of the same uid, with the same keys.
void expect_same_animation(const Animation& source, const Animation& loaded)
{
    EXPECT_EQ(source.get_name(),       loaded.get_name());
    EXPECT_EQ(source.samplers.size(),  loaded.samplers.size());
    ASSERT_EQ(source.channels.size(),  loaded.channels.size());
    for (const Animation_channel& channel : source.channels) {
        const std::string        what         = fmt::format("{}.{}", channel.target->get_name(), channel.property->get_name());
        const Animation_channel* loaded_match = find_channel(loaded, channel.target->get_gltf_uid(), channel.property);
        ASSERT_NE(loaded_match, nullptr) << what;
        EXPECT_EQ(loaded_match->value_offset, channel.value_offset) << what;
        const Animation_sampler& source_sampler = source.samplers.at(channel.sampler_index);
        const Animation_sampler& loaded_sampler = loaded.samplers.at(loaded_match->sampler_index);
        EXPECT_EQ(source_sampler.interpolation_mode, loaded_sampler.interpolation_mode) << what;
        expect_same_bits(source_sampler.timestamps, loaded_sampler.timestamps, what + " timestamps");
        expect_same_bits(source_sampler.data,       loaded_sampler.data,       what + " data");
    }
}

class Content
{
public:
    Content()
    {
        node->set_parent(scene->get_root_node());
        light->set_parent(scene->get_root_node());
        scope->set_parent(scene->get_root_node());
        for (const std::shared_ptr<erhe::Item_base>& item : std::vector<std::shared_ptr<erhe::Item_base>>{node, light, scope, material}) {
            make_content(*item);
        }
        node    ->set_gltf_uid("node-uid");
        light   ->set_gltf_uid("light-uid");
        scope   ->set_gltf_uid("scope-uid");
        material->set_gltf_uid("material-uid");
    }

    [[nodiscard]] auto export_glb(const std::vector<std::shared_ptr<Animation>>& animations) const -> std::string
    {
        const erhe::gltf::Gltf_export_arguments arguments{
            .root_node       = *scene->get_root_node(),
            .binary          = true,
            .animations      = animations,
            .extra_materials = {material}
        };
        return erhe::gltf::export_gltf(arguments);
    }

    std::shared_ptr<erhe::scene::Scene>        scene   {std::make_shared<erhe::scene::Scene>("source", nullptr)};
    std::shared_ptr<erhe::scene::Xform>        node    {std::make_shared<erhe::scene::Xform>("Node")};
    std::shared_ptr<erhe::scene::Light>        light   {std::make_shared<erhe::scene::Light>("Lamp")};
    std::shared_ptr<erhe::Scope>               scope   {std::make_shared<erhe::Scope>("Group")};
    std::shared_ptr<erhe::primitive::Material> material{std::make_shared<erhe::primitive::Material>("Paint")};
};

[[nodiscard]] auto make_animation(const std::string_view name) -> std::shared_ptr<Animation>
{
    std::shared_ptr<Animation> animation = std::make_shared<Animation>(name);
    animation->set_gltf_uid(fmt::format("{}-uid", name));
    return animation;
}

const Dependency_property* translation() { return erhe::scene::get_transform_property(Animation_path::TRANSLATION); }
const Dependency_property* rotation   () { return erhe::scene::get_transform_property(Animation_path::ROTATION); }

[[nodiscard]] auto count_logged(const std::string_view text) -> std::size_t
{
    std::size_t count = 0;
    erhe::log::get_tail_store_log().access_entries(
        [&count, text](auto& entries) {
            for (const erhe::log::Entry& entry : entries) {
                if (entry.message.find(text) != std::string::npos) {
                    ++count;
                }
            }
        }
    );
    return count;
}

TEST(Gltf_animation, transform_float_color_and_bool_channels)
{
    const Content                    content;
    const std::shared_ptr<Animation> animation = make_animation("mixed");
    const std::size_t shared_vec3 = add_sampler(*animation, Animation_interpolation_mode::CUBICSPLINE, 3);
    add_channel(*animation, content.node,     translation(),                                                     shared_vec3);
    add_channel(*animation, content.light,    erhe::scene::Light::color_property.get_ptr(),                      shared_vec3);
    add_channel(*animation, content.node,     rotation(),                                                        add_sampler(*animation, Animation_interpolation_mode::LINEAR,      4));
    add_channel(*animation, content.light,    erhe::scene::Light::intensity_property.get_ptr(),                  add_sampler(*animation, Animation_interpolation_mode::LINEAR,      1));
    add_channel(*animation, content.light,    erhe::scene::Light::range_property.get_ptr(),                      add_sampler(*animation, Animation_interpolation_mode::CUBICSPLINE, 1));
    add_channel(*animation, content.material, erhe::primitive::Material::base_color_property.get_ptr(),          add_sampler(*animation, Animation_interpolation_mode::LINEAR,      3));
    add_channel(*animation, content.material, erhe::primitive::Material::roughness_property.get_ptr(),           add_sampler(*animation, Animation_interpolation_mode::CUBICSPLINE, 2));
    add_channel(*animation, content.material, erhe::primitive::Material::normal_texture_decode_scale_property.get_ptr(), add_sampler(*animation, Animation_interpolation_mode::CUBICSPLINE, 4));
    add_channel(*animation, content.node,     erhe::Item_base::visible_property.get_ptr(),                       add_sampler(*animation, Animation_interpolation_mode::STEP,        1));
    add_channel(*animation, content.scope,    erhe::Item_base::visible_property.get_ptr(),                       add_sampler(*animation, Animation_interpolation_mode::STEP,        1));

    const std::string glb = content.export_glb({animation});
    ASSERT_FALSE(glb.empty());
    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_mixed.glb", glb), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    EXPECT_TRUE(data.unresolved_animation_channels.empty());
    expect_same_animation(*animation, *data.animations[0]);

    // The target is the parsed item itself, and the channel plays on it.
    const Animation_channel* const color = find_channel(*data.animations[0], "material-uid", erhe::primitive::Material::base_color_property.get_ptr());
    ASSERT_NE(color, nullptr);
    ASSERT_EQ(data.materials.size(), 1u);
    EXPECT_EQ(color->target, data.materials[0]);

    // Only the two transform channels are core channels.
    simdjson::dom::parser  parser;
    simdjson::dom::element root;
    const std::string      json = split_glb(glb).json;
    ASSERT_EQ(parser.parse(json).get(root), simdjson::SUCCESS);
    EXPECT_EQ(root.at_pointer("/animations/0/channels").get_array().size(), 2u);
    EXPECT_EQ(root.at_pointer("/extensions/ERHE_animation/animations/0/channels").get_array().size(), 8u);
    EXPECT_NE(root.at_pointer("/extensions/ERHE_animation/animations/0/placeholder_sampler").error(), simdjson::SUCCESS);
}

// Two lights and two nodes of one name: every channel comes back on its own item with its own keys.
TEST(Gltf_animation, targets_of_one_name)
{
    const Content                             content;
    const std::shared_ptr<erhe::scene::Light> other_light = std::make_shared<erhe::scene::Light>("Lamp");
    const std::shared_ptr<erhe::scene::Xform> other_node  = std::make_shared<erhe::scene::Xform>("Node");
    other_light->set_parent(content.node);
    other_node ->set_parent(content.node);
    make_content(*other_light);
    make_content(*other_node);
    other_light->set_gltf_uid("other-light-uid");
    other_node ->set_gltf_uid("other-node-uid");
    ASSERT_EQ(other_light->get_name(), content.light->get_name());
    ASSERT_EQ(other_node->get_name(),  content.node->get_name());

    const std::shared_ptr<Animation> animation = make_animation("twins");
    const auto add_keys = [&animation](const std::shared_ptr<erhe::Item_base>& target, const Dependency_property* property, std::vector<float> values) {
        animation->samplers.emplace_back(Animation_interpolation_mode::LINEAR).set(std::vector<float>{c_times}, std::move(values));
        add_channel(*animation, target, property, animation->samplers.size() - 1);
    };
    const Dependency_property* const intensity = erhe::scene::Light::intensity_property.get_ptr();
    add_keys(other_light,   intensity,     {1.0f, 2.0f, 3.0f});
    add_keys(content.light, intensity,     {4.0f, 5.0f, 6.0f});
    add_keys(other_node,    translation(), {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f});
    add_keys(content.node,  translation(), {9.0f, 8.0f, 7.0f, 6.0f, 5.0f, 4.0f, 3.0f, 2.0f, 1.0f});

    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_twins.glb", content.export_glb({animation})), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    expect_same_animation(*animation, *data.animations[0]);
}

TEST(Gltf_animation, no_transform_channel)
{
    const Content                    content;
    const std::shared_ptr<Animation> animation = make_animation("property_only");
    add_channel(*animation, content.light, erhe::scene::Light::intensity_property.get_ptr(), add_sampler(*animation, Animation_interpolation_mode::LINEAR, 1));
    add_channel(*animation, content.node,  erhe::Item_base::visible_property.get_ptr(),      add_sampler(*animation, Animation_interpolation_mode::STEP,   1));
    const std::shared_ptr<Animation> empty = make_animation("empty");
    ASSERT_TRUE(animation->set_value(Animation::start_time_property.get(), 0.25f));
    ASSERT_TRUE(animation->set_value(Animation::end_time_property.get(), 0.5f));
    ASSERT_TRUE(empty->set_value(Animation::end_time_property.get(), 2.0f));

    const std::string glb = content.export_glb({animation, empty});
    ASSERT_FALSE(glb.empty());

    // Core glTF requires a channel with a sampler: one that targets no node.
    simdjson::dom::parser  parser;
    simdjson::dom::element root;
    const std::string      json = split_glb(glb).json;
    ASSERT_EQ(parser.parse(json).get(root), simdjson::SUCCESS);
    for (const char* const channels : {"/animations/0/channels", "/animations/1/channels"}) {
        simdjson::dom::array core_channels;
        ASSERT_EQ(root.at_pointer(channels).get_array().get(core_channels), simdjson::SUCCESS);
        ASSERT_EQ(core_channels.size(), 1u);
        EXPECT_NE(core_channels.at(0).at_pointer("/target/node").error(), simdjson::SUCCESS);
    }

    // The placeholder is not content: neither load nor a second save grows the animation.
    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_property_only.glb", glb), loaded_scene);
    ASSERT_EQ(data.animations.size(), 2u);
    expect_same_animation(*animation, *data.animations[0]);
    expect_same_animation(*empty,     *data.animations[1]);
    EXPECT_EQ(data.animations[0]->read_local_value(Animation::start_time_property), 0.25f);
    EXPECT_EQ(data.animations[0]->read_local_value(Animation::end_time_property), 0.5f);
    EXPECT_GT(data.animations[0]->get_last_time(), data.animations[0]->get_value(Animation::end_time_property));
    EXPECT_FALSE(data.animations[1]->read_local_value(Animation::start_time_property).has_value());
    EXPECT_EQ(data.animations[1]->read_local_value(Animation::end_time_property), 2.0f);

    const std::string second_glb = erhe::gltf::export_gltf(
        erhe::gltf::Gltf_export_arguments{
            .root_node       = *loaded_scene.get_root_node(),
            .binary          = true,
            .animations      = data.animations,
            .extra_materials = data.materials
        }
    );
    ASSERT_FALSE(second_glb.empty());
    const std::string      second_json = split_glb(second_glb).json;
    simdjson::dom::parser  second_parser;
    simdjson::dom::element second_root;
    ASSERT_EQ(second_parser.parse(second_json).get(second_root), simdjson::SUCCESS);
    EXPECT_EQ(simdjson::minify(root.at_pointer("/extensions/ERHE_animation")), simdjson::minify(second_root.at_pointer("/extensions/ERHE_animation")));
    EXPECT_EQ(simdjson::minify(root["animations"]),                            simdjson::minify(second_root["animations"]));
}

// What core glTF refuses of a transform channel: a second one on the same component, and a CUBICSPLINE sampler of one key.
TEST(Gltf_animation, transform_channels_core_refuses)
{
    const Content                    content;
    const std::shared_ptr<Animation> animation = make_animation("odd");
    add_channel(*animation, content.node, translation(), add_sampler(*animation, Animation_interpolation_mode::LINEAR, 3));
    add_channel(*animation, content.node, translation(), add_sampler(*animation, Animation_interpolation_mode::STEP,   3));
    animation->samplers.emplace_back(Animation_interpolation_mode::CUBICSPLINE).set({0.5f}, make_values(12));
    add_channel(*animation, content.light, rotation(), 2);

    const std::string glb = content.export_glb({animation});
    ASSERT_FALSE(glb.empty());
    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_odd.glb", glb), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    const Animation& loaded = *data.animations[0];
    ASSERT_EQ(loaded.channels.size(), 3u);
    EXPECT_EQ(loaded.samplers.at(loaded.channels[0].sampler_index).interpolation_mode, Animation_interpolation_mode::LINEAR);
    EXPECT_EQ(loaded.samplers.at(loaded.channels[1].sampler_index).interpolation_mode, Animation_interpolation_mode::STEP);
    const Animation_channel* const cubic = find_channel(loaded, "light-uid", rotation());
    ASSERT_NE(cubic, nullptr);
    expect_same_bits(animation->samplers[2].data, loaded.samplers.at(cubic->sampler_index).data, "one key");
}

// A sampler read at two strides is one sampler per accessor type in the file.
TEST(Gltf_animation, sampler_shared_by_two_component_counts)
{
    const Content                    content;
    const std::shared_ptr<Animation> animation = make_animation("strides");
    const std::size_t sampler = add_sampler(*animation, Animation_interpolation_mode::LINEAR, 3);
    add_channel(*animation, content.node,  translation(),                                    sampler);
    add_channel(*animation, content.light, erhe::scene::Light::intensity_property.get_ptr(), sampler);

    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_strides.glb", content.export_glb({animation})), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    Animation& loaded = *data.animations[0];
    ASSERT_EQ(loaded.channels.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        for (const float time : {0.0f, 0.2f, 0.5f, 1.0f}) {
            const glm::vec4 expected = animation->samplers[sampler].evaluate(animation->channels[i], time);
            const glm::vec4 actual   = loaded.samplers[loaded.channels[i].sampler_index].evaluate(loaded.channels[i], time);
            EXPECT_EQ(expected, actual) << "channel " << i << " time " << time;
        }
    }
}

// Catches: an animatable material value of doc/erhe/property_inventory.md without the flag.
TEST(Gltf_animation, declared_material_properties)
{
    using erhe::primitive::Material;
    const Material material{"m"};
    for (const Dependency_property* property : {
        Material::base_color_property.get_ptr(), Material::opacity_property.get_ptr(), Material::roughness_property.get_ptr(), Material::metallic_property.get_ptr()
    }) {
        EXPECT_EQ(erhe::scene::get_animation_refusal(material, *property), "") << property->get_name();
    }
    EXPECT_EQ(erhe::scene::get_animation_refusal(material, Material::blending_mode_property.get()), "it is not declared animatable");
}

// Catches: a load that drops a channel on a property no animation may drive, a pose of it, and a second warning.
TEST(Gltf_animation, refused_properties_load_and_save_whole_and_do_not_play)
{
    const spdlog::level::level_enum log_level = erhe::scene::log->level();
    erhe::scene::log->set_level(spdlog::level::warn);
    const Content                    content;
    const std::shared_ptr<Animation> animation = make_animation("kept");
    const Dependency_property* const cast_shadow = erhe::scene::Light::cast_shadow_property.get_ptr();
    const Dependency_property* const flux        = erhe::scene::Light::flux_property.get_ptr();
    const std::size_t                linear      = add_sampler(*animation, Animation_interpolation_mode::LINEAR, 1);
    add_channel(*animation, content.light, erhe::scene::Light::intensity_property.get_ptr(), linear);
    add_channel(*animation, content.light, cast_shadow,                                      linear);
    add_channel(*animation, content.light, flux,                                             linear);

    const std::string glb = content.export_glb({animation});
    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_kept.glb", glb), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    Animation& loaded = *data.animations[0];
    expect_same_animation(*animation, loaded);

    loaded.apply(0.2f);
    loaded.apply(0.5f);
    const Animation_channel* const refused = find_channel(loaded, "light-uid", cast_shadow);
    ASSERT_NE(refused, nullptr);
    EXPECT_TRUE (refused->target->has_animated_value(erhe::scene::Light::intensity_property.get()));
    EXPECT_FALSE(refused->target->has_animated_value(*cast_shadow));
    EXPECT_EQ(count_logged("animation 'kept' keeps channels that do not play: 'cast_shadow' of 'Lamp' (it is not declared animatable), 'flux' of 'Lamp' (it is computed)"), 1u);
    EXPECT_EQ(count_logged("animation 'kept'"), 1u);

    const std::string second_glb = erhe::gltf::export_gltf(
        erhe::gltf::Gltf_export_arguments{.root_node = *loaded_scene.get_root_node(), .binary = true, .animations = data.animations, .extra_materials = data.materials}
    );
    erhe::scene::Scene          second_scene{"second", nullptr};
    const erhe::gltf::Gltf_data second = parse_file(write_temporary_file("animation_kept_again.glb", second_glb), second_scene);
    ASSERT_EQ(second.animations.size(), 1u);
    expect_same_animation(*animation, *second.animations[0]);
    erhe::scene::log->set_level(log_level);
}

// The scene item and a shared item exist only in the scene the content enters.
TEST(Gltf_animation, targets_resolved_after_the_parse)
{
    const Content                                    content;
    const std::shared_ptr<erhe::primitive::Material> proxy = std::make_shared<erhe::primitive::Material>("Borrowed");
    const std::shared_ptr<Animation>                 animation = make_animation("late");
    add_channel(*animation, content.scene, erhe::scene::Scene::ambient_light_property.get_ptr(),     add_sampler(*animation, Animation_interpolation_mode::LINEAR, 3));
    add_channel(*animation, proxy,         erhe::primitive::Material::base_color_property.get_ptr(), add_sampler(*animation, Animation_interpolation_mode::LINEAR, 3));

    const std::string glb = erhe::gltf::export_gltf(
        erhe::gltf::Gltf_export_arguments{
            .root_node                 = *content.scene->get_root_node(),
            .binary                    = true,
            .material_asset_references = {{proxy.get(), erhe::gltf::Gltf_export_asset_reference{.path = "other.glb", .mime_type = "model/gltf-binary", .uid = "u"}}},
            .animations                = {animation},
            .extra_materials           = {proxy}
        }
    );
    ASSERT_FALSE(glb.empty());
    const std::shared_ptr<erhe::scene::Scene> loaded_scene = std::make_shared<erhe::scene::Scene>("loaded", nullptr);
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_late.glb", glb), *loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    EXPECT_TRUE(data.animations[0]->channels.empty());
    ASSERT_EQ(data.unresolved_animation_channels.size(), 2u);
    const erhe::gltf::Unresolved_animation_channel& on_scene = data.unresolved_animation_channels[0];
    const erhe::gltf::Unresolved_animation_channel& on_proxy = data.unresolved_animation_channels[1];
    EXPECT_EQ(on_scene.target_kind, erhe::gltf::Animation_target_kind::scene);
    EXPECT_EQ(on_proxy.target_kind, erhe::gltf::Animation_target_kind::path);
    EXPECT_EQ(on_proxy.target_path, proxy->get_reference_path());
    EXPECT_EQ(on_scene.animation, data.animations[0]);

    EXPECT_EQ(erhe::gltf::append_property_channel(*on_scene.animation, loaded_scene, on_scene.property_name, on_scene.sampler_index), "");
    ASSERT_EQ(on_scene.animation->channels.size(), 1u);
    EXPECT_EQ(on_scene.animation->channels[0].property, erhe::scene::Scene::ambient_light_property.get_ptr());
    expect_same_bits(on_scene.animation->samplers.at(on_scene.sampler_index).data, animation->samplers[0].data, "ambient light");
}

// One warning per animation names every channel that does not survive, on either side.
TEST(Gltf_animation, refused_channels_are_named)
{
    const spdlog::level::level_enum log_level = erhe::gltf::log_gltf->level();
    erhe::gltf::log_gltf->set_level(spdlog::level::warn);
    const Content                              content;
    const std::shared_ptr<erhe::scene::Light>  stray          = std::make_shared<erhe::scene::Light>("Stray lamp");
    const std::shared_ptr<erhe::primitive::Material> stray_material = std::make_shared<erhe::primitive::Material>("Stray paint");
    const std::shared_ptr<Animation>           animation      = make_animation("partial");
    const std::size_t                          sampler        = add_sampler(*animation, Animation_interpolation_mode::LINEAR, 1);
    add_channel(*animation, stray,          erhe::scene::Light::intensity_property.get_ptr(),            sampler);
    add_channel(*animation, stray_material, erhe::primitive::Material::back_roughness_property.get_ptr(), sampler);
    add_channel(*animation, content.light,  erhe::scene::Light::intensity_property.get_ptr(),            sampler);
    const std::string glb = content.export_glb({animation});
    ASSERT_FALSE(glb.empty());
    EXPECT_EQ(count_logged("animation 'partial' is written without the channels"), 1u);
    EXPECT_EQ(count_logged("'intensity' of 'Stray lamp' (outside the exported content), 'back_roughness' of 'Stray paint' (outside the exported content)"), 1u);

    const char* const text = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"N","uid":"n"}],
"extensionsUsed":["ERHE_animation"],
"buffers":[{"byteLength":8,"uri":"data:application/octet-stream;base64,AAAAAAAAgD8="}],
"bufferViews":[{"buffer":0,"byteLength":8}],
"accessors":[{"bufferView":0,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]}],
"animations":[{"name":"foreign","samplers":[{"input":0,"output":0}],"channels":[{"sampler":0,"target":{"path":"translation"}}]}],
"extensions":{"ERHE_animation":{"version":1,"animations":[{"animation":0,"channels":[
{"sampler":0,"target":{"uid":"gone"},"property":"visible"},
{"sampler":0,"target":{"uid":"n"},"property":"wobble"},
{"sampler":0,"target":{"uid":"n"},"property":"tags"},
{"sampler":0,"target":{"uid":"n"},"property":"translation"},
{"sampler":0,"target":{"uid":"n"},"property":"visible"}]}]}}})";
    erhe::scene::Scene          loaded_scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("animation_refused.gltf", text), loaded_scene);
    ASSERT_EQ(data.animations.size(), 1u);
    ASSERT_EQ(data.animations[0]->channels.size(), 1u);
    EXPECT_EQ(data.animations[0]->channels[0].property, erhe::Item_base::visible_property.get_ptr());
    EXPECT_EQ(count_logged("animation 'foreign' loads without the channels it cannot make"), 1u);
    for (const char* const named : {"'visible' of 'gone'", "'wobble' of 'N'", "'tags' of 'N'", "'translation' of 'N'"}) {
        EXPECT_EQ(count_logged(named), 1u) << named;
    }
    erhe::gltf::log_gltf->set_level(log_level);
}

} // anonymous namespace
