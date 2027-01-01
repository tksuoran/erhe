#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <geogram/mesh/mesh.h>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// No value of an input of a part node makes a fault: each ends in a mesh or in a message (doc/editor/geometry_nodes.md
// "Wrong values").
namespace {

using editor::Geometry_graph_node;
using json = nlohmann::json;

class Source
{
public:
    const char*         pin;
    std::string         type;
    json                parameters = json::object();
    std::vector<Source> sources    = {};
};

constexpr std::array<float, 10> c_values{0.0f, -1.0f, 1.0e30f, 1.0e7f, 1.0e5f, 1.0e-4f, 1.0e-5f, 1.0e-30f, -1.0e30f, 3.0e38f};
constexpr std::array<int, 5>    c_counts{0, -1, 1, 2, 2000000000};

class Built
{
public:
    explicit Built(const Source& source)
    {
        Geometry_graph_node& node = add(source);
        const bool is_part = std::ranges::any_of(node.get_output_pins(), [](const erhe::graph::Pin& pin) { return pin.get_key() == editor::Geometry_pin_key::part; });
        if (is_part) {
            m_mesh = &add(Source{.pin = nullptr, .type = "part_to_geometry"});
            connect(node, *m_mesh, "part");
        }
        m_node = &node;
        m_graph.evaluate();
    }
    ~Built() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            m_graph.unregister_node(node.get());
        }
    }
    Built(const Built&)            = delete;
    Built(Built&&)                 = delete;
    void operator=(const Built&)   = delete;
    void operator=(Built&&)        = delete;

    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> { return m_node->get_warnings(); }
    [[nodiscard]] auto has_warning () const -> bool
    {
        return std::ranges::any_of(m_nodes, [](const std::shared_ptr<Geometry_graph_node>& node) { return !node->get_warnings().empty(); });
    }
    [[nodiscard]] auto has_part    () const -> bool { return m_mesh != nullptr; }
    [[nodiscard]] auto has_mesh    () const -> bool { return (m_mesh == nullptr) || (m_mesh->get_output(0).get_geometry() != nullptr); }
    [[nodiscard]] auto is_finite() const -> bool
    {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = (m_mesh != nullptr) ? m_mesh->get_output(0).get_geometry() : nullptr;
        if (!geometry) {
            return true;
        }
        const GEO::Mesh& mesh = geometry->get_mesh();
        for (const GEO::index_t vertex : mesh.vertices) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return false;
            }
        }
        const erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
        for (const GEO::index_t vertex : mesh.vertices) {
            for (const auto* const attribute : {&attributes.vertex_wind_branch_origin, &attributes.vertex_wind_branch_axis, &attributes.vertex_wind_leaf}) {
                if (const std::optional<GEO::vec4f> v = attribute->try_get(vertex); v.has_value() && !(std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->z) && std::isfinite(v->w))) {
                    return false;
                }
            }
        }
        for (const GEO::index_t corner : mesh.facet_corners) {
            const std::optional<GEO::vec2f> t = attributes.corner_texcoord_0.try_get(corner);
            const std::optional<GEO::vec3f> n = attributes.corner_normal.try_get(corner);
            if ((t.has_value() && !(std::isfinite(t->x) && std::isfinite(t->y))) || (n.has_value() && !(std::isfinite(n->x) && std::isfinite(n->y) && std::isfinite(n->z)))) {
                return false;
            }
        }
        return true;
    }

private:
    auto add(const Source& source) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), source.type);
        node->read_parameters(source.parameters);
        m_nodes.push_back(node);
        m_graph.register_node(node.get());
        for (const Source& linked : source.sources) {
            connect(add(linked), *node, linked.pin);
        }
        return *node;
    }
    void connect(Geometry_graph_node& source, Geometry_graph_node& sink, const std::string_view name)
    {
        const auto pin = std::ranges::find_if(sink.get_input_pins(), [name](const erhe::graph::Pin& input) { return input.get_name() == name; });
        ASSERT_NE(pin, sink.get_input_pins().end()) << name;
        ASSERT_NE(m_graph.connect(&source.get_output_pins().at(0), &*pin), nullptr) << name;
    }

    editor::Geometry_graph                            m_graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
    Geometry_graph_node*                              m_node{nullptr};
    Geometry_graph_node*                              m_mesh{nullptr};
};

