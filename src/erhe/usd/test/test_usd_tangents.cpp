// Tangents (doc/erhe/usd.md, "Tangents"): `primvars:tangents` and `primvars:bitangents`, written and read.

#include "test_temporary_directory.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <geogram/mesh/mesh.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using erhe::geometry::Corner_frame;
using erhe::geometry::Geometry;
using erhe::geometry::Normal_style;

[[nodiscard]] auto temporary_path(const std::string& file_name) -> std::filesystem::path
{
    const std::filesystem::path directory = erhe_usd_test::process_temporary_directory() / "erhe_usd_tangent_tests";
    std::error_code             error_code{};
    std::filesystem::create_directories(directory, error_code);
    return directory / file_name;
}

[[nodiscard]] auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream     stream{path, std::ios::binary};
    std::stringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

class Loaded
{
public:
    explicit Loaded(const std::filesystem::path& path)
        : root  {std::make_shared<erhe::scene::Xform>("root")}
        , result{erhe::usd::load_usd(erhe::usd::Usd_load_arguments{.path = path, .root_node = root, .mesh_layer_id = 0})}
    {
        EXPECT_TRUE(result.error.empty()) << result.error;
    }

    void save(const std::filesystem::path& path) const
    {
        const erhe::usd::Usd_save_result saved = erhe::usd::save_usda(
            erhe::usd::Usd_save_arguments{.path = path, .root_node = root, .materials = result.data.materials}
        );
        EXPECT_TRUE(saved.error.empty()) << saved.error;
    }

    [[nodiscard]] auto primitives() const -> const std::vector<erhe::scene::Mesh_primitive>&
    {
        return result.data.meshes.at(0)->get_primitives();
    }

    [[nodiscard]] auto geometry(const std::size_t primitive = 0) const -> Geometry&
    {
        return *primitives().at(primitive).primitive->render_shape->get_geometry_const().get();
    }

    std::shared_ptr<erhe::scene::Node> root;
    erhe::usd::Usd_load_result         result;
};

[[nodiscard]] auto load_text(const std::string& text, const std::string& file_name) -> Loaded
{
    const std::filesystem::path path = temporary_path(file_name);
    std::ofstream{path, std::ios::binary} << text;
    return Loaded{path};
}

// Two quads in the XY plane that share an edge: 6 points, 2 faces, 8 corners.
[[nodiscard]] auto two_quads(const std::string& attributes, const std::string& scheme = "none") -> std::string
{
    return
        "#usda 1.0\n(\n    defaultPrim = \"root\"\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n"
        "def Xform \"root\"\n{\n    def Mesh \"quads\"\n    {\n"
        "        uniform token subdivisionScheme = \"" + scheme + "\"\n"
        "        int[] faceVertexCounts = [4, 4]\n"
        "        int[] faceVertexIndices = [0, 1, 4, 3, 1, 2, 5, 4]\n"
        "        point3f[] points = [(0, 0, 0), (1, 0, 0), (2, 0, 0), (0, 1, 0), (1, 1, 0), (2, 1, 0)]\n"
        "        normal3f[] normals = [(0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1)] (interpolation = \"vertex\")\n"
        + attributes +
        "    }\n}\n";
}

[[nodiscard]] auto primvar(const std::string& type, const std::string& name, const std::string& values, const std::string& interpolation) -> std::string
{
    return "        " + type + " primvars:" + name + " = " + values + " (interpolation = \"" + interpolation + "\")\n";
}

// The tangents of the eight corners as "xy handedness" letters: X, Y for +X, +Y; `-` before a mirrored one; `.` for none.
[[nodiscard]] auto describe_tangents(const Geometry& geometry) -> std::string
{
    std::string text;
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const std::optional<GEO::vec4f> tangent = geometry.get_attributes().corner_tangent.try_get(corner);
        if (!tangent.has_value()) {
            text += ".";
            continue;
        }
        EXPECT_FLOAT_EQ(std::abs(tangent.value().w), 1.0f);
        text += (tangent.value().w < 0.0f) ? "-" : "";
        text += (tangent.value().x == 1.0f) ? "X" : (tangent.value().y == 1.0f) ? "Y" : "?";
    }
    return text;
}

