#include "erhe_bfxr/file_formats.hpp"
#include "erhe_bfxr/decoder.hpp"

namespace erhe::bfxr {

auto parse_sound(std::string_view, std::string& out_error) -> std::optional<Sound>
{
    out_error = "Reading .bfxr is not implemented";
    return {};
}

auto serialize_sound(const Sound&) -> std::string
{
    return {};
}

auto parse_collection(std::string_view, std::string& out_error) -> std::optional<std::vector<Sound>>
{
    out_error = "Reading .bcol is not implemented";
    return {};
}

} // namespace erhe::bfxr