// Calls visit for the constant with each of its numbers, and with all of them, at each wrong value.
void visit_wrong_values(const json& constant, const std::function<void(const json&)>& visit)
{
    if (constant.is_array() && !constant.empty() && std::ranges::all_of(constant, [](const json& entry) { return entry.is_number_float(); })) {
        for (const float value : c_values) {
            visit(json(std::vector<float>(constant.size(), value)));
            for (std::size_t i = 0; i < constant.size(); ++i) {
                json changed = constant;
                changed[i] = value;
                visit(changed);
            }
        }
    } else if (constant.is_number_float()) {
        for (const float value : c_values) {
            visit(value);
        }
    } else if (constant.is_number_integer()) {
        for (const int value : c_counts) {
            visit(value);
        }
    }
}

// The rows of points of a formula node with a number of the first, the last or every point at each wrong value.
void visit_wrong_rows(const json& rows, const std::function<void(const json&)>& visit)
{
    for (std::size_t row = 0; row < rows.size(); ++row) {
        const std::string        text = rows[row].get<std::string>();
        std::vector<std::string> numbers;
        if ((text.find('=') != std::string::npos) || (text.find(':') != std::string::npos)) {
            continue;
        }
        for (std::size_t begin = 0; begin <= text.size();) {
            const std::size_t end = std::min(text.find(';', begin), text.size());
            numbers.push_back(text.substr(begin, end - begin));
            begin = end + 1;
        }
        for (std::size_t i = 0; i < numbers.size(); ++i) {
            for (const float value : c_values) {
                for (const char* const form : {"select(eq(i, 0) * eq(j, 0), {0}, {1})", "select(eq(i, n - 1), {0}, {1})", "{0} + 0 * ({1})", "{0} * ({1})"}) {
                    if ((rows.size() > 1) && (std::string_view{form}.starts_with("select(eq(i, n"))) {
                        continue; // each row is a point of its own
                    }
                    std::vector<std::string> changed = numbers;
                    changed[i] = fmt::format(fmt::runtime(form), fmt::format("{:.9g}", value), numbers[i]);
                    json changed_rows = rows;
                    changed_rows[row] = fmt::format("{}", fmt::join(changed, "; "));
                    visit(changed_rows);
                }
            }
        }
    }
}

enum class Changed : unsigned int {
    own = 0, // values of the node alone
    linked   // those of what is linked to it too
};

// Calls visit for the source with one value changed.
void visit_changes(const Source& source, const Changed which, const std::function<void(const Source&)>& visit)
{
    const std::shared_ptr<Geometry_graph_node> given = editor::make_geometry_graph_node(editor::test::get_empty_context(), source.type);
    given->read_parameters(source.parameters);
    ASSERT_EQ(given->get_refused_parameters(), "") << source.type;
    json parameters = json::object();
    given->write_parameters(parameters);
    const auto visit_key = [&](const std::string& key, const json& value) {
        if (given->refuse_parameters({{key, value}}).empty()) {
            Source changed = source;
            changed.parameters[key] = value;
            visit(changed);
        }
    };
    for (const auto& [key, constant] : parameters.items()) {
        const std::string name{key};
        if ((name == "rows") && constant.is_array() && !constant.empty() && constant[0].is_string()) {
            if (source.type.starts_with("formula")) {
                visit_wrong_rows(constant, [&](const json& rows) { visit_key(name, rows); });
            }
        } else if (name == "rows") {
            for (std::size_t row = 0; row < constant.size(); ++row) {
                visit_wrong_values(constant[row], [&](const json& value) {
                    json rows = constant;
                    rows[row] = value;
                    visit_key(name, rows);
                });
            }
        } else {
            visit_wrong_values(constant, [&](const json& value) { visit_key(name, value); });
        }
    }
    for (std::size_t i = 0; (which == Changed::linked) && (i < source.sources.size()); ++i) {
        visit_changes(source.sources[i], which, [&](const Source& linked) {
            Source changed = source;
            changed.sources[i] = linked;
            visit(changed);
        });
    }
}

[[nodiscard]] auto points(const char* const pin, const json& rows, const int count = 1, const int around = 1) -> Source
{
    return Source{.pin = pin, .type = "formula_points", .parameters = {{"rows", rows}, {"count", count}, {"around", around}}};
}

