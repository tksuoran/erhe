#include "collection.hpp"
#include "recording_output.hpp"
#include "render_gate.hpp"

#include "erhe_bfxr/decoder.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace bfxr::test {

namespace {

using Json = nlohmann::ordered_json;

class Files_test : public testing::Test
{
protected:
    [[nodiscard]] auto get_tab(const std::string_view name) const -> Sound_tab& { return *model.find_tab(name); }

    void finish() { ASSERT_TRUE(model.finish_renders(time_limit)); }

    Recording_output output;
    Collection_model model{1, output};
    std::string      error;
};

} // anonymous namespace

TEST_F(Files_test, a_sound_survives_copy_and_paste)
{
    Sound_tab& bfxr = get_tab("Bfxr");
    const std::string                name = bfxr.get_selected_sound()->file.name;
    const erhe::bfxr::Params         params = bfxr.get_synth().get_params();
    const std::optional<std::string> text = model.save_sound();
    ASSERT_TRUE(text.has_value());

    bfxr.toggle_create_new_sound(); // a paste makes a new sound all the same
    model.click_tab(get_tab("Clonkr"));
    finish();
    output.reset();
    ASSERT_TRUE(model.open_sound(text.value(), error)) << error;
    finish();
    EXPECT_EQ(&model.get_active_tab(), &bfxr);
    ASSERT_EQ(bfxr.get_sounds().size(), 2u);
    EXPECT_EQ(bfxr.get_selected_index(), 1);
    EXPECT_NE(bfxr.get_sounds()[1].file.name, name);
    EXPECT_TRUE(bfxr.get_sounds()[1].file.current == params);
    EXPECT_FALSE(bfxr.get_sounds()[1].is_modified);
    EXPECT_EQ(output.play_count, 1);
}

TEST_F(Files_test, a_sound_is_saved_as_it_is_in_the_list)
{
    Sound_tab& bfxr = get_tab("Bfxr");
    bfxr.change_param("masterVolume", 0.125);
    const std::optional<erhe::bfxr::Sound> sound = erhe::bfxr::parse_sound(model.save_sound().value(), error);
    ASSERT_TRUE(sound.has_value()) << error;
    EXPECT_EQ(sound->params.get_number("masterVolume"), 0.125);
    EXPECT_TRUE(bfxr.get_selected_sound()->is_modified); // only Apply changes the saved state

    bfxr.clear();
    EXPECT_FALSE(model.save_sound().has_value());
}

TEST_F(Files_test, a_saved_collection_opens_as_it_was)
{
    Sound_tab& clonkr = get_tab("Clonkr");
    clonkr.click_template("randomize_params");
    clonkr.click_template("randomize_params");
    clonkr.change_param("seed", 0.271);
    clonkr.rename(0, "First");
    clonkr.select(1);
    clonkr.toggle_lock("seed");
    clonkr.toggle_create_new_sound();
    clonkr.toggle_play_on_change();
    get_tab("Birdr").clear();
    model.click_tab(clonkr);
    const std::string text = model.save_collection();

    Recording_output other_output;
    Collection_model other{2, other_output};
    ASSERT_TRUE(other.open_collection(text, error)) << error;
    ASSERT_TRUE(other.finish_renders(time_limit));
    EXPECT_EQ(other.save_collection(), text);
    EXPECT_EQ(other_output.play_count, 0);

    const Sound_tab& opened = other.get_active_tab();
    EXPECT_EQ(opened.get_synth().get_name(), "Clonkr");
    ASSERT_EQ(opened.get_sounds().size(), 3u);
    EXPECT_EQ(opened.get_selected_index(), 1);
    EXPECT_FALSE(opened.get_sounds()[0].is_modified);
    EXPECT_TRUE(opened.get_sounds()[2].is_modified);
    EXPECT_TRUE(opened.get_synth().locked_param("seed"));
    EXPECT_FALSE(opened.is_create_new_sound());
    EXPECT_FALSE(opened.is_play_on_change());
    EXPECT_TRUE(opened.get_synth().get_params() == clonkr.get_synth().get_params());
    EXPECT_TRUE(opened.is_sound_current());
    EXPECT_TRUE(other.find_tab("Birdr")->get_sounds().empty());
    EXPECT_EQ(other.find_tab("Birdr")->get_selected_index(), -1);
}