void expect_same_frames(const Geometry& expected, const Geometry& actual)
{
    ASSERT_EQ(expected.get_mesh().facet_corners.nb(), actual.get_mesh().facet_corners.nb());
    for (const GEO::index_t corner : expected.get_mesh().facet_corners) {
        const Corner_frame a = erhe::geometry::resolve_corner_frame(expected, corner, Normal_style::corner_normals);
        const Corner_frame b = erhe::geometry::resolve_corner_frame(actual,   corner, Normal_style::corner_normals);
        EXPECT_NEAR(GEO::length(a.normal  - b.normal),  0.0f, 1e-6f) << "corner " << corner;
        EXPECT_NEAR(GEO::length(a.tangent - b.tangent), 0.0f, 1e-6f) << "corner " << corner;
        EXPECT_EQ(a.handedness, b.handedness) << "corner " << corner;
    }
}

[[nodiscard]] auto make_frame(const GEO::index_t corner) -> Corner_frame
{
    const float angle = 0.7f * static_cast<float>(corner + 1);
    return erhe::geometry::orthonormalize(
        erhe::geometry::Raw_corner_frame{
            .normal  = GEO::vec3f{std::cos(angle), std::sin(angle), 0.3f},
            .tangent = GEO::vec4f{0.2f, std::cos(2.0f * angle), std::sin(3.0f * angle), ((corner % 3) == 0) ? -1.0f : 1.0f}
        }
    );
}

} // anonymous namespace

TEST(Usd_tangents, edited_frames_round_trip)
{
    const Loaded source{std::filesystem::path{ERHE_USD_TEST_DATA_DIR} / "cube.usda"};
    ASSERT_EQ(source.primitives().size(), 2u);
    for (std::size_t primitive = 0; primitive < 2; ++primitive) {
        Geometry& geometry = source.geometry(primitive);
        for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
            erhe::geometry::write_corner_frame(geometry.get_attributes(), corner, make_frame(corner));
        }
    }
    source.save(temporary_path("edited.usda"));
    const Loaded reloaded{temporary_path("edited.usda")};
    ASSERT_EQ(reloaded.primitives().size(), 2u);
    for (std::size_t primitive = 0; primitive < 2; ++primitive) {
        const Geometry& before = source  .geometry(primitive);
        const Geometry& after  = reloaded.geometry(primitive);
        expect_same_frames(before, after);
        for (const GEO::index_t corner : before.get_mesh().facet_corners) {
            // The stored values, bit for bit.
            const GEO::vec3f normal_before  = before.get_attributes().corner_normal .get(corner);
            const GEO::vec3f normal_after   = after .get_attributes().corner_normal .get(corner);
            const GEO::vec4f tangent_before = before.get_attributes().corner_tangent.get(corner);
            const GEO::vec4f tangent_after  = after .get_attributes().corner_tangent.get(corner);
            EXPECT_EQ(std::memcmp(&normal_before,  &normal_after,  sizeof(normal_before)),  0) << "corner " << corner;
            EXPECT_EQ(std::memcmp(&tangent_before, &tangent_after, sizeof(tangent_before)), 0) << "corner " << corner;
            EXPECT_TRUE(after.get_attributes().corner_bitangent.has(corner));
        }
    }
    reloaded.save(temporary_path("edited_2.usda"));
    const Loaded again{temporary_path("edited_2.usda")};
    again.save(temporary_path("edited_3.usda"));
    EXPECT_EQ(read_text(temporary_path("edited_2.usda")), read_text(temporary_path("edited_3.usda")));
}