[[nodiscard]] auto profile(const char* const pin, const json& rows) -> Source
{
    return Source{.pin = pin, .type = "profile", .parameters = {{"rows", rows}}};
}

[[nodiscard]] auto get_setups() -> std::vector<Source>
{
    const Source frame        {.pin = "frame",         .type = "frame", .parameters = {{"form", 1}, {"origin", {0.25f, 0.5f, -0.75f}}, {"direction", {0.6f, 0.0f, 0.8f}}}};
    const Source leaning      {.pin = "frame",         .type = "frame", .parameters = {{"form", 2}, {"lean_x", 0.125f}, {"lean_z", 0.25f}}};
    const Source sloping      {.pin = "frame",         .type = "frame", .parameters = {{"form", 3}, {"slope", 0.25f}}};
    const Source rising       {.pin = "frame",         .type = "frame", .parameters = {{"form", 4}}};
    const Source along        {.pin = "frame",         .type = "frame", .parameters = {{"form", 5}, {"direction", {0.6f, 0.0f, 0.8f}}}};
    const Source beam         {.pin = "frame",         .type = "frame", .parameters = {{"form", 6}, {"direction", {0.6f, 0.0f, 0.8f}}}};
    const Source texture_frame{.pin = "texture frame", .type = "frame", .parameters = {{"form", 2}, {"lean_x", 0.125f}}};
    const Source box          {.pin = "part",          .type = "box",   .parameters = {{"hi", {0.5f, 2.0f, 0.75f}}}};
    const Source box_in       {.pin = "in",            .type = "box",   .parameters = {{"hi", {0.5f, 2.0f, 0.75f}}}};
    const Source arc          {.pin = "arc",           .type = "leaf_arc"};
    const Source square     = profile("outline", {{1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}});
    const Source outline    = profile("outline", {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 1.0f}});
    const Source stations   = profile("stations", {{1.0f, 0.34f}, {0.82f, 0.72f}, {0.46f, 1.0f}});
    const json   ring       {"cos(2 * pi * j / m); i; -sin(2 * pi * j / m)"};
    const Source blade      = points("stations", {"i / 4; 1; 0", "1; -1; 0"}, 3);
    const Source path       = points("centers", {"0.125 * i * i; 0.5 * i; 0"}, 4);
    const Source outer      = profile("outer", {{2.0f, 2.0f}, {2.0f, -2.0f}, {-2.0f, -2.0f}, {-2.0f, 2.0f}});
    const Source inner      = profile("inner", {{1.7f, 1.7f}, {1.7f, -1.7f}, {-1.7f, -1.7f}, {-1.7f, 1.7f}});
    const json   shaft      {"1; 0; 0", "1; 0; 0", "0.8; 0.1; 0.25", "1; 0; 0", "0.7; 0.4; 0", "1.05; 1; 1", "0.65; 0.5; 0", "1; 1; 2", "0.6; 0.7; 0", "0.95; 2; 0", "0.5; 0.85; 0", "1; 3; 0", "0.8; 0.95; 0", "1; -1; 0"};
    const json   face       {"1; 0; 0", "0; 0; 0", "0.9; 0.5; 0.1", "0; 0; 0", "0.8; 1; 0.1", "1; 0; 0", "0.7; 1.5; 0", "1; 0; 0"};
    const std::vector<Source> face_sources{points("rows", face), points("bulges", {"0.5; 1; 0.75", "-1; 0; 0"}), points("patches", {"0.25 * i; 0; 0"}, 12), points("features", {"eq(i, 2); 0; 0"}, 6)};
    const json   tetrahedron{"0; 2; 1", "0; 1; 3", "1; 2; 3", "2; 0; 3"};
    const json   corners    {"0; 0; 0", "1; 0; 0", "0; 0; 1", "0; 1; 0"};
    std::vector<Source> setups;
    const auto add = [&setups](const char* const type, const json& parameters, std::vector<Source> sources = {}) {
        setups.push_back(Source{.pin = nullptr, .type = type, .parameters = parameters, .sources = std::move(sources)});
    };
    const json nought = json::object();
    for (const Source& placed : {frame, leaning, sloping, rising, along, beam}) {
        add("box", nought, {placed});
    }
    for (const char* const mode : {"fitted", "along"}) {
        add("box", {{"map_mode", mode}, {"longest_ratio", 3.0f}, {"offset", {0.25f, 0.75f}}}, {frame, texture_frame});
    }
    add("prism",       {{"phase", "side"}}, {frame});
    add("lathe",       nought, {frame, profile("profile", {{1.0f, 0.0f}, {0.75f, 1.0f}, {0.5f, 1.5f}})});
    add("lathe",       {{"bottom", "point"}, {"top", "point"}, {"bottom_y", -0.5f}, {"top_y", 2.0f}, {"segments", 4}},
                       {frame, profile("profile", {{1.0f, 0.0f}, {0.75f, 1.0f}}), profile("plan", {{1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}})});
    add("lathe",       {{"bottom", "loop"}, {"top", "loop"}, {"segments", 4}},
                       {profile("profile", {{1.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 0.0f}}), profile("point scales", {{1.0f, 0.0f}, {1.25f, 0.0f}, {1.0f, 0.0f}, {1.25f, 0.0f}})});
    add("extrusion",   nought, {frame, outline});
    add("extrusion",   {{"end", "point"}, {"point", {0.5f, 0.25f}}, {"map", "along"}, {"map_space", "piece"}}, {frame, outline});
    add("extrusion",   {{"pieces", json::array({json::array({0, 1, 2, 3})})}, {"axis", "y"}, {"front", -1.0f}, {"back", 1.0f}}, {profile("outline", {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}})});
    for (const char* const measure : {"longest_ring", "widest_cell", "all_rings"}) {
        for (const char* const measure_along : {"middle", "longest_cell"}) {
            add("loft", {{"ring_points", 5}, {"around", measure}, {"along", measure_along}}, {frame, points("points", ring, 3, 5)});
        }
    }
    add("loft",        {{"ring_points", 5}, {"first_end", "point"}, {"last_end", "point"}, {"first_point", {0.0f, -1.0f, 0.0f}}, {"last_point", {0.0f, 3.0f, 0.0f}}, {"map", "along"}, {"cells", "1"}, {"along", "profile"}},
                       {points("points", ring, 3, 5), profile("profile", {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 2.0f}})});
    add("loft",        {{"ring_points", 4}, {"first_end", "loop"}, {"last_end", "loop"}},
                       {points("points", {"(2 + cos(pi * j / 2)) * cos(pi * i / 3); sin(pi * j / 2); (2 + cos(pi * j / 2)) * sin(pi * i / 3)"}, 6, 4)});
    add("loft",        {{"ring_points", 5}, {"first_end", "point"}, {"last_point", {0.0f, 3.0f, 0.0f}}, {"first_point", {0.0f, -1.0f, 0.0f}}, {"last_end", "point"}},
                       {points("points", ring, 3, 5), points("cell slots", {"1; 0; 0"}, 10), points("point places", {"i / 5; 0; 0"}, 5), points("ring places", {"i; 0; 0"}, 5), points("ring weights", {"i / 2; 0; 0"}, 3)});
    for (const char* const measure_along : {"middle", "longest_cell"}) {
        add("sweep",   {{"side", {0.0f, 0.0f, 0.25f}}, {"up", {0.25f, 0.0f, 0.0f}}, {"along", measure_along}}, {frame, path});
    }
    add("sweep",       {{"along", "profile"}}, {path, points("sides", {"0; 0; 0.25"}, 4), points("ups", {"0.25; 0; 0"}, 4), profile("section", {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}}),
                                                profile("profile", {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 2.0f}, {0.0f, 3.0f}})});
    // Rings of three points, whose sides may be half of the length around.
    const json triangle{{0.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}};
    add("lathe",       nought, {frame, profile("profile", {{1.0f, 0.0f}, {0.75f, 1.0f}}), profile("plan", triangle)});
    add("loft",        {{"ring_points", 3}, {"seam_point", 1}}, {frame, points("points", ring, 3, 3)});
    add("sweep",       {{"side", {0.0f, 0.0f, 0.25f}}, {"up", {0.25f, 0.0f, 0.0f}}}, {frame, path, profile("section", {{-1.0f, -1.0f}, {1.0f, -1.0f}, {0.0f, 1.0f}})});
    const Source cut    {.pin = "region", .type = "region_boolean", .parameters = {{"operation", "difference"}},
                         .sources = {Source{.pin = "a", .type = "region_rectangle", .parameters = {{"corner_radius", 0.125f}}}, Source{.pin = "b", .type = "region_circle", .parameters = {{"radius", 0.25f}, {"chord_error", 0.01f}}}}};
    const Source beside {.pin = "region", .type = "region_transform", .parameters = {{"x", 1.0f}}, .sources = {cut}};
    for (const char* const axis : {"y", "z"}) {
        add("extrude_region", {{"axis", axis}, {"taper", 0.01f}}, {frame, cut});
    }
    add("extrusion",   {{"axis", "x"}}, {frame, cut});
    add("lathe",       {{"segments", 8}}, {frame, beside});
    add("sweep",       {{"up", {0.25f, 0.0f, 0.0f}}, {"along", "longest_cell"}}, {frame, path, cut});
    add("bored_plate", {{"bore", 0.25f}}, {frame, profile("outline", triangle)});
    add("bored_plate", nought, {frame, square});
    add("ring_wall",   nought, {frame, outer, inner, points("openings", {"-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.7"})});
    add("ring_wall",   {{"high_y", 2.0f}}, {outer, inner, points("splayed openings", {"-0.25; 0.5; 2", "-0.125; 0.5; 1.85", "-0.25; 0.5; 1.7", "0.25; 1; 2", "0.125; 1; 1.85", "0.25; 1; 1.7"})});
    for (const char* const map : {"planar", "projected", "unrolled", "first_edge"}) {
        add("faces",   {{"rows", tetrahedron}, {"map", map}}, {frame, points("points", corners), texture_frame});
    }
    add("faces",       {{"rows", tetrahedron}, {"map", "given"}, {"s_period", 8.0f}, {"t_period", 8.0f}}, {points("points", corners), points("texture points", corners)});
    add("weld",        nought, {Source{.pin = "part", .type = "faces", .parameters = {{"rows", tetrahedron}}, .sources = {points("points", corners)}}});
    add("weld",        nought, {box});
    add("rock_piece",  {{"seed", 7}}, {frame, stations});
    add("stone",       {{"seed", 7}, {"tilt", 0.25f}, {"crown", 0.1f}}, {frame, stations});
    add("rock_shaft",  {{"seed", 7}, {"lean", 0.1f}, {"apex_drift", 0.05f}, {"cell_stream", "cells"}, {"ledge_stream", "ledges"}}, {frame, points("rows", shaft)});
    add("rock_face",   {{"columns", 5}, {"length", 2.5f}, {"side_jitter", 0.1f}, {"noise", 0.05f}, {"patch_width", 2}, {"rim", 0.125f}, {"least_z", 0.25f}, {"seed", 7}}, face_sources);
    add("grid_solid",  {{"row_points", 6}, {"end", -0.5f}, {"top_slot", 1}},
                       {frame, Source{.pin = "points", .type = "rock_face", .parameters = {{"columns", 5}, {"length", 2.5f}, {"side_jitter", 0.1f}, {"noise", 0.05f}, {"patch_width", 2}, {"rim", 0.125f}, {"least_z", 0.25f}, {"seed", 7}}, .sources = face_sources}});
    add("grid_solid",  {{"row_points", 3}, {"end", -1.0f}, {"side", "ground"}}, {frame, points("points", {"i; 0.25 * i * j; j"}, 3, 3)});
    add("loft_lengths", {{"ring_points", 5}}, {points("points", ring, 3, 5)});
    add("loft_slope",  {{"ring_points", 5}, {"last_point", {0.0f, 3.0f, 0.0f}}}, {points("points", ring, 3, 5)});
    add("hex_lattice", nought);
    add("limit_rise",  nought, {points("points", {"i; i * i; 0"}, 4)});
    add("trunk",         {{"bend", {0.25f, 0.0f, 0.25f}}}, {frame});
    add("limb",          {{"weight", "along"}}, {frame});
    add("foliage_clump", nought, {frame});
    add("foliage_clump", {{"base", "flat"}});
    add("foliage_tier",  nought, {frame});
    add("stem",          {{"scales", 0.1f}}, {frame, points("stations", {"i / 2; 1; 0.125"}, 3)});
    add("tube",          nought, {frame, profile("taper", {{0.0f, 1.0f}, {0.5f, 1.25f}, {1.0f, 0.0f}})});
    add("tube",          {{"axis", "line"}}, {frame});
    for (const char* const section : {"flat", "folded", "thick"}) {
        for (const int across : {1, 3}) {
            add("leaf",  {{"section", section}, {"across", across}, {"roll", 0.25f}, {"flutters", "across"}}, {frame});
        }
    }
    add("leaf",          {{"flutters", "along"}});
    add("leaf_arc",      {{"fall", "over_lowest"}, {"lowest", 0.1f}});
    for (const char* const section : {"keeled", "ridged"}) {
        for (const char* const foot : {"tapered", "blunt", "on_ground"}) {
            add("ribbon", {{"section", section}, {"foot", foot}}, {frame, arc, blade});
        }
    }
    add("frond",         nought, {frame, arc, points("leaflets", {"0.5; 1; 0"})});
    add("pointed_leaf",  nought, {frame});
    add("leaf_shell",    {{"flutter", 1.0f}, {"image_to", 1.0f}, {"image_from", -1.0f}, {"image_half_width", 1.0f}}, {frame, points("points", {"select(i, cos(i * 1.5), 0); 0; select(i, -sin(i * 1.5), 0)"}, 5)});
    add("leaf_shell",    {{"rim", "open"}, {"folds", "all"}, {"ground", "over_floor"}, {"floor", -0.5f}}, {frame, points("points", {"select(i, cos(i), 0); 0.1 * i; select(i, -sin(i), 0)"}, 3)});
    for (const char* const weights : {"by_place", "one", "ends"}) {
        add("wind_branch", {{"weights", weights}}, {box});
    }
    for (const char* const measure : {"distance", "height"}) {
        add("leaf_coordinate", {{"measure", measure}}, {box});
    }
    add("transform_part", {{"translation", {0.25f, 0.5f, 0.75f}}, {"rotation", {10.0f, 20.0f, 30.0f}}}, {box_in});
    add("transform_part", {{"rotation_mode", 1}, {"rotation_quaternion", {0.0f, 0.6f, 0.0f, 0.8f}}}, {box_in});
    add("transform_part", nought, {Source{.pin = "in", .type = "wind_branch", .parameters = json::object(), .sources = {box}}});
    Source step = frame;
    step.pin = "step";
    add("repeat_part",   {{"count", 3}}, {box_in, step});
    add("switch_part",   nought, {Source{.pin = "option 0", .type = "box"}});
    const Source mesh{.pin = "geometry", .type = "mesh_box"};
    for (const char* const edges : {"by_angle", "hard"}) {
        add("geometry_part", {{"edges", edges}}, {frame, mesh});
    }
    Source mapped = mesh;
    mapped.pin = "in";
    for (const char* const map : {"planar", "projected"}) {
        add("geometry_part", nought, {Source{.pin = "geometry", .type = "kit_map", .parameters = {{"map", map}}, .sources = {frame, mapped}}});
    }
    return setups;
}

} // anonymous namespace

