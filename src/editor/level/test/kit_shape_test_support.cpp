#include "kit_shape_test_support.hpp"

#include "level/kit_blocks.hpp"
#include "level/kit_geometry.hpp"
#include "app_context.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape_files.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace editor::kit_test {

auto get_library() -> const Kit_shape_library&
{
    // The files stand in for the C++ shapes of their ids, as in the editor.
    static App_context       context;
    static Kit_shape_library library;
    static const bool        is_loaded = []() {
        load_kit_shape_files(context, Kit_shape_home::shipped, ERHE_KIT_SHAPE_DIR, 1, library);
        for (const Kit_failed_shape& failed : library.get_failed_shapes()) {
            ADD_FAILURE() << failed.file << ": " << failed.failure;
        }
        return library.get_failed_shapes().empty();
    }();
    static_cast<void>(is_loaded);
    return library;
}

auto get_shape(const char* id) -> const Kit_shape_definition&
{
    const Kit_shape_definition* shape = get_library().find(id);
    EXPECT_NE(shape, nullptr) << id;
    return *shape;
}

auto defaults(const Kit_shape_definition& shape) -> Kit_parameter_values
{
    return make_default_values(shape, default_module, default_wall_height);
}

auto generate(const Kit_parameter_values& values) -> std::unique_ptr<GEO::Mesh>
{
    std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
    values.get_shape()->generator(values, *mesh);
    return mesh;
}

auto describe(const Kit_mesh_report& report) -> std::string
{
    return fmt::format(
        "{} vertices, {} facets, {} triangles, {} components; problems: {}",
        report.vertex_count, report.facet_count, report.triangle_count, report.component_count,
        report.problems.empty() ? std::string{"none"} : report.problems.front()
    );
}

auto c_str(const Range_end end) -> const char*
{
    return (end == Range_end::max) ? "max" : "min";
}

auto make_range_end(const Kit_shape_definition& shape, const std::size_t index, const Range_end range_end) -> Kit_parameter_values
{
    const bool at_max = (range_end == Range_end::max);
    Kit_parameter_values values    = defaults(shape);
    const Kit_parameter& parameter = shape.parameters[index];
    Kit_parameter_value  value     = values.get_values()[index];
    if (parameter.type == Kit_parameter_type::float_value) {
        value.float_value = at_max ? parameter.float_max : parameter.float_min;
    } else {
        value.int_value = at_max ? parameter.int_max : parameter.int_min;
    }
    values.set_value(index, value);
    return values;
}

auto all_derived(const Kit_shape_definition& shape, const int seed) -> Kit_parameter_values
{
    Kit_parameter_values values = defaults(shape);
    EXPECT_TRUE(values.set_int("seed", seed));
    for (std::size_t i = 0, end = shape.parameters.size(); i < end; ++i) {
        if (shape.parameters[i].derive == Kit_derive::derivable) {
            values.set_value_source(i, Kit_value_source::seed);
        }
    }
    values.resolve_derived(default_module, default_wall_height);
    return values;
}

auto explicit_values(const Kit_shape_definition& shape, const int seed) -> Kit_parameter_values
{
    Kit_parameter_values values = defaults(shape);
    for (std::size_t i = 0, end = shape.parameters.size(); i < end; ++i) {
        values.set_value_source(i, Kit_value_source::explicit_value);
    }
    EXPECT_TRUE(values.set_int("seed", seed));
    return values;
}

auto sweep_seeds(const Kit_shape_definition& shape) -> std::vector<int>
{
    const int count = (shape.randomness == Kit_randomness::seeded) ? c_seed_sweep_count : 1;
    std::vector<int> seeds;
    for (int seed = 0; seed < count; ++seed) {
        seeds.push_back(seed);
    }
    return seeds;
}

auto derive_seeds() -> std::vector<int>
{
    std::vector<int> seeds;
    for (int seed = 0; seed < c_derive_sweep_count; ++seed) {
        seeds.push_back(seed);
    }
    return seeds;
}

auto vertices_on_x(const GEO::Mesh& mesh, const float plane_x) -> std::vector<std::array<float, 3>>
{
    std::vector<std::array<float, 3>> points;
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
        if (p.x == plane_x) {
            points.push_back({p.x, p.y, p.z});
        }
    }
    std::sort(points.begin(), points.end());
    return points;
}

