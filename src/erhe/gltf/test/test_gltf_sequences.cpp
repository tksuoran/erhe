// Animation sequences in a glTF file (doc/gltf_extensions/ERHE_sequences.md).

#include "gltf_test_util.hpp"

#include "erhe_gltf/gltf_log.hpp"
#include "erhe_log/log.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using erhe::scene::Animation;
using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_sequence;
using erhe::scene::Clip_direction;
using erhe::scene::Clip_hold;
using erhe::scene::Light;
using erhe::scene::Loaded_animation_sequence;
using erhe_gltf_test::parse_file;
using erhe_gltf_test::write_temporary_file;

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

class Warnings_on
{
public:
    Warnings_on () { erhe::gltf::log_gltf->set_level(spdlog::level::warn); }
    ~Warnings_on() { erhe::gltf::log_gltf->set_level(m_level); }

private:
    spdlog::level::level_enum m_level{erhe::gltf::log_gltf->level()};
};

void expect_same_bits(const float lhs, const float rhs, const std::string_view what)
{
    EXPECT_EQ(std::bit_cast<std::uint32_t>(lhs), std::bit_cast<std::uint32_t>(rhs)) << what << ": " << lhs << " / " << rhs;
}

void expect_same_clip(const Animation_clip& source, const Animation_clip& loaded)
{
    EXPECT_EQ(source.name,      loaded.name);
    EXPECT_EQ(source.track,     loaded.track);
    EXPECT_EQ(source.direction, loaded.direction);
    EXPECT_EQ(source.before,    loaded.before);
    EXPECT_EQ(source.after,     loaded.after);
    EXPECT_EQ(source.muted,     loaded.muted);
    expect_same_bits(source.start,        loaded.start,        "start");
    expect_same_bits(source.source_in,    loaded.source_in,    "source_in");
    expect_same_bits(source.source_out,   loaded.source_out,   "source_out");
    expect_same_bits(source.speed,        loaded.speed,        "speed");
    expect_same_bits(source.repeat_count, loaded.repeat_count, "repeat_count");
}

class Content
{
public:
    Content()
    {
        for (const std::shared_ptr<Light>& light : {lamp, other_lamp}) {
            light->set_parent(scene->get_root_node());
            light->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        }
    }

    [[nodiscard]] static auto make_animation(const char* name, const std::shared_ptr<Light>& light, const float peak) -> std::shared_ptr<Animation>
    {
        const std::shared_ptr<Animation> animation = std::make_shared<Animation>(name);
        animation->samplers.emplace_back(erhe::scene::Animation_interpolation_mode::LINEAR).set({0.0f, 1.0f, 2.0f}, {0.0f, peak, 1.0f / 3.0f});
        animation->channels.push_back(
            erhe::scene::Animation_channel{.property = Light::intensity_property.get_ptr(), .sampler_index = 0, .target = light, .start_position = 0, .value_offset = 0}
        );
        return animation;
    }

    [[nodiscard]] auto load(
        const char*                                             file_name,
        const std::vector<std::shared_ptr<Animation>>&          animations,
        const std::vector<std::shared_ptr<Animation_sequence>>& sequences
    ) -> erhe::gltf::Gltf_data
    {
        const std::string glb = erhe::gltf::export_gltf(
            erhe::gltf::Gltf_export_arguments{.root_node = *scene->get_root_node(), .binary = true, .animations = animations, .sequences = sequences}
        );
        EXPECT_FALSE(glb.empty());
        loaded_scene = std::make_shared<erhe::scene::Scene>("loaded", nullptr);
        return parse_file(write_temporary_file(file_name, glb), *loaded_scene);
    }

    std::shared_ptr<erhe::scene::Scene> scene     {std::make_shared<erhe::scene::Scene>("source", nullptr)};
    std::shared_ptr<erhe::scene::Scene> loaded_scene;
    std::shared_ptr<Light>              lamp      {std::make_shared<Light>("Lamp")};
    std::shared_ptr<Light>              other_lamp{std::make_shared<Light>("Other lamp")};
};

// Values no short decimal form keeps by accident.
const float c_odd_in  = std::nextafter(0.1f, 1.0f);
const float c_odd_out = 5.0f / 3.0f;