TEST(Wrong_values, every_part_node_is_set_up)
{
    std::set<std::string_view> set_up{"for_each_part"}; // a group: its parts are those of the nodes in it
    const std::vector<Source>   setups = get_setups();
    for (const Source& setup : setups) {
        set_up.insert(setup.type);
        const Built built{setup};
        EXPECT_EQ(built.get_warnings(), std::vector<std::string>{}) << setup.type << setup.parameters;
        EXPECT_TRUE(built.has_mesh()) << setup.type << setup.parameters;
    }
    for (const std::string_view type : editor::get_geometry_graph_node_types()) {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), std::string{type});
        if (node && std::ranges::any_of(node->get_output_pins(), [](const erhe::graph::Pin& pin) { return pin.get_key() == editor::Geometry_pin_key::part; })) {
            EXPECT_TRUE(set_up.contains(type)) << type;
        }
    }
}

// A part is judged by its own scale at its own place, whatever it is joined with and in every order.
TEST(Wrong_values, a_small_part_and_a_far_one_are_one_list)
{
    using Part = std::shared_ptr<const editor::Kit_part_list>;
    editor::Kit_profile triangle;
    triangle.points = {glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{0.5f, 1.0f}};
    const Part      piece = editor::make_kit_part(std::make_shared<const editor::Kit_extrusion_part>(std::make_shared<const editor::Kit_profile>(triangle), editor::Kit_extrusion_shape{}), editor::Kit_frame{}, 0);
    const glm::mat4 tiny  = glm::scale(glm::mat4{1.0f}, glm::vec3{1.0e-3f});
    const glm::mat4 away  = glm::translate(glm::mat4{1.0f}, glm::vec3{1.0e4f, 0.0f, 0.0f});
    const Part      both  = editor::join_kit_parts(editor::transform_kit_parts(piece, tiny), editor::transform_kit_parts(piece, away));
    ASSERT_EQ(both->get_refusal(), nullptr);
    EXPECT_EQ(editor::transform_kit_parts(both, glm::mat4{1.0f})->get_refusal(), nullptr);
    EXPECT_NE(editor::transform_kit_parts(both, away)->get_refusal(), nullptr); // the small one is far now
    EXPECT_NE(editor::transform_kit_parts(editor::transform_kit_parts(piece, tiny), away)->get_refusal(), nullptr);
}