auto range_corner(const Kit_shape_definition& shape, const Range_end range_end) -> Kit_parameter_values
{
    Kit_parameter_values values = defaults(shape);
    for (std::size_t i = 0, end = shape.parameters.size(); i < end; ++i) {
        values.set_value_source(i, Kit_value_source::explicit_value);
        const Kit_parameter& parameter = shape.parameters[i];
        if (parameter.name == "seed") {
            continue;
        }
        Kit_parameter_value value = values.get_values()[i];
        if (parameter.type == Kit_parameter_type::float_value) {
            value.float_value = (range_end == Range_end::max) ? parameter.float_max : parameter.float_min;
        } else {
            value.int_value = (range_end == Range_end::max) ? parameter.int_max : parameter.int_min;
        }
        values.set_value(i, value);
    }
    return values;
}

auto bounds_value_sets(const Kit_shape_definition& shape) -> std::vector<Kit_parameter_values>
{
    std::vector<Kit_parameter_values> sets{defaults(shape), range_corner(shape, Range_end::min), range_corner(shape, Range_end::max)};
    for (const int seed : {1, 3, 17, 4242}) {
        sets.push_back(all_derived(shape, seed));
    }
    return sets;
}

void expect_bounds(const Kit_parameter_values& values, const glm::vec3& expected_min, const glm::vec3& expected_max)
{
    SCOPED_TRACE(fmt::format("{} {}", values.get_shape()->id, values.to_canonical_text()));
    const Kit_mesh_report report = check_kit_shape(values);
    EXPECT_TRUE(report.is_valid()) << describe(report);
    const float tolerance = 1.0e-5f * std::max(1.0f, glm::length(expected_max - expected_min));
    EXPECT_LT(glm::distance(report.bounds_min, expected_min), tolerance)
        << report.bounds_min.x << " " << report.bounds_min.y << " " << report.bounds_min.z;
    EXPECT_LT(glm::distance(report.bounds_max, expected_max), tolerance)
        << report.bounds_max.x << " " << report.bounds_max.y << " " << report.bounds_max.z;
}

auto expect_valid_with_every_slot_within(const Kit_parameter_values& values, const unsigned int triangle_ceiling) -> Kit_mesh_report
{
    SCOPED_TRACE(values.to_canonical_text());
    GEO::Mesh mesh{3, true};
    const Kit_mesh_report report = check_kit_shape(values, mesh);
    EXPECT_TRUE(report.is_valid()) << describe(report);
    EXPECT_LE(report.triangle_count, triangle_ceiling);
    std::vector<uint32_t> facet_slots;
    read_kit_facet_slots(mesh, facet_slots);
    std::sort(facet_slots.begin(), facet_slots.end());
    const std::size_t used = static_cast<std::size_t>(std::unique(facet_slots.begin(), facet_slots.end()) - facet_slots.begin());
    EXPECT_EQ(used, values.get_shape()->material_slots.size());
    return report;
}

void expect_valid_with_every_slot(const Kit_parameter_values& values)
{
    static_cast<void>(expect_valid_with_every_slot_within(values, get_library().find_kit(values.get_shape()->kit)->triangle_ceiling));
}

auto circle_extent(const int n, const float radius) -> std::array<float, 4>
{
    std::array<float, 4> extent{
        std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()
    };
    for (int i = 0; i < n; ++i) {
        const glm::vec2 point = radius * get_kit_circle_point(i, n);
        extent[0] = std::min(extent[0], point.x);
        extent[1] = std::max(extent[1], point.x);
        extent[2] = std::min(extent[2], point.y);
        extent[3] = std::max(extent[3], point.y);
    }
    return extent;
}

