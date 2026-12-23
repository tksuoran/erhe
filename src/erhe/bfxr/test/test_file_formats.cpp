#include "golden.hpp"
#include "parity.hpp"
#include "reference_tool.hpp"
#include "test_log.hpp"

#include "erhe_bfxr/decoder.hpp"
#include "erhe_bfxr/file_formats.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file.hpp"

#include <spdlog/spdlog.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <fstream>

namespace erhe::bfxr::test {

namespace {

using Json = nlohmann::ordered_json;

[[nodiscard]] auto read_fixture(const std::string& name) -> std::string
{
    const std::optional<std::string> text = erhe::file::read("fixture", get_golden_directory() / "files" / name);
    if (!text.has_value()) {
        throw std::runtime_error{"no fixture " + name};
    }
    std::string result = text.value();
    std::erase(result, '\r'); // a checkout may have converted line ends
    return result;
}

// What the reader gives for a value the page holds: the same, brought into range
[[nodiscard]] auto sanitized(const std::string& synth_name, const std::string& name, const Parameter_value& value, const std::string& where) -> Parameter_value
{
    const std::unique_ptr<Synth> synth = make_synth(synth_name);
    synth->set_param(name, value, Locks::ignore);
    const Parameter_value result = *synth->get_params().find(name);
    if (!(result == value)) {
        log_test->info("{}: {} holds a raw value on the page, compared after sanitizing", where, name);
    }
    return result;
}

void expect_in_range(const std::string& synth_name, const Params& params)
{
    const std::unique_ptr<Synth> synth = make_synth(synth_name);
    for (const Parameter_definition& info : synth->get_definition().parameters) {
        const Parameter_value* const value = params.find(info.name);
        ASSERT_NE(value, nullptr) << info.name;
        synth->set_param(info.name, *value, Locks::ignore);
        EXPECT_TRUE(*synth->get_params().find(info.name) == *value) << synth_name << " " << info.name;
    }
    EXPECT_EQ(params.size(), synth->get_definition().parameters.size()) << synth_name;
}

void expect_equal(const Collection& a, const Collection& b)
{
    EXPECT_EQ(a.active_tab, b.active_tab);
    ASSERT_EQ(a.retired.size(), b.retired.size());
    for (std::size_t i = 0; i < a.retired.size(); ++i) {
        EXPECT_EQ(a.retired[i].name, b.retired[i].name);
        EXPECT_EQ(a.retired[i].json, b.retired[i].json);
    }
    ASSERT_EQ(a.synths.size(), b.synths.size());
    for (const Synth_collection& synth : a.synths) {
        SCOPED_TRACE(synth.synth_type);
        const Synth_collection* const other = b.find_synth(synth.synth_type);
        ASSERT_NE(other, nullptr);
        EXPECT_EQ(synth.selected_file_index, other->selected_file_index);
        EXPECT_EQ(synth.create_new_sound, other->create_new_sound);
        EXPECT_EQ(synth.play_on_change, other->play_on_change);
        EXPECT_TRUE(synth.locked_params == other->locked_params);
        ASSERT_EQ(synth.files.size(), other->files.size());
        for (std::size_t i = 0; i < synth.files.size(); ++i) {
            EXPECT_EQ(synth.files[i].name, other->files[i].name);
            EXPECT_TRUE(synth.files[i].current == other->files[i].current);
            EXPECT_TRUE(synth.files[i].saved == other->files[i].saved);
        }
    }
}

[[nodiscard]] auto read_collection_fixture(const std::string& file) -> Collection
{
    std::string error;
    const std::optional<Collection> collection = parse_collection_file(read_fixture(file), error);
    if (!collection.has_value()) {
        throw std::runtime_error{file + ": " + error};
    }
    return collection.value();
}

// The entry of golden/files/collections.json, or what load says of a file, against a collection
void expect_page_holds(const Json& page, const Collection& collection, const std::string& where)
{
    EXPECT_EQ(page.at("active_tab").get<std::string>(), collection.active_tab);
    ASSERT_EQ(page.at("synths").size(), collection.synths.size());
    for (const auto& [name, tab] : page.at("synths").items()) {
        SCOPED_TRACE(name);
        const Synth_collection* const synth = collection.find_synth(name);
        ASSERT_NE(synth, nullptr);
        ASSERT_EQ(tab.at("selected_file_index").get<int>(), synth->selected_file_index);
        // A flag the file does not have is undefined on the page, which off stands for
        EXPECT_EQ(tab.value("create_new_sound", false), synth->create_new_sound);
        EXPECT_EQ(tab.value("play_on_change", false), synth->play_on_change);

        ASSERT_EQ(tab.at("files").size(), synth->files.size());
        for (std::size_t i = 0; i < synth->files.size(); ++i) {
            EXPECT_EQ(tab.at("files")[i].at("name").get<std::string>(), synth->files[i].name);
            EXPECT_EQ(tab.at("files")[i].at("modified").get<bool>(), !(synth->files[i].current == synth->files[i].saved));
        }

        const std::unique_ptr<Synth> instance = make_synth(name);
        Locked_params locks = instance->get_locked_params();
        for (const Locked_params::Entry& entry : synth->locked_params) {
            locks.set(entry.name, entry.value);
        }
        std::vector<std::string> locked;
        for (const Locked_params::Entry& entry : locks) {
            if (entry.value) {
                locked.push_back(entry.name);
            }
        }
        EXPECT_EQ(tab.at("locked").get<std::vector<std::string>>(), locked);

        if (synth->selected_file_index < 0) {
            continue;
        }
        const Params& actual = synth->files[static_cast<std::size_t>(synth->selected_file_index)].current;
        expect_in_range(name, actual);
        Params held;
        decode_params(instance->get_definition(), tab.at("selected_params"), held);
        for (const Parameter_definition& info : instance->get_definition().parameters) {
            const Parameter_value* const value = actual.find(info.name);
            ASSERT_NE(value, nullptr) << info.name;
            EXPECT_TRUE(*value == sanitized(name, info.name, *held.find(info.name), where)) << info.name;
        }
    }
}

[[nodiscard]] auto make_temporary_directory() -> std::filesystem::path
{
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("erhe_bfxr_tests_" + std::to_string(tick));
    std::filesystem::create_directories(path);
    return path;
}

[[nodiscard]] auto load_in_javascript(const std::filesystem::path& path, const std::string& text) -> Json
{
    std::ofstream{path, std::ios::binary} << text;
    const std::vector<char> output = run_reference_tool("load \"" + path.string() + "\"");
    return Json::parse(output.begin(), output.end());
}

} // anonymous namespace

TEST(File_format, bfxr_files_read_as_the_page_reads_them)
{
    const Json file = read_json(get_golden_directory() / "files" / "sounds.json");
    ASSERT_FALSE(file.at("sounds").empty());
    for (const Json& entry : file.at("sounds")) {
        const std::string name = entry.at("file").get<std::string>();
        SCOPED_TRACE(name);
        const std::string text = read_fixture(name);
        std::string error;
        const std::optional<Sound> sound = parse_sound(text, error);
        if (entry.at("synth").is_null()) {
            EXPECT_FALSE(sound.has_value());
            EXPECT_FALSE(error.empty());
            continue;
        }
        ASSERT_TRUE(sound.has_value()) << error;
        const std::string synth_name = entry.at("synth").get<std::string>();
        EXPECT_EQ(sound->synth_type, synth_name);
        const Json json = Json::parse(text);
        EXPECT_EQ(sound->name, json.at("file_name").get<std::string>());
        expect_in_range(synth_name, sound->params);
        const Synth_definition& definition = get_definitions().get_synth(synth_name);
        Params before;
        Params after;
        decode_params(definition, entry.at("before"), before);
        decode_params(definition, entry.at("after"),  after);
        for (const Parameter_definition& info : definition.parameters) {
            const Parameter_value* const actual = sound->params.find(info.name);
            ASSERT_NE(actual, nullptr) << info.name;
            const bool is_kept = !json.at("params").contains(info.name) && (*after.find(info.name) == *before.find(info.name));
            // The page had another sound under a partial file, and Jinglr composes a phrase from it
            const bool is_composed = (info.type == Parameter_type::text) && name.ends_with("_partial.bfxr");
            if (is_composed) {
                continue;
            }
            const Parameter_value expected = is_kept ? info.default_value : sanitized(synth_name, info.name, *after.find(info.name), name);
            EXPECT_TRUE(*actual == expected) << info.name;
        }
    }
}

TEST(File_format, bfxr_round_trip)
{
    const Json file = read_json(get_golden_directory() / "files" / "sounds.json");
    for (const Json& entry : file.at("sounds")) {
        if (entry.at("synth").is_null()) {
            continue;
        }
        const std::string name = entry.at("file").get<std::string>();
        SCOPED_TRACE(name);
        const std::string text = read_fixture(name);
        std::string error;
        const std::optional<Sound> first = parse_sound(text, error);
        ASSERT_TRUE(first.has_value()) << error;
        const std::string written = serialize_sound(first.value());
        const std::optional<Sound> second = parse_sound(written, error);
        ASSERT_TRUE(second.has_value()) << error;
        EXPECT_EQ(second->synth_type, first->synth_type);
        EXPECT_EQ(second->name, first->name);
        EXPECT_TRUE(second->params == first->params);
        EXPECT_EQ(serialize_sound(second.value()), written);
        // A file of the current version comes out as the page wrote it
        if (!name.starts_with("old_")) {
            EXPECT_EQ(written, text);
        }
    }
}

TEST(File_format, bcol_files_read_as_the_page_reads_them)
{
    const Json file = read_json(get_golden_directory() / "files" / "collections.json");
    ASSERT_FALSE(file.at("collections").empty());
    for (const Json& entry : file.at("collections")) {
        const std::string name = entry.at("file").get<std::string>();
        SCOPED_TRACE(name);
        expect_page_holds(entry, read_collection_fixture(name), name);
    }
}

TEST(File_format, bcol_round_trip)
{
    for (const std::string name : {"collection_current.bcol", "collection_old.bcol", "collection_retired_active_tab.bcol"}) {
        SCOPED_TRACE(name);
        const Collection  first   = read_collection_fixture(name);
        const std::string written = serialize_collection_file(first);
        std::string error;
        const std::optional<Collection> second = parse_collection_file(written, error);
        ASSERT_TRUE(second.has_value()) << error;
        expect_equal(first, second.value());
        EXPECT_EQ(serialize_collection_file(second.value()), written);
    }
    EXPECT_EQ(serialize_collection_file(read_collection_fixture("collection_current.bcol")), read_fixture("collection_current.bcol"));
}

TEST(File_format, bcol_keeps_records_of_retired_synths)
{
    const Collection collection = read_collection_fixture("collection_old.bcol");
    ASSERT_EQ(collection.retired.size(), 1);
    EXPECT_EQ(collection.retired.front().name, "Stackr");
    const Json written = Json::parse(serialize_collection_file(collection));
    const Json read    = Json::parse(read_fixture("collection_old.bcol"));
    EXPECT_EQ(written.at("Stackr"), read.at("Stackr"));
}

TEST(File_format, bcol_active_tab)
{
    const auto active_tab = [](const std::string& text) -> std::string {
        std::string error;
        const std::optional<Collection> collection = parse_collection_file(text, error);
        EXPECT_TRUE(collection.has_value()) << error;
        return collection.has_value() ? collection->active_tab : std::string{};
    };
    EXPECT_EQ(active_tab(R"({"active_tab_name":"Birdr","active_tab_index":0})"), "Birdr");
    EXPECT_EQ(active_tab(R"({"active_tab_name":"Tappr"})"), "Jinglr");
    EXPECT_EQ(active_tab(R"({"active_tab_name":"Holor"})"), "Bfxr");
    EXPECT_EQ(active_tab(R"({"active_tab_index":9})"), "Mixr"); // Stackr
    EXPECT_EQ(active_tab(R"({"active_tab_index":-1})"), "");
    EXPECT_EQ(active_tab(R"({"active_tab_index":1000})"), "");
    EXPECT_EQ(active_tab(R"({"active_tab_name":"Chattr"})"), "");
}

TEST(File_format, bad_bfxr_texts_are_errors)
{
    const std::vector<std::string> texts{
        "",
        "   ",
        "{",
        "null",
        "7",
        "[]",
        "{}",
        "not json",
        R"({"synth_type":"Birdr","file_name":"a","params":{"pitch":NaN}})",
        R"({"file_name":"a","params":{}})",
        R"({"synth_type":7,"file_name":"a","params":{}})",
        R"({"synth_type":"Stackr","file_name":"a","params":{}})",
        R"({"synth_type":"","file_name":"a","params":{}})",
        R"({"synth_type":"Birdr","params":{}})",
        R"({"synth_type":"Birdr","file_name":null,"params":{}})",
        R"({"synth_type":"Birdr","file_name":"a"})",
        R"({"synth_type":"Birdr","file_name":"a","params":[]})",
        R"({"synth_type":"Birdr","file_name":"a","params":"{}"})",
        std::string(100000, '['),
        R"({"synth_type":"Birdr","file_name":"a","params":{"pitch":)" + std::string(1000, '[') + std::string(1000, ']') + "}}"
    };
    for (const std::string& text : texts) {
        SCOPED_TRACE(text.substr(0, 100));
        std::string error;
        EXPECT_FALSE(parse_sound(text, error).has_value());
        EXPECT_FALSE(error.empty());
    }
}

TEST(File_format, an_object_with_too_many_keys_is_an_error)
{
    const auto members = [](const std::size_t count, const std::string& value) -> std::string {
        std::string result;
        for (std::size_t i = 0; i < count; ++i) {
            result += (result.empty() ? "\"k" : ",\"k") + std::to_string(i) + "\":" + value;
        }
        return result;
    };
    const auto sound = [&members](const std::size_t count) -> std::string {
        return R"({"synth_type":"Birdr","file_name":"a","params":{)" + members(count, "1") + "}}";
    };
    const std::string birdr = R"("Birdr":{"files":[],"locked_params":{)";
    std::string       error;
    EXPECT_TRUE(parse_sound(sound(js::max_object_keys), error).has_value()) << error;

    const std::size_t too_many = js::max_object_keys + 1;
    EXPECT_FALSE(parse_sound(sound(too_many), error).has_value());
    EXPECT_NE(error.find("1024 keys"), std::string::npos) << error;
    for (const std::string& text : {"{" + birdr + members(too_many, "true") + "}}}", "{" + birdr + "}}," + members(too_many, "1") + "}"}) {
        error.clear();
        EXPECT_FALSE(parse_collection_file(text, error).has_value());
        EXPECT_NE(error.find("1024 keys"), std::string::npos) << error;
    }
}

TEST(File_format, a_number_beyond_double_reads_as_the_default)
{
    const Params       defaults = make_synth("Birdr")->default_params();
    const std::string& name     = get_definitions().get_synth("Birdr").parameters.back().name;
    for (const std::string_view number : {"1e999", "-1e999"}) {
        const std::string params = "{\"" + name + "\":" + std::string{number} + "}";
        std::string error;
        const std::optional<Sound> sound = parse_sound(R"({"synth_type":"Birdr","file_name":"a","params":)" + params + "}", error);
        ASSERT_TRUE(sound.has_value()) << error;
        EXPECT_TRUE(sound->params == defaults);
    }
}

// "Mix this sound" of the page cuts a name at 60 units, also inside a pair
TEST(File_format, a_mix_with_half_a_surrogate_pair_keeps_its_sources)
{
    const Json data{
        {"synth_type", "Mixr"},
        {"file_name", "a"},
        {"params", {{"sources", R"([{"synth":"Birdr","name":"abc\ud83d","params":{}},{"synth":"Clonkr","name":"b","params":{}}])"}}}
    };
    std::string error;
    const std::optional<Sound> sound = parse_sound(data.dump(), error);
    ASSERT_TRUE(sound.has_value()) << error;
    const std::unique_ptr<Synth> synth = make_synth("Mixr");
    synth->set_params(sound->params);
    const std::vector<std::optional<Mix_source>> sources = synth->get_mix_synth()->get_sources();
    ASSERT_EQ(sources.size(), 2u);
    ASSERT_TRUE(sources[0].has_value());
    ASSERT_TRUE(sources[1].has_value());
    EXPECT_EQ(sources[0]->name, "abc\xef\xbf\xbd");
    EXPECT_EQ(sources[1]->synth, "Clonkr");
}

TEST(File_format, a_falsy_synth_record_is_skipped)
{
    for (const std::string_view record : {"null", "false", "0", R"("")"}) {
        SCOPED_TRACE(record);
        std::string error;
        const std::optional<Collection> collection = parse_collection_file(R"({"Birdr":)" + std::string{record} + R"(,"Clonkr":{"files":[]}})", error);
        ASSERT_TRUE(collection.has_value()) << error;
        ASSERT_EQ(collection->synths.size(), 1u);
        EXPECT_EQ(collection->synths[0].synth_type, "Clonkr");
    }
}

TEST(File_format, a_selection_that_names_no_file_selects_nothing)
{
    const std::string file = R"(["a","{}","{}"])";
    for (const std::string_view selection : {"", R"(,"selected_file_index":"0")", R"(,"selected_file_index":1)", R"(,"selected_file_index":-2)", R"(,"selected_file_index":0.5)"}) {
        SCOPED_TRACE(selection);
        std::string                     error;
        const std::optional<Collection> collection = parse_collection_file(R"({"Birdr":{"files":[)" + file + "]" + std::string{selection} + "}}", error);
        ASSERT_TRUE(collection.has_value()) << error;
        ASSERT_EQ(collection->synths.size(), 1u);
        EXPECT_EQ(collection->synths[0].files.size(), 1u);
        EXPECT_EQ(collection->synths[0].selected_file_index, -1);
    }
}

TEST(File_format, bad_bcol_texts_are_errors)
{
    const auto record = [](const std::string& members) -> std::string {
        return R"({"Birdr":{)" + members + "}}";
    };
    const std::string good_file = R"(["a","{}","{}"])";
    const std::vector<std::string> texts{
        "",
        "{",
        "null",
        "[]",
        "{}",
        R"({"synth_type":"Birdr","file_name":"a","params":{}})", // a .bfxr
        R"({"Birdr":7})",
        R"({"Birdr":[]})",
        record(""),
        record(R"("files":{},"selected_file_index":-1)"),
        record(R"("files":[7],"selected_file_index":0)"),
        record(R"("files":[["a","{}"]],"selected_file_index":0)"),
        record(R"("files":[[7,"{}","{}"]],"selected_file_index":0)"),
        record(R"("files":[["a",{},"{}"]],"selected_file_index":0)"),
        record(R"("files":[["a","{","{}"]],"selected_file_index":0)"),
        record(R"("files":[["a","{}","[]"]],"selected_file_index":0)"),
        record(R"("files":[["a",")" + std::string(1000, '[') + R"(","{}"]],"selected_file_index":0)"),
        record(R"("files":[],"selected_file_index":-1,"create_new_sound":1)"),
        record(R"("files":[],"selected_file_index":-1,"play_on_change":"yes")"),
        record(R"("files":[],"selected_file_index":-1,"locked_params":[])"),
        record(R"("files":[],"selected_file_index":-1,"locked_params":{"pitch":1})"),
        std::string(100000, '{')
    };
    for (const std::string& text : texts) {
        SCOPED_TRACE(text.substr(0, 100));
        std::string error;
        EXPECT_FALSE(parse_collection_file(text, error).has_value());
        EXPECT_FALSE(error.empty());
        error.clear();
        EXPECT_FALSE(parse_collection(text, error).has_value());
        EXPECT_FALSE(error.empty());
    }
}

// Whatever a file holds for a parameter, what leaves the reader is valid
TEST(File_format, hostile_parameter_values_are_sanitized)
{
    const std::vector<std::string> values{
        "null", "true", "[]", "{}", "[1,2]", R"("x")", R"("[{")", "-1e300", "1e300", "-1e999", "1e999", "2.5",
        R"({"start":1e300,"end":"x","curve":7})", R"({"curve":"none"})"
    };
    for (const std::string_view synth_name : get_synth_names()) {
        SCOPED_TRACE(synth_name);
        const Synth_definition& definition = get_definitions().get_synth(synth_name);
        for (const std::string& value : values) {
            std::string members;
            for (const Parameter_definition& info : definition.parameters) {
                members += (members.empty() ? "\"" : ",\"") + info.name + "\":" + value;
            }
            const std::string text =
                R"({"synth_type":")" + definition.name + R"(","file_name":"a","params":{)" + members + "}}";
            std::string error;
            const std::optional<Sound> sound = parse_sound(text, error);
            ASSERT_TRUE(sound.has_value()) << error;
            expect_in_range(definition.name, sound->params);
        }
    }
}

TEST(File_format, the_javascript_reads_what_is_written)
{
    if (!has_clone()) {
        GTEST_SKIP() << "ERHE_BFXR2_CLONE is not set";
    }
    const std::filesystem::path directory = make_temporary_directory();

    // One collection carries a sound of every synth, so one process reads the parameters of all
    Collection every_synth;
    every_synth.active_tab = "Birdr";
    const std::string odd_name = "Say \"a\\b\"\t\xc3\xa9";
    for (const std::string_view synth_name : get_synth_names()) {
        std::string error;
        const std::optional<Sound> sound = parse_sound(read_fixture(std::string{synth_name} + ".bfxr"), error);
        ASSERT_TRUE(sound.has_value()) << error;
        Synth_collection synth;
        synth.synth_type          = sound->synth_type;
        synth.selected_file_index = 1;
        synth.create_new_sound    = false;
        synth.files.push_back(Sound_file{.name = odd_name, .current = sound->params, .saved = make_synth(synth_name)->default_params()});
        synth.files.push_back(Sound_file{.name = sound->name, .current = sound->params, .saved = sound->params});
        synth.locked_params.set(get_definitions().get_synth(synth_name).parameters.back().name, true);
        every_synth.synths.push_back(std::move(synth));
    }
    const Json every_page = load_in_javascript(directory / "every.bcol", serialize_collection_file(every_synth));
    expect_page_holds(every_page, every_synth, "every.bcol");

    const Json golden = read_json(get_golden_directory() / "files" / "collections.json");
    for (const Json& entry : golden.at("collections")) {
        const std::string name = entry.at("file").get<std::string>();
        SCOPED_TRACE(name);
        const Collection collection = read_collection_fixture(name);
        const Json       page       = load_in_javascript(directory / name, serialize_collection_file(collection));
        expect_page_holds(page, collection, name);
        for (const Retired_record& record : collection.retired) {
            const Json& keys = page.at("saved_keys");
            EXPECT_NE(std::find(keys.begin(), keys.end(), record.name), keys.end());
        }
    }

    // Numbers, a text and transitions as .bfxr
    for (const std::string synth_name : {"Bfxr", "Jinglr", "Transfxr"}) {
        SCOPED_TRACE(synth_name);
        std::string error;
        const std::optional<Sound> sound = parse_sound(read_fixture(synth_name + ".bfxr"), error);
        ASSERT_TRUE(sound.has_value()) << error;
        const Json page = load_in_javascript(directory / (synth_name + ".bfxr"), serialize_sound(sound.value()));
        ASSERT_EQ(page.at("synth"), synth_name);
        EXPECT_EQ(page.at("active_tab"), synth_name);
        EXPECT_EQ(page.at("sound_name"), sound->name);
        Params held;
        decode_params(get_definitions().get_synth(synth_name), page.at("after"), held);
        const std::optional<std::string> difference = compare_params(sound->params, held, 0.0);
        EXPECT_FALSE(difference.has_value()) << difference.value_or("");
    }
    std::filesystem::remove_all(directory);
}

} // namespace erhe::bfxr::test