[[nodiscard]] auto describe(const Source& source) -> json
{
    json described{{"type", source.type}, {"parameters", source.parameters}};
    for (const Source& linked : source.sources) {
        described[linked.pin] = describe(linked);
    }
    return described;
}

// The counts of a mesh node have a most as well as a least: a file can state any int.
TEST(Wrong_values, a_mesh_node_makes_at_most_the_parts_of_its_limit)
{
    class Case
    {
    public:
        std::string  type;
        json         parameters;
        GEO::index_t facet_count;
    };
    for (const Case& c : {
        Case{"mesh_torus",  {{"major_steps", 5},     {"minor_steps", 4}},     20},
        Case{"mesh_torus",  {{"major_steps", 65536}, {"minor_steps", 3}},     1024 * 3},
        Case{"mesh_torus",  {{"major_steps", 3},     {"minor_steps", 65536}}, 1024 * 3},
        Case{"mesh_sphere", {{"slices", 2000000000}, {"stacks", 2}},          1024 * 2},
        Case{"mesh_cone",   {{"slices", 65536},      {"stacks", 1}, {"use_bottom", false}}, 1024},
        Case{"mesh_disc",   {{"slices", 65536},      {"stacks", 2}},          1024},
        Case{"mesh_box",    {{"subdivisions", {65536, 0, 0}}},                (4 * 257) + 2}
    }) {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), c.type);
        ASSERT_TRUE(node) << c.type;
        node->read_parameters(c.parameters);
        editor::Geometry_graph graph;
        graph.register_node(node.get());
        graph.evaluate();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = node->get_output(0).get_geometry();
        ASSERT_TRUE(geometry) << c.type;
        EXPECT_EQ(geometry->get_mesh().facets.nb(), c.facet_count) << c.type << " " << c.parameters.dump();
        graph.unregister_node(node.get());
    }
}