auto make_mesh_pin(const std::string& name, const GEO::Mesh& mesh) -> Mesh_pin
{
    Mesh_pin pin;
    pin.name     = name;
    pin.vertices = mesh.vertices.nb();
    pin.facets   = mesh.facets.nb();
    glm::dvec3 sum{0.0};
    glm::vec3  low { std::numeric_limits<float>::max()};
    glm::vec3  high{-std::numeric_limits<float>::max()};
    const auto point = [&mesh](const GEO::index_t v) -> glm::vec3 {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
        return glm::vec3{p.x, p.y, p.z};
    };
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        const glm::vec3 p = point(v);
        sum  += glm::dvec3{p};
        low   = glm::min(low, p);
        high  = glm::max(high, p);
    }
    const glm::dvec3 mean = (pin.vertices > 0) ? (sum / static_cast<double>(pin.vertices)) : glm::dvec3{0.0};
    std::vector<uint32_t> facet_slots;
    read_kit_facet_slots(mesh, facet_slots);
    std::vector<uint32_t> slot_counts;
    double area = 0.0;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(f);
        pin.corners += corner_count;
        const glm::dvec3 origin{point(mesh.facets.vertex(f, 0))};
        for (GEO::index_t c = 1; (c + 1) < corner_count; ++c) {
            const glm::dvec3 a = glm::dvec3{point(mesh.facets.vertex(f, c))} - origin;
            const glm::dvec3 b = glm::dvec3{point(mesh.facets.vertex(f, c + 1))} - origin;
            area += 0.5 * glm::length(glm::cross(a, b));
        }
        if (facet_slots[f] >= slot_counts.size()) {
            slot_counts.resize(facet_slots[f] + 1, 0);
        }
        ++slot_counts[facet_slots[f]];
    }
    pin.slots = 0xcbf29ce484222325ull;
    for (const uint32_t count : slot_counts) {
        for (int i = 0; i < 4; ++i) {
            pin.slots ^= static_cast<uint64_t>((count >> (8 * i)) & 0xffu);
            pin.slots *= 0x100000001b3ull;
        }
    }
    for (int i = 0; i < 3; ++i) {
        pin.min[i]      = low[i];
        pin.max[i]      = high[i];
        pin.centroid[i] = static_cast<float>(mean[i]);
    }
    pin.area = static_cast<float>(area);
    return pin;
}

auto get_texcoord_enforced_shapes() -> const std::vector<std::string>&
{
    static const std::vector<std::string> enforced{
        "basic.block",
        "basic.floor_slab",
        "architecture.wall",
        "architecture.pillar",
        "architecture.torii",
        "nature.cliff",
        "nature.shore",
        "nature.water",
        "nature.basalt_columns",
        "nature.dune",
        "nature.ground_patch",
        "nature.boulder_cluster",
        "nature.stepping_stone",
        "architecture.stepped_platform",
        "architecture.timber_bay",
        "architecture.spiral_stairs",
        "architecture.buttress",
        "architecture.bridge_deck",
        "nature.log",
        "nature.shell",
        "architecture.stone_lantern",
        "nature.blocky_tree",
        "prop.crate",
        "traversal.ladder",
        "harbour.pier",
        "harbour.quay_wall",
        "prop.table",
        "prop.market_stall",
        "prop.signpost",
        "ruin.broken_pillar",
        "harbour.cargo",
        "harbour.crane",
        "industrial.truss",
        "industrial.container",
        "industrial.vent",
        "traversal.rope_bridge",
        "ruin.cracked_floor",
        "machine.rack",
        "machine.spring",
        "machine.piston",
        "machine.crankshaft",
        "machine.cylinder",
        "basic.cylinder",
        "prop.barrel",
        "nature.palm_clump",
        "ruin.rubble",
        "prop.pot",
        "prop.well",
        "machine.nut",
        "machine.connecting_rod",
        "machine.follower",
        "machine.camshaft",
        "machine.washer",
        "machine.pillow_block",
        "basic.wedge",
        "basic.stairs",
        "architecture.column",
        "architecture.entablature",
        "architecture.tower",
        "architecture.arch",
        "ruin.broken_wall",
        "harbour.mooring",
        "light.lamp_post",
        "industrial.pipe",
        "prop.cart",
        "ruin.broken_arch",
        "light.lantern",
        "light.fire",
        "harbour.buoy",
        "architecture.tunnel",
        "harbour.lighthouse",
        "industrial.tank",
        "industrial.antenna",
        "light.garland",
        "harbour.boat",
        "machine.gear",
        "machine.bolt",
        "machine.bearing",
        "machine.cam",
        "machine.bevel_gear",
        "machine.worm",
        "machine.pulley",
        "architecture.opening_wall",
        "architecture.window_row",
        "prop.bracket",
        "prop.cog_wheel",
        "architecture.gutter",
        "prop.crate_open",
        "architecture.window_wall",
        "architecture.pediment",
        "architecture.railing",
        "architecture.stairs",
        "nature.rock",
        "nature.hill",
        "nature.land_mass",
        "nature.tree",
        "nature.bush",
        "nature.palm",
        "nature.leaf_plant",
        "nature.succulent",
        "nature.grass_tuft",
        "nature.bamboo",
        "architecture.door_wall",
        "architecture.battlement",
        "architecture.roof",
        "nature.rock_arch",
        "nature.palm_shrub",
        "traversal.trestle",
        "traversal.scaffold",
    };
    return enforced;
}