TEST(Usd_tangents, partial_presence_shows_the_same_frames)
{
    const Loaded source{std::filesystem::path{ERHE_USD_TEST_DATA_DIR} / "cube.usda"};
    // The first primitive stores no tangent at all; of the second, some corners, one facet and one vertex do.
    Geometry&                        geometry   = source.geometry(1);
    const GEO::Mesh&                 mesh       = geometry.get_mesh();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    ASSERT_GE(mesh.facets.nb(), 2u);
    for (const GEO::index_t corner : mesh.facet_corners) {
        attributes.corner_normal.unset(corner);
    }
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); corner += 5) {
        erhe::geometry::write_corner_frame(attributes, corner, make_frame(corner));
    }
    attributes.facet_tangent .set(1, GEO::vec4f{0.6f, 0.0f, 0.8f, -1.0f});
    attributes.vertex_tangent.set(0, GEO::vec4f{0.0f, 0.6f, 0.8f, -1.0f});

    source.save(temporary_path("partial.usda"));
    const Loaded reloaded{temporary_path("partial.usda")};
    ASSERT_EQ(reloaded.primitives().size(), 2u);
    expect_same_frames(source.geometry(0), reloaded.geometry(0));
    expect_same_frames(source.geometry(1), reloaded.geometry(1));
    for (const GEO::index_t corner : reloaded.geometry(0).get_mesh().facet_corners) {
        EXPECT_FALSE(reloaded.geometry(0).get_attributes().corner_tangent.has(corner));
    }
    for (const GEO::index_t corner : reloaded.geometry(1).get_mesh().facet_corners) {
        EXPECT_TRUE(reloaded.geometry(1).get_attributes().corner_tangent.has(corner));
    }
}

// One edited corner in a mesh that shows vertex normals: the other corners keep theirs.
TEST(Usd_tangents, partial_normals_show_the_same_normals)
{
    const Loaded source = load_text(two_quads(""), "partial_normals_source.usda");
    Geometry&    geometry = source.geometry();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        geometry.get_attributes().corner_normal.unset(corner);
    }
    geometry.get_attributes().corner_normal.set(3, GEO::vec3f{0.0f, 0.6f, 0.8f});
    source.save(temporary_path("partial_normals.usda"));
    EXPECT_EQ(read_text(temporary_path("partial_normals.usda")).find("tangents"), std::string::npos);
    expect_same_frames(geometry, Loaded{temporary_path("partial_normals.usda")}.geometry());
}

// A tangent along the normal has no side of its own; the frame shown for it is what is written.
TEST(Usd_tangents, tangent_along_the_normal_keeps_the_shown_frame)
{
    const Loaded source   = load_text(two_quads(""), "degenerate_source.usda");
    Geometry&    geometry = source.geometry();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        geometry.get_attributes().corner_tangent.set(corner, GEO::vec4f{0.0f, 0.0f, ((corner % 2) == 0) ? 1.0f : 0.0f, ((corner % 3) == 0) ? -1.0f : 1.0f});
    }
    source.save(temporary_path("degenerate.usda"));
    expect_same_frames(geometry, Loaded{temporary_path("degenerate.usda")}.geometry());
}

TEST(Usd_tangents, mesh_without_tangents_writes_and_reads_none)
{
    const Loaded source = load_text(two_quads(""), "none_source.usda");
    EXPECT_EQ(describe_tangents(source.geometry()), "........");
    source.save(temporary_path("none.usda"));
    const std::string text = read_text(temporary_path("none.usda"));
    EXPECT_NE(text.find("normals"),  std::string::npos);
    EXPECT_EQ(text.find("tangents"), std::string::npos);
    EXPECT_EQ(describe_tangents(Loaded{temporary_path("none.usda")}.geometry()), "........");
}