class Wrong_values_of : public testing::TestWithParam<std::size_t> {};

TEST_P(Wrong_values_of, a_node_ends_in_a_finite_mesh_or_a_message)
{
    const Source setup = get_setups().at(GetParam());
    const auto run = [&](const Source& changed) {
        const Built built{changed};
        EXPECT_TRUE(built.is_finite()) << describe(changed).dump();
        const bool  is_none = changed.type == "repeat_part"; // a count of 0 is no part
        EXPECT_TRUE(built.has_mesh() || built.has_warning() || is_none) << describe(changed).dump();
    };
    visit_changes(setup, Changed::linked, run);
    if (Built{setup}.has_part()) {
        Source welded = setup;
        welded.pin = "part";
        const Source weld{.pin = "in", .type = "weld", .parameters = json::object(), .sources = {welded}};
        visit_changes(Source{.pin = nullptr, .type = "transform_part", .parameters = json::object(), .sources = {weld}}, Changed::own, run);
        Source placed = setup;
        placed.pin = "in";
        visit_changes(Source{.pin = nullptr, .type = "transform_part", .parameters = json::object(), .sources = {placed}}, Changed::own, run);
    }
}

INSTANTIATE_TEST_SUITE_P(setups, Wrong_values_of, testing::Range(std::size_t{0}, get_setups().size()), [](const testing::TestParamInfo<std::size_t>& info) {
    return fmt::format("{}_{}", info.param, get_setups().at(info.param).type);
});