TEST_F(Files_test, a_partial_collection_leaves_the_rest)
{
    Sound_tab& clonkr = get_tab("Clonkr");
    Sound_tab& birdr  = get_tab("Birdr");
    const std::string birdr_name = birdr.get_selected_sound()->file.name;
    birdr.toggle_lock("seed");
    clonkr.toggle_lock("seed");
    ASSERT_TRUE(
        model.open_collection(
            R"({"Clonkr":{"files":[["Imported","{\"seed\":0.271}","{\"seed\":0.5}"]],"selected_file_index":0,)"
            R"("create_new_sound":false,"play_on_change":false,"locked_params":{"masterVolume":true}}})",
            error
        )
    ) << error;
    finish();
    EXPECT_EQ(model.get_active_tab().get_synth().get_name(), "Bfxr");
    EXPECT_EQ(clonkr.get_synth().get_number("seed"), 0.271);
    EXPECT_EQ(clonkr.get_selected_sound()->file.name, "Imported");
    EXPECT_TRUE(clonkr.get_selected_sound()->is_modified);
    EXPECT_FALSE(clonkr.is_create_new_sound());
    EXPECT_FALSE(clonkr.is_play_on_change());
    EXPECT_TRUE(clonkr.get_synth().locked_param("seed")); // the file has no such lock
    EXPECT_EQ(clonkr.get_samples(), nullptr);   // it is not shown yet
    EXPECT_EQ(birdr.get_selected_sound()->file.name, birdr_name);
    EXPECT_TRUE(birdr.get_synth().locked_param("seed"));
    EXPECT_TRUE(birdr.is_create_new_sound());
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Files_test, opening_a_collection_ends_the_sound_it_replaces)
{
    const std::string text = model.save_collection();
    get_tab("Bfxr").play();
    finish();
    EXPECT_NE(output.playing, nullptr);
    ASSERT_TRUE(model.open_collection(text, error)) << error;
    finish();
    EXPECT_EQ(output.playing, nullptr);
}

TEST_F(Files_test, records_of_retired_synths_are_written_back)
{
    ASSERT_TRUE(model.open_collection(R"({"Weathr":{"files":[["Old weather","{}","{}"]]},"active_tab_index":28})", error)) << error;
    finish();
    EXPECT_EQ(model.get_active_tab().get_synth().get_name(), "Pluckr");
    EXPECT_EQ(output.play_count, 0);
    ASSERT_TRUE(model.open_collection(R"({"Rollr":{"files":[]},"Weathr":{"files":[["New","{}","{}"]]}})", error)) << error;
    const Json saved = Json::parse(model.save_collection());
    EXPECT_EQ(saved.begin().key(), "Weathr");
    EXPECT_EQ(saved.at("Weathr").at("files").at(0).at(0), "New");
    EXPECT_TRUE(saved.contains("Rollr"));
    EXPECT_TRUE(saved.contains("Glitchr"));
    EXPECT_EQ(saved.at("active_tab_name"), "Pluckr");
}

TEST_F(Files_test, a_failure_leaves_everything_as_it_was)
{
    Sound_tab& clonkr = get_tab("Clonkr");
    model.click_tab(clonkr);
    finish();
    output.reset();
    const std::string                               before  = model.save_collection();
    const std::shared_ptr<const std::vector<float>> samples = clonkr.get_samples();
    const auto expect_unchanged = [this, &before, &samples, &clonkr](const bool is_open) {
        finish();
        EXPECT_FALSE(is_open);
        EXPECT_FALSE(error.empty());
        error.clear();
        EXPECT_EQ(model.save_collection(), before);
        EXPECT_EQ(clonkr.get_samples(), samples);
        EXPECT_EQ(output.play_count, 0);
        EXPECT_EQ(output.stop_count, 0);
    };
    expect_unchanged(model.open_sound("", error));
    expect_unchanged(model.open_sound("some text", error));
    expect_unchanged(model.open_sound(R"({"synth_type":"Weathr","version":"1","file_name":"a","params":{}})", error));
    expect_unchanged(model.open_sound(before, error));
    expect_unchanged(model.open_collection("[]", error));
    expect_unchanged(model.open_collection(R"({"Weathr":{"files":[]},"Bfxr":{"files":[]},"Birdr":{"files":[["a","{","{}"]]}})", error));
    expect_unchanged(model.open_data("sound.wav", before, error));
}

TEST_F(Files_test, the_extension_tells_the_kind_of_a_file)
{
    const std::string sound      = model.save_sound().value();
    const std::string collection = model.save_collection();
    ASSERT_TRUE(model.open_data("dir.bcol/a.bfxr", sound, error)) << error;
    EXPECT_EQ(get_tab("Bfxr").get_sounds().size(), 2u);
    ASSERT_TRUE(model.open_data("collection.bcol", collection, error)) << error;
    EXPECT_EQ(get_tab("Bfxr").get_sounds().size(), 1u);
    ASSERT_TRUE(model.open_data("A.BFXR", sound, error)) << error;
    EXPECT_EQ(get_tab("Bfxr").get_sounds().size(), 2u);
    ASSERT_TRUE(model.open_data("Collection.bCol", collection, error)) << error;
    EXPECT_EQ(get_tab("Bfxr").get_sounds().size(), 1u);
    EXPECT_FALSE(has_extension("bfxr", ".bfxr"));
    EXPECT_FALSE(has_extension("a.bfxr.txt", ".bfxr"));
    EXPECT_TRUE(has_extension(".Bfxr", ".bfxr"));
}

} // namespace bfxr::test