auto get_texcoord_excluded_shapes() -> const std::vector<Texcoord_exclusion>&
{
    static const std::vector<Texcoord_exclusion> excluded{
        {"nature.rock_spire",       "R4F: under smooth shading a few corners of its rough faces have no stable tangent (K6), 2 at seed 3"},
    };
    return excluded;
}

auto get_all_rows() -> const std::vector<Kit_shape_rows>&
{
    static const std::vector<Kit_shape_rows> all = [] {
        std::vector<Kit_shape_rows> batches{
        get_starter_rows(),
        get_graph_rows(),
        get_build_13_16_rows(),
        get_build_17_20_rows(),
        get_build_21_24_rows(),
        get_extra_01_08_rows(),
        get_extra_09_16_rows(),
        get_extra_17_24_rows(),
        get_extra_25_32_rows(),
        get_extra_33_36_rows(),
        get_machine_01_08_rows(),
        get_machine_09_18_rows()
        };
        return batches;
    }();
    return all;
}

auto get_vertex_point(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::vec3
{
    const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
    return glm::vec3{p.x, p.y, p.z};
}

auto position_fingerprint(const GEO::Mesh& mesh) -> std::array<double, 7>
{
    std::array<double, 7> sums{static_cast<double>(mesh.vertices.nb()), static_cast<double>(mesh.facets.nb()), 0.0, 0.0, 0.0, 0.0, 0.0};
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        const glm::vec3 p = get_vertex_point(mesh, v);
        sums[2] += p.x;
        sums[3] += p.y;
        sums[4] += p.z;
        sums[5] += glm::length(p);
        sums[6] += static_cast<double>(v) * (static_cast<double>(p.x) + (2.0 * p.y) + (3.0 * p.z));
    }
    return sums;
}

void expect_fingerprint(const Kit_parameter_values& values, const std::array<double, 7>& expected)
{
    const std::array<double, 7> actual = position_fingerprint(*generate(values));
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_NEAR(actual[i], expected[i], 1.0e-3 + (1.0e-6 * std::abs(expected[i])))
            << values.to_canonical_text() << " component " << i << " is " << std::hexfloat << actual[i];
    }
}

auto variant_values(const char* shape_id, const char* enum_name, const char* variant, const int seed) -> Kit_parameter_values
{
    Kit_parameter_values values = explicit_values(get_shape(shape_id), seed);
    EXPECT_TRUE(values.set_enum(enum_name, variant)) << shape_id << " " << enum_name << " " << variant;
    return values;
}

auto read_vertex_wind(const GEO::Mesh& mesh) -> std::vector<Vertex_wind>
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    std::vector<Vertex_wind> out;
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        EXPECT_TRUE(attributes.vertex_wind_branch_origin.has(v) && attributes.vertex_wind_branch_axis.has(v) && attributes.vertex_wind_leaf.has(v)) << "vertex " << v;
        const GEO::vec4f origin = attributes.vertex_wind_branch_origin.try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        const GEO::vec4f axis   = attributes.vertex_wind_branch_axis  .try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        const GEO::vec4f leaf   = attributes.vertex_wind_leaf         .try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        out.push_back(Vertex_wind{
            .root  = glm::vec3{origin.x, origin.y, origin.z},
            .w1    = origin.w,
            .axis  = glm::vec3{axis.x, axis.y, axis.z},
            .phase  = axis.w,
            .flex   = leaf.z,
            .leaf_x = leaf.x
        });
    }
    return out;
}

auto read_vertex_slots(const GEO::Mesh& mesh) -> std::vector<uint32_t>
{
    std::vector<uint32_t> facet_slots;
    read_kit_facet_slots(mesh, facet_slots);
    std::vector<uint32_t> vertex_slots(mesh.vertices.nb(), 0u);
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(f); ++c) {
            vertex_slots[mesh.facets.vertex(f, c)] = facet_slots[f];
        }
    }
    return vertex_slots;
}

