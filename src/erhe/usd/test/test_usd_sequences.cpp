// Animations and animation sequences as prims of a USD file (doc/erhe/usd.md, "Animation and sequence prims").

#include "test_temporary_directory.hpp"

#include "erhe_item/item.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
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

[[nodiscard]] auto temporary_path(const char* file_name) -> std::filesystem::path
{
    const std::filesystem::path directory = erhe_usd_test::process_temporary_directory() / "erhe_usd_sequence_tests";
    std::error_code             error_code{};
    std::filesystem::create_directories(directory, error_code);
    return directory / file_name;
}

[[nodiscard]] auto read_file(const std::filesystem::path& path) -> std::string
{
    std::ifstream stream{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

void expect_same_bits(const float lhs, const float rhs, const std::string_view what)
{
    EXPECT_EQ(std::bit_cast<std::uint32_t>(lhs), std::bit_cast<std::uint32_t>(rhs)) << what << ": " << lhs << " / " << rhs;
}

void expect_same_bits(const std::vector<float>& lhs, const std::vector<float>& rhs, const std::string_view what)
{
    ASSERT_EQ(lhs.size(), rhs.size()) << what;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        expect_same_bits(lhs[i], rhs[i], what);
    }
}

class Loaded_file
{
public:
    explicit Loaded_file(const std::filesystem::path& path)
    {
        result = erhe::usd::load_usd(erhe::usd::Usd_load_arguments{.path = path, .root_node = root, .mesh_layer_id = 0, .variant_selections = {}});
        EXPECT_TRUE(result.error.empty()) << result.error;
    }

    [[nodiscard]] auto find(const std::string& path) const -> std::shared_ptr<erhe::Hierarchy>
    {
        if (path.empty()) {
            return root;
        }
        erhe::Hierarchy* const item = erhe::find_by_path(*root, path.substr(1));
        return (item != nullptr) ? item->shared_hierarchy_from_this() : std::shared_ptr<erhe::Hierarchy>{};
    }

    // What the editor does with the items the loader hands it: each at the place of its prim, the clips judged.
    void place_items() const
    {
        const auto place = [this](const std::shared_ptr<erhe::Hierarchy>& item, const std::string& stage_path) {
            if (!stage_path.empty()) {
                const std::shared_ptr<erhe::Hierarchy> parent = find(stage_path.substr(0, stage_path.rfind('/')));
                ASSERT_TRUE(parent) << stage_path;
                item->set_parent(parent);
            }
        };
        for (std::size_t i = 0; i < result.data.animations.size(); ++i) {
            place(result.data.animations[i], result.data.animation_stage_paths.at(i));
        }
        for (const Loaded_animation_sequence& loaded : result.data.sequences) {
            place(loaded.sequence, loaded.stage_path);
            EXPECT_TRUE(loaded.sequence->set_accepted_arrangement(loaded.arrangement).empty());
        }
    }

    std::shared_ptr<erhe::scene::Node> root{std::make_shared<erhe::scene::Xform>("root")};
    erhe::usd::Usd_load_result         result;
};

[[nodiscard]] auto save(
    const std::filesystem::path&                   path,
    const std::shared_ptr<erhe::scene::Node>&      root,
    const std::vector<std::shared_ptr<Animation>>& animations
) -> erhe::usd::Usd_save_result
{
    erhe::usd::Usd_save_arguments arguments{.path = path, .root_node = root};
    arguments.animations            = animations;
    arguments.time_codes_per_second = 24.0;
    erhe::usd::Usd_save_result result = erhe::usd::save_usda(arguments);
    EXPECT_TRUE(result.error.empty()) << result.error;
    return result;
}

// Values no short decimal form keeps by accident.
const float c_odd_in  = std::nextafter(0.1f, 1.0f);
const float c_odd_out = 5.0f / 3.0f;

class Sequence_content
{
public:
    Sequence_content()
    {
        for (const std::shared_ptr<Light>& light : {lamp, other_lamp}) {
            light->set_light_type(erhe::scene::Light_type::directional);
            light->set_intensity(0.0f); // the pose of the first key, which a load gives the light
            light->set_parent(root);
            light->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        }
        animation_scope->set_parent(root);
        sequence_scope ->set_parent(root);
    }

    auto add_animation(const char* name) -> std::shared_ptr<Animation>
    {
        const std::shared_ptr<Animation> animation = std::make_shared<Animation>(name);
        animation->set_parent(animation_scope);
        animations.push_back(animation);
        return animation;
    }

    auto add_animation(const char* name, const std::shared_ptr<Light>& light, const float peak) -> std::shared_ptr<Animation>
    {
        const std::shared_ptr<Animation> animation = add_animation(name);
        add_channel(*animation, light, Light::intensity_property.get_ptr(), {0.0f, peak, 0.25f});
        return animation;
    }

    static void add_channel(Animation& animation, const std::shared_ptr<erhe::Item_base>& target, const erhe::property::Dependency_property* property, std::vector<float> values)
    {
        animation.samplers.emplace_back(erhe::scene::Animation_interpolation_mode::LINEAR).set({0.0f, 2.0f / 3.0f, 2.0f}, std::move(values));
        animation.channels.push_back(
            erhe::scene::Animation_channel{.property = property, .sampler_index = animation.samplers.size() - 1, .target = target, .start_position = 0, .value_offset = 0}
        );
    }

    auto add_sequence(const char* name, const Animation_arrangement& arrangement) -> std::shared_ptr<Animation_sequence>
    {
        const std::shared_ptr<Animation_sequence> sequence = std::make_shared<Animation_sequence>(name);
        sequence->set_parent(sequence_scope);
        EXPECT_EQ(sequence->set_arrangement(arrangement), "");
        return sequence;
    }

    std::shared_ptr<erhe::scene::Node>      root           {std::make_shared<erhe::scene::Xform>("root")};
    std::shared_ptr<Light>                  lamp           {std::make_shared<Light>("Lamp")};
    std::shared_ptr<Light>                  other_lamp     {std::make_shared<Light>("Other")};
    std::shared_ptr<erhe::Scope>            animation_scope{std::make_shared<erhe::Scope>("Animations")};
    std::shared_ptr<erhe::Scope>            sequence_scope {std::make_shared<erhe::Scope>("Sequences")};
    std::vector<std::shared_ptr<Animation>> animations;
};

TEST(Usd_sequences, round_trip_of_two_tracks)
{
    // The USDA writer prints time samples with six digits, so the keys are values that survive that; the clips are exact.
    Sequence_content content;
    // Two animations of one name: the clips tell them apart, by the prim each has.
    const std::shared_ptr<Animation> first  = content.add_animation("Walk", content.lamp,       2.5f);
    const std::shared_ptr<Animation> second = content.add_animation("Walk", content.other_lamp, 4.0f);
    const std::shared_ptr<Animation> empty  = content.add_animation("Empty");

    Animation_arrangement arrangement{.tracks = {{.name = "Upper \"track\"", .muted = false}, {.name = "", .muted = true}}, .clips = {}};
    Animation_clip trimmed{first, 0, 0.0f};
    trimmed.name       = "Trimmed \\ clip";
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
    missing.source_out = 1.0e-7f;
    arrangement.clips = {trimmed, retimed, reversed, repeated, missing, Animation_clip{empty, 0, 30.0f}};
    const std::shared_ptr<Animation_sequence> sequence = content.add_sequence("Main", arrangement);
    sequence->set_value(Animation_sequence::frame_rate_property, 23.976f);
    sequence->set_value(Animation_sequence::end_time_property,   c_odd_out * 20.0f);
    sequence->set_value(Animation_sequence::loop_property,       erhe::scene::Sequence_loop::repeat);

    const std::filesystem::path path = temporary_path("sequence.usda");
    const erhe::usd::Usd_save_result saved = save(path, content.root, content.animations);
    EXPECT_TRUE(saved.warning.empty()) << saved.warning;
    const Loaded_file file{path};
    const erhe::usd::Usd_data& data = file.result.data;
    ASSERT_EQ(data.animations.size(), 3u);
    ASSERT_EQ(data.sequences.size(),  1u);
    file.place_items();

    const Loaded_animation_sequence& loaded = data.sequences[0];
    EXPECT_EQ(loaded.sequence->get_name(), "Main");
    EXPECT_EQ(loaded.sequence->get_value(Animation_sequence::loop_property), erhe::scene::Sequence_loop::repeat);
    expect_same_bits(loaded.sequence->get_value(Animation_sequence::frame_rate_property), 23.976f,           "frame_rate");
    expect_same_bits(loaded.sequence->get_value(Animation_sequence::end_time_property),   c_odd_out * 20.0f, "end_time");
    const Animation_arrangement& read = loaded.sequence->get_arrangement();
    ASSERT_EQ(read.tracks.size(), 2u);
    EXPECT_EQ(read.tracks[0].name, "Upper \"track\"");
    EXPECT_FALSE(read.tracks[0].muted);
    EXPECT_EQ(read.tracks[1].name, "");
    EXPECT_TRUE(read.tracks[1].muted);
    ASSERT_EQ(read.clips.size(), arrangement.clips.size());
    const std::vector<std::shared_ptr<Animation>> placed{data.animations[0], data.animations[1], data.animations[0], data.animations[1], {}, data.animations[2]};
    for (std::size_t i = 0; i < arrangement.clips.size(); ++i) {
        SCOPED_TRACE(i);
        const Animation_clip& source = arrangement.clips[i];
        const Animation_clip& clip   = read.clips[i];
        EXPECT_EQ(clip.animation.lock(), placed[i]);
        EXPECT_EQ(clip.name,      source.name);
        EXPECT_EQ(clip.track,     source.track);
        EXPECT_EQ(clip.direction, source.direction);
        EXPECT_EQ(clip.before,    source.before);
        EXPECT_EQ(clip.after,     source.after);
        EXPECT_EQ(clip.muted,     source.muted);
        expect_same_bits(clip.start,        source.start,        "start");
        expect_same_bits(clip.source_in,    source.source_in,    "source_in");
        expect_same_bits(clip.source_out,   source.source_out,   "source_out");
        expect_same_bits(clip.speed,        source.speed,        "speed");
        expect_same_bits(clip.repeat_count, source.repeat_count, "repeat_count");
    }
    for (std::size_t i = 0; i < 2; ++i) {
        ASSERT_EQ(data.animations[i]->channels.size(), 1u);
        EXPECT_EQ(data.animations[i]->channels[0].target->get_name(), (i == 0) ? "Lamp" : "Other");
        expect_same_bits(data.animations[i]->samplers.at(0).timestamps, content.animations[i]->samplers[0].timestamps, "timestamps");
        expect_same_bits(data.animations[i]->samplers.at(0).data,       content.animations[i]->samplers[0].data,       "data");
    }
    EXPECT_TRUE(data.animations[2]->channels.empty());

    const std::filesystem::path second_path = temporary_path("sequence_second.usda");
    static_cast<void>(save(second_path, file.root, data.animations));
    EXPECT_EQ(read_file(path), read_file(second_path));
}

// The stage holds one set of samples per attribute: the second animation of it keeps its prim and its clips, and the save
// names what it loses, as it does for a transform no sampled xformOp carries.
TEST(Usd_sequences, channels_the_samples_cannot_hold_are_named)
{
    Sequence_content content;
    const std::shared_ptr<erhe::scene::Xform> mover = std::make_shared<erhe::scene::Xform>("Mover");
    mover->set_parent(content.root);
    mover->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    const std::shared_ptr<Animation> rise = content.add_animation("Rise", content.lamp, 2.0f);
    const std::shared_ptr<Animation> fall = content.add_animation("Fall", content.lamp, 4.0f);
    Sequence_content::add_channel(
        *fall, mover, erhe::scene::get_transform_property(erhe::scene::Animation_path::TRANSLATION), {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f}
    );
    static_cast<void>(
        content.add_sequence("Main", Animation_arrangement{.tracks = {{.name = "T"}}, .clips = {Animation_clip{rise, 0, 0.0f}, Animation_clip{fall, 0, 2.0f}}})
    );
    const std::filesystem::path      path  = temporary_path("shadowed.usda");
    const erhe::usd::Usd_save_result saved = save(path, content.root, content.animations);
    EXPECT_EQ(
        saved.warning,
        "animation 'Fall' is written without the channels the file cannot hold: 'intensity' of 'Lamp' (its time samples are the keys of 'Rise'), "
        "'translation' of 'Mover' (USD carries no time samples of it here)"
    );
    EXPECT_EQ(fall->channels.size(), 2u);
    const Loaded_file file{path};
    ASSERT_EQ(file.result.data.animations.size(), 2u);
    EXPECT_EQ(file.result.data.animations[0]->channels.size(), 1u);
    EXPECT_TRUE(file.result.data.animations[1]->channels.empty());
    ASSERT_EQ(file.result.data.sequences.size(), 1u);
    EXPECT_EQ(file.result.data.sequences[0].arrangement.clips.at(1).animation.lock(), file.result.data.animations[1]);
}

// Every channel a load makes of the samples goes to the animation they were written from, also the ones a conversion adds.
TEST(Usd_sequences, the_samples_of_a_file_stay_with_its_animation)
{
    for (const char* const file_name : {"attribute_samples_lens_cone.usda", "skel_animation.usda", "xform_ops.usda", "time_samples.usda"}) {
        const std::filesystem::path source_path = std::filesystem::path{ERHE_USD_TEST_DATA_DIR} / file_name;
        if (!std::filesystem::exists(source_path)) {
            continue;
        }
        SCOPED_TRACE(file_name);
        const Loaded_file source{source_path};
        if (source.result.data.animations.empty()) {
            continue;
        }
        EXPECT_EQ(source.result.data.animation_stage_paths, std::vector<std::string>{std::string{}});
        EXPECT_TRUE(source.result.data.sequences.empty());
        const std::shared_ptr<Animation>          animation = source.result.data.animations.front();
        const std::shared_ptr<Animation_sequence> sequence  = std::make_shared<Animation_sequence>("Main");
        animation->set_parent(source.root);
        sequence ->set_parent(source.root);
        ASSERT_EQ(sequence->set_arrangement(Animation_arrangement{.tracks = {{.name = "T"}}, .clips = {Animation_clip{animation, 0, 0.0f}}}), "");
        const std::filesystem::path path = temporary_path(file_name);
        static_cast<void>(save(path, source.root, {animation}));
        const Loaded_file file{path};
        ASSERT_EQ(file.result.data.animations.size(), 1u);
        EXPECT_EQ(file.result.data.animations[0]->channels.size(), animation->channels.size());
        EXPECT_FALSE(file.result.data.animation_stage_paths[0].empty());
        EXPECT_EQ(file.result.data.sequences.at(0).arrangement.clips.at(0).animation.lock(), file.result.data.animations[0]);
    }
}

TEST(Usd_sequences, overlapping_and_malformed_files)
{
    const std::filesystem::path path = temporary_path("malformed.usda");
    {
        std::ofstream stream{path};
        stream << R"(#usda 1.0
(
    defaultPrim = "World"
    timeCodesPerSecond = 24
)
def Xform "World"
{
    def DistantLight "Lamp"
    {
        float inputs:intensity = 1
        float inputs:intensity.timeSamples = { 0: 0, 24: 1 }
        color3f inputs:color = (1, 1, 1)
        color3f inputs:color.timeSamples = { 0: (0, 0, 0), 24: (1, 1, 1) }
    }
    def Animation "Glow"
    {
        def Animation_channel "channel_0"
        {
            custom string erhe:Animation_channel:property = "intensity"
            custom rel erhe:Animation_channel:target = </World/Lamp>
        }
        def Animation_channel "channel_1"
        {
            custom string erhe:Animation_channel:property = "range"
            custom rel erhe:Animation_channel:target = </World/Gone>
        }
    }
    def Animation_sequence "Main"
    {
        def Animation_track "track_0"
        {
        }
        def Animation_clip "a"
        {
            custom int erhe:Animation_clip:track = 0
            custom rel erhe:Animation_clip:animation = </World/Glow>
            custom string erhe:Animation_clip:name = "one"
            custom float erhe:Animation_clip:source_out = 1
        }
        def Animation_clip "b"
        {
            custom int erhe:Animation_clip:track = 0
            custom rel erhe:Animation_clip:animation = </World/Glow>
            custom string erhe:Animation_clip:name = "two"
            custom float erhe:Animation_clip:start = 0.5
            custom float erhe:Animation_clip:source_out = 1
        }
        def Animation_clip "c"
        {
            custom int erhe:Animation_clip:track = 0
            custom rel erhe:Animation_clip:animation = </World/Nothing>
            custom float erhe:Animation_clip:start = 1
            custom float erhe:Animation_clip:wobble = 1
            custom token erhe:Animation_clip:direction = "Sideways"
        }
        def Animation_clip "d"
        {
        }
    }
}
)";
    }
    const Loaded_file          file{path};
    const erhe::usd::Usd_data& data = file.result.data;
    // What no prim names stays with the animation named after the file.
    ASSERT_EQ(data.animations.size(), 2u);
    EXPECT_EQ(data.animations[0]->get_name(), "Glow");
    ASSERT_EQ(data.animations[0]->channels.size(), 1u);
    EXPECT_EQ(data.animations[0]->channels[0].property, Light::intensity_property.get_ptr());
    EXPECT_EQ(data.animations[1]->get_name(), "malformed");
    ASSERT_EQ(data.animations[1]->channels.size(), 1u);
    EXPECT_EQ(data.animations[1]->samplers.size(), 1u);
    EXPECT_EQ(data.animations[1]->channels[0].property, Light::color_property.get_ptr());
    EXPECT_EQ(data.animation_stage_paths[1], "");

    ASSERT_EQ(data.sequences.size(), 1u);
    const Loaded_animation_sequence& loaded = data.sequences[0];
    EXPECT_NE(file.result.warning.find("'/World/Main': the sequence loads without 4 malformed clip entries"), std::string::npos) << file.result.warning;
    ASSERT_EQ(loaded.arrangement.clips.size(), 3u);
    EXPECT_EQ(loaded.sequence->set_accepted_arrangement(loaded.arrangement), std::vector<std::string>{"'two' and 'one' overlap on track ''"});
    ASSERT_EQ(loaded.sequence->get_arrangement().clips.size(), 2u);
    EXPECT_EQ(loaded.sequence->get_arrangement().clips[1].start, 1.0f);
    EXPECT_FALSE(loaded.sequence->get_arrangement().clips[1].animation.lock());
    EXPECT_EQ(loaded.sequence->get_arrangement().clips[1].direction, Clip_direction::forward);
}

