#pragma once

#include "erhe_hash/content_hash.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct plutosvg_document;

namespace power_deluxe {

// How the units are drawn that have both images
enum class Unit_images : unsigned int {
    tileset = 0,
    icons
};

enum class Icon_alpha : unsigned int {
    premultiplied = 0, // for the map
    straight           // for ImGui
};

// The shapes of res/power_deluxe/unit_icons/markers.svg; an edge is one side of the hex, in the order of the directions
enum class Marker_icon : unsigned int {
    corners = 0,
    dot,
    edge_north,
    edge_north_east,
    edge_south_east,
    edge_south,
    edge_south_west,
    edge_north_west,
    unit_mark_north_west, // on a unit: it can still move
    unit_mark_north_east, // on a unit: on sentry
    count
};

// Each marker is drawn as a black outline under a white line that its color multiplies
enum class Marker_layer : unsigned int {
    outline = 0,
    line,
    count
};

// Where an icon is drawn: sRGB pixels of 4 bytes
class Icon_target
{
public:
    std::span<uint8_t> pixels; // from the first one of the icon
    std::size_t        bytes_per_row{0};
    glm::ivec2         size         {0, 0};
    float              zoom         {1.0f}; // pixels for each texel of a tile
    Icon_alpha         alpha        {Icon_alpha::premultiplied};
};

// The units and the markers of the hexes as vector images, white on transparent with black lines (doc/power_deluxe.md "Drawing the map")
class Svg_icons
{
public:
    Svg_icons(); // reads res/power_deluxe/unit_icons/<place in the unit tiles>_<name>.svg and markers.svg
    ~Svg_icons() noexcept;

    [[nodiscard]] static auto get_unit_count() -> int; // places in the unit tiles

    [[nodiscard]] auto has_unit         (int unit) const -> bool;
    [[nodiscard]] auto has_markers      () const -> bool;
    [[nodiscard]] auto get_source_hashes() const -> const std::vector<erhe::hash::Content_hash>&; // of the units by place, then of the markers; zero without a file

    // From any thread, but one document from one thread at a time: all markers are one
    void draw_unit  (int unit, const Icon_target& target) const;
    void draw_marker(Marker_icon marker, Marker_layer layer, const Icon_target& target) const;

    [[nodiscard]] static auto get_renderer_version() -> std::string;

private:
    class Document_deleter
    {
    public:
        void operator()(plutosvg_document* document) const noexcept;
    };
    using Document = std::unique_ptr<plutosvg_document, Document_deleter>;

    [[nodiscard]] static auto load(const std::filesystem::path& path, erhe::hash::Content_hash& out_hash) -> Document;

    std::vector<Document>                 m_units; // by the place in the unit tiles; nullptr where there is no icon
    Document                              m_markers;
    std::vector<erhe::hash::Content_hash> m_source_hashes;
};

} // namespace power_deluxe
