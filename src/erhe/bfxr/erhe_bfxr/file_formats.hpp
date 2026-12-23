#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The whole content of a .bcol file, for an editor (doc/erhe/bfxr.md "Files"). decoder.hpp is all a player needs.
namespace erhe::bfxr {

// An entry of "files" of a synth
class Sound_file
{
public:
    std::string name;
    Params      current;
    Params      saved;
};

// What a collection holds for one synth
class Synth_collection
{
public:
    std::string             synth_type;
    std::vector<Sound_file> files;
    int                     selected_file_index{-1}; // -1 or an index into files
    bool                    create_new_sound   {true};
    bool                    play_on_change     {true};
    Locked_params           locked_params;           // as the file has them, to go over the locks the synth has
};

// A record of a synth that no longer exists, written back as it was
class Retired_record
{
public:
    std::string name;
    std::string json;
};

class Collection
{
public:
    std::vector<Synth_collection> synths;
    std::string                   active_tab; // a synth name, or empty when the file names none that exists
    std::vector<Retired_record>   retired;
    std::vector<std::string>      key_order;  // the keys of the file, which keep their places when written

    [[nodiscard]] auto find_synth(std::string_view synth_type) const -> const Synth_collection*;
};

// Parameters are complete, finite and in range, in the form of the current version of the synth
[[nodiscard]] auto parse_collection_file    (std::string_view text, std::string& out_error) -> std::optional<Collection>;
[[nodiscard]] auto serialize_collection_file(const Collection& collection) -> std::string;

} // namespace erhe::bfxr