auto group_branches(const std::vector<Vertex_wind>& wind) -> std::vector<std::vector<uint32_t>>
{
    std::vector<std::vector<uint32_t>> groups;
    for (uint32_t v = 0; v < wind.size(); ++v) {
        if (glm::length(wind[v].axis) == 0.0f) {
            continue;
        }
        bool found = false;
        for (std::vector<uint32_t>& group : groups) {
            if ((wind[group.front()].root == wind[v].root) && (wind[group.front()].axis == wind[v].axis)) {
                group.push_back(v);
                found = true;
                break;
            }
        }
        if (!found) {
            groups.push_back({v});
        }
    }
    return groups;
}

auto expect_arc_branch(const GEO::Mesh& mesh, const std::vector<Vertex_wind>& wind, const std::vector<uint32_t>& group, const Arc_branch_expectation& expectation) -> std::size_t
{
    const Vertex_wind& branch = wind[group.front()];
    const float        length = glm::length(branch.axis);
    EXPECT_GT(length, 0.0f);
    EXPECT_GE(branch.root.y, 0.0f);
    EXPECT_GE(branch.phase, 0.0f);
    EXPECT_LT(branch.phase, 1.0f);
    for (const uint32_t v : group) {
        EXPECT_GE(wind[v].w1, 0.0f) << "vertex " << v;
        EXPECT_LE(wind[v].w1, 1.0f) << "vertex " << v;
        EXPECT_EQ(wind[v].phase, branch.phase) << "vertex " << v;
        EXPECT_FLOAT_EQ(wind[v].flex, expectation.flexibility) << "vertex " << v;
    }
    std::size_t root_count = 0;
    while ((root_count < group.size()) && (wind[group[root_count]].w1 == 0.0f)) {
        const uint32_t v = group[root_count];
        EXPECT_EQ(v, group.front() + static_cast<uint32_t>(root_count)) << "the root station is consecutive";
        EXPECT_LE(glm::length(get_vertex_point(mesh, v) - branch.root), expectation.root_reach * length) << "root station vertex " << v;
        ++root_count;
    }
    EXPECT_GE(root_count, 3u) << "the whole root station has w1 = 0";
    std::size_t rising = root_count;
    while (((rising + 1) < group.size()) && (wind[group[rising + 1]].w1 >= wind[group[rising]].w1) && (group[rising + 1] == (group[rising] + 1))) {
        ++rising;
    }
    EXPECT_GT(rising, root_count) << "stations after the root";
    if (rising < group.size()) {
        EXPECT_GE(wind[group[rising]].w1, 0.75f) << "the stations rise toward the tip";
    }
    const glm::vec3 tip = branch.root + branch.axis;
    float tip_distance = std::numeric_limits<float>::max();
    for (const uint32_t v : group) {
        if (wind[v].w1 == 1.0f) {
            tip_distance = std::min(tip_distance, glm::length(get_vertex_point(mesh, v) - tip));
        }
    }
    EXPECT_LE(tip_distance, expectation.tip_reach * length) << "a vertex at w1 = 1 at the tip";
    return rising + 1;
}

void expect_level0_vertices(const std::vector<Vertex_wind>& wind)
{
    uint32_t first_branch_vertex = 0;
    while ((first_branch_vertex < wind.size()) && (glm::length(wind[first_branch_vertex].axis) == 0.0f)) {
        ++first_branch_vertex;
    }
    EXPECT_GT(first_branch_vertex, 0u) << "the level 0 part is built first";
    EXPECT_LT(first_branch_vertex, wind.size()) << "a branch follows";
}

void expect_wind_through_slot_split(const Kit_parameter_values& values)
{
    SCOPED_TRACE(values.to_canonical_text());
    const std::shared_ptr<erhe::geometry::Geometry> whole = make_kit_geometry(values);
    std::vector<std::shared_ptr<erhe::geometry::Geometry>> parts;
    EXPECT_EQ(make_kit_part_geometries(values, parts), "");
    std::size_t whole_branch_vertices = 0;
    for (const Vertex_wind& vertex : read_vertex_wind(whole->get_mesh())) {
        whole_branch_vertices += (glm::length(vertex.axis) > 0.0f) ? 1u : 0u;
    }
    std::size_t branch_vertices = 0;
    for (const std::shared_ptr<erhe::geometry::Geometry>& part : parts) {
        for (const Vertex_wind& vertex : read_vertex_wind(part->get_mesh())) {
            branch_vertices += (glm::length(vertex.axis) > 0.0f) ? 1u : 0u;
            EXPECT_GE(vertex.root.y, 0.0f);
        }
    }
    EXPECT_GT(whole_branch_vertices, 0u);
    // A vertex shared by two slots' facets is in both parts.
    EXPECT_GE(branch_vertices, whole_branch_vertices);
}

