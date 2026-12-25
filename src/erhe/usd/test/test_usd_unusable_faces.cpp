// The faces of a mesh that have no area to show: too few different corners, or a point that is not finite.

#include "test_temporary_directory.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <fmt/format.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

class Face_mesh
{
public:
    Face_mesh(const std::string_view scheme, const std::string_view counts, const std::string_view indices, const std::string_view last_point)
    {
        const std::filesystem::path path = erhe_usd_test::process_temporary_directory() / "faces.usda";
        std::ofstream{path, std::ios::binary} << fmt::format(
            R"(#usda 1.0
(
    defaultPrim = "faces"
)
def Mesh "faces"
{{
    uniform token subdivisionScheme = "{}"
    int[] faceVertexCounts = [{}]
    int[] faceVertexIndices = [{}]
    point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0), {}]
    texCoord2f[] primvars:st = [(0, 0), (1, 0), (1, 1), (0, 1), (0.5, 0.25)] (
        interpolation = "vertex"
    )
}}
)",
            scheme, counts, indices, last_point
        );
        root = std::make_shared<erhe::scene::Xform>("import_root");
        result = erhe::usd::load_usd(erhe::usd::Usd_load_arguments{.path = path, .root_node = root, .mesh_layer_id = 0});
        EXPECT_TRUE(result.error.empty()) << result.error;
        if (!result.data.meshes.empty() && !result.data.meshes.front()->get_primitives().empty()) {
            primitive = result.data.meshes.front()->get_primitives().front().primitive;
        }
    }

    std::shared_ptr<erhe::scene::Node>          root;
    erhe::usd::Usd_load_result                  result;
    std::shared_ptr<erhe::primitive::Primitive> primitive;
};

} // anonymous namespace

TEST(Usd_unusable_faces, a_repeated_corner_is_one_corner)
{
    // A quad with a corner twice, a quad with its first corner again at the end, and a quad of two points.
    const Face_mesh loaded{"none", "4, 4, 4", "0, 1, 1, 2, 0, 2, 3, 0, 0, 1, 0, 1", "(2, 0, 0)"};
    ASSERT_TRUE(loaded.primitive);
    const std::shared_ptr<erhe::geometry::Geometry> geometry = loaded.primitive->render_shape->get_geometry_const();
    ASSERT_TRUE(geometry);
    const GEO::Mesh& mesh = geometry->get_mesh();
    ASSERT_EQ(mesh.facets.nb(), 3u);
    EXPECT_EQ(mesh.facets.nb_vertices(0), 3u);
    EXPECT_EQ(mesh.facets.nb_vertices(1), 3u);
    EXPECT_EQ(mesh.facets.nb_vertices(2), 4u); // no side of it is without length
    EXPECT_EQ(mesh.vertices.nb(), 6u);         // 4 points, and 2 again for the facet that comes back to them
    for (const GEO::index_t corner : mesh.facet_corners) {
        const GEO::index_t           vertex   = mesh.facet_corners.vertex(corner);
        const GEO::vec2f             texcoord = geometry->get_attributes().corner_texcoord_0.get(corner);
        const float*                 point    = mesh.vertices.single_precision_point_ptr(vertex);
        EXPECT_EQ(texcoord.x, point[0]);
        EXPECT_EQ(texcoord.y, 1.0f - point[1]);
    }
}

TEST(Usd_unusable_faces, a_face_without_area_is_left_out)
{
    const Face_mesh loaded{"none", "3, 3", "0, 1, 2, 0, 0, 1", "(2, 0, 0)"};
    ASSERT_TRUE(loaded.primitive);
    const std::shared_ptr<erhe::geometry::Geometry> geometry = loaded.primitive->render_shape->get_geometry_const();
    ASSERT_TRUE(geometry);
    EXPECT_EQ(geometry->get_mesh().facets.nb(), 1u);
}

TEST(Usd_unusable_faces, a_face_with_a_point_that_is_not_finite_is_left_out)
{
    for (const std::string_view point : {"(nan, 0, 0)", "(0, inf, 0)"}) {
        const Face_mesh polygons{"none", "3, 3", "0, 1, 2, 0, 2, 4", point};
        ASSERT_TRUE(polygons.primitive);
        const std::shared_ptr<erhe::geometry::Geometry> geometry = polygons.primitive->render_shape->get_geometry_const();
        ASSERT_TRUE(geometry);
        EXPECT_EQ(geometry->get_mesh().facets.nb(), 1u);

        const Face_mesh cage{"catmullClark", "3, 3", "0, 1, 2, 0, 2, 4", point};
        ASSERT_TRUE(cage.primitive);
        const std::shared_ptr<erhe::primitive::Triangle_soup> soup = cage.primitive->render_shape->get_triangle_soup();
        ASSERT_TRUE(soup);
        EXPECT_EQ(soup->index_data.size(), 3u);
    }
}
