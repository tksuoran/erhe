#pragma once

#include <string>
#include <vector>

// Runs scripts/bfxr_reference.py on the clone named by ERHE_BFXR2_CLONE
namespace erhe::bfxr::test {

[[nodiscard]] auto has_clone() -> bool;

// The standard output; throws when the tool fails
auto run_reference_tool(const std::string& arguments) -> std::vector<char>;

class Reference_buffer
{
public:
    std::string        name; // <Synth>/<case id>
    std::vector<float> samples;
};

// Every golden case of the synth in file order, from one node process
[[nodiscard]] auto get_reference_buffers(const std::string& synth_name) -> std::vector<Reference_buffer>;

} // namespace erhe::bfxr::test
