#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace editor {

// What a Save Scene did with the scene's terrain container (doc/editor/terrain.md "Storage").
enum class Terrain_store_outcome : unsigned int
{
    nothing_to_store = 0, // no terrain, and none loaded from or stored to the container
    stored,
    refused,              // the container is not this scene's or did not read; left as it is
    failed                // the write failed; the terrains are not stored
};

[[nodiscard]] constexpr auto c_str(const Terrain_store_outcome outcome) -> const char*
{
    switch (outcome) {
        case Terrain_store_outcome::nothing_to_store: return "nothing_to_store";
        case Terrain_store_outcome::stored:           return "stored";
        case Terrain_store_outcome::refused:          return "refused";
        case Terrain_store_outcome::failed:           return "failed";
        default:                                      return "?";
    }
}

class Terrain_store_result
{
public:
    Terrain_store_outcome    outcome{Terrain_store_outcome::nothing_to_store};
    std::string              reason;          // refused, failed
    std::string              container_name;  // the file name, without its directory
    std::size_t              terrain_count       {0};
    std::size_t              written_region_count{0};
    std::size_t              written_surface_count{0}; // surface map items
    std::size_t              written_texcoord_count{0}; // texture displacement items
    std::size_t              written_walkability_count{0}; // walkability layer items
    std::size_t              written_color_count{0}; // color layer items
    std::size_t              removed_item_count  {0};
    // "<terrain>: (i, j) ...": terrains stored without the regions that did not read when the scene opened.
    std::vector<std::string> incomplete_terrains;
    // A save to another path: what the copy lacks since the open did not read it; empty otherwise.
    std::string              not_read_at_open;

    // The terrain data is not stored: the save reports it as a terrain store problem.
    [[nodiscard]] auto is_problem() const -> bool
    {
        return (outcome == Terrain_store_outcome::refused) || (outcome == Terrain_store_outcome::failed);
    }

    // What the user of a finished save has to know of its terrains; empty when they are stored whole.
    [[nodiscard]] auto get_notice() const -> std::string
    {
        return is_problem() ? ("The terrains are not saved: " + reason) : not_read_at_open;
    }
};

} // namespace editor