namespace {

void expect_leaf_coordinates_of(const Kit_parameter_values& values, const std::span<const std::string_view> wood_slots, const float least_reach, const Kit_leaf_parts parts)
{
    SCOPED_TRACE(values.to_canonical_text());
    const Kit_shape_definition&      shape = *values.get_shape();
    const std::unique_ptr<GEO::Mesh> mesh  = generate(values);
    const std::vector<Vertex_wind>   wind  = read_vertex_wind(*mesh);
    std::vector<uint32_t> facet_slots;
    read_kit_facet_slots(*mesh, facet_slots);
    std::vector<bool> is_wood_slot(shape.material_slots.size(), false);
    for (std::size_t slot = 0; slot < shape.material_slots.size(); ++slot) {
        is_wood_slot[slot] = std::find(wood_slots.begin(), wood_slots.end(), shape.material_slots[slot]) != wood_slots.end();
    }
    // Wood vertices, and the foliage parts as connected components of the foliage facets.
    const GEO::index_t   vertex_count = mesh->vertices.nb();
    std::vector<bool>    on_wood   (vertex_count, false);
    std::vector<bool>    on_foliage(vertex_count, false);
    std::vector<GEO::index_t> parent(vertex_count);
    for (GEO::index_t v = 0; v < vertex_count; ++v) {
        parent[v] = v;
    }
    const auto find = [&parent](GEO::index_t v) -> GEO::index_t {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v = parent[v];
        }
        return v;
    };
    for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
        const bool wood = is_wood_slot[facet_slots[f]];
        const GEO::index_t first = mesh->facets.vertex(f, 0);
        for (GEO::index_t c = 0; c < mesh->facets.nb_vertices(f); ++c) {
            const GEO::index_t v = mesh->facets.vertex(f, c);
            if (wood) {
                on_wood[v] = true;
            } else {
                on_foliage[v] = true;
                parent[find(v)] = find(first);
            }
        }
    }
    float reach = 0.0f;
    std::vector<float> part_least(vertex_count, std::numeric_limits<float>::max());
    for (GEO::index_t v = 0; v < vertex_count; ++v) {
        const float x = wind[v].leaf_x;
        EXPECT_GE(x, 0.0f) << "vertex " << v;
        EXPECT_LE(x, 1.0f) << "vertex " << v;
        if (on_wood[v]) {
            EXPECT_EQ(x, 0.0f) << "wood vertex " << v;
        } else if (on_foliage[v]) {
            reach = std::max(reach, x);
            const GEO::index_t part = find(v);
            part_least[part] = std::min(part_least[part], x);
        }
    }
    EXPECT_GT(reach, least_reach) << "the foliage flutters";
    if (parts == Kit_leaf_parts::each_attached) {
        for (GEO::index_t v = 0; v < vertex_count; ++v) {
            if (on_foliage[v] && (find(v) == v)) {
                EXPECT_EQ(part_least[v], 0.0f) << "the foliage part of vertex " << v << " has its attachment at 0";
            }
        }
    }
}

} // anonymous namespace

void expect_leaf_coordinates(
    const char*                             shape_id,
    const std::string_view                  enum_name,
    const std::span<const std::string_view> wood_slots,
    const float                             least_reach,
    const Kit_leaf_parts                    parts
)
{
    const Kit_shape_definition& shape = get_shape(shape_id);
    for (const int seed : {1, 7}) {
        if (enum_name.empty()) {
            Kit_parameter_values values = explicit_values(shape, seed);
            expect_leaf_coordinates_of(values, wood_slots, least_reach, parts);
            continue;
        }
        const std::optional<std::size_t> index = shape.find_parameter(enum_name);
        ASSERT_TRUE(index.has_value()) << shape_id << " " << enum_name;
        for (const std::string& variant : shape.parameters[index.value()].enum_values) {
            Kit_parameter_values values = explicit_values(shape, seed);
            EXPECT_TRUE(values.set_enum(enum_name, variant)) << shape_id << " " << variant;
            expect_leaf_coordinates_of(values, wood_slots, least_reach, parts);
        }
    }
}

} // namespace editor::kit_test
