#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/primitive.hpp"

#include "erhe_buffer/ibuffer.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <mutex>
#include <set>
#include <shared_mutex>

// The geometry-path optimized-variant build with the split position encoding:
// the base (content) format stores float3 positions, the optimized format
// stores format_16_vec3_snorm, and take_optimizable_snapshot() encodes during
// the gather - against the same AABB affine the decoders use. The weld then
// runs on the encoded bytes. A wrong affine here mispositions every optimized
// vertex rather than failing, which is why this checks the decoded values.

namespace {

using erhe::dataformat::Format;
using erhe::dataformat::Vertex_attribute_usage;
using erhe::dataformat::Vertex_format;
using erhe::dataformat::Vertex_stream;

[[nodiscard]] auto make_content_format() -> Vertex_format
{
    return Vertex_format{
        Vertex_stream{
            0,
            {
                {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0}
            }
        }
    };
}

[[nodiscard]] auto make_optimized_format() -> Vertex_format
{
    return Vertex_format{
        Vertex_stream{
            0,
            {
                {Format::format_16_vec3_snorm, Vertex_attribute_usage::position, 0}
            }
        }
    };
}

} // namespace

TEST(OptimizedVariantBuild, geometry_path_encodes_snorm16_positions_and_welds)
{
    // Unit box: 8 distinct vertices at (+-1, +-1, +-1), 6 facets, 24 corners.
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("box");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
    geometry->process(
        {
            .flags =
                erhe::geometry::Geometry::process_flag_connect |
                erhe::geometry::Geometry::process_flag_compute_facet_centroids |
                erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals
        }
    );

    const Vertex_format content_format   = make_content_format();
    const Vertex_format optimized_format = make_optimized_format();

    erhe::buffer::Cpu_buffer                vertex_buffer{"test_vertex", 1024 * 1024};
    erhe::buffer::Cpu_buffer                index_buffer {"test_index",  1024 * 1024};
    erhe::primitive::Cpu_vertex_buffer_sink vertex_buffer_sink{{&vertex_buffer}};
    erhe::primitive::Cpu_index_buffer_sink  index_buffer_sink {index_buffer};

    erhe::primitive::Primitive primitive{geometry};
    const erhe::primitive::Build_info build_info{
        .primitive_types = {
            .fill_triangles = true
        },
        .buffer_info = {
            .normal_style               = erhe::primitive::Normal_style::corner_normals,
            .index_type                 = Format::format_32_scalar_uint,
            .vertex_format              = content_format,
            .vertex_buffer_sink         = vertex_buffer_sink,
            .index_buffer_sink          = index_buffer_sink,
            .optimize_meshes            = true,
            .optimized_vertex_format    = &optimized_format,
            .optimized_vertex_input_key = 1
        },
        .normal_style = erhe::primitive::Normal_style::corner_normals
    };
    const bool build_ok = primitive.make_renderable_mesh(build_info, erhe::primitive::Normal_style::corner_normals);
    ASSERT_TRUE(build_ok);
    ASSERT_TRUE(primitive.render_shape);
    ASSERT_TRUE(primitive.optimized_render_shape);

    // Base variant: per-corner, float3, exact.
    const erhe::primitive::Buffer_mesh& base_mesh = primitive.render_shape->get_renderable_mesh();
    ASSERT_FALSE(base_mesh.vertex_buffer_ranges.empty());
    const erhe::primitive::Buffer_range& base_range = base_mesh.vertex_buffer_ranges.front();
    EXPECT_EQ(base_range.element_size, 12u);
    EXPECT_EQ(base_range.count,        24u);
    for (std::size_t vertex = 0; vertex < base_range.count; ++vertex) {
        float position[3] = {0.0f, 0.0f, 0.0f};
        std::memcpy(position, vertex_buffer.get_span().data() + base_range.byte_offset + vertex * 12, sizeof(position));
        for (const float component : position) {
            EXPECT_TRUE((component == 1.0f) || (component == -1.0f));
        }
    }

    // Optimized variant: welded (24 position-only corners collapse to the 8 box
    // vertices) and snorm16-encoded against the base build's AABB.
    const erhe::primitive::Buffer_mesh& optimized_mesh = primitive.optimized_render_shape->get_renderable_mesh();
    ASSERT_FALSE(optimized_mesh.vertex_buffer_ranges.empty());
    const erhe::primitive::Buffer_range& optimized_range = optimized_mesh.vertex_buffer_ranges.front();
    EXPECT_EQ(optimized_range.element_size, 6u);
    EXPECT_EQ(optimized_range.count,        8u);

    // The box AABB is [-1, 1] on every axis: center 0, scale 1, so the decode is
    // encoded / 32767. Every decoded component must land on +-1 within one
    // quantization step, and all 8 sign combinations must be present.
    std::set<std::array<int, 3>> sign_combinations;
    for (std::size_t vertex = 0; vertex < optimized_range.count; ++vertex) {
        int16_t encoded[3] = {0, 0, 0};
        std::memcpy(encoded, vertex_buffer.get_span().data() + optimized_range.byte_offset + vertex * 6, sizeof(encoded));
        std::array<int, 3> signs{0, 0, 0};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const float decoded = static_cast<float>(encoded[axis]) / 32767.0f;
            EXPECT_NEAR(std::abs(decoded), 1.0f, 1.0f / 32767.0f);
            signs[axis] = (decoded < 0.0f) ? -1 : 1;
        }
        sign_combinations.insert(signs);
    }
    EXPECT_EQ(sign_combinations.size(), 8u);

    // 6 facets -> 12 fill triangles; the composed mappings describe them all.
    const erhe::primitive::Element_mappings& mappings = primitive.optimized_render_shape->get_element_mappings();
    EXPECT_EQ(mappings.triangle_to_mesh_facet.size(), 12u);
}