TEST(Gltf_sequences, round_trip_of_two_tracks)
{
    Content content;
    // Two animations of one name: the clips tell them apart.
    const std::shared_ptr<Animation> first  = Content::make_animation("Walk", content.lamp,       2.0f);
    const std::shared_ptr<Animation> second = Content::make_animation("Walk", content.other_lamp, 4.0f);
    const std::shared_ptr<Animation> empty  = std::make_shared<Animation>("Empty");

    const std::shared_ptr<Animation_sequence> sequence = std::make_shared<Animation_sequence>("Main \"one\"");
    sequence->set_value(Animation_sequence::frame_rate_property, 23.976f);
    sequence->set_value(Animation_sequence::end_time_property,   c_odd_out * 20.0f);
    sequence->set_value(Animation_sequence::loop_property,       erhe::scene::Sequence_loop::repeat);
    Animation_arrangement arrangement{.tracks = {{.name = "Upper\n/track", .muted = false}, {.name = "", .muted = true}}, .clips = {}};
    Animation_clip trimmed{first, 0, 0.0f};
    trimmed.name       = "Trimmed";
    trimmed.source_in  = c_odd_in;
    trimmed.source_out = c_odd_out;
    Animation_clip retimed{second, 1, 1.0f / 3.0f};
    retimed.speed  = std::nextafter(0.7f, 0.0f);
    retimed.before = Clip_hold::release;
    Animation_clip reversed{first, 0, 4.0f + c_odd_in};
    reversed.direction = Clip_direction::reverse;
    reversed.after     = Clip_hold::release;
    Animation_clip repeated{second, 1, 8.0f};
    repeated.repeat_count = 2.0f + c_odd_in;
    repeated.muted        = true;
    Animation_clip missing{{}, 0, 20.0f};
    missing.source_out = 1.0f;
    const Animation_clip of_empty{empty, 0, 30.0f};
    arrangement.clips = {trimmed, retimed, reversed, repeated, missing, of_empty};
    ASSERT_EQ(sequence->set_arrangement(arrangement), "");
    const std::shared_ptr<Animation_sequence> bare = std::make_shared<Animation_sequence>("Bare");

    erhe::gltf::Gltf_data data = content.load("sequences.glb", {first, second, empty}, {sequence, bare});
    ASSERT_EQ(data.animations.size(), 3u);
    ASSERT_EQ(data.sequences.size(),  2u);
    const Loaded_animation_sequence& loaded = data.sequences[0];
    EXPECT_TRUE(loaded.sequence->get_arrangement().clips.empty()) << "the caller judges the arrangement";
    EXPECT_TRUE(loaded.sequence->set_accepted_arrangement(loaded.arrangement).empty());
    EXPECT_EQ(loaded.sequence->get_name(), "Main \"one\"");
    EXPECT_EQ(loaded.sequence->get_value(Animation_sequence::loop_property), erhe::scene::Sequence_loop::repeat);
    expect_same_bits(loaded.sequence->get_value(Animation_sequence::frame_rate_property), 23.976f,            "frame_rate");
    expect_same_bits(loaded.sequence->get_value(Animation_sequence::end_time_property),   c_odd_out * 20.0f,  "end_time");

    const Animation_arrangement& read = loaded.sequence->get_arrangement();
    ASSERT_EQ(read.tracks.size(), 2u);
    EXPECT_EQ(read.tracks[0].name, "Upper\n/track");
    EXPECT_FALSE(read.tracks[0].muted);
    EXPECT_EQ(read.tracks[1].name, "");
    EXPECT_TRUE(read.tracks[1].muted);
    ASSERT_EQ(read.clips.size(), arrangement.clips.size());
    const std::vector<std::shared_ptr<Animation>> placed{data.animations[0], data.animations[1], data.animations[0], data.animations[1], {}, data.animations[2]};
    for (std::size_t i = 0; i < arrangement.clips.size(); ++i) {
        SCOPED_TRACE(i);
        expect_same_clip(arrangement.clips[i], read.clips[i]);
        EXPECT_EQ(read.clips[i].animation.lock(), placed[i]);
    }
    EXPECT_EQ(data.animations[0]->channels.at(0).target->get_name(), "Lamp");
    EXPECT_EQ(data.animations[1]->channels.at(0).target->get_name(), "Other lamp");

    EXPECT_EQ(data.sequences[1].sequence->get_name(), "Bare");
    EXPECT_TRUE(data.sequences[1].arrangement.tracks.empty());
    EXPECT_FALSE(data.sequences[1].sequence->has_local_value(Animation_sequence::frame_rate_property.get()));
}