TEST(Usd_tangents, every_interpolation_is_read)
{
    const std::string x = "(1, 0, 0)";
    const std::string y = "(0, 1, 0)";
    const std::string all_points  = "[" + x + ", " + y + ", " + x + ", " + y + ", " + x + ", " + x + "]";
    const std::string all_corners = "[" + x + ", " + y + ", " + y + ", " + y + ", " + x + ", " + x + ", " + x + ", " + y + "]";
    const auto read = [](const std::string& type, const std::string& values, const std::string& interpolation) -> std::string {
        return describe_tangents(load_text(two_quads(primvar(type, "tangents", values, interpolation)), "interpolation.usda").geometry());
    };
    EXPECT_EQ(read("float3[]", "[" + y + "]",            "constant"),    "YYYYYYYY");
    EXPECT_EQ(read("float3",   y,                        "constant"),    "YYYYYYYY");
    EXPECT_EQ(read("float3[]", "[" + x + ", " + y + "]", "uniform"),     "XXXXYYYY");
    EXPECT_EQ(read("float3[]", all_points,               "vertex"),      "XYXYYXXX");
    EXPECT_EQ(read("float3[]", all_points,               "varying"),     "XYXYYXXX");
    EXPECT_EQ(read("float3[]", all_corners,              "faceVarying"), "XYYYXXXY");
}

TEST(Usd_tangents, indexed_primvars_are_read)
{
    const auto read = [](const std::string& indices, const std::string& interpolation) -> std::string {
        return describe_tangents(
            load_text(
                two_quads(
                    primvar("float3[]", "tangents", "[(1, 0, 0), (0, 1, 0)]", interpolation) +
                    "        int[] primvars:tangents:indices = " + indices + "\n"
                ),
                "indexed.usda"
            ).geometry()
        );
    };
    EXPECT_EQ(read("[1, 0]",                   "uniform"),     "YYYYXXXX");
    EXPECT_EQ(read("[0, 1, 0, 1, 0, 0]",       "vertex"),      "XYXYYXXX");
    EXPECT_EQ(read("[0, 1, 1, 1, 0, 0, 0, 1]", "faceVarying"), "XYYYXXXY");
    EXPECT_EQ(read("[0, 1, 1, 1, 0, 0, 0, 7]", "faceVarying"), "........"); // out of range
}

TEST(Usd_tangents, vector_types_are_read)
{
    for (const char* type : {"float3[]", "vector3f[]", "normal3f[]", "color3f[]", "half3[]", "vector3h[]", "double3[]", "vector3d[]"}) {
        const Loaded loaded = load_text(two_quads(primvar(type, "tangents", "[(0, 1, 0)]", "constant")), "types.usda");
        EXPECT_EQ(describe_tangents(loaded.geometry()), "YYYYYYYY") << type;
    }
    for (const char* type : {"float4[]", "half4[]", "double4[]", "color4f[]"}) {
        const Loaded loaded = load_text(two_quads(primvar(type, "tangents", "[(1, 0, 0, 1), (0, 1, 0, -1)]", "uniform")), "types.usda");
        EXPECT_EQ(describe_tangents(loaded.geometry()), "XXXX-Y-Y-Y-Y") << type;
    }
    EXPECT_EQ(describe_tangents(load_text(two_quads(primvar("float2[]", "tangents", "[(0, 1)]", "constant")), "types.usda").geometry()), "........");
}

TEST(Usd_tangents, bitangent_gives_the_handedness)
{
    for (const char* name : {"bitangents", "binormals"}) {
        const Loaded loaded = load_text(
            two_quads(
                primvar("float3[]", "tangents", "[(1, 0, 0)]",             "constant") +
                primvar("float3[]", name,       "[(0, 1, 0), (0, -1, 0)]", "uniform")
            ),
            "bitangents.usda"
        );
        EXPECT_EQ(describe_tangents(loaded.geometry()), "XXXX-X-X-X-X") << name;
        const GEO::vec3f bitangent = loaded.geometry().get_attributes().corner_bitangent.get(7);
        EXPECT_FLOAT_EQ(bitangent.y, -1.0f);
    }
}

