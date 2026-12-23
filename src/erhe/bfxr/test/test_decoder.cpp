#include "golden.hpp"

#include "erhe_bfxr/decoder.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

#include <thread>

namespace erhe::bfxr::test {

namespace {

[[nodiscard]] auto read_text(const std::string& name) -> std::string
{
    const std::optional<std::string> text = erhe::file::read("fixture", get_golden_directory() / "files" / name);
    if (!text.has_value()) {
        throw std::runtime_error{"no fixture " + name};
    }
    return text.value();
}

// The .bfxr text of every synth that renders
[[nodiscard]] auto ported_texts() -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const std::string_view synth_name : get_synth_names()) {
        if (make_synth(synth_name)->is_ported()) {
            texts.push_back(read_text(std::string{synth_name} + ".bfxr"));
        }
    }
    return texts;
}

using Samples = std::vector<std::vector<float>>;

void decode(const std::vector<std::string>& texts, Samples& out_samples)
{
    out_samples.clear();
    for (const std::string& text : texts) {
        std::string error;
        const std::optional<Sound> sound = parse_sound(text, error);
        std::optional<std::vector<float>> samples;
        if (sound.has_value()) {
            samples = render_sound(sound.value(), 1, error);
        }
        out_samples.push_back(samples.value_or(std::vector<float>{}));
    }
}

} // anonymous namespace

TEST(Decoder, an_unknown_synth_is_an_error)
{
    std::string error;
    EXPECT_FALSE(render_sound(Sound{.synth_type = "Stackr", .name = "Old", .params = {}}, 1, error).has_value());
    EXPECT_NE(error.find("Stackr"), std::string::npos);
}

TEST(Decoder, texts_decode_to_samples_without_files)
{
    const std::vector<std::string> texts = ported_texts();
    ASSERT_FALSE(texts.empty());

    const std::filesystem::path previous  = std::filesystem::current_path();
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "erhe_bfxr_tests_empty";
    std::filesystem::create_directories(directory);
    std::filesystem::current_path(directory);
    Samples first;
    Samples second;
    decode(texts, first);
    decode(texts, second);
    std::filesystem::current_path(previous);

    ASSERT_EQ(first.size(), texts.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_FALSE(first[i].empty()) << texts[i].substr(0, 40);
        EXPECT_EQ(first[i], second[i]) << texts[i].substr(0, 40);
    }
}

TEST(Decoder, two_threads_decode_at_once)
{
    const std::vector<std::string> texts = ported_texts();
    Samples expected;
    decode(texts, expected);

    Samples a;
    Samples b;
    std::thread thread_a{[&texts, &a]() { decode(texts, a); }};
    std::thread thread_b{[&texts, &b]() { decode(texts, b); }};
    thread_a.join();
    thread_b.join();
    EXPECT_EQ(a, expected);
    EXPECT_EQ(b, expected);
}

TEST(Decoder, the_sounds_of_a_collection_render)
{
    std::string error;
    const std::optional<std::vector<Sound>> sounds = parse_collection(read_text("collection_old.bcol"), error);
    ASSERT_TRUE(sounds.has_value()) << error;
    ASSERT_EQ(sounds->size(), 4); // two of Transfxr, one of Fractr and Jinglr; the Stackr sound is left out
    for (const Sound& sound : sounds.value()) {
        SCOPED_TRACE(sound.name);
        const std::optional<std::vector<float>> samples = render_sound(sound, 1, error);
        ASSERT_TRUE(samples.has_value()) << error;
        EXPECT_FALSE(samples->empty());
    }
}

} // namespace erhe::bfxr::test