// Catches: a clip property added without its place in the files.
TEST(Gltf_sequences, every_clip_property_is_carried)
{
    const Animation_clip  clip{};
    std::set<std::string> carried{"animation"};
    erhe::scene::for_each_clip_file_value(
        clip,
        [&carried](const erhe::property::Dependency_property& property, const erhe::property::Property_value&) { carried.emplace(property.get_name()); }
    );
    erhe::property::Property_registry::get().for_each_property_of_object(
        Animation_clip::property_owner_type(),
        [&carried](const erhe::property::Dependency_property& property) {
            EXPECT_TRUE(carried.contains(std::string{property.get_name()})) << property.get_name();
        }
    );
}

// An expression is session state, so a clip driven by one is written with the value it has.
TEST(Gltf_sequences, an_expression_is_written_as_its_value)
{
    Content content;
    const std::shared_ptr<Animation>          animation = Content::make_animation("Walk", content.lamp, 2.0f);
    const std::shared_ptr<Animation_sequence> sequence  = std::make_shared<Animation_sequence>("Main");
    ASSERT_EQ(sequence->set_arrangement(Animation_arrangement{.tracks = {{.name = "T"}}, .clips = {Animation_clip{animation, 0, 0.0f}}}), "");
    ASSERT_TRUE(sequence->get_property_sub_object(0)->set_expression(Animation_clip::start_property.get(), "1 + 2"));
    const erhe::gltf::Gltf_data data = content.load("sequences_expression.glb", {animation}, {sequence});
    ASSERT_EQ(data.sequences.size(), 1u);
    ASSERT_EQ(data.sequences[0].arrangement.clips.size(), 1u);
    EXPECT_EQ(data.sequences[0].arrangement.clips[0].start, 3.0f);
}

// An animation the file can hold no channel of keeps its clips, and one the export does not write is named.
TEST(Gltf_sequences, animations_that_do_not_survive)
{
    const Warnings_on warnings;
    Content           content;
    const std::shared_ptr<Light>              stray      = std::make_shared<Light>("Stray");
    const std::shared_ptr<Animation>          hollow     = Content::make_animation("Hollow",    stray,        1.0f);
    const std::shared_ptr<Animation>          unwritten  = Content::make_animation("Unwritten", content.lamp, 1.0f);
    const std::shared_ptr<Animation_sequence> sequence   = std::make_shared<Animation_sequence>("Main");
    ASSERT_EQ(
        sequence->set_arrangement(
            Animation_arrangement{.tracks = {{.name = "T"}}, .clips = {Animation_clip{hollow, 0, 0.0f}, Animation_clip{unwritten, 0, 5.0f}}}
        ),
        ""
    );
    const erhe::gltf::Gltf_data data = content.load("sequences_hollow.glb", {hollow}, {sequence});
    ASSERT_EQ(data.animations.size(), 1u);
    EXPECT_TRUE(data.animations[0]->channels.empty());
    ASSERT_EQ(data.sequences.size(), 1u);
    const std::vector<Animation_clip>& clips = data.sequences[0].arrangement.clips;
    ASSERT_EQ(clips.size(), 2u);
    EXPECT_EQ(clips[0].animation.lock(), data.animations[0]);
    EXPECT_FALSE(clips[1].animation.lock());
    EXPECT_EQ(clips[1].source_out, 2.0f);
    EXPECT_EQ(count_logged("sequence 'Main' places the animation 'Unwritten', which the file does not hold"), 1u);
}

[[nodiscard]] auto load_text(const char* file_name, const std::string& extension) -> erhe::gltf::Gltf_data
{
    const std::string text =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"N"}],"extensionsUsed":["ERHE_sequences"],
"buffers":[{"byteLength":32,"uri":"data:application/octet-stream;base64,AAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAA="}],
"bufferViews":[{"buffer":0,"byteLength":8},{"buffer":0,"byteOffset":8,"byteLength":24}],
"accessors":[{"bufferView":0,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},{"bufferView":1,"componentType":5126,"count":2,"type":"VEC3"}],
"animations":[{"name":"move","samplers":[{"input":0,"output":1}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}],
"extensions":{"ERHE_sequences":)" + extension + "}}";
    erhe::scene::Scene scene{"loaded", nullptr};
    return parse_file(write_temporary_file(file_name, text), scene);
}

