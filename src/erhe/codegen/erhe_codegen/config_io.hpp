#pragma once

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_codegen/deserialize_problems.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "migration.hpp"

#include <simdjson.h>

#include <optional>
#include <string>
#include <string_view>

namespace erhe::codegen {

// Empty when there is no such file, and when it is damaged (then reported; out_needs_save as for load_config())
[[nodiscard]] auto read_config_text(std::string_view file_path, bool& out_needs_save) -> std::optional<std::string>;
[[nodiscard]] auto report_damaged_config(std::string_view file_path, std::string_view problem) -> bool; // whether the file can be written anew without a loss
// load_config() tells for each file it read whether a newer version of the program wrote it; save_config() leaves such a file alone.
enum class Config_file_version : unsigned int { known = 0, newer };
void set_config_file_version(std::string_view file_path, Config_file_version version);
[[nodiscard]] auto save_config_text(std::string_view file_path, std::string_view text) -> bool;

// Loads a generated struct from a JSON file, that of erhe::file::get_configuration_path().
// What the file does not have, or not as the field takes it, keeps its default; a damaged
// file is reported and kept as a copy (doc/erhe/codegen.md "Damaged configuration files").
// out_needs_save tells the owner to save the file once: an older schema version wrote a part
// of it, or it was damaged, and the next start would report it again. A file of a newer schema version
// is no damaged one: it is reported as that, and neither copied nor written.
template <typename T>
[[nodiscard]] auto load_config(std::string_view file_path, bool* out_needs_save = nullptr) -> T
{
    bool  unused_needs_save = false;
    bool& needs_save        = (out_needs_save != nullptr) ? *out_needs_save : unused_needs_save;
    needs_save = false;
    set_config_file_version(file_path, Config_file_version::known);
    T config{};
    const std::optional<std::string> contents = read_config_text(file_path, needs_save);
    if (!contents.has_value()) {
        return config;
    }
    const simdjson::padded_string padded{contents.value()};

    // deserialize() needs well formed text: the on-demand parser checks only what it passes
    simdjson::dom::parser  checker;
    simdjson::dom::element root;
    if (const simdjson::error_code error = checker.parse(padded).get(root); error) {
        needs_save = report_damaged_config(file_path, std::string{"it is not valid JSON ("} + simdjson::error_message(error) + "), the defaults are used");
        return config;
    }

    simdjson::ondemand::parser   parser;
    simdjson::ondemand::document doc;
    simdjson::ondemand::object   obj;
    if (parser.iterate(padded).get(doc) || doc.get_object().get(obj)) {
        needs_save = report_damaged_config(file_path, "it is not a JSON object, the defaults are used");
        return config;
    }
    const Deserialize_problems problems;
    clear_deserialized_old_version_flag();
    deserialize(obj, config);
    if (deserialized_newer_version()) {
        set_config_file_version(file_path, Config_file_version::newer);
        return config;
    }
    // A damaged file whose content could not be kept is not replaced, also when it is an old one
    needs_save = problems.is_empty()
        ? deserialized_old_version()
        : report_damaged_config(file_path, "values that cannot be used have their defaults: " + problems.get_text());
    return config;
}

// Saves a generated struct to a JSON file. False when it could not be written, which is
// logged and told as a notice, when the persistence policy is read_only (config_persistence.hpp),
// and when load_config() found the file to be of a newer version.
template <typename T>
[[nodiscard]] auto save_config(const T& config, std::string_view file_path) -> bool
{
    return save_config_text(file_path, serialize(config, 0) + '\n');
}

// load_config() for a file that the program also writes: a file with needs_save is saved here, before the caller changes a value.
template <typename T>
[[nodiscard]] auto load_and_repair_config(std::string_view file_path) -> T
{
    bool needs_save = false;
    T    config     = load_config<T>(file_path, &needs_save);
    if (needs_save) {
        static_cast<void>(save_config(config, file_path)); // reports a failure
    }
    return config;
}

} // namespace erhe::codegen