TEST(Usd_tangents, wrong_sized_array_is_ignored)
{
    const std::string two_x = "[(1, 0, 0), (1, 0, 0)]";
    for (const char* interpolation : {"constant", "vertex", "varying", "faceVarying"}) {
        const Loaded loaded = load_text(two_quads(primvar("float3[]", "tangents", two_x, interpolation)), "wrong_size.usda");
        ASSERT_EQ(loaded.result.data.meshes.size(), 1u);
        EXPECT_EQ(describe_tangents(loaded.geometry()), "........") << interpolation;
        EXPECT_TRUE(loaded.geometry().get_attributes().corner_normal.has(0));
    }
    // Bitangents of the wrong size leave the tangents usable.
    const Loaded loaded = load_text(
        two_quads(primvar("float3[]", "tangents", two_x, "uniform") + primvar("float3[]", "bitangents", "[(0, -1, 0)]", "faceVarying")),
        "wrong_size.usda"
    );
    EXPECT_EQ(describe_tangents(loaded.geometry()), "XXXXXXXX");
}

// Without the check Tydra fails the whole stage for constant and uniform normals, and leaves corners without a direction for the others.
TEST(Usd_normals, wrong_sized_array_is_ignored)
{
    const std::string authored = "normal3f[] normals = [(0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1), (0, 0, 1)] (interpolation = \"vertex\")";
    const std::string text     = two_quads("");
    const std::size_t at       = text.find(authored);
    ASSERT_NE(at, std::string::npos);
    const auto array = [](const std::string& name, const int count, const std::string& interpolation) -> std::string {
        std::string values = "(0, 1, 0)";
        for (int i = 1; i < count; ++i) {
            values += ", (0, 1, 0)";
        }
        return "normal3f[] " + name + " = [" + values + "] (interpolation = \"" + interpolation + "\")";
    };
    // The y of the normal of each corner: 1 of the array, 0 of the surface or the attribute; `.` for none.
    const auto read = [&](const std::string& normals) -> std::string {
        std::string changed = text;
        changed.replace(at, authored.size(), normals);
        const Loaded loaded = load_text(changed, "normals.usda");
        if (loaded.result.data.meshes.size() != 1u) {
            return "no mesh";
        }
        const erhe::geometry::Mesh_attributes& attributes = loaded.geometry().get_attributes();
        std::string result;
        for (GEO::index_t corner = 0; corner < 8; ++corner) {
            result += attributes.corner_normal.has(corner) ? ((attributes.corner_normal.get(corner).y > 0.5f) ? "1" : "0") : ".";
        }
        return result + ((loaded.result.warning.find("is ignored") != std::string::npos) ? " warned" : "");
    };
    const std::vector<std::pair<std::string, int>> needed{{"constant", 1}, {"uniform", 2}, {"vertex", 6}, {"varying", 6}, {"faceVarying", 8}};
    for (const auto& [interpolation, count] : needed) {
        for (const std::string name : {"normals", "primvars:normals"}) {
            EXPECT_EQ(read(array(name, count, interpolation)), "11111111") << name << " " << interpolation;
            for (const int wrong : {3, 9}) {
                EXPECT_EQ(read(array(name, wrong, interpolation)), "00000000 warned") << name << " " << interpolation << " " << wrong;
            }
        }
        // Sampled: one wrong sample is enough. The samples are read at the first one.
        const auto samples = [&array, &interpolation](const std::string& name, const int first, const int second) -> std::string {
            const auto values = [&array](const int count) -> std::string {
                const std::string text = array("n", count, "");
                return text.substr(text.find('[', 12), text.rfind(']') - text.find('[', 12) + 1);
            };
            return "normal3f[] " + name + " (interpolation = \"" + interpolation + "\")\n        normal3f[] " + name + ".timeSamples = { 1: " + values(first) + ", 2: " + values(second) + " }";
        };
        for (const std::string name : {"normals", "primvars:normals"}) {
            EXPECT_EQ(read(samples(name, count, count)), "11111111")        << name << " " << interpolation;
            EXPECT_EQ(read(samples(name, 3,     3    )), "00000000 warned") << name << " " << interpolation;
            EXPECT_EQ(read(samples(name, count, 3    )), "00000000 warned") << name << " " << interpolation;
        }
        // The attribute is read in place of a primvar that is ignored.
        EXPECT_EQ(read(authored + "\n        " + array("primvars:normals", 3, interpolation)), "00000000 warned") << interpolation;
    }
}