// doc/erhe/scene.md "Animation sequence": the clips a file may not have together are named, the rest loads in order.
TEST(Gltf_sequences, overlapping_and_malformed_files)
{
    const Warnings_on warnings;
    erhe::gltf::Gltf_data data = load_text("sequences_overlap.gltf", R"({"version":1,"sequences":[{"name":"S",
"tracks":[{"name":"A"},{"name":"B","muted":false}],"clips":[
{"track":0,"animation":0,"properties":{"name":"one","source_out":"1"}},
{"track":0,"animation":0,"properties":{"name":"same track","start":"0.5","source_out":"1"}},
{"track":1,"animation":0,"properties":{"name":"same lane","start":"0.5","source_out":"1"}},
{"track":7,"animation":0,"properties":{"name":"no track","start":"9","source_out":"1"}},
{"track":1,"animation":0,"properties":{"name":"stopped","start":"9","source_out":"1","speed":"0"}},
{"track":1,"animation":0,"properties":{"name":"two","start":"1","source_out":"1"}}]}]})");
    ASSERT_EQ(data.sequences.size(), 1u);
    const Loaded_animation_sequence& loaded = data.sequences[0];
    ASSERT_EQ(loaded.arrangement.clips.size(), 6u);
    const std::vector<std::string> refusals = loaded.sequence->set_accepted_arrangement(loaded.arrangement);
    ASSERT_EQ(refusals.size(), 4u);
    EXPECT_EQ(refusals[0], "'same track' and 'one' overlap on track 'A'");
    EXPECT_NE(refusals[1].find("'same lane' and 'one' overlap and both drive"), std::string::npos) << refusals[1];
    EXPECT_EQ(refusals[2], "'no track': the sequence has no track 7");
    EXPECT_EQ(refusals[3], "'stopped': the speed of a clip is above zero");
    const Animation_arrangement& read = loaded.sequence->get_arrangement();
    EXPECT_EQ(read.tracks.size(), 2u);
    ASSERT_EQ(read.clips.size(), 2u);
    EXPECT_EQ(read.clips[0].name, "one");
    EXPECT_EQ(read.clips[1].name, "two");

    // What cannot be read is counted, and an entry keeps its index.
    data = load_text("sequences_malformed.gltf", R"({"version":1,"sequences":[7,{"name":"M","tracks":[{}],"clips":[
5,{"animation":0},{"track":0,"animation":4,"properties":{"start":"1.5","wobble":"1","speed":"fast","muted":true}}]}]})");
    ASSERT_EQ(data.sequences.size(), 2u);
    EXPECT_TRUE(data.sequences[0].arrangement.tracks.empty());
    EXPECT_EQ(data.sequences[1].sequence->get_name(), "M");
    ASSERT_EQ(data.sequences[1].arrangement.clips.size(), 1u);
    const Animation_clip& clip = data.sequences[1].arrangement.clips[0];
    EXPECT_FALSE(clip.animation.lock());
    EXPECT_EQ(clip.start, 1.5f);
    EXPECT_EQ(clip.speed, 1.0f);
    EXPECT_FALSE(clip.muted);
    EXPECT_EQ(count_logged("sequence 'M' loads without 6 malformed clip entries"), 1u);

    EXPECT_TRUE(load_text("sequences_version.gltf", R"({"version":2,"sequences":[{"name":"S"}]})").sequences.empty());
    EXPECT_TRUE(load_text("sequences_none.gltf",    R"({"version":1})").sequences.empty());
    EXPECT_EQ(count_logged("ERHE_sequences: unsupported version 2"), 1u);
}

TEST(Gltf_sequences, a_file_without_sequences_declares_none)
{
    Content           content;
    const std::string glb = erhe::gltf::export_gltf(erhe::gltf::Gltf_export_arguments{.root_node = *content.scene->get_root_node(), .binary = true});
    EXPECT_EQ(glb.find("ERHE_sequences"), std::string::npos);
    EXPECT_TRUE(content.load("sequences_absent.glb", {}, {}).sequences.empty());
}

} // anonymous namespace
