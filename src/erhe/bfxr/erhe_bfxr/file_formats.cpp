#include "erhe_bfxr/file_formats.hpp"

#include "erhe_bfxr/decoder.hpp"
#include "erhe_bfxr/definitions.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"
#include "erhe_bfxr/synth_registry.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <utility>

// js/SaveLoad.js, Tab.serialize_params()
namespace erhe::bfxr {

namespace {

using Json = nlohmann::ordered_json;

constexpr std::string_view c_active_tab_name  = "active_tab_name";
constexpr std::string_view c_active_tab_index = "active_tab_index";

[[nodiscard]] auto find_member(const Json& object, const std::string_view key) -> const Json*
{
    const auto i = object.find(key);
    return (i != object.end()) ? &*i : nullptr;
}

[[nodiscard]] auto find_string(const Json& object, const std::string_view key, std::string& out_error) -> const std::string*
{
    const Json* const member = find_member(object, key);
    if ((member == nullptr) || !member->is_string()) {
        out_error = fmt::format("\"{}\" is {}", key, (member == nullptr) ? "missing" : "not a text");
        return nullptr;
    }
    return &member->get_ref<const std::string&>();
}

// The parameters a synth holds after it was given those of a file
[[nodiscard]] auto read_params(Synth& synth, const Json& json, std::string& out_error) -> std::optional<Params>
{
    const Params            params    = params_from_json(json);
    const IMix_synth* const mix_synth = synth.get_mix_synth();
    if (mix_synth != nullptr) {
        const std::string left_out = mix_synth->find_left_out_source(params);
        if (!left_out.empty()) {
            out_error = make_left_out_message(left_out);
            return {};
        }
    }
    synth.set_params(synth.default_params());
    synth.sanitize_params(params);
    return synth.get_params();
}

// A sound state: the JSON text of the parameters
[[nodiscard]] auto read_state(Synth& synth, const Json& json, Params& out_params, std::string& out_error) -> bool
{
    if (!json.is_string()) {
        out_error = "a sound state is not a text";
        return false;
    }
    const std::optional<Json> params = js::parse(json.get_ref<const std::string&>(), out_error);
    if (!params.has_value()) {
        return false;
    }
    if (!params->is_object()) {
        out_error = "a sound state is not an object";
        return false;
    }
    std::optional<Params> read = read_params(synth, params.value(), out_error);
    if (!read.has_value()) {
        return false;
    }
    out_params = std::move(read.value());
    return true;
}

// An absent flag is off: Open Data of the page leaves it undefined
[[nodiscard]] auto read_flag(const Json& record, const std::string_view key, bool& out_value, std::string& out_error) -> bool
{
    const Json* const member = find_member(record, key);
    if ((member != nullptr) && !member->is_boolean()) {
        out_error = fmt::format("\"{}\" is not true or false", key);
        return false;
    }
    out_value = (member != nullptr) && member->get<bool>();
    return true;
}

[[nodiscard]] auto read_synth_record(const Json& record, Synth_collection& out, std::string& out_error) -> bool
{
    if (!record.is_object()) {
        out_error = "not an object";
        return false;
    }
    const Json* const files = find_member(record, "files");
    if ((files == nullptr) || !files->is_array()) {
        out_error = "\"files\" is missing or not an array";
        return false;
    }
    const std::unique_ptr<Synth> synth = make_synth(out.synth_type);
    out.files.reserve(files->size());
    for (const Json& entry : *files) {
        const std::string where = fmt::format("file {}: ", out.files.size());
        if (!entry.is_array() || (entry.size() < 3) || !entry[0].is_string()) {
            out_error = where + "not [name, current state, saved state]";
            return false;
        }
        Sound_file file;
        file.name = entry[0].get<std::string>();
        if (!read_state(*synth, entry[1], file.current, out_error) || !read_state(*synth, entry[2], file.saved, out_error)) {
            out_error = where + out_error;
            return false;
        }
        out.files.push_back(std::move(file));
    }

    // As on the page, an index that names no file selects nothing
    const Json* const selected = find_member(record, "selected_file_index");
    const double      index    = ((selected != nullptr) && selected->is_number()) ? selected->get<double>() : -1.0;
    out.selected_file_index = js::is_element(out.files.size(), index) ? static_cast<int>(index) : -1;

    if (!read_flag(record, "create_new_sound", out.create_new_sound, out_error) || !read_flag(record, "play_on_change", out.play_on_change, out_error)) {
        return false;
    }

    const Json* const locks = find_member(record, "locked_params");
    if (locks != nullptr) {
        if (!locks->is_object()) {
            out_error = "\"locked_params\" is not an object";
            return false;
        }
        for (const auto& [name, locked] : locks->items()) {
            if (!locked.is_boolean()) {
                out_error = fmt::format("the lock of \"{}\" is not true or false", name);
                return false;
            }
            out.locked_params.set(name, locked.get<bool>());
        }
    }
    return true;
}

// SaveLoad.restore_active_tab(), which names no tab for anything it does not know
[[nodiscard]] auto read_active_tab(const Json& data) -> std::string
{
    std::string previous;
    const Json* const name = find_member(data, c_active_tab_name);
    if ((name != nullptr) && name->is_string()) {
        previous = name->get<std::string>();
    }
    if (previous.empty()) {
        const Json* const                index       = find_member(data, c_active_tab_index);
        const std::vector<std::string>&  legacy_tabs = get_definitions().get_legacy_tabs();
        if ((index != nullptr) && index->is_number()) {
            const double i = index->get<double>();
            if ((i == js::floor(i)) && (i >= 0.0) && (i < static_cast<double>(legacy_tabs.size()))) {
                previous = legacy_tabs[static_cast<std::size_t>(i)];
            }
        }
    }
    if (previous == "Stackr") {
        previous = "Mixr";
    } else if ((previous == "Notifr") || (previous == "Tappr")) {
        previous = "Jinglr";
    } else if (previous == "Holor") {
        previous = "Bfxr";
    }
    return (get_definitions().find_synth(previous) != nullptr) ? previous : std::string{};
}

[[nodiscard]] auto parse_object(const std::string_view text, std::string& out_error) -> std::optional<Json>
{
    std::optional<Json> json = js::parse(text, out_error);
    if (json.has_value() && !json->is_object()) {
        out_error = "Not a JSON object";
        return {};
    }
    return json;
}

[[nodiscard]] auto synth_record_to_json(const Synth_collection& synth) -> Json
{
    Json files = Json::array();
    for (const Sound_file& file : synth.files) {
        files.push_back(Json::array({file.name, js::stringify(file.current), js::stringify(file.saved)}));
    }
    Json locks = Json::object();
    for (const Locked_params::Entry& entry : synth.locked_params) {
        locks[entry.name] = entry.value;
    }
    Json record = Json::object();
    record["files"]               = std::move(files);
    record["selected_file_index"] = synth.selected_file_index;
    record["create_new_sound"]    = synth.create_new_sound;
    record["play_on_change"]      = synth.play_on_change;
    record["locked_params"]       = std::move(locks);
    return record;
}

// JSON.stringify(x, null, 2) from the text of JSON.stringify(x)
[[nodiscard]] auto indent_json(const std::string& compact) -> std::string
{
    std::string out;
    std::size_t depth     = 0;
    bool        in_string = false;
    const auto new_line = [&out, &depth]() {
        out += '\n';
        out.append(2 * depth, ' ');
    };
    for (std::size_t i = 0; i < compact.size(); ++i) {
        const char c = compact[i];
        if (in_string) {
            out += c;
            if (c == '\\') {
                out += compact[++i];
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        switch (c) {
            case '{':
            case '[': {
                out += c;
                const char next = compact[i + 1];
                if ((next == '}') || (next == ']')) {
                    out += next;
                    ++i;
                } else {
                    ++depth;
                    new_line();
                }
                break;
            }
            case '}':
            case ']': {
                --depth;
                new_line();
                out += c;
                break;
            }
            case ',': {
                out += c;
                new_line();
                break;
            }
            case ':': {
                out += ": ";
                break;
            }
            default: {
                out += c;
                in_string = (c == '"');
                break;
            }
        }
    }
    return out;
}

} // anonymous namespace

auto Collection::find_synth(const std::string_view synth_type) const -> const Synth_collection*
{
    const auto i = std::ranges::find(synths, synth_type, &Synth_collection::synth_type);
    return (i != synths.end()) ? &*i : nullptr;
}

auto parse_sound(const std::string_view text, std::string& out_error) -> std::optional<Sound>
{
    const std::optional<Json> data = parse_object(text, out_error);
    if (!data.has_value()) {
        return {};
    }
    const std::string* const synth_type = find_string(data.value(), "synth_type", out_error);
    if (synth_type == nullptr) {
        return {};
    }
    const std::string* const file_name = find_string(data.value(), "file_name", out_error);
    if (file_name == nullptr) {
        return {};
    }
    const Json* const params = find_member(data.value(), "params");
    if ((params == nullptr) || !params->is_object()) {
        out_error = "\"params\" is missing or not an object";
        return {};
    }
    const std::unique_ptr<Synth> synth = make_synth(*synth_type);
    if (!synth) {
        out_error = is_left_out(*synth_type) ? make_left_out_message(*synth_type) : ("Unknown synth: " + *synth_type);
        return {};
    }
    std::optional<Params> read = read_params(*synth, *params, out_error);
    if (!read.has_value()) {
        return {};
    }
    return Sound{.synth_type = *synth_type, .name = *file_name, .params = std::move(read.value())};
}

auto serialize_sound(const Sound& sound) -> std::string
{
    const Synth_definition* const definition = get_definitions().find_synth(sound.synth_type);
    Json data = Json::object();
    data["synth_type"] = sound.synth_type;
    data["version"]    = (definition != nullptr) ? definition->version : std::string{};
    data["file_name"]  = sound.name;
    data["params"]     = params_to_json(sound.params);
    return indent_json(js::stringify(data));
}

auto parse_collection_file(const std::string_view text, std::string& out_error) -> std::optional<Collection>
{
    const std::optional<Json> data = parse_object(text, out_error);
    if (!data.has_value()) {
        return {};
    }
    Collection collection;
    bool       has_content = false;
    for (const auto& [key, value] : data->items()) {
        collection.key_order.push_back(key);
        if ((key == c_active_tab_name) || (key == c_active_tab_index)) {
            has_content = true;
        } else if (get_definitions().find_synth(key) == nullptr) {
            collection.retired.push_back(Retired_record{.name = key, .json = js::stringify(value)});
            has_content = has_content || (value.is_object() && value.contains("files"));
        } else if (js::is_truthy(value)) { // the page skips a record of null, false, 0 or ""
            Synth_collection synth;
            synth.synth_type = key;
            if (!read_synth_record(value, synth, out_error)) {
                out_error = key + ": " + out_error;
                return {};
            }
            collection.synths.push_back(std::move(synth));
            has_content = true;
        }
    }
    if (!has_content) {
        out_error = "Not a .bcol: it holds no synth";
        return {};
    }
    collection.active_tab = read_active_tab(data.value());
    return collection;
}

auto serialize_collection_file(const Collection& collection) -> std::string
{
    // SaveLoad.serialize_collection(): what was loaded keeps its place, what is new follows in tab order
    Json data = Json::object();
    for (const std::string& key : collection.key_order) {
        data[key] = nullptr;
    }
    for (const Retired_record& record : collection.retired) {
        std::string               error;
        const std::optional<Json> json = js::parse(record.json, error);
        if (json.has_value()) {
            data[record.name] = json.value();
        }
    }
    int active_tab_index = -1;
    int tab_index        = 0;
    for (const std::string_view name : get_synth_names()) {
        const Synth_collection* const synth = collection.find_synth(name);
        if (synth != nullptr) {
            data[synth->synth_type] = synth_record_to_json(*synth);
        }
        if (collection.active_tab == name) {
            active_tab_index = tab_index;
            data[std::string{c_active_tab_name}] = collection.active_tab;
        }
        ++tab_index;
    }
    if (active_tab_index < 0) {
        data.erase(std::string{c_active_tab_name});
    }
    data[std::string{c_active_tab_index}] = active_tab_index;
    return js::stringify(data);
}

auto parse_collection(const std::string_view text, std::string& out_error) -> std::optional<std::vector<Sound>>
{
    std::optional<Collection> collection = parse_collection_file(text, out_error);
    if (!collection.has_value()) {
        return {};
    }
    std::vector<Sound> sounds;
    for (Synth_collection& synth : collection->synths) {
        for (Sound_file& file : synth.files) {
            sounds.push_back(Sound{.synth_type = synth.synth_type, .name = std::move(file.name), .params = std::move(file.current)});
        }
    }
    return sounds;
}

} // namespace erhe::bfxr