namespace {

using erhe::geometry::Geometry;
using erhe::primitive::Normal_style;
using erhe::primitive::Primitive_render_shape;

// A box shape with the CPU buffers and the Build_info its builds use.
// Set while a lock is held: who takes the lock afterwards finds it set
class Release_flag
{
public:
    void set()
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_set = true;
    }
    [[nodiscard]] auto is_set() -> bool
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return m_is_set;
    }

private:
    std::mutex m_mutex;
    bool       m_is_set{false};
};

class In_place_edit_fixture : public ::testing::Test
{
protected:
    In_place_edit_fixture()
    {
        erhe::geometry::shapes::make_box(geometry->get_mesh(), -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
        geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges | Geometry::process_flag_compute_facet_centroids | Geometry::process_flag_compute_smooth_vertex_normals});
    }

    void move_first_vertex(const float x)
    {
        const std::unique_lock<std::shared_mutex> content_lock = geometry->lock_content_for_edit();
        erhe::geometry::set_pointf(geometry->get_mesh().vertices, 0, GEO::vec3f{x, 0.0f, 0.0f});
    }

    [[nodiscard]] auto get_max_x() const -> float
    {
        const erhe::primitive::Buffer_range& range = shape.get_renderable_mesh().vertex_buffer_ranges.front();
        float max_x = -100.0f;
        for (std::size_t vertex = 0; vertex < range.count; ++vertex) {
            float x = 0.0f;
            std::memcpy(&x, vertex_buffer.get_span().data() + range.byte_offset + (vertex * range.element_size), sizeof(x));
            max_x = std::max(max_x, x);
        }
        return max_x;
    }

    std::shared_ptr<Geometry>               geometry{std::make_shared<Geometry>("box")};
    Vertex_format                           format{make_content_format()};
    mutable erhe::buffer::Cpu_buffer        vertex_buffer{"test_vertex", 1024 * 1024};
    erhe::buffer::Cpu_buffer                index_buffer {"test_index",  1024 * 1024};
    erhe::primitive::Cpu_vertex_buffer_sink vertex_buffer_sink{{&vertex_buffer}};
    erhe::primitive::Cpu_index_buffer_sink  index_buffer_sink {index_buffer};
    erhe::primitive::Build_info             build_info{
        .primitive_types = {.fill_triangles = true},
        .buffer_info = {
            .normal_style       = Normal_style::corner_normals,
            .index_type         = Format::format_32_scalar_uint,
            .vertex_format      = format,
            .vertex_buffer_sink = vertex_buffer_sink,
            .index_buffer_sink  = index_buffer_sink
        },
        .normal_style = Normal_style::corner_normals
    };
    Primitive_render_shape                  shape{geometry};
    std::shared_ptr<Primitive_render_shape> optimized;
};

} // namespace

TEST_F(In_place_edit_fixture, build_started_after_an_edit_is_skipped)
{
    ASSERT_TRUE(shape.make_buffer_mesh(build_info, Normal_style::corner_normals));
    const uint64_t taken = geometry->get_content_revision();
    move_first_vertex(5.0f);
    EXPECT_TRUE(shape.prepare_geometry_buffer_mesh(build_info, Normal_style::corner_normals, {}, true, taken));
    EXPECT_FALSE(shape.commit_geometry_buffer_mesh(optimized));
    EXPECT_FLOAT_EQ(get_max_x(), 1.0f); // the shape an undo brings back
}