// Catches: prims read by name, where track_10 comes before track_2 and every clip changes its track.
TEST(Usd_sequences, round_trip_of_more_than_ten_tracks_and_clips)
{
    Sequence_content                 content;
    const std::shared_ptr<Animation> glow = content.add_animation("Glow", content.lamp, 2.5f);
    Animation_arrangement            arrangement;
    for (std::size_t i = 0; i < 23; ++i) {
        arrangement.tracks.push_back(erhe::scene::Animation_track{.name = "Track " + std::to_string(i)});
        arrangement.clips.push_back(Animation_clip{glow, i, 100.0f - (4.0f * static_cast<float>(i))});
        arrangement.clips.back().name = "Clip " + std::to_string(i);
    }
    content.add_sequence("Main", arrangement);
    const std::filesystem::path path = temporary_path("many_tracks.usda");
    EXPECT_TRUE(save(path, content.root, content.animations).warning.empty());
    const Loaded_file file{path};
    file.place_items();
    ASSERT_EQ(file.result.data.sequences.size(), 1u);
    const Animation_arrangement& loaded = file.result.data.sequences[0].sequence->get_arrangement();
    ASSERT_EQ(loaded.tracks.size(), arrangement.tracks.size());
    ASSERT_EQ(loaded.clips.size(),  arrangement.clips.size());
    for (std::size_t i = 0; i < loaded.tracks.size(); ++i) {
        EXPECT_EQ(loaded.tracks[i].name, arrangement.tracks[i].name);
        EXPECT_EQ(loaded.clips[i].name,  arrangement.clips[i].name);
        EXPECT_EQ(loaded.clips[i].track, i);
        EXPECT_EQ(loaded.clips[i].start, arrangement.clips[i].start);
    }
}

} // anonymous namespace
