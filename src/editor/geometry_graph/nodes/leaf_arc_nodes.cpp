#include "geometry_graph/nodes/leaf_arc_nodes.hpp"

#include "level/kit_leaf_arc.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>

#include <cmath>
#include <memory>
#include <utility>

namespace editor {

namespace {

constexpr Block_input c_frame{.name = "frame", .key = nullptr, .type = Block_input_type::frame, .tooltip = "Where the part stands; the points and lengths below are in it"};
constexpr Block_input c_arc  {.name = "arc",   .key = nullptr, .type = Block_input_type::arc,   .tooltip = "The midrib, of a Leaf Arc node"};
constexpr const char* c_weights[] = {"of_branch", "along"}; // Kit_branch_w1
constexpr Block_choice c_weight{
    .key     = "weight",
    .label   = "Wind weight",
    .tooltip = "How far the points follow the wind branch the part is on:\n"
               "of_branch - as the branch says\n"
               "along - 0 at the base to 1 at the tip, by the length along the arc: the part is the branch",
    .names   = c_weights
};

enum Arc_row : std::size_t { arc_base = 0, arc_azimuth, arc_length, arc_elevation, arc_end_elevation, arc_power, arc_roll, arc_twist, arc_lowest, arc_steps, arc_at };
constexpr Block_input c_arc_inputs[] = {
    {.name = "base",          .key = "base",          .type = Block_input_type::vector, .tooltip = "Where the midrib begins"},
    {.name = "azimuth",       .key = "azimuth",       .type = Block_input_type::number, .tooltip = "Its direction around the y axis, from +X toward -Z, in radians"},
    {.name = "length",        .key = "length",        .type = Block_input_type::number, .tooltip = "Along the midrib, in meters", .value = glm::vec3{1.0f}},
    {.name = "elevation",     .key = "elevation",     .type = Block_input_type::number, .tooltip = "How steep it rises at the base, in radians over the horizontal", .value = glm::vec3{1.0f}},
    {.name = "end elevation", .key = "end_elevation", .type = Block_input_type::number, .tooltip = "And at the tip; below 0 it hangs"},
    {.name = "power",         .key = "power",         .type = Block_input_type::number, .tooltip = "Above 1 the base stays straight and the end bends", .value = glm::vec3{1.0f}},
    {.name = "roll",          .key = "roll",          .type = Block_input_type::number, .tooltip = "Turn of the leaf about its midrib, in radians"},
    {.name = "twist",         .key = "twist",         .type = Block_input_type::number, .tooltip = "How much further it is turned by the tip"},
    {.name = "lowest",        .key = "lowest",        .type = Block_input_type::number, .tooltip = "With 'over_lowest': the height the tip stays over"},
    {.name = "steps",         .key = "steps",         .type = Block_input_type::count,  .tooltip = "Of the sum that gives a point of the midrib", .value = glm::vec3{12.0f}},
    {.name = "at",            .key = "at",            .type = Block_input_type::number, .tooltip = "The share of the length that place, frame, weight and reach are of: a point there, the leaf's axes, the share of a wind branch and the distance from the root", .value = glm::vec3{1.0f}}
};
constexpr const char*  c_arc_falls[]   = {"free", "over_lowest"};
constexpr Block_choice c_arc_choices[] = {
    {.key = "fall", .label = "Fall", .tooltip = "free - it goes down as its elevation says\nover_lowest - it goes down less where the tip would come under the lowest height", .names = c_arc_falls}
};
constexpr Block_output c_arc_outputs[] = {
    {.name = "arc",    .key = Geometry_pin_key::leaf_arc},
    {.name = "root",   .key = Geometry_pin_key::vec3_value},
    {.name = "tip",    .key = Geometry_pin_key::vec3_value},
    {.name = "place",  .key = Geometry_pin_key::vec3_value},
    {.name = "frame",  .key = Geometry_pin_key::mat4_value},
    {.name = "weight", .key = Geometry_pin_key::float_value},
    {.name = "reach",  .key = Geometry_pin_key::float_value}
};

enum Ribbon_row : std::size_t { ribbon_frame = 0, ribbon_arc, ribbon_stations, ribbon_scale, ribbon_detail, ribbon_least_stations };
constexpr Block_input c_ribbon_inputs[] = {
    c_frame,
    c_arc,
    {.name = "stations",       .key = nullptr,          .type = Block_input_type::points, .tooltip =
        "Two points for each ring, from the base to the tip:\n"
        "its share of the arc, from 0 to below 1, half its width, how far its edges are over the midrib\n"
        "how far its keel is under the midrib, the slot from it on (-1: that of the part), 0"},
    {.name = "scale",          .key = "scale",          .type = Block_input_type::number, .tooltip = "The meters of a 1 in the stations", .value = glm::vec3{1.0f}},
    {.name = "detail",         .key = "detail",         .type = Block_input_type::number, .tooltip = "The factor of a Detail node: rings are added between the stations, or some are left out", .value = glm::vec3{1.0f}},
    {.name = "least stations", .key = "least_stations", .type = Block_input_type::count,  .tooltip = "The fewest rings a low detail leaves", .value = glm::vec3{3.0f}}
};
constexpr const char*  c_ribbon_sections[] = {"keeled", "ridged"};             // Kit_ribbon_section
constexpr const char*  c_ribbon_skins[]    = {"leaf", "creased", "round"};     // Kit_ribbon_skin
constexpr const char*  c_ribbon_feet[]     = {"tapered", "blunt", "on_ground"}; // Kit_ribbon_foot
constexpr Block_choice c_ribbon_choices[]  = {
    {.key = "section", .label = "Section", .tooltip = "keeled - two edges and a keel under them\nridged - the midrib between the edges too", .names = c_ribbon_sections},
    {.key = "skin",    .label = "Skin",    .tooltip = "leaf - its two edges are sharp, with one image from the base to the tip\ncreased - the midrib and the keel are sharp too\nround - nothing is sharp and the texture goes around: a stalk", .names = c_ribbon_skins},
    {.key = "foot",    .label = "Foot",    .tooltip = "Where the ribbon closes at its base:\ntapered - close behind the first station\nblunt - half its size behind it\non_ground - at the height 0 under the base", .names = c_ribbon_feet},
    c_weight
};

enum Frond_row : std::size_t { frond_frame = 0, frond_arc, frond_leaflets, frond_rachis_width, frond_leaflet_width, frond_rise, frond_sag, frond_flutter };
constexpr Block_input c_frond_inputs[] = {
    c_frame,
    c_arc,
    {.name = "leaflets",      .key = nullptr,         .type = Block_input_type::points, .tooltip = "A point for each pair: its share of the arc, the length of a leaflet, and the angle it points toward the tip, in radians"},
    {.name = "rachis width",  .key = "rachis_width",  .type = Block_input_type::number, .tooltip = "Half the width of the midrib at its base", .value = glm::vec3{0.01f}},
    {.name = "leaflet width", .key = "leaflet_width", .type = Block_input_type::number, .tooltip = "Half the width of a leaflet at its root", .value = glm::vec3{0.02f}},
    {.name = "rise",          .key = "rise",          .type = Block_input_type::number, .tooltip = "How far the leaflets stand up from the plane of the frond, in radians"},
    {.name = "sag",           .key = "sag",           .type = Block_input_type::number, .tooltip = "How far their tips hang, a share of their length"},
    {.name = "flutter",       .key = "flutter",       .type = Block_input_type::number, .tooltip = "The leaf coordinate at the tip of a leaflet, 0 to 1", .value = glm::vec3{1.0f}}
};
constexpr Block_choice c_frond_choices[] = {c_weight};

enum Pointed_row : std::size_t { pointed_frame = 0, pointed_base, pointed_azimuth, pointed_length, pointed_width, pointed_lift, pointed_droop };
constexpr Block_input c_pointed_inputs[] = {
    c_frame,
    {.name = "base",    .key = "base",    .type = Block_input_type::vector, .tooltip = "Where the leaf is held"},
    c_arc_inputs[arc_azimuth],
    {.name = "length",  .key = "length",  .type = Block_input_type::number, .tooltip = "Along the level", .value = glm::vec3{0.3f}},
    {.name = "width",   .key = "width",   .type = Block_input_type::number, .tooltip = "At its middle", .value = glm::vec3{0.07f}},
    {.name = "lift",    .key = "lift",    .type = Block_input_type::number, .tooltip = "How far the middle is over the base, a share of the length", .value = glm::vec3{0.1f}},
    {.name = "droop",   .key = "droop",   .type = Block_input_type::number, .tooltip = "How far the tip is under the middle, a share of the length", .value = glm::vec3{0.4f}}
};

} // anonymous namespace

Leaf_arc_node::Leaf_arc_node()
    : Block_part_node{"Leaf Arc", Block_table{.inputs = c_arc_inputs, .choices = c_arc_choices, .slot = Block_slot::none, .outputs = c_arc_outputs}}
{
}

auto Leaf_arc_node::make() const -> Made
{
    const std::shared_ptr<Kit_leaf_arc> arc = std::make_shared<Kit_leaf_arc>(Kit_leaf_arc{
        .base        = get_vector(arc_base),
        .out         = get_kit_around_y(get_number(arc_azimuth)),
        .length      = get_number(arc_length),
        .elevation_0 = get_number(arc_elevation),
        .elevation_1 = get_number(arc_end_elevation),
        .power       = get_number(arc_power),
        .roll        = get_number(arc_roll),
        .twist       = get_number(arc_twist),
        .steps       = get_count(arc_steps)
    });
    if (std::string refusal = check_kit_leaf_arc(*arc); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    const float at = get_number(arc_at);
    if (!(at >= 0.0f) || !(at <= 1.0f)) {
        return Made{.refusal = fmt::format("The place on the arc is at {}; it takes 0 to 1", at)};
    }
    if (get_choice<int>(0) == 1) {
        arc->fit(get_number(arc_lowest));
    }
    const Kit_leaf_arc_frame frame  = arc->get_frame(at);
    const glm::vec3          root   = arc->get_frame(0.0f).center;
    const float              weight = ((at == 0.0f) || (at == 1.0f)) ? at : arc->get_arc_length().get_share(at);
    return Made{.values = {
        Geometry_payload{.value = std::shared_ptr<const Kit_leaf_arc>{arc}},
        Geometry_payload{.value = root},
        Geometry_payload{.value = arc->get_frame(1.0f).center},
        Geometry_payload{.value = frame.center},
        Geometry_payload{.value = glm::mat4{glm::vec4{frame.along, 0.0f}, glm::vec4{frame.up, 0.0f}, glm::vec4{-frame.side, 0.0f}, glm::vec4{frame.center, 1.0f}}},
        Geometry_payload{.value = weight},
        Geometry_payload{.value = glm::length(frame.center - root)}
    }};
}

Ribbon_node::Ribbon_node()
    : Block_part_node{"Ribbon", Block_table{.inputs = c_ribbon_inputs, .choices = c_ribbon_choices}}
{
}

auto Ribbon_node::make() const -> Made
{
    const std::shared_ptr<const Kit_leaf_arc> arc    = get_input(ribbon_arc).get_leaf_arc();
    const std::shared_ptr<const Point_cloud>  points = get_input(ribbon_stations).get_points();
    if (!arc || !points) {
        return Made{.refusal = !arc ? "The ribbon has no arc" : "The ribbon has no stations"};
    }
    if ((points->positions.size() % 2) != 0) {
        return Made{.refusal = fmt::format("{} points are no stations: each is two points", points->positions.size())};
    }
    std::vector<Kit_ribbon_station> stations;
    for (std::size_t k = 0; k < points->positions.size(); k += 2) {
        const glm::vec3& place = points->positions[k];
        const glm::vec3& more  = points->positions[k + 1];
        const bool       is_slot = (more.y >= -1.0f) && (more.y <= static_cast<float>(c_last_kit_part_slot)) && (more.y == std::round(more.y));
        stations.push_back(Kit_ribbon_station{.at = place.x, .half_width = place.y, .lift = place.z, .depth = more.x, .slot = is_slot ? static_cast<int>(more.y) : -2});
    }
    const Kit_ribbon ribbon{
        .arc            = *arc,
        .stations       = stations,
        .section        = get_choice<Kit_ribbon_section>(0),
        .skin           = get_choice<Kit_ribbon_skin>(1),
        .foot           = get_choice<Kit_ribbon_foot>(2),
        .scale          = get_number(ribbon_scale),
        .detail         = get_number(ribbon_detail),
        .least_stations = get_count(ribbon_least_stations),
        .w1             = get_choice<Kit_branch_w1>(3)
    };
    std::string refusal = check_kit_ribbon(ribbon);
    return Made{.block = std::make_shared<const Kit_ribbon_part>(ribbon, std::move(stations)), .refusal = std::move(refusal)};
}

Frond_node::Frond_node()
    : Block_part_node{"Frond", Block_table{.inputs = c_frond_inputs, .choices = c_frond_choices}}
{
}

auto Frond_node::make() const -> Made
{
    const std::shared_ptr<const Kit_leaf_arc> arc    = get_input(frond_arc).get_leaf_arc();
    const std::shared_ptr<const Point_cloud>  points = get_input(frond_leaflets).get_points();
    if (!arc || !points) {
        return Made{.refusal = !arc ? "The frond has no arc" : "The frond has no leaflets"};
    }
    std::vector<Kit_leaflet_pair> leaflets;
    for (const glm::vec3& point : points->positions) {
        leaflets.push_back(Kit_leaflet_pair{.at = point.x, .length = point.y, .sweep = point.z});
    }
    const Kit_frond frond{
        .arc           = *arc,
        .leaflets      = leaflets,
        .rachis_width  = get_number(frond_rachis_width),
        .leaflet_width = get_number(frond_leaflet_width),
        .rise          = get_number(frond_rise),
        .sag           = get_number(frond_sag),
        .tip_x         = get_number(frond_flutter),
        .w1            = get_choice<Kit_branch_w1>(0)
    };
    std::string refusal = check_kit_frond(frond);
    return Made{.block = std::make_shared<const Kit_frond_part>(frond, std::move(leaflets)), .refusal = std::move(refusal)};
}

Pointed_leaf_node::Pointed_leaf_node()
    : Block_part_node{"Pointed Leaf", Block_table{.inputs = c_pointed_inputs}}
{
}

auto Pointed_leaf_node::make() const -> Made
{
    const Kit_pointed_leaf leaf{
        .base   = get_vector(pointed_base),
        .out    = get_kit_around_y(get_number(pointed_azimuth)),
        .length = get_number(pointed_length),
        .width  = get_number(pointed_width),
        .lift   = get_number(pointed_lift),
        .droop  = get_number(pointed_droop)
    };
    return Made{.block = std::make_shared<const Kit_pointed_leaf_part>(leaf), .refusal = check_kit_pointed_leaf(leaf)};
}

} // namespace editor