TEST(Usd_tangents, zero_tangent_is_no_tangent)
{
    const Loaded loaded = load_text(two_quads(primvar("float3[]", "tangents", "[(0, 0, 0), (0, 1, 0)]", "uniform")), "zero.usda");
    EXPECT_EQ(describe_tangents(loaded.geometry()), "....YYYY");
}

// The importer keeps normals as authored under all of these, and so the tangents and their handedness.
TEST(Usd_tangents, orientation_mirroring_and_up_axis_keep_the_frames)
{
    const std::string frames =
        primvar("float3[]", "tangents",   "[(1, 0, 0), (0, 1, 0)]",  "uniform") +
        primvar("float3[]", "bitangents", "[(0, 1, 0), (1, 0, 0)]", "uniform");
    const std::string mirror =
        "        double3 xformOp:scale = (-1, 1, 1)\n"
        "        uniform token[] xformOpOrder = [\"xformOp:scale\"]\n";
    std::string z_up = two_quads(frames);
    z_up.replace(z_up.find("upAxis = \"Y\""), 12, "upAxis = \"Z\"");
    z_up.replace(z_up.find("metersPerUnit = 1"), 17, "metersPerUnit = 0.01");
    for (const std::string& text : {
        two_quads(frames),
        two_quads(frames + "        uniform token orientation = \"leftHanded\"\n"),
        two_quads(frames + mirror),
        z_up
    }) {
        const Loaded loaded = load_text(text, "oriented.usda");
        EXPECT_EQ(describe_tangents(loaded.geometry()), "XXXX-Y-Y-Y-Y") << text;
        EXPECT_FLOAT_EQ(loaded.geometry().get_attributes().corner_normal.get(0).z, 1.0f);
        loaded.save(temporary_path("oriented_2.usda"));
        EXPECT_EQ(describe_tangents(Loaded{temporary_path("oriented_2.usda")}.geometry()), "XXXX-Y-Y-Y-Y") << text;
    }
}

// The `t` of USD runs up the image, and erhe's bitangent does: a generated frame is the (dP/ds, dP/dt) USD tools write.
TEST(Usd_tangents, handedness_matches_generated_tangents)
{
    const std::string st      = primvar("texCoord2f[]", "st", "[(0, 0), (1, 0), (2, 0), (0, 1), (1, 1), (2, 1)]", "vertex");
    const Loaded      loaded  = load_text(two_quads(st), "generated.usda");
    ASSERT_TRUE(erhe::geometry::compute_mesh_tangents(loaded.geometry().get_mesh(), {.texcoord_usage_index = 0}));
    for (const GEO::index_t corner : loaded.geometry().get_mesh().facet_corners) {
        const GEO::vec4f tangent = loaded.geometry().get_attributes().corner_tangent.get(corner);
        EXPECT_NEAR(tangent.x, 1.0f, 1e-5f);
        EXPECT_FLOAT_EQ(tangent.w, 1.0f);
    }
}

// A subdivision cage is a triangle soup in erhe, and carries its tangents there.
TEST(Usd_tangents, triangle_soup_round_trips)
{
    const Loaded loaded = load_text(
        two_quads(primvar("float4[]", "tangents", "[(1, 0, 0, 1), (0, 1, 0, -1)]", "uniform"), "catmullClark"),
        "soup.usda"
    );
    const std::shared_ptr<erhe::primitive::Triangle_soup>& soup = loaded.primitives().at(0).primitive->render_shape->get_triangle_soup();
    ASSERT_TRUE(soup.operator bool());
    const erhe::dataformat::Vertex_attribute* attribute =
        soup->vertex_format.streams.front().find_attribute(erhe::dataformat::Vertex_attribute_usage::tangent);
    ASSERT_NE(attribute, nullptr);
    loaded.save(temporary_path("soup_2.usda"));
    EXPECT_EQ(describe_tangents(Loaded{temporary_path("soup_2.usda")}.geometry()), "XXXXXX-Y-Y-Y-Y-Y-Y");
}