TEST_F(In_place_edit_fixture, build_edited_before_its_commit_is_dropped_and_built_again)
{
    ASSERT_TRUE(shape.make_buffer_mesh(build_info, Normal_style::corner_normals));
    ASSERT_TRUE(shape.prepare_geometry_buffer_mesh(build_info, Normal_style::corner_normals, {}, true));
    move_first_vertex(5.0f);
    // The outdated pending build does not stand in for a new one.
    ASSERT_TRUE(shape.prepare_geometry_buffer_mesh(build_info, Normal_style::corner_normals, {}, true, geometry->get_content_revision()));
    EXPECT_TRUE(shape.commit_geometry_buffer_mesh(optimized));
    EXPECT_FLOAT_EQ(get_max_x(), 5.0f);

    ASSERT_TRUE(shape.prepare_geometry_buffer_mesh(build_info, Normal_style::corner_normals, {}, true));
    move_first_vertex(7.0f);
    EXPECT_FALSE(shape.commit_geometry_buffer_mesh(optimized));
    EXPECT_FLOAT_EQ(get_max_x(), 5.0f);
}

TEST_F(In_place_edit_fixture, complete_shape_without_a_geometry_needs_no_build)
{
    build_info.primitive_types.edge_lines = true;
    ASSERT_TRUE(shape.make_buffer_mesh(build_info, Normal_style::corner_normals));
    ASSERT_TRUE(shape.has_edge_lines());
    Primitive_render_shape complete{std::move(shape.get_mutable_renderable_mesh()), erhe::primitive::Element_mappings{}};
    EXPECT_TRUE(complete.prepare_geometry_buffer_mesh(build_info, Normal_style::corner_normals));
    EXPECT_FALSE(complete.commit_geometry_buffer_mesh(optimized)) << "nothing was built";
    EXPECT_FALSE(complete.get_geometry_const());
}

TEST_F(In_place_edit_fixture, raytrace_follows_the_same_rule)
{
    const uint64_t taken = geometry->get_content_revision();
    move_first_vertex(5.0f);
    EXPECT_TRUE(shape.prepare_real_raytrace(taken));
    EXPECT_FALSE(shape.commit_real_raytrace());
    ASSERT_TRUE(shape.prepare_real_raytrace());
    move_first_vertex(7.0f);
    EXPECT_FALSE(shape.commit_real_raytrace());
    ASSERT_TRUE(shape.prepare_real_raytrace());
    EXPECT_TRUE(shape.commit_real_raytrace());
    EXPECT_TRUE(shape.has_real_raytrace());
}

TEST_F(In_place_edit_fixture, a_build_writes_nothing_into_the_geometry)
{
    ASSERT_TRUE(shape.make_buffer_mesh(build_info, Normal_style::corner_normals));
    const erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
    for (const GEO::index_t facet : geometry->get_mesh().facets) {
        EXPECT_FALSE(attributes.facet_id.has(facet));
    }
}

TEST_F(In_place_edit_fixture, a_direct_build_waits_for_the_edit)
{
    erhe::primitive::Primitive primitive{geometry};
    std::shared_ptr<Geometry>  other_geometry = std::make_shared<Geometry>("other");
    erhe::geometry::shapes::make_box(other_geometry->get_mesh(), -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
    Release_flag               released;
    std::promise<void>         build_starts;
    std::promise<void>         raytrace_starts;
    std::future<bool>          built;    // these two are true when the build ends after the edit
    std::future<bool>          raytrace;
    {
        const std::unique_lock<std::shared_mutex> content_lock = geometry->lock_content_for_edit();
        built    = std::async(std::launch::async, [&]() { build_starts.set_value(); return shape.make_buffer_mesh(build_info, Normal_style::corner_normals) && released.is_set(); });
        raytrace = std::async(std::launch::async, [&]() { raytrace_starts.set_value(); return primitive.make_raytrace() && released.is_set(); });
        build_starts   .get_future().wait();
        raytrace_starts.get_future().wait();
        for (int i = 0; i < 200; ++i) { // the work of many builds: one that does not wait ends meanwhile
            erhe::primitive::Primitive other{other_geometry};
            EXPECT_TRUE(other.make_raytrace());
        }
        erhe::geometry::set_pointf(geometry->get_mesh().vertices, 0, GEO::vec3f{5.0f, 0.0f, 0.0f});
        released.set();
    }
    EXPECT_TRUE(built.get());
    EXPECT_TRUE(raytrace.get());
    EXPECT_EQ(get_max_x(), 5.0f) << "the build has the edit";
}
