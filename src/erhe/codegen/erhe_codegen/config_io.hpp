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

// Empty when there is no such file, and when it is damaged (then reported)
[[nodiscard]] auto read_config_text(std::string_view file_path) -> std::optional<std::string>;
void               report_damaged_config(std::string_view file_path, std::string_view problem);
[[nodiscard]] auto save_config_text(std::string_view file_path, std::string_view text) -> bool;

// Loads a generated struct from a JSON file, that of erhe::file::get_configuration_path().
// What the file does not have, or not as the field takes it, keeps its default; a damaged
// file is reported and kept as a copy (doc/erhe/codegen.md "Damaged configuration files").
// out_upgraded tells that an older schema version wrote a part of the file.
template <typename T>
[[nodiscard]] auto load_config(std::string_view file_path, bool* out_upgraded = nullptr) -> T
{
    if (out_upgraded != nullptr) {
        *out_upgraded = false;
    }
    T config{};
    const std::optional<std::string> contents = read_config_text(file_path);
    if (!contents.has_value()) {
        return config;
    }
    const simdjson::padded_string padded{contents.value()};

    // deserialize() needs well formed text: the on-demand parser checks only what it passes
    simdjson::dom::parser  checker;
    simdjson::dom::element root;
    if (const simdjson::error_code error = checker.parse(padded).get(root); error) {
        report_damaged_config(file_path, std::string{"it is not valid JSON ("} + simdjson::error_message(error) + "), the defaults are used");
        return config;
    }

    simdjson::ondemand::parser   parser;
    simdjson::ondemand::document doc;
    simdjson::ondemand::object   obj;
    if (parser.iterate(padded).get(doc) || doc.get_object().get(obj)) {
        report_damaged_config(file_path, "it is not a JSON object, the defaults are used");
        return config;
    }
    const Deserialize_problems problems;
    clear_deserialized_old_version_flag();
    deserialize(obj, config);
    if (out_upgraded != nullptr) {
        *out_upgraded = deserialized_old_version();
    }
    if (!problems.is_empty()) {
        report_damaged_config(file_path, "values that cannot be used have their defaults: " + problems.get_text());
    }
    return config;
}

// Saves a generated struct to a JSON file. False when it could not be written, which is
// logged and told as a notice, or when the persistence policy is read_only (config_persistence.hpp).
template <typename T>
[[nodiscard]] auto save_config(const T& config, std::string_view file_path) -> bool
{
    return save_config_text(file_path, serialize(config, 0) + '\n');
}

} // namespace erhe::codegen
