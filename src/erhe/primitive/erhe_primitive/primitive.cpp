#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_primitive/primitive_log.hpp"
#include "erhe_primitive/prepared_primitive.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_primitive/stored_vertex_streams.hpp"
#include "erhe_primitive/mesh_optimizer.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_buffer/ibuffer.hpp"
#include "erhe_raytrace/igeometry.hpp"
#include "erhe_raytrace/prebuilt_bvh.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace erhe::primitive {

auto supports_anisotropy(Bxdf_model bxdf_model) -> bool
{
    switch (bxdf_model) {
        case Bxdf_model::unlit: return false;
        case Bxdf_model::isotropic_brdf: return false;
        case Bxdf_model::anisotropic_brdf: return true;
        case Bxdf_model::anisotropic_slope: return true;
        case Bxdf_model::anisotropic_engine_ready: return true;
        case Bxdf_model::leaf: return false;
        default: {
            ERHE_FATAL("Bad Bxdf_model");
        }
    }
}

auto c_str(const Primitive_mode primitive_mode) -> const char*
{
    switch (primitive_mode) {
        //using enum Primitive_mode;
        case Primitive_mode::not_set:           return "not_set";
        case Primitive_mode::polygon_fill:      return "polygon_fill";
        case Primitive_mode::edge_lines:        return "edge_lines";
        case Primitive_mode::corner_points:     return "corner_points";
        case Primitive_mode::corner_normals:    return "corner_normals";
        case Primitive_mode::polygon_centroids: return "polygon_centroids";
        case Primitive_mode::solid_wireframe:   return "solid_wireframe";
        case Primitive_mode::count:             return "count";
        default: {
            ERHE_FATAL("Bad mesh mode");
        }
    }
}

auto c_str(const Normal_style normal_style) -> const char*
{
    switch (normal_style) {
        //using enum Normal_style;
        case Normal_style::none:            return "none";
        case Normal_style::corner_normals:  return "corner_normals";
        case Normal_style::polygon_normals: return "polygon_normals";
        case Normal_style::point_normals:   return "point_normals";
        default: {
            ERHE_FATAL("Bad mesh normal style");
        }
    }
}

auto c_str(const Mesh_variant variant) -> const char*
{
    switch (variant) {
        case Mesh_variant::original:  return "original";
        case Mesh_variant::optimized: return "optimized";
        default: {
            ERHE_FATAL("Bad mesh variant");
        }
    }
}

namespace {

constexpr erhe::property::Enum_entry c_bxdf_model_entries[] = {
    {"Unlit",                    static_cast<int32_t>(Bxdf_model::unlit)},
    {"Isotropic BRDF",           static_cast<int32_t>(Bxdf_model::isotropic_brdf)},
    {"Anisotropic BRDF",         static_cast<int32_t>(Bxdf_model::anisotropic_brdf)},
    {"Anisotropic Slope",        static_cast<int32_t>(Bxdf_model::anisotropic_slope)},
    {"Anisotropic Engine-Ready", static_cast<int32_t>(Bxdf_model::anisotropic_engine_ready)},
    {"Leaf",                     static_cast<int32_t>(Bxdf_model::leaf)},
};
constexpr erhe::property::Enum_entry c_material_blending_mode_entries[] = {
    {"Opaque",      static_cast<int32_t>(Material_blending_mode::opaque)},
    {"Alpha Blend", static_cast<int32_t>(Material_blending_mode::alpha_blend)},
    {"Multiply",    static_cast<int32_t>(Material_blending_mode::multiply)},
    {"Add",         static_cast<int32_t>(Material_blending_mode::add)},
    {"Subtract",    static_cast<int32_t>(Material_blending_mode::subtract)},
    {"Screen Door", static_cast<int32_t>(Material_blending_mode::screen_door)},
    {"Alpha Test",  static_cast<int32_t>(Material_blending_mode::alpha_test)},
};
constexpr erhe::property::Enum_entry c_texgen_mode_entries[] = {
    {"Uv 0",     static_cast<int32_t>(Texgen_mode::uv0)},
    {"Uv 1",     static_cast<int32_t>(Texgen_mode::uv1)},
    {"Uv 2",     static_cast<int32_t>(Texgen_mode::uv2)},
    {"World XY", static_cast<int32_t>(Texgen_mode::world_xy)},
    {"World XZ", static_cast<int32_t>(Texgen_mode::world_xz)},
    {"World YZ", static_cast<int32_t>(Texgen_mode::world_yz)},
    {"Node XY",  static_cast<int32_t>(Texgen_mode::node_xy)},
    {"Node XZ",  static_cast<int32_t>(Texgen_mode::node_xz)},
    {"Node YZ",  static_cast<int32_t>(Texgen_mode::node_yz)},
    {"Tangent",  static_cast<int32_t>(Texgen_mode::tangent)},
    {"Terrain UV", static_cast<int32_t>(Texgen_mode::terrain_uv)},
};
constexpr erhe::property::Enum_entry c_normalmap_encoding_entries[] = {
    {"Right Handed RGB",      static_cast<int32_t>(Normalmap_encoding::right_handed_three_channel)},
    {"Right Handed X+Y (GA)", static_cast<int32_t>(Normalmap_encoding::right_handed_two_channel_ga)},
    {"Left Handed RGB",       static_cast<int32_t>(Normalmap_encoding::left_handed_three_channel)},
    {"Left Handed X+Y (GA)",  static_cast<int32_t>(Normalmap_encoding::left_handed_two_channel_ga)},
    {"Right Handed X+Y (RG)", static_cast<int32_t>(Normalmap_encoding::right_handed_two_channel_rg)},
    {"Left Handed X+Y (RG)",  static_cast<int32_t>(Normalmap_encoding::left_handed_two_channel_rg)},
};

} // anonymous namespace

const erhe::property::Enum_info c_bxdf_model_enum_info            {"Bxdf_model",             c_bxdf_model_entries};
const erhe::property::Enum_info c_material_blending_mode_enum_info{"Material_blending_mode", c_material_blending_mode_entries};
const erhe::property::Enum_info c_texgen_mode_enum_info           {"Texgen_mode",            c_texgen_mode_entries};
const erhe::property::Enum_info c_normalmap_encoding_enum_info    {"Normalmap_encoding",     c_normalmap_encoding_entries};

namespace {

constexpr erhe::property::Enum_entry c_texture_channel_entries[] = {
    {"Red",   static_cast<int32_t>(Texture_channel::r)},
    {"Green", static_cast<int32_t>(Texture_channel::g)},
    {"Blue",  static_cast<int32_t>(Texture_channel::b)},
    {"Alpha", static_cast<int32_t>(Texture_channel::a)},
    {"None",  static_cast<int32_t>(Texture_channel::none)},
};

constexpr erhe::property::Enum_entry c_material_input_source_entries[] = {
    {"Value",        static_cast<int32_t>(Material_input_source::value)},
    {"Vertex Color", static_cast<int32_t>(Material_input_source::vertex_color)},
};

constexpr erhe::property::Enum_entry c_detail_blend_noise_space_entries[] = {
    {"World", static_cast<int32_t>(Detail_blend_noise_space::world)},
    {"Node",  static_cast<int32_t>(Detail_blend_noise_space::node)},
};

} // anonymous namespace

const erhe::property::Enum_info c_texture_channel_enum_info{"Texture_channel", c_texture_channel_entries};
const erhe::property::Enum_info c_material_input_source_enum_info{"Material_input_source", c_material_input_source_entries};
const erhe::property::Enum_info c_detail_blend_noise_space_enum_info{"Detail_blend_noise_space", c_detail_blend_noise_space_entries};

constexpr erhe::property::Enum_entry c_sampler_address_mode_entries[] = {
    {"Repeat",          static_cast<int32_t>(erhe::graphics::Sampler_address_mode::repeat)},
    {"Clamp to Edge",   static_cast<int32_t>(erhe::graphics::Sampler_address_mode::clamp_to_edge)},
    {"Mirrored Repeat", static_cast<int32_t>(erhe::graphics::Sampler_address_mode::mirrored_repeat)},
};
constexpr erhe::property::Enum_entry c_filter_entries[] = {
    {"Nearest", static_cast<int32_t>(erhe::graphics::Filter::nearest)},
    {"Linear",  static_cast<int32_t>(erhe::graphics::Filter::linear)},
};
constexpr erhe::property::Enum_entry c_sampler_mipmap_mode_entries[] = {
    {"Not Mipmapped", static_cast<int32_t>(erhe::graphics::Sampler_mipmap_mode::not_mipmapped)},
    {"Nearest",       static_cast<int32_t>(erhe::graphics::Sampler_mipmap_mode::nearest)},
    {"Linear",        static_cast<int32_t>(erhe::graphics::Sampler_mipmap_mode::linear)},
};
const erhe::property::Enum_info c_sampler_address_mode_enum_info{"Sampler_address_mode", c_sampler_address_mode_entries};
const erhe::property::Enum_info c_filter_enum_info              {"Filter",               c_filter_entries};
const erhe::property::Enum_info c_sampler_mipmap_mode_enum_info {"Sampler_mipmap_mode",  c_sampler_mipmap_mode_entries};

auto c_str(const Bxdf_model bxdf_model) -> const char*
{
    switch (bxdf_model) {
        case Bxdf_model::unlit                   : return "unlit";
        case Bxdf_model::isotropic_brdf          : return "isotropic_brdf";
        case Bxdf_model::anisotropic_brdf        : return "anisotropic_brdf";
        case Bxdf_model::anisotropic_slope       : return "anisotropic_slope";
        case Bxdf_model::anisotropic_engine_ready: return "anisotropic_engine_ready";
        case Bxdf_model::leaf                    : return "leaf";
        default: { 
            ERHE_FATAL("Bad Bxdf_model");
        }
    }
}

auto c_str(const Material_blending_mode blending_mode) -> const char*
{
    switch (blending_mode) {
        case Material_blending_mode::opaque     : return "opaque";
        case Material_blending_mode::alpha_blend: return "alpha_blend";
        case Material_blending_mode::multiply   : return "multiply";
        case Material_blending_mode::add        : return "add";
        case Material_blending_mode::subtract   : return "subtract";
        case Material_blending_mode::screen_door: return "screen_door";
        case Material_blending_mode::alpha_test : return "alpha_test";
        default: {
            ERHE_FATAL("Bad Material_blending_mode");
        }
    }
}

auto get_blending_class(const Material_blending_mode blending_mode) -> Blending_class
{
    switch (blending_mode) {
        case Material_blending_mode::opaque     : return Blending_class::opaque;
        case Material_blending_mode::screen_door:
        case Material_blending_mode::alpha_test : return Blending_class::alpha_tested;
        case Material_blending_mode::alpha_blend:
        case Material_blending_mode::multiply   :
        case Material_blending_mode::add        :
        case Material_blending_mode::subtract   : return Blending_class::translucent;
        default: {
            ERHE_FATAL("Bad Material_blending_mode");
        }
    }
}

auto c_str(const Blending_class blending_class) -> const char*
{
    switch (blending_class) {
        case Blending_class::opaque      : return "opaque";
        case Blending_class::alpha_tested: return "alpha_tested";
        case Blending_class::translucent : return "translucent";
        default: {
            ERHE_FATAL("Bad Blending_class");
        }
    }
}

auto c_str(const Texgen_mode texgen_mode) -> const char*
{
    switch (texgen_mode) {
        case Texgen_mode::uv0     : return "Uv 0";
        case Texgen_mode::uv1     : return "Uv 1";
        case Texgen_mode::uv2     : return "Uv 2";
        case Texgen_mode::world_xy: return "World XY";
        case Texgen_mode::world_xz: return "World XZ";
        case Texgen_mode::world_yz: return "World YZ";
        case Texgen_mode::node_xy : return "Node XY";
        case Texgen_mode::node_xz : return "Node XZ";
        case Texgen_mode::node_yz : return "Node YZ";
        case Texgen_mode::tangent : return "Tangent";
        case Texgen_mode::terrain_uv: return "Terrain UV";
        default: { 
            ERHE_FATAL("Bad Texgen_mode");
        }
    }
}

[[nodiscard]] auto c_str(const Normalmap_encoding normalmap_encoding) -> const char*
{
    switch (normalmap_encoding) {
        case Normalmap_encoding::right_handed_three_channel : return "Right Handed RGB";
        case Normalmap_encoding::right_handed_two_channel_ga: return "Right Handed X+Y (GA)";
        case Normalmap_encoding::left_handed_three_channel  : return "Left Handed RGB";
        case Normalmap_encoding::left_handed_two_channel_ga : return "Left Handed X+Y (GA)";
        case Normalmap_encoding::right_handed_two_channel_rg: return "Right Handed X+Y (RG)";
        case Normalmap_encoding::left_handed_two_channel_rg : return "Left Handed X+Y (RG)";
        default: {
            ERHE_FATAL("Bad Normalmap_encoding");
        }
    }
}

[[nodiscard]] auto c_str(const Texture_channel texture_channel) -> const char*
{
    switch (texture_channel) {
        case Texture_channel::r: return "Red";
        case Texture_channel::g: return "Green";
        case Texture_channel::b: return "Blue";
        case Texture_channel::a: return "Alpha";
        case Texture_channel::none: return "None";
        default: {
            ERHE_FATAL("Bad Texture_channel");
        }
    }
}

auto to_uint32(const Texture_channel texture_channel) -> uint32_t
{
    switch (texture_channel) {
        case Texture_channel::r: return 0u;
        case Texture_channel::g: return 1u;
        case Texture_channel::b: return 2u;
        case Texture_channel::a: return 3u;
        case Texture_channel::none: return 4u;
        default: {
            ERHE_FATAL("Bad Texture_channel");
        }
    }
}

auto c_str(const Material_input_source input_source) -> const char*
{
    switch (input_source) {
        case Material_input_source::value:        return "Value";
        case Material_input_source::vertex_color: return "Vertex Color";
        default: {
            ERHE_FATAL("Bad Material_input_source");
        }
    }
}

auto to_uint32(const Material_input_source input_source) -> uint32_t
{
    switch (input_source) {
        case Material_input_source::value:        return 0u;
        case Material_input_source::vertex_color: return 1u;
        default: {
            ERHE_FATAL("Bad Material_input_source");
        }
    }
}

auto c_str(const Detail_blend_noise_space noise_space) -> const char*
{
    switch (noise_space) {
        case Detail_blend_noise_space::world: return "World";
        case Detail_blend_noise_space::node:  return "Node";
        default: {
            ERHE_FATAL("Bad Detail_blend_noise_space");
        }
    }
}

auto to_uint32(const Detail_blend_noise_space noise_space) -> uint32_t
{
    switch (noise_space) {
        case Detail_blend_noise_space::world: return 0u;
        case Detail_blend_noise_space::node:  return 1u;
        default: {
            ERHE_FATAL("Bad Detail_blend_noise_space");
        }
    }
}

auto to_uint32(const Texgen_mode texgen_mode) -> uint32_t
{
    switch (texgen_mode) {
        case Texgen_mode::uv0     : return ERHE_TEXGEN_MODE_UV0;
        case Texgen_mode::uv1     : return ERHE_TEXGEN_MODE_UV1;
        case Texgen_mode::uv2     : return ERHE_TEXGEN_MODE_UV2;
        case Texgen_mode::world_xy: return ERHE_TEXGEN_MODE_WORLD_XY;
        case Texgen_mode::world_xz: return ERHE_TEXGEN_MODE_WORLD_XZ;
        case Texgen_mode::world_yz: return ERHE_TEXGEN_MODE_WORLD_YZ;
        case Texgen_mode::node_xy : return ERHE_TEXGEN_MODE_NODE_XY;
        case Texgen_mode::node_xz : return ERHE_TEXGEN_MODE_NODE_XZ;
        case Texgen_mode::node_yz : return ERHE_TEXGEN_MODE_NODE_YZ;
        case Texgen_mode::tangent : return ERHE_TEXGEN_MODE_TANGENT;
        case Texgen_mode::terrain_uv: return ERHE_TEXGEN_MODE_TERRAIN_UV;
        default: { 
            ERHE_FATAL("Bad Texgen_mode");
        }
    }
}

namespace {

constexpr std::array<std::pair<Texgen_mode, std::string_view>, 11> c_texgen_mode_identifiers{{
    {Texgen_mode::uv0,        "uv0"},
    {Texgen_mode::uv1,        "uv1"},
    {Texgen_mode::uv2,        "uv2"},
    {Texgen_mode::world_xy,   "world_xy"},
    {Texgen_mode::world_xz,   "world_xz"},
    {Texgen_mode::world_yz,   "world_yz"},
    {Texgen_mode::node_xy,    "node_xy"},
    {Texgen_mode::node_xz,    "node_xz"},
    {Texgen_mode::node_yz,    "node_yz"},
    {Texgen_mode::tangent,    "tangent"},
    {Texgen_mode::terrain_uv, "terrain_uv"}
}};

} // anonymous namespace

auto get_identifier(const Texgen_mode texgen_mode) -> const char*
{
    for (const std::pair<Texgen_mode, std::string_view>& entry : c_texgen_mode_identifiers) {
        if (entry.first == texgen_mode) {
            return entry.second.data();
        }
    }
    ERHE_FATAL("Bad Texgen_mode");
}

auto parse_texgen_mode(const std::string_view identifier) -> std::optional<Texgen_mode>
{
    for (const std::pair<Texgen_mode, std::string_view>& entry : c_texgen_mode_identifiers) {
        if (entry.second == identifier) {
            return entry.first;
        }
    }
    return {};
}

auto to_uint32(const Normalmap_encoding normalmap_encoding) -> uint32_t
{
    switch (normalmap_encoding) {
        case Normalmap_encoding::right_handed_three_channel : return ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_THREE_CHANNEL;
        case Normalmap_encoding::right_handed_two_channel_ga: return ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_GA;
        case Normalmap_encoding::left_handed_three_channel  : return ERHE_NORMALMAP_ENCODING_LEFT_HANDED_THREE_CHANNEL;
        case Normalmap_encoding::left_handed_two_channel_ga : return ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_GA;
        case Normalmap_encoding::right_handed_two_channel_rg: return ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_RG;
        case Normalmap_encoding::left_handed_two_channel_rg : return ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG;
        default: {
            ERHE_FATAL("Bad Normalmap_encoding");
        }
    }
}


#pragma region Primitive_raytrace
Primitive_raytrace::Primitive_raytrace() = default;

Primitive_raytrace::Primitive_raytrace(const GEO::Mesh& mesh)
{
    ERHE_PROFILE_FUNCTION();

    const erhe::dataformat::Vertex_format vertex_format{
        {
            0,
            {{erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position}}
        }
    };
    const erhe::dataformat::Vertex_stream& vertex_stream = vertex_format.streams.front();
    const std::size_t vertex_stride = vertex_stream.stride;
    const std::size_t index_stride = 4;
    const erhe::geometry::Mesh_info mesh_info = erhe::geometry::get_mesh_info(mesh);
    if (mesh_info.index_count_fill_triangles == 0) {
        // A mesh with no facets (e.g. a Geometry left with no facets by a
        // delete or merge operation) has nothing to trace: its raytrace is the
        // empty one - no buffers, no IGeometry, has_raytrace_triangles() false.
        // Cpu_buffer has no zero-size state, so none is created.
        return;
    }
    // Tail padding of 16 bytes is required by Embree 4 for shared buffers
    static constexpr std::size_t raytrace_buffer_tail_padding = 16;
    m_rt_vertex_buffer = std::make_shared<erhe::buffer::Cpu_buffer>("raytrace_vertex", mesh_info.vertex_count_corners * vertex_stride, raytrace_buffer_tail_padding);
    m_rt_index_buffer  = std::make_shared<erhe::buffer::Cpu_buffer>("raytrace_index",  mesh_info.index_count_fill_triangles * index_stride, raytrace_buffer_tail_padding);
    Cpu_vertex_buffer_sink vertex_buffer_sink{{m_rt_vertex_buffer.get()}};
    Cpu_index_buffer_sink index_buffer_sink{*m_rt_index_buffer.get()};
    Build_info build_info{
        .primitive_types = {
            .fill_triangles = true,
        },
        .buffer_info = {
            .normal_style       = Normal_style::corner_normals,
            .index_type         = erhe::dataformat::Format::format_32_scalar_uint,
            .vertex_format      = vertex_format,
            .vertex_buffer_sink = vertex_buffer_sink,
            .index_buffer_sink  = index_buffer_sink
        }
    };

    Element_mappings element_mappings;

    // Breadcrumb with mesh counts: the raytrace buffer-mesh build walks the
    // whole mesh and a watchdog dump should attribute a stall here (and
    // reveal an absurdly sized mesh) rather than to the previous phase.
    erhe::log::set_breadcrumb(
        fmt::format(
            "raytrace: build_buffer_mesh facets={} verts={}",
            mesh.facets.nb(), mesh.vertices.nb()
        )
    );
    build_buffer_mesh(
        m_rt_mesh,
        mesh,
        build_info,
        element_mappings,
        Normal_style::none
    );
    m_triangle_to_mesh_facet = std::move(element_mappings.triangle_to_mesh_facet);

    make_raytrace_geometry();
    m_rt_geometry->set_user_data(nullptr);
}

Primitive_raytrace::Primitive_raytrace(const erhe::math::Aabb& aabb)
    : m_is_proxy{true}
{
    ERHE_PROFILE_FUNCTION();

    constexpr std::size_t vertex_stride = 3 * sizeof(float);
    constexpr std::size_t index_stride  = 4;
    constexpr std::size_t vertex_count  = 8;
    constexpr std::size_t index_count   = 36;
    // Tail padding of 16 bytes is required by Embree 4 for shared buffers
    constexpr std::size_t raytrace_buffer_tail_padding = 16;
    m_rt_vertex_buffer = std::make_shared<erhe::buffer::Cpu_buffer>("raytrace_proxy_vertex", vertex_count * vertex_stride, raytrace_buffer_tail_padding);
    m_rt_index_buffer  = std::make_shared<erhe::buffer::Cpu_buffer>("raytrace_proxy_index",  index_count * index_stride,   raytrace_buffer_tail_padding);

    const glm::vec3 corners[vertex_count] = {
        { aabb.min.x, aabb.min.y, aabb.min.z },
        { aabb.max.x, aabb.min.y, aabb.min.z },
        { aabb.max.x, aabb.max.y, aabb.min.z },
        { aabb.min.x, aabb.max.y, aabb.min.z },
        { aabb.min.x, aabb.min.y, aabb.max.z },
        { aabb.max.x, aabb.min.y, aabb.max.z },
        { aabb.max.x, aabb.max.y, aabb.max.z },
        { aabb.min.x, aabb.max.y, aabb.max.z }
    };
    // Outward-facing winding; hit position is what proxy picking consumes,
    // orientation only affects the (approximate anyway) reported normal.
    const uint32_t indices[index_count] = {
        0, 3, 2,  0, 2, 1, // -z
        4, 5, 6,  4, 6, 7, // +z
        0, 4, 7,  0, 7, 3, // -x
        1, 2, 6,  1, 6, 5, // +x
        0, 1, 5,  0, 5, 4, // -y
        3, 7, 6,  3, 6, 2  // +y
    };
    memcpy(m_rt_vertex_buffer->get_span().data(), &corners[0], vertex_count * vertex_stride);
    memcpy(m_rt_index_buffer ->get_span().data(), &indices[0], index_count * index_stride);

    m_rt_mesh.triangle_fill_indices.primitive_type = Primitive_type::triangles;
    m_rt_mesh.triangle_fill_indices.first_index    = 0;
    m_rt_mesh.triangle_fill_indices.index_count    = index_count;
    m_rt_mesh.vertex_buffer_ranges.push_back(
        Buffer_range{
            .count        = vertex_count,
            .element_size = vertex_stride,
            .byte_offset  = 0
        }
    );
    m_rt_mesh.index_buffer_range = Buffer_range{
        .count        = index_count,
        .element_size = index_stride,
        .byte_offset  = 0
    };
    m_rt_mesh.bounding_box    = aabb;
    m_rt_mesh.bounding_sphere = erhe::math::Sphere{
        .center = aabb.center(),
        .radius = 0.5f * glm::length(aabb.diagonal())
    };

    make_raytrace_geometry();
    m_rt_geometry->set_user_data(nullptr);
}

Primitive_raytrace::Primitive_raytrace(
    const std::span<const float>                  positions_xyz,
    const std::span<const uint32_t>               indices,
    const erhe::math::Aabb&                       bounding_box,
    const erhe::math::Sphere&                     bounding_sphere,
    std::unique_ptr<erhe::raytrace::Prebuilt_bvh> prebuilt
)
{
    ERHE_PROFILE_FUNCTION();

    constexpr std::size_t vertex_stride = 3 * sizeof(float);
    constexpr std::size_t index_stride  = sizeof(uint32_t);
    const std::size_t     vertex_count  = positions_xyz.size() / 3;
    const std::size_t     index_count   = indices.size();
    if ((vertex_count == 0) || (index_count < 3)) {
        return; // the empty raytrace, as for a mesh without facets
    }
    // Tail padding of 16 bytes is required by Embree 4 for shared buffers
    constexpr std::size_t raytrace_buffer_tail_padding = 16;
    m_rt_vertex_buffer = std::make_shared<erhe::buffer::Cpu_buffer>("stored_streams_raytrace_vertex", vertex_count * vertex_stride, raytrace_buffer_tail_padding);
    m_rt_index_buffer  = std::make_shared<erhe::buffer::Cpu_buffer>("stored_streams_raytrace_index",  index_count * index_stride,   raytrace_buffer_tail_padding);
    memcpy(m_rt_vertex_buffer->get_span().data(), positions_xyz.data(), vertex_count * vertex_stride);
    memcpy(m_rt_index_buffer ->get_span().data(), indices.data(),       index_count * index_stride);

    m_rt_mesh.triangle_fill_indices.primitive_type = Primitive_type::triangles;
    m_rt_mesh.triangle_fill_indices.first_index    = 0;
    m_rt_mesh.triangle_fill_indices.index_count    = index_count;
    m_rt_mesh.vertex_buffer_ranges.push_back(
        Buffer_range{
            .count        = vertex_count,
            .element_size = vertex_stride,
            .byte_offset  = 0
        }
    );
    m_rt_mesh.index_buffer_range = Buffer_range{
        .count        = index_count,
        .element_size = index_stride,
        .byte_offset  = 0
    };
    m_rt_mesh.bounding_box    = bounding_box;
    m_rt_mesh.bounding_sphere = bounding_sphere;
    // Identity facet mapping, as for the soup raytrace.
    m_identity_facet_map = true;

    make_raytrace_geometry(std::move(prebuilt));
    m_rt_geometry->set_user_data(nullptr);
}

auto Primitive_raytrace::is_proxy() const -> bool
{
    return m_is_proxy;
}

auto Primitive_raytrace::get_raytrace_mesh() const -> const Buffer_mesh&
{
    return m_rt_mesh;
}

auto Primitive_raytrace::get_raytrace_geometry() const -> const std::shared_ptr<erhe::raytrace::IGeometry>&
{
    return m_rt_geometry;
}

auto Primitive_raytrace::get_bvh_source() const -> unsigned int
{
    if (!m_rt_geometry) {
        return static_cast<unsigned int>(erhe::raytrace::Bvh_source::none);
    }
    return static_cast<unsigned int>(m_rt_geometry->get_bvh_source());
}

auto Primitive_raytrace::get_mesh_facet_from_triangle(const uint32_t triangle) const -> GEO::index_t
{
    if (m_identity_facet_map) {
        ERHE_VERIFY(triangle < (m_rt_mesh.triangle_fill_indices.index_count / 3));
        return static_cast<GEO::index_t>(triangle);
    }
    if (m_triangle_to_mesh_facet.empty()) {
        return GEO::NO_INDEX;
    }
    ERHE_VERIFY(triangle < m_triangle_to_mesh_facet.size());
    return m_triangle_to_mesh_facet[triangle];
}

void Primitive_raytrace::add_memory_statistics(Shape_memory_statistics& out, std::unordered_set<const void*>& counted) const
{
    if (m_is_proxy) {
        ++out.raytrace_proxy_count;
    } else if (m_rt_geometry) {
        ++out.raytrace_count;
    }
    if (m_rt_vertex_buffer && counted.insert(m_rt_vertex_buffer.get()).second) {
        out.raytrace_buffer_bytes += m_rt_vertex_buffer->get_capacity_byte_count();
    }
    if (m_rt_index_buffer && counted.insert(m_rt_index_buffer.get()).second) {
        out.raytrace_buffer_bytes += m_rt_index_buffer->get_capacity_byte_count();
    }
    out.raytrace_facet_map_bytes += m_triangle_to_mesh_facet.capacity() * sizeof(uint32_t);
    if (m_rt_geometry && counted.insert(m_rt_geometry.get()).second) {
        const erhe::raytrace::Geometry_memory_statistics geometry = m_rt_geometry->get_memory_statistics();
        out.raytrace_bvh_node_bytes             += geometry.bvh_node_bytes;
        out.raytrace_primitive_id_bytes         += geometry.primitive_id_bytes;
        out.raytrace_precomputed_triangle_bytes += geometry.precomputed_triangle_bytes;
        out.raytrace_pending_prebuilt_bvh_bytes += geometry.pending_prebuilt_bvh_bytes;
    }
}

auto Primitive_raytrace::has_raytrace_triangles() const -> bool
{
    // The vertex / index buffers are gone after a commit whose backend does
    // not read them (release_buffers_after_commit()); the mesh ranges stay.
    return
        m_rt_geometry &&
        (m_rt_mesh.index_range(Primitive_mode::polygon_fill).index_count > 0);
}

void Primitive_raytrace::make_raytrace_geometry(std::unique_ptr<erhe::raytrace::Prebuilt_bvh> prebuilt)
{
    // Distinct label for AABB proxies: the "BVH build <label> in <n> ms" log
    // line is the only visible difference between a 12-triangle proxy and a
    // real triangle BVH build, and identical labels made load-time proxy
    // builds read as real BVH work.
    m_rt_geometry = erhe::raytrace::IGeometry::create_unique(
        m_is_proxy ? "rt_geometry_proxy" : "rt_geometry",
        erhe::raytrace::Geometry_type::GEOMETRY_TYPE_TRIANGLE
    );
    if (prebuilt) {
        static_cast<void>(m_rt_geometry->set_prebuilt_bvh(std::move(*prebuilt)));
        prebuilt.reset();
    }

    ERHE_VERIFY(m_rt_mesh.vertex_buffer_ranges.size() == 1);
    const auto& vertex_buffer_range   = m_rt_mesh.vertex_buffer_ranges.front();
    const auto& index_buffer_range    = m_rt_mesh.index_buffer_range;
    const auto& triangle_fill_indices = m_rt_mesh.triangle_fill_indices;

    m_rt_geometry->set_buffer(
        erhe::raytrace::Buffer_type::BUFFER_TYPE_VERTEX,
        0, // slot
        erhe::dataformat::Format::format_32_vec3_float,
        m_rt_vertex_buffer.get(),
        vertex_buffer_range.byte_offset,
        vertex_buffer_range.element_size,
        vertex_buffer_range.count
    );

    ERHE_VERIFY(index_buffer_range.element_size == 4);
    const auto index_count    = index_buffer_range.count;
    const auto index_size     = index_buffer_range.element_size;
    const auto triangle_count = index_count / 3;
    const auto triangle_size  = index_size * 3;
    m_rt_geometry->set_buffer(
        erhe::raytrace::Buffer_type::BUFFER_TYPE_INDEX,
        0, // slot
        erhe::dataformat::Format::format_32_vec3_uint,
        m_rt_index_buffer.get(),
        index_buffer_range.byte_offset + triangle_fill_indices.first_index * index_buffer_range.element_size,
        triangle_size,
        triangle_count
    );
    //SPDLOG_LOGGER_TRACE(log_raytrace, "{}:", m_source_geometry->name);

    {
        ERHE_PROFILE_SCOPE("geometry commit");
        // Distinct breadcrumb for an AABB proxy, for the reason the distinct
        // debug label above gives: a 12-triangle proxy build is not BVH work,
        // and a stall watchdog line naming it as such sends the reader after
        // a cost that is not there.
        erhe::log::set_breadcrumb(m_is_proxy ? "raytrace: proxy BVH commit" : "raytrace: BVH commit");
        m_rt_geometry->commit();
    }
    release_buffers_after_commit();
}

void Primitive_raytrace::release_buffers_after_commit()
{
    // The backend copied what traversal and hit reporting read; its copies
    // of the vertex / index data are only the commit's input. m_rt_mesh keeps
    // its ranges and bounds (the developer Properties view and
    // Primitive::get_bounding_box() read them) and drops the allocations
    // before the buffers they point into.
    if (!m_rt_geometry || !m_rt_geometry->release_buffers()) {
        return;
    }
    m_rt_mesh.release_buffer_allocations();
    m_rt_index_buffer.reset();
    m_rt_vertex_buffer.reset();
}

Primitive_raytrace::Primitive_raytrace(const Triangle_soup& triangle_soup, std::unique_ptr<erhe::raytrace::Prebuilt_bvh> prebuilt)
{
    ERHE_PROFILE_FUNCTION();

    const erhe::dataformat::Vertex_format vertex_format{
        {
            0,
            {{erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position}}
        }
    };
    const erhe::dataformat::Vertex_stream& vertex_stream = vertex_format.streams.front();
    const std::size_t vertex_stride = vertex_stream.stride;
    const std::size_t index_stride = 4;
    const std::size_t vertex_count = triangle_soup.get_vertex_count();
    const std::size_t index_count = triangle_soup.get_index_count();
    if ((vertex_count == 0) || (index_count < 3)) {
        return; // the empty raytrace, as for a mesh without facets
    }
    // Tail padding of 16 bytes is required by Embree 4 for shared buffers
    static constexpr std::size_t raytrace_buffer_tail_padding = 16;
    m_rt_vertex_buffer = std::make_shared<erhe::buffer::Cpu_buffer>("triangle_soup_raytrace_vertex", vertex_count * vertex_stride, raytrace_buffer_tail_padding);
    m_rt_index_buffer = std::make_shared<erhe::buffer::Cpu_buffer>("triangle_soup_raytrace_index", index_count * index_stride, raytrace_buffer_tail_padding);
    Cpu_vertex_buffer_sink vertex_buffer_sink{{m_rt_vertex_buffer.get()}};
    Cpu_index_buffer_sink  index_buffer_sink{*m_rt_index_buffer.get()};
    const Buffer_info buffer_info{
        .normal_style       = Normal_style::corner_normals,
        .index_type         = erhe::dataformat::Format::format_32_scalar_uint,
        .vertex_format      = vertex_format,
        .vertex_buffer_sink = vertex_buffer_sink,
        .index_buffer_sink  = index_buffer_sink
    };

    std::optional<Buffer_mesh> buffer_mesh_opt = build_buffer_mesh_from_triangle_soup(triangle_soup, buffer_info);
    if (!buffer_mesh_opt.has_value()) {
        m_rt_vertex_buffer.reset();
        m_rt_index_buffer.reset();
        return;
    }
    m_rt_mesh = std::move(buffer_mesh_opt.value());
    m_rt_geometry = erhe::raytrace::IGeometry::create_unique(
        "rt_geometry",
        erhe::raytrace::Geometry_type::GEOMETRY_TYPE_TRIANGLE
    );
    m_rt_geometry->set_user_data(nullptr);
    if (prebuilt) {
        static_cast<void>(m_rt_geometry->set_prebuilt_bvh(std::move(*prebuilt)));
        prebuilt.reset();
    }
    // Identity facet mapping: triangle t of the soup is facet t. Held as a
    // flag, not as a table.
    m_identity_facet_map = true;

    ERHE_VERIFY(m_rt_mesh.vertex_buffer_ranges.size() == 1);

    const auto& vertex_buffer_range   = m_rt_mesh.vertex_buffer_ranges.front();
    const auto& index_buffer_range    = m_rt_mesh.index_buffer_range;
    const auto& triangle_fill_indices = m_rt_mesh.triangle_fill_indices;

    m_rt_geometry->set_buffer(
        erhe::raytrace::Buffer_type::BUFFER_TYPE_VERTEX,
        0, // slot
        erhe::dataformat::Format::format_32_vec3_float,
        m_rt_vertex_buffer.get(),
        vertex_buffer_range.byte_offset,
        vertex_buffer_range.element_size,
        vertex_buffer_range.count
    );

    ERHE_VERIFY(index_buffer_range.element_size == 4);
    const auto index_size     = index_buffer_range.element_size;
    const auto triangle_count = index_count / 3;
    const auto triangle_size  = index_size * 3;
    m_rt_geometry->set_buffer(
        erhe::raytrace::Buffer_type::BUFFER_TYPE_INDEX,
        0, // slot
        erhe::dataformat::Format::format_32_vec3_uint,
        m_rt_index_buffer.get(),
        index_buffer_range.byte_offset + triangle_fill_indices.first_index * index_buffer_range.element_size,
        triangle_size,
        triangle_count
    );
    //SPDLOG_LOGGER_TRACE(log_raytrace, "{}:", m_source_geometry->name);

    {
        ERHE_PROFILE_SCOPE("geometry commit");
        erhe::log::set_breadcrumb("raytrace: BVH commit");
        m_rt_geometry->commit();
    }
    release_buffers_after_commit();
}

Primitive_raytrace::Primitive_raytrace(Primitive_raytrace&&) noexcept = default;

Primitive_raytrace& Primitive_raytrace::operator=(Primitive_raytrace&& other) noexcept
{
    // Not defaulted: a defaulted move assignment assigns in declaration order,
    // replacing m_rt_vertex_buffer / m_rt_index_buffer (freeing them when this
    // held the last reference) while m_rt_mesh still holds allocations owned
    // by their allocators. Release in destruction order instead: the mesh
    // allocations first, then the IGeometry reading the buffers, then the
    // buffers.
    if (this != &other) {
        m_rt_mesh                = std::move(other.m_rt_mesh);
        m_rt_geometry            = std::move(other.m_rt_geometry);
        m_rt_index_buffer        = std::move(other.m_rt_index_buffer);
        m_rt_vertex_buffer       = std::move(other.m_rt_vertex_buffer);
        m_triangle_to_mesh_facet = std::move(other.m_triangle_to_mesh_facet);
        m_identity_facet_map     = other.m_identity_facet_map;
        m_is_proxy               = other.m_is_proxy;
    }
    return *this;
}

Primitive_raytrace::~Primitive_raytrace() noexcept = default;
#pragma endregion Primitive_raytrace

#pragma region Primitive_shape
Primitive_shape::Primitive_shape()
{
}

// Manual moves: the mutex is not movable (each shape keeps its own).
// Shapes are only moved during construction, never while shared.
Primitive_shape::Primitive_shape(Primitive_shape&& old) noexcept
    : m_element_mappings       {std::move(old.m_element_mappings)}
    , m_geometry               {std::move(old.m_geometry)}
    , m_triangle_soup          {std::move(old.m_triangle_soup)}
    , m_triangle_soup_source   {std::move(old.m_triangle_soup_source)}
    , m_reloaded_triangle_soup {std::move(old.m_reloaded_triangle_soup)}
    , m_triangle_soup_counts   {old.m_triangle_soup_counts}
    , m_triangle_soup_released {old.m_triangle_soup_released}
    , m_prepared_data          {std::move(old.m_prepared_data)}
    , m_payload_pending        {old.m_payload_pending}
    , m_stored_bvh             {std::move(old.m_stored_bvh)}
    , m_prepared_data_stale    {old.m_prepared_data_stale}
    , m_content_hash           {old.m_content_hash}
    , m_authoring_soup         {std::move(old.m_authoring_soup)}
    , m_authoring_soup_source  {std::move(old.m_authoring_soup_source)}
    , m_raytrace               {std::move(old.m_raytrace)}
    , m_pending_raytrace       {std::move(old.m_pending_raytrace)}
    , m_retired_proxy_raytrace {std::move(old.m_retired_proxy_raytrace)}
{
    // Carry the publish flag and clear the source's: a moved-from m_geometry
    // is null, and leaving the source flag set would publish that null to
    // lock-free readers.
    m_geometry_published.store(old.m_geometry_published.exchange(false, std::memory_order_relaxed), std::memory_order_relaxed);
}

Primitive_shape& Primitive_shape::operator=(Primitive_shape&& old) noexcept
{
    if (this != &old) {
        m_element_mappings       = std::move(old.m_element_mappings);
        m_geometry               = std::move(old.m_geometry);
        m_triangle_soup          = std::move(old.m_triangle_soup);
        m_triangle_soup_source   = std::move(old.m_triangle_soup_source);
        m_reloaded_triangle_soup = std::move(old.m_reloaded_triangle_soup);
        m_triangle_soup_counts   = old.m_triangle_soup_counts;
        m_triangle_soup_released = old.m_triangle_soup_released;
        m_prepared_data          = std::move(old.m_prepared_data);
        m_payload_pending        = old.m_payload_pending;
        m_stored_bvh             = std::move(old.m_stored_bvh);
        m_prepared_data_stale    = old.m_prepared_data_stale;
        m_content_hash           = old.m_content_hash;
        m_authoring_soup         = std::move(old.m_authoring_soup);
        m_authoring_soup_source  = std::move(old.m_authoring_soup_source);
        m_raytrace               = std::move(old.m_raytrace);
        m_pending_raytrace       = std::move(old.m_pending_raytrace);
        m_retired_proxy_raytrace = std::move(old.m_retired_proxy_raytrace);
        m_geometry_published.store(old.m_geometry_published.exchange(false, std::memory_order_relaxed), std::memory_order_relaxed);
    }
    return *this;
}

Primitive_shape::Primitive_shape(const std::shared_ptr<erhe::geometry::Geometry>& geometry)
    : m_geometry{geometry}
{
    m_geometry_published.store(m_geometry != nullptr, std::memory_order_release);
}

namespace {

[[nodiscard]] auto get_counts(const std::shared_ptr<Triangle_soup>& triangle_soup) -> Triangle_soup_counts
{
    if (!triangle_soup) {
        return {};
    }
    return Triangle_soup_counts{
        .vertex_count = triangle_soup->get_vertex_count(),
        .index_count  = triangle_soup->get_index_count()
    };
}

class Triangle_soup_reload_counter
{
public:
    std::mutex                      mutex;
    Triangle_soup_reload_statistics statistics;
};

auto get_triangle_soup_reload_counter() -> Triangle_soup_reload_counter&
{
    static Triangle_soup_reload_counter counter;
    return counter;
}

}

Triangle_soup_source::~Triangle_soup_source() noexcept = default;

auto Triangle_soup_source::load_prepared_data(const Triangle_soup&) const -> std::shared_ptr<Prepared_primitive_data>
{
    return {};
}

auto Triangle_soup_source::load_content_hash(const Triangle_soup&) const -> std::optional<erhe::hash::Content_hash>
{
    return {};
}

auto Triangle_soup_source::load_stored_vertex_streams(const Stored_vertex_stream_request&, std::string& out_reason) const -> std::unique_ptr<Stored_vertex_streams>
{
    out_reason = "no stored streams";
    return {};
}

auto Triangle_soup_source::references_file(const std::filesystem::path&) const -> bool
{
    return false;
}

auto get_triangle_soup_reload_statistics() -> Triangle_soup_reload_statistics
{
    Triangle_soup_reload_counter& counter = get_triangle_soup_reload_counter();
    const std::lock_guard<std::mutex> lock{counter.mutex};
    return counter.statistics;
}

Primitive_shape::Primitive_shape(const std::shared_ptr<Triangle_soup>& triangle_soup)
    : m_triangle_soup       {triangle_soup}
    , m_triangle_soup_counts{get_counts(triangle_soup)}
{
}

Primitive_shape::Primitive_shape(const std::shared_ptr<Triangle_soup>& triangle_soup, std::shared_ptr<Prepared_primitive_data> prepared_data)
    : m_triangle_soup       {triangle_soup}
    , m_triangle_soup_counts{get_counts(triangle_soup)}
{
    ERHE_VERIFY(m_triangle_soup);
    if (prepared_data && prepared_data->bvh.has_value()) {
        m_stored_bvh = std::make_unique<erhe::raytrace::Prebuilt_bvh>(std::move(prepared_data->bvh.value()));
        prepared_data->bvh.reset();
    }
    m_prepared_data = std::move(prepared_data);
}

Primitive_shape::Primitive_shape(std::shared_ptr<const Triangle_soup_source> source, const Triangle_soup_counts counts)
    : m_triangle_soup_source  {std::move(source)}
    , m_triangle_soup_counts  {counts}
    , m_triangle_soup_released{true}
    , m_payload_pending       {true}
{
    ERHE_VERIFY(m_triangle_soup_source);
}

Primitive_shape::~Primitive_shape() noexcept
{
}

auto Primitive_shape::is_payload_pending() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_payload_pending;
}

auto Primitive_shape::load_payload() -> bool
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    std::shared_ptr<const Triangle_soup_source> source;
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (!m_payload_pending) {
            return true;
        }
        source = m_triangle_soup_source;
    }
    std::shared_ptr<Triangle_soup> soup = source->load();
    if (!soup) {
        return false; // the source logged why
    }
    const Triangle_soup_counts counts = get_counts(soup);
    if ((counts.vertex_count != m_triangle_soup_counts.vertex_count) || (counts.index_count != m_triangle_soup_counts.index_count)) {
        log_primitive->error(
            "payload load of {}: {} vertices / {} indices, the file listed {} / {} - refused",
            source->describe(), counts.vertex_count, counts.index_count,
            m_triangle_soup_counts.vertex_count, m_triangle_soup_counts.index_count
        );
        return false;
    }
    std::shared_ptr<Prepared_primitive_data> prepared_data = source->load_prepared_data(*soup);
    // The soup was read by this call and is not shared yet: drop the levels
    // of a chain the validation rejected (the loader read them with the soup).
    if (!prepared_data || !prepared_data->lod.has_value()) {
        soup->lod_index_data = std::vector<uint32_t>{};
    }
    if (prepared_data && prepared_data->bvh.has_value()) {
        m_stored_bvh = std::make_unique<erhe::raytrace::Prebuilt_bvh>(std::move(prepared_data->bvh.value()));
        prepared_data->bvh.reset();
    }
    const std::optional<erhe::hash::Content_hash> stored_hash = source->load_content_hash(*soup);
    m_prepared_data = std::move(prepared_data);
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (stored_hash.has_value()) {
        m_content_hash = stored_hash;
    }
    m_triangle_soup          = std::move(soup);
    m_triangle_soup_released = false;
    m_payload_pending        = false;
    return true;
}

auto Primitive_shape::make_geometry() -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return make_geometry_build_locked() != nullptr;
}

auto Primitive_shape::make_geometry_build_locked() -> std::shared_ptr<erhe::geometry::Geometry>
{
    // Fast path: already published. Safe without the state lock - the slot is
    // written exactly once (see m_geometry_published).
    if (m_geometry_published.load(std::memory_order_acquire)) {
        return m_geometry;
    }
    const std::shared_ptr<Triangle_soup> triangle_soup = get_triangle_soup();
    if (!triangle_soup) {
        return {};
    }

    // Authoritative pre-build check under the state lock. m_element_mappings
    // is a state-protected slot (commit_geometry_buffer_mesh() writes it), so
    // the preconditions are asserted here rather than under the build lock
    // alone. They cannot change between here and the publish below: a commit
    // requires a prepare, which requires a published geometry.
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_geometry_published.load(std::memory_order_relaxed)) {
            return m_geometry;
        }
        ERHE_VERIFY(m_element_mappings.triangle_to_mesh_facet.empty());
        ERHE_VERIFY(m_element_mappings.mesh_corner_to_vertex_buffer_index.empty());
    }

    // Build into locals with no state lock held: this is the multi-second
    // part, and nothing on the main thread may wait for it.
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>();
    Element_mappings element_mappings;
    GEO::Mesh& mesh = geometry->get_mesh();

    // Geogram concurrency: mesh_from_triangle_soup (colocate) serializes
    // itself internally on erhe::geometry::geogram_lock();
    // Geometry::process and compute_mesh_tangents are mesh-local and need
    // no lock. A prepared soup carries its colocation (ERHE_mesh_topology):
    // the stored-colocation overload builds the same mesh with no colocate()
    // and no geogram lock.
    const bool stored_colocation_ok =
        m_prepared_data &&
        m_prepared_data->colocation.has_value() &&
        mesh_from_triangle_soup(
            *triangle_soup.get(),
            m_prepared_data->colocation->vertex_points,
            m_prepared_data->colocation->point_count,
            mesh,
            element_mappings
        );
    if (!stored_colocation_ok) {
        if (m_prepared_data && m_prepared_data->colocation.has_value()) {
            log_primitive->warn("make_geometry: the stored colocation was refused - colocating");
        }
        mesh_from_triangle_soup(*triangle_soup.get(), mesh, element_mappings);
    }

    const erhe::dataformat::Attribute_stream tangent_stream = triangle_soup->vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::tangent);
    if (tangent_stream.attribute == nullptr) {
        erhe::geometry::compute_mesh_tangents(mesh, {.orthonormalize = false, .make_facets_flat = false, .texcoord_usage_index = 0});
    }
    geometry->process({.flags =
        erhe::geometry::Geometry::process_flag_connect                       |
        erhe::geometry::Geometry::process_flag_build_edges                   |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids
    });

    // Publish: the mappings and the geometry they index become visible
    // together, and the release store hands both to lock-free readers.
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_geometry_published.load(std::memory_order_relaxed)) {
            return m_geometry; // another path won while we built; drop ours
        }
        m_element_mappings = std::move(element_mappings);
        m_geometry         = std::move(geometry);
        m_geometry_published.store(true, std::memory_order_release);
        return m_geometry;
    }
}

auto Primitive_shape::get_geometry() -> const std::shared_ptr<erhe::geometry::Geometry>&
{
    if (!m_geometry_published.load(std::memory_order_acquire)) {
        make_geometry();
    }
    return m_geometry;
}

auto Primitive_shape::get_geometry_const() const -> const std::shared_ptr<erhe::geometry::Geometry>&
{
    if (!m_geometry_published.load(std::memory_order_acquire)) {
        static const std::shared_ptr<erhe::geometry::Geometry> empty{};
        return empty;
    }
    return m_geometry;
}

auto Primitive_shape::get_raytrace() -> Primitive_raytrace&
{
    return m_raytrace;
}

auto Primitive_shape::get_raytrace() const -> const Primitive_raytrace&
{
    return m_raytrace;
}

auto Primitive_shape::get_triangle_soup() const -> std::shared_ptr<Triangle_soup>
{
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_triangle_soup || !m_triangle_soup_released) {
            return m_triangle_soup;
        }
        std::shared_ptr<Triangle_soup> reloaded = m_reloaded_triangle_soup.lock();
        if (reloaded) {
            return reloaded;
        }
    }

    // Released: read it back once, however many callers ask at the same time.
    const std::lock_guard<std::mutex> reload_lock{m_reload_mutex};
    std::shared_ptr<const Triangle_soup_source> source;
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        std::shared_ptr<Triangle_soup> reloaded = m_reloaded_triangle_soup.lock();
        if (reloaded) {
            return reloaded;
        }
        source = m_triangle_soup_source;
    }
    ERHE_VERIFY(source); // release_triangle_soup() refuses a shape without one

    ERHE_PROFILE_SCOPE("reload triangle soup");
    std::shared_ptr<Triangle_soup> reloaded = source->load();
    if (!reloaded) {
        // A save onto the source file gives the shape a new source
        // (Primitive::rebind_triangle_soup_source()); a reload that captured
        // the old one just before reads through the new one.
        std::shared_ptr<const Triangle_soup_source> current;
        {
            const std::lock_guard<std::mutex> state_lock{m_state_mutex};
            current = m_triangle_soup_source;
        }
        if (current && (current != source)) {
            source   = current;
            reloaded = source->load();
        }
    }
    if (reloaded) {
        const Triangle_soup_counts reloaded_counts = get_counts(reloaded);
        if (
            (reloaded_counts.vertex_count != m_triangle_soup_counts.vertex_count) ||
            (reloaded_counts.index_count  != m_triangle_soup_counts.index_count)
        ) {
            log_primitive->error(
                "triangle soup reload of {}: {} vertices / {} indices, the released soup had {} / {} - refused",
                source->describe(),
                reloaded_counts.vertex_count, reloaded_counts.index_count,
                m_triangle_soup_counts.vertex_count, m_triangle_soup_counts.index_count
            );
            reloaded.reset();
        }
    }
    {
        Triangle_soup_reload_counter& counter = get_triangle_soup_reload_counter();
        const std::lock_guard<std::mutex> lock{counter.mutex};
        if (reloaded) {
            ++counter.statistics.reload_count;
            counter.statistics.reload_bytes += reloaded->vertex_data.size() + (reloaded->index_data.size() * sizeof(uint32_t));
        } else {
            ++counter.statistics.reload_failure_count;
        }
    }
    if (!reloaded) {
        return {};
    }
    log_primitive->trace("triangle soup reloaded: {}", source->describe());
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_reloaded_triangle_soup = reloaded;
    return reloaded;
}

auto Primitive_shape::has_triangle_soup() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_triangle_soup || m_triangle_soup_released;
}

auto Primitive_shape::get_triangle_soup_counts() const -> Triangle_soup_counts
{
    return m_triangle_soup_counts;
}

void Primitive_shape::set_triangle_soup_source(std::shared_ptr<const Triangle_soup_source> source)
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_triangle_soup_source = std::move(source);
}

auto Primitive_shape::get_triangle_soup_source() const -> std::shared_ptr<const Triangle_soup_source>
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_triangle_soup_source;
}

auto Primitive_shape::release_triangle_soup() -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_triangle_soup_released) {
        return true;
    }
    if (!m_triangle_soup || !m_triangle_soup_source) {
        return false;
    }
    m_triangle_soup.reset();
    m_triangle_soup_released = true;
    return true;
}

auto Primitive_shape::detach_triangle_soup_source() -> bool
{
    const std::shared_ptr<Triangle_soup> soup = get_triangle_soup();
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if ((m_triangle_soup_released || m_payload_pending) && !soup) {
        return false;
    }
    if (m_triangle_soup_released) {
        m_triangle_soup          = soup;
        m_triangle_soup_released = false;
    }
    m_triangle_soup_source.reset();
    return true;
}

auto Primitive_shape::is_triangle_soup_released() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_triangle_soup_released;
}

auto Primitive_shape::shares_resident_triangle_soup(const Primitive_shape& other) const -> bool
{
    std::shared_ptr<Triangle_soup> this_soup;
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        this_soup = m_triangle_soup;
    }
    const std::lock_guard<std::mutex> other_state_lock{other.m_state_mutex};
    return this_soup && (this_soup == other.m_triangle_soup);
}

auto Primitive_shape::get_prepared_data() const -> const std::shared_ptr<const Prepared_primitive_data>&
{
    return m_prepared_data;
}

auto Primitive_shape::has_stored_bvh() const -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return static_cast<bool>(m_stored_bvh);
}

namespace {

// The stored LOD chain of `prepared_data` (its level table) with the level
// indices `lod_indices` (the CPU copy the soup or the stored streams carry),
// checked against `vertex_count`.
[[nodiscard]] auto make_stored_lod_chain(
    const Prepared_primitive_data* const prepared_data,
    const std::span<const uint32_t>      lod_indices,
    const std::size_t                    vertex_count
) -> std::optional<Stored_lod_chain>
{
    if ((prepared_data == nullptr) || !prepared_data->lod.has_value()) {
        return std::nullopt;
    }
    Stored_lod_chain stored{
        .settings = prepared_data->lod->settings,
        .chain    = Lod_chain_indices{
            .indices = std::vector<uint32_t>{lod_indices.begin(), lod_indices.end()},
            .levels  = prepared_data->lod->chain.levels
        }
    };
    const std::string reason = stored.chain.indices.empty()
        ? std::string{"no level indices"}
        : validate_stored_lod_chain(stored, vertex_count);
    if (!reason.empty()) {
        log_primitive->warn("stored LOD chain rejected: {} - no chain", reason);
        return std::nullopt;
    }
    return stored;
}

} // anonymous namespace

auto Primitive_shape::load_stored_lod_chain() const -> std::optional<Stored_lod_chain>
{
    if (!m_prepared_data || !m_prepared_data->lod.has_value()) {
        return std::nullopt;
    }
    // A released soup is read back from its source with its levels.
    const std::shared_ptr<Triangle_soup> soup = get_triangle_soup();
    if (!soup) {
        return std::nullopt; // the source logged why
    }
    return make_stored_lod_chain(m_prepared_data.get(), soup->lod_index_data, soup->get_vertex_count());
}

void Primitive_shape::mark_prepared_data_stale()
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_prepared_data_stale = true;
    if (!m_triangle_soup && !m_triangle_soup_source) {
        m_content_hash.reset();
    }
}

auto Primitive_shape::get_content_hash() const -> std::optional<erhe::hash::Content_hash>
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_content_hash;
}

void Primitive_shape::set_content_hash(const erhe::hash::Content_hash& content_hash)
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_content_hash = content_hash;
}

void Primitive_shape::set_authoring_soup(std::shared_ptr<Triangle_soup> resident, std::shared_ptr<const Triangle_soup_source> source)
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_authoring_soup        = std::move(resident);
    m_authoring_soup_source = std::move(source);
}

auto Primitive_shape::has_authoring_soup() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_authoring_soup || m_authoring_soup_source;
}

auto Primitive_shape::get_authoring_triangle_soup() const -> std::shared_ptr<Triangle_soup>
{
    std::shared_ptr<const Triangle_soup_source> source;
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_authoring_soup) {
            return m_authoring_soup;
        }
        source = m_authoring_soup_source;
    }
    return source ? source->load() : std::shared_ptr<Triangle_soup>{};
}

auto Primitive_shape::get_authoring_soup_source() const -> std::shared_ptr<const Triangle_soup_source>
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_authoring_soup_source;
}

void Primitive_shape::rebind_authoring_soup_source(std::shared_ptr<const Triangle_soup_source> source)
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_authoring_soup_source = std::move(source);
}

auto Primitive_shape::is_prepared_data_current() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_prepared_data && !m_prepared_data_stale;
}

auto Primitive_shape::has_raytrace_triangles() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_raytrace.has_raytrace_triangles();
}

auto Primitive_shape::has_real_raytrace() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return has_real_raytrace_state_locked();
}

auto Primitive_shape::has_real_raytrace_state_locked() const -> bool
{
    return m_raytrace.has_raytrace_triangles() && !m_raytrace.is_proxy();
}

auto Primitive_shape::make_raytrace(const GEO::Mesh& mesh) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return make_raytrace_build_locked(mesh);
}

auto Primitive_shape::make_raytrace_build_locked(const GEO::Mesh& mesh) -> bool
{
    // Build aside, install under the state lock: the BVH build is one of the
    // long steps the state lock must never be held across. A mesh with no
    // fill triangles builds to the empty raytrace (no IGeometry), which is the
    // raytrace of that mesh and is installed like any other.
    Primitive_raytrace raytrace{mesh};
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_raytrace = std::move(raytrace);
    return true;
}

auto Primitive_shape::make_raytrace() -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};

    // Ensure geometry and element mappings exists
    const std::shared_ptr<erhe::geometry::Geometry> geometry = make_geometry_build_locked();
    if (!geometry) {
        return false;
    }

    //bool has_element_mappings =
    //    !m_element_mappings.triangle_to_mesh_facet.empty() &&
    //    !m_element_mappings.mesh_corner_to_vertex_buffer_index.empty();

    const std::shared_lock<std::shared_mutex> content_lock = geometry->lock_content_for_read();
    return make_raytrace_build_locked(geometry->get_mesh());
}

auto Primitive_shape::make_soup_raytrace() -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return make_soup_raytrace_build_locked(std::unique_ptr<erhe::raytrace::Prebuilt_bvh>{});
}

auto Primitive_shape::make_prepared_raytrace() -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (has_real_raytrace_state_locked()) {
            return true;
        }
    }
    if (!m_prepared_data || !m_stored_bvh) {
        return false;
    }
    // The stored BVH moves into the build: used or not, it is not kept twice.
    return make_soup_raytrace_build_locked(std::move(m_stored_bvh));
}

auto Primitive_shape::make_soup_raytrace_build_locked(std::unique_ptr<erhe::raytrace::Prebuilt_bvh> stored_bvh) -> bool
{
    // Installing over a raytrace or a pending one would free an IGeometry
    // that Raytrace_primitives or a later commit_real_raytrace() rely on.
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_raytrace.has_raytrace_triangles() || m_pending_raytrace) {
            return has_real_raytrace_state_locked();
        }
    }
    const std::shared_ptr<Triangle_soup> triangle_soup = get_triangle_soup();
    if (!triangle_soup) {
        return false;
    }
    const bool use_stored_bvh = static_cast<bool>(stored_bvh);
    // Built aside with no state lock held, like every raytrace build.
    Primitive_raytrace raytrace{*triangle_soup, std::move(stored_bvh)};
    if (!raytrace.has_raytrace_triangles()) {
        return false;
    }
    if (use_stored_bvh && (raytrace.get_bvh_source() != static_cast<unsigned int>(erhe::raytrace::Bvh_source::prebuilt))) {
        // The parse validated this BVH against the same soup, so the backend
        // refusing it is unexpected; the caller falls back to the deferred
        // raytrace.
        log_primitive->warn(
            "prepared raytrace: stored BVH not used ({}) - falling back to the deferred raytrace",
            raytrace.get_raytrace_geometry()->get_prebuilt_bvh_rejection()
        );
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_raytrace.has_raytrace_triangles() || m_pending_raytrace) {
        return has_real_raytrace_state_locked(); // another path won while we built
    }
    m_raytrace = std::move(raytrace);
    return true;
}

auto Primitive_shape::make_raytrace_proxy(const erhe::math::Aabb& aabb) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_raytrace.has_raytrace_triangles()) {
            return true;
        }
    }
    if (!aabb.is_valid_3d()) {
        return false;
    }
    // 12 triangles, but built aside and installed under the state lock like
    // every other build step, so the sequence is the same everywhere.
    Primitive_raytrace raytrace{aabb};
    if (!raytrace.has_raytrace_triangles()) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_raytrace.has_raytrace_triangles()) {
        return true; // another path won while we built; drop ours
    }
    m_raytrace = std::move(raytrace);
    return true;
}

auto Primitive_shape::prepare_real_raytrace(const std::optional<uint64_t> content_revision) -> bool
{
    // The build lock is what makes this idempotent for a shape shared by many
    // meshes: the second task in blocks here, then sees the first task's
    // result in the authoritative check below and returns without rebuilding.
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (has_real_raytrace_state_locked()) {
            return true;
        }
        if (m_pending_raytrace && !m_pending_raytrace_revision.has_value()) {
            return true; // prepared from the soup by another task, not yet committed
        }
    }
    // The BVH build runs with no state lock held.
    std::unique_ptr<Primitive_raytrace> pending;
    std::optional<uint64_t>             pending_revision;
    const std::shared_ptr<Triangle_soup> soup = (m_full_build_policy == Full_build_policy::on_demand) && !get_geometry_const()
        ? get_triangle_soup()
        : std::shared_ptr<Triangle_soup>{};
    if (soup) {
        pending = std::make_unique<Primitive_raytrace>(*soup, std::unique_ptr<erhe::raytrace::Prebuilt_bvh>{});
    } else {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = make_geometry_build_locked();
        if (!geometry) {
            return false;
        }
        const std::shared_lock<std::shared_mutex> content_lock = geometry->lock_content_for_read();
        pending_revision = geometry->get_content_revision();
        if (content_revision.has_value() && (content_revision != pending_revision)) {
            return true; // edited since the caller took the primitive: the Geometry no longer describes it
        }
        {
            const std::lock_guard<std::mutex> state_lock{m_state_mutex};
            if (m_pending_raytrace && (m_pending_raytrace_revision == pending_revision)) {
                return true; // prepared by another task, not yet committed
            }
            m_pending_raytrace.reset(); // never committed, so no Raytrace_primitive points at it
        }
        pending = std::make_unique<Primitive_raytrace>(geometry->get_mesh());
    }
    if (!pending->has_raytrace_triangles()) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    // Re-check: commit_real_raytrace() runs on the main thread under the state
    // lock only, so it can have landed while we built. Installing a stale
    // second pending would later free an IGeometry that live
    // Raytrace_primitives still point at (see the retirement below).
    if (has_real_raytrace_state_locked() || m_pending_raytrace) {
        return true;
    }
    m_pending_raytrace          = std::move(pending);
    m_pending_raytrace_revision = pending_revision;
    return true;
}

auto Primitive_shape::commit_real_raytrace() -> bool
{
    // State lock only: the main thread's Scene_commit_queue::flush() must
    // never wait for a loader worker's build.
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (!m_pending_raytrace) {
        return false;
    }
    if (m_pending_raytrace_revision.has_value() && (m_pending_raytrace_revision.value() != m_geometry->get_content_revision())) {
        m_pending_raytrace.reset(); // the Geometry was edited after the build read it
        return false;
    }
    if (m_raytrace.has_raytrace_triangles() && m_raytrace.is_proxy() && !m_retired_proxy_raytrace) {
        // Keep the proxy alive: Raytrace_primitives of meshes sharing this
        // shape may still reference its IGeometry until their own deferred
        // task refreshes them (Mesh::update_rt_primitives).
        m_retired_proxy_raytrace = std::make_unique<Primitive_raytrace>(std::move(m_raytrace));
    }
    m_raytrace = std::move(*m_pending_raytrace);
    m_pending_raytrace.reset();
    return true;
}
#pragma endregion Primitive_shape

#pragma region Primitive_render_shape
Primitive_render_shape::Primitive_render_shape(const std::shared_ptr<erhe::geometry::Geometry>& geometry)
    : Primitive_shape{geometry}
{
    // TODO if (geometry->has_corner_normals()) {
        m_normal_style = Normal_style::corner_normals;
    //} else if (geometry->has_point_normals()) {
    //    m_normal_style = Normal_style::point_normals;
    //} else if (geometry->has_polygon_normals()) {
    //    m_normal_style = Normal_style::polygon_normals;
    //} else {
    //    m_normal_style = Normal_style::none;
    //}
}

Primitive_render_shape::Primitive_render_shape(Buffer_mesh&& renderable_mesh)
    : m_normal_style   {Normal_style::corner_normals}
    , m_renderable_mesh{std::move(renderable_mesh)}
{
}

Primitive_render_shape::Primitive_render_shape(const std::shared_ptr<Triangle_soup>& triangle_soup)
    : Primitive_shape{triangle_soup}
    , m_normal_style {Normal_style::corner_normals}
{
}

Primitive_render_shape::Primitive_render_shape(const std::shared_ptr<Triangle_soup>& triangle_soup, std::shared_ptr<Prepared_primitive_data> prepared_data)
    : Primitive_shape{triangle_soup, std::move(prepared_data)}
    , m_normal_style {Normal_style::corner_normals}
{
}

Primitive_render_shape::Primitive_render_shape(std::shared_ptr<const Triangle_soup_source> source, const Triangle_soup_counts counts)
    : Primitive_shape{std::move(source), counts}
    , m_normal_style {Normal_style::corner_normals}
{
}

Primitive_render_shape::Primitive_render_shape(const std::shared_ptr<Triangle_soup>& triangle_soup, Element_mappings&& element_mappings)
    : Primitive_shape{triangle_soup}
    , m_normal_style {Normal_style::corner_normals}
{
    // Set directly rather than through a build: no build produced these, they
    // were composed onto this soup's order from another shape's.
    m_element_mappings = std::move(element_mappings);
}

Primitive_render_shape::Primitive_render_shape(Buffer_mesh&& renderable_mesh, Element_mappings&& element_mappings)
    : m_normal_style   {Normal_style::corner_normals}
    , m_renderable_mesh{std::move(renderable_mesh)}
{
    // Set directly rather than through a build: no build produced these, they
    // were composed onto this mesh's order from the source build's.
    m_element_mappings = std::move(element_mappings);
}

auto Primitive_render_shape::install_stored_build(
    Buffer_mesh&&                            buffer_mesh,
    std::shared_ptr<Prepared_primitive_data> prepared_data,
    std::optional<Primitive_raytrace>&&      raytrace,
    const Base_mesh_build                    base_mesh_build
) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (!m_payload_pending) {
        return false;
    }
    m_renderable_mesh = std::move(buffer_mesh);
    m_base_deferred   = (base_mesh_build == Base_mesh_build::deferred);
    m_prepared_data   = std::move(prepared_data);
    if (raytrace.has_value() && !m_raytrace.has_raytrace_triangles()) {
        m_raytrace = std::move(raytrace.value());
    }
    m_payload_pending = false;
    return true;
}

auto Primitive_render_shape::install_deferred_base_mesh(Buffer_mesh&& descriptor) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_renderable_mesh.index_range(Primitive_mode::polygon_fill).index_count > 0) {
        return false;
    }
    m_renderable_mesh = std::move(descriptor);
    m_base_deferred   = true;
    return true;
}

auto Primitive_render_shape::is_base_deferred() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_base_deferred;
}

auto Primitive_render_shape::prepare_deferred_base_mesh(const Buffer_info& buffer_info) -> bool
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (!m_base_deferred) {
            return false;
        }
        if (m_pending_base_mesh) {
            return true; // staged by another task, not committed yet
        }
    }
    const std::shared_ptr<Triangle_soup> triangle_soup = get_triangle_soup();
    if (!triangle_soup) {
        return false;
    }
    std::optional<Buffer_mesh> buffer_mesh = build_buffer_mesh_from_triangle_soup(*triangle_soup, buffer_info);
    if (!buffer_mesh.has_value()) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_pending_base_mesh = std::make_unique<Buffer_mesh>(std::move(buffer_mesh.value()));
    return true;
}

auto Primitive_render_shape::commit_deferred_base_mesh() -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (!m_pending_base_mesh) {
        return false;
    }
    if (m_base_deferred) {
        m_renderable_mesh = std::move(*m_pending_base_mesh);
        m_base_deferred   = false;
    }
    m_pending_base_mesh.reset();
    return true;
}

auto Primitive_render_shape::claim_base_build_request() -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (!m_base_deferred || m_base_build_requested) {
        return false;
    }
    m_base_build_requested = true;
    return true;
}

auto Primitive_render_shape::has_buffer_mesh_triangles() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_renderable_mesh.index_range(Primitive_mode::polygon_fill).index_count > 0;
}

auto Primitive_render_shape::has_edge_lines() const -> bool
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return has_edge_lines_state_locked();
}

void Primitive_render_shape::set_indexed_edge_lines(std::shared_ptr<const Indexed_edge_lines> indexed_edge_lines)
{
    // Swapped out under the state lock, released after it.
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (indexed_edge_lines) {
            // One edge-line form per mesh, and indices inside the mesh's vertices.
            ERHE_VERIFY(m_renderable_mesh.edge_line_vertex_buffer_range.count == 0);
            ERHE_VERIFY(!m_renderable_mesh.vertex_buffer_ranges.empty());
            ERHE_VERIFY(indexed_edge_lines->get_vertex_count() <= m_renderable_mesh.vertex_buffer_ranges.front().count);
        }
        std::swap(m_renderable_mesh.indexed_edge_lines, indexed_edge_lines);
    }
}

auto Primitive_render_shape::has_edge_lines_state_locked() const -> bool
{
    return m_renderable_mesh.index_range(Primitive_mode::edge_lines).index_count > 0;
}

auto Primitive_render_shape::prepare_geometry_buffer_mesh(
    const Build_info&      build_info,
    const Normal_style     normal_style,
    const std::string_view name,
    const bool             force_rebuild,
    const std::optional<uint64_t> content_revision
) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (!force_rebuild && has_edge_lines_state_locked()) {
            return true; // already committed: needs no Geometry, and may have none
        }
    }
    const std::shared_ptr<erhe::geometry::Geometry> geometry = make_geometry_build_locked();
    if (!geometry) {
        return false;
    }
    std::shared_lock<std::shared_mutex> content_lock     = geometry->lock_content_for_read();
    const uint64_t                      current_revision = geometry->get_content_revision();
    if (content_revision.has_value() && (content_revision.value() != current_revision)) {
        return true; // edited since the caller took the primitive: the Geometry no longer describes it
    }
    {
        const std::lock_guard<std::mutex> state_lock{m_state_mutex};
        if (m_pending_buffer_mesh && (m_pending_buffer_mesh->content_revision == current_revision)) {
            return true; // prepared by another task, not yet committed
        }
        m_pending_buffer_mesh.reset();
        if (!force_rebuild && has_edge_lines_state_locked()) {
            return true; // committed since the first check
        }
    }
    // The buffer mesh build (GPU allocation, polygon fill, edge lines) runs
    // with no state lock held.
    std::unique_ptr<Pending_buffer_mesh> pending = std::make_unique<Pending_buffer_mesh>();
    pending->normal_style     = normal_style;
    pending->content_revision = current_revision;
    const bool ok = build_buffer_mesh(
        pending->buffer_mesh,
        geometry->get_mesh(),
        build_info,
        pending->element_mappings,
        normal_style,
        &pending->optimized_shape,
        name.empty() ? geometry->get_name() : name,
        &content_lock
    );
    if (!ok) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_pending_buffer_mesh || (!force_rebuild && has_edge_lines_state_locked())) {
        // Another path won while we built; drop ours. Under force_rebuild the
        // committed edge lines are exactly what is being rebuilt, so only a
        // pending build (a genuinely newer preparation) wins.
        return true;
    }
    m_pending_buffer_mesh = std::move(pending);
    return true;
}

auto Primitive_render_shape::commit_geometry_buffer_mesh(std::shared_ptr<Primitive_render_shape>& out_optimized_shape) -> bool
{
    // State lock only, and the caller must hold the item host lock: the
    // per-frame readers of get_renderable_mesh() are protected by that lock,
    // not by this one. See doc/erhe/primitive_shape_locking.md.
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (!m_pending_buffer_mesh) {
        return false;
    }
    if (m_pending_buffer_mesh->content_revision != m_geometry->get_content_revision()) {
        m_pending_buffer_mesh.reset(); // the Geometry was edited after the build read it
        return false;
    }
    // Mesh and mappings swap together: they describe one order, so a renderer
    // can never see one beside the other's.
    m_renderable_mesh  = std::move(m_pending_buffer_mesh->buffer_mesh);
    m_base_deferred    = false;
    m_element_mappings = std::move(m_pending_buffer_mesh->element_mappings);
    m_normal_style     = m_pending_buffer_mesh->normal_style;
    // The variant belongs to the Primitive, not to this shape, so it rides the
    // same atomic swap and is handed out here for the caller to attach - which
    // it must do BEFORE the mesh is re-registered with the draw list, since
    // registration bakes the drawn variant's base_vertex and index ranges.
    // Null when optimization is off, which correctly clears any variant built
    // from the pre-finalize soup: that one describes a different build of this
    // primitive, not a reordering of the one just committed.
    out_optimized_shape = std::move(m_pending_buffer_mesh->optimized_shape);
    m_pending_buffer_mesh.reset();
    return true;
}

auto Primitive_render_shape::make_buffer_mesh(
    const Build_info&                        build_info,
    Normal_style                             normal_style,
    std::shared_ptr<Primitive_render_shape>* out_optimized_shape
) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return make_buffer_mesh_build_locked(build_info, normal_style, out_optimized_shape);
}

auto Primitive_render_shape::make_buffer_mesh(const Buffer_info& buffer_info, const Lod_settings* const lod_settings) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    return make_buffer_mesh_build_locked(buffer_info, lod_settings);
}

auto Primitive_render_shape::make_buffer_mesh(const Buffer_info& buffer_info, Lod_chain_indices&& stored_levels) -> bool
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    const std::shared_ptr<Triangle_soup> triangle_soup = get_triangle_soup();
    if (!triangle_soup) {
        return false;
    }
    std::optional<Buffer_mesh> buffer_mesh_opt = build_buffer_mesh_from_triangle_soup(*triangle_soup.get(), buffer_info, std::move(stored_levels));
    if (!buffer_mesh_opt.has_value()) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_renderable_mesh = std::move(buffer_mesh_opt.value());
    m_base_deferred   = false;
    return true;
}

auto Primitive_render_shape::make_buffer_mesh_build_locked(
    const Build_info&                        build_info,
    Normal_style                             normal_style,
    std::shared_ptr<Primitive_render_shape>* out_optimized_shape
) -> bool
{
    if (!m_geometry_published.load(std::memory_order_acquire)) {
        // The overload below takes the same build lock via its own entry
        // point, so it must be called through the *_build_locked() helper.
        return make_buffer_mesh_build_locked(build_info.buffer_info, nullptr);
    }
    // Build into locals and publish under the state lock: m_renderable_mesh
    // and m_element_mappings are state-protected slots.
    Buffer_mesh                         buffer_mesh;
    Element_mappings                    element_mappings;
    std::shared_lock<std::shared_mutex> content_lock = m_geometry->lock_content_for_read();
    const bool ok = build_buffer_mesh(
        buffer_mesh,
        m_geometry->get_mesh(),
        build_info,
        element_mappings,
        normal_style,
        out_optimized_shape,
        m_geometry->get_name(),
        &content_lock
    );
    if (!ok) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_renderable_mesh  = std::move(buffer_mesh);
    m_base_deferred    = false;
    m_element_mappings = std::move(element_mappings);
    m_normal_style     = normal_style;
    return true;
}

auto Primitive_render_shape::get_normal_style() const -> Normal_style
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    return m_normal_style;
}

void Primitive_render_shape::set_normal_style(const Normal_style normal_style)
{
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_normal_style = normal_style;
}

auto Primitive_render_shape::make_buffer_mesh_build_locked(const Buffer_info& buffer_info, const Lod_settings* const lod_settings) -> bool
{
    const std::shared_ptr<Triangle_soup> triangle_soup = get_triangle_soup();
    if (!triangle_soup) {
        return false;
    }
    std::optional<Buffer_mesh> buffer_mesh_opt = build_buffer_mesh_from_triangle_soup(*triangle_soup.get(), buffer_info, lod_settings);
    if (!buffer_mesh_opt.has_value()) {
        return false;
    }
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    m_renderable_mesh = std::move(buffer_mesh_opt.value());
    m_base_deferred   = false;
    return true;
}
#pragma endregion Primitive_render_shape

namespace {

// Captures what a build enqueues instead of uploading it: every allocation
// gets its own pool id (so the lockstep check sees one buffer, offset 0).
class Capturing_buffer_sink
    : public Vertex_buffer_sink
    , public Index_buffer_sink
{
public:
    auto allocate_vertex_buffer_range(const erhe::dataformat::Vertex_stream& vertex_stream, const std::size_t vertex_count) -> Buffer_sink_allocation override
    {
        vertex_data.emplace_back();
        return Buffer_sink_allocation{
            .range = Buffer_range{
                .count        = vertex_count,
                .element_size = vertex_stream.stride,
                .byte_offset  = 0,
                .pool_id      = vertex_data.size() - 1,
                .buffer_id    = 0
            },
            .allocation = {}
        };
    }
    void enqueue_vertex_data(const Buffer_range& buffer_range, std::vector<uint8_t>&& data) override
    {
        vertex_data.at(buffer_range.pool_id) = std::move(data);
    }
    void vertex_writer_ready(Vertex_buffer_writer&) override
    {
    }
    auto allocate_index_buffer_range(const erhe::dataformat::Format index_format, const std::size_t index_count) -> Buffer_sink_allocation override
    {
        return Buffer_sink_allocation{
            .range = Buffer_range{
                .count        = index_count,
                .element_size = erhe::dataformat::get_format_size_bytes(index_format),
                .byte_offset  = 0,
                .pool_id      = 0,
                .buffer_id    = 0
            },
            .allocation = {}
        };
    }
    void enqueue_index_data(const Buffer_range&, std::vector<uint8_t>&& data) override
    {
        index_data = std::move(data);
    }
    void index_writer_ready(Index_buffer_writer&) override
    {
    }

    std::vector<std::vector<uint8_t>> vertex_data;
    std::vector<uint8_t>              index_data;
};

} // anonymous namespace

auto pack_triangle_soup_streams(
    const Triangle_soup&                   triangle_soup,
    const erhe::dataformat::Vertex_format& vertex_format,
    const erhe::dataformat::Format         index_type
) -> std::optional<Packed_vertex_streams>
{
    Capturing_buffer_sink sink;
    const Buffer_info buffer_info{
        .normal_style       = Normal_style::corner_normals,
        .index_type         = index_type,
        .vertex_format      = vertex_format,
        .vertex_buffer_sink = sink,
        .index_buffer_sink  = sink
    };
    const std::optional<Buffer_mesh> buffer_mesh = build_buffer_mesh_from_triangle_soup(triangle_soup, buffer_info);
    if (!buffer_mesh.has_value() || (sink.vertex_data.size() != vertex_format.streams.size())) {
        return std::nullopt;
    }
    return Packed_vertex_streams{
        .streams               = std::move(sink.vertex_data),
        .indices               = std::move(sink.index_data),
        .position_quantization = buffer_mesh->position_quantization,
        .texcoord_quantization = buffer_mesh->texcoord_quantization
    };
}

namespace {

// The index and vertex range allocations of a fill-only build of
// vertex_count / index_count, one atomic multi-pool transaction, and the
// lockstep check of the vertex streams (see below). With `lod_indices`, the
// index allocation holds its indices after the fill range (the LOD levels
// after level 0), and its edge-line data is allocated in the same transaction
// (allocate_lod_edge_lines(), into `out_lod_edge_line_vertices` /
// `out_lod_edge_line_joints`). False when an allocation fails or the streams
// are out of lockstep.
[[nodiscard]] auto allocate_fill_buffer_mesh(
    Buffer_mesh&                   buffer_mesh,
    const Buffer_info&             buffer_info,
    const std::size_t              vertex_count,
    const std::size_t              index_count,
    const Lod_chain_indices* const lod_indices,
    Buffer_range&                  out_lod_edge_line_vertices,
    Buffer_range&                  out_lod_edge_line_joints,
    const char* const              caller
) -> bool
{
    const std::size_t lod_index_count = (lod_indices != nullptr) ? lod_indices->indices.size() : 0;
    out_lod_edge_line_vertices = Buffer_range{};
    out_lod_edge_line_joints   = Buffer_range{};
    {
        // One atomic multi-pool allocation transaction per mesh - see
        // buffer_mesh_allocation_mutex() (primitive_builder.hpp).
        const std::lock_guard<std::mutex> allocation_lock{buffer_mesh_allocation_mutex()};

        Buffer_sink_allocation index_sink_allocation = buffer_info.index_buffer_sink.allocate_index_buffer_range(buffer_info.index_type, index_count + lod_index_count);
        if (index_sink_allocation.range.count == 0) {
            return false;
        }

        buffer_mesh.triangle_fill_indices.primitive_type = Primitive_type::triangles;
        buffer_mesh.triangle_fill_indices.first_index    = 0;
        buffer_mesh.triangle_fill_indices.index_count    = index_count;
        buffer_mesh.index_buffer_range                   = index_sink_allocation.range;
        buffer_mesh.index_allocation                     = std::move(index_sink_allocation.allocation);
        buffer_mesh.vertex_input_key                     = buffer_info.vertex_input_key;

        for (std::size_t i = 0, end = buffer_info.vertex_format.streams.size(); i < end; ++i) {
            const erhe::dataformat::Vertex_stream& stream = buffer_info.vertex_format.streams.at(i);
            Buffer_sink_allocation vertex_sink_allocation = buffer_info.vertex_buffer_sink.allocate_vertex_buffer_range(stream, vertex_count);
            if (vertex_sink_allocation.range.count == 0) {
                return false;
            }
            buffer_mesh.vertex_buffer_ranges.emplace_back(vertex_sink_allocation.range);
            buffer_mesh.vertex_allocations.emplace_back(std::move(vertex_sink_allocation.allocation));
        }
        if (
            (lod_indices != nullptr) &&
            !allocate_lod_edge_lines(buffer_mesh, buffer_info, *lod_indices, out_lod_edge_line_vertices, out_lod_edge_line_joints)
        ) {
            return false;
        }
    }

    // Lockstep invariant: the indirect draw applies a single vertexOffset
    // (computed from stream 0 in Buffer_mesh::base_vertex()) to every vertex
    // binding, so byte_offset / stride and the block index must be identical
    // for all streams of this mesh (see buffer_pool.hpp). If a pool has
    // desynced, refuse the mesh loudly instead of letting the GPU fetch
    // non-position attributes from the wrong offsets (symptom: positions
    // correct, normals / tangents / tex_coords / colors garbage or zero).
    if (!buffer_mesh.vertex_buffer_ranges.empty()) {
        const Buffer_range& range_0     = buffer_mesh.vertex_buffer_ranges.front();
        const std::size_t   base_vertex = range_0.byte_offset / range_0.element_size;
        for (std::size_t stream = 1, stream_end = buffer_mesh.vertex_buffer_ranges.size(); stream < stream_end; ++stream) {
            const Buffer_range& range = buffer_mesh.vertex_buffer_ranges[stream];
            if (
                ((range.byte_offset % range.element_size) != 0)           ||
                ((range.byte_offset / range.element_size) != base_vertex) ||
                (range.buffer_id != range_0.buffer_id)
            ) {
                log_primitive->error(
                    "{}: vertex stream allocations out of lockstep "
                    "(stream 0: pool {} buffer {} byte_offset {} stride {}; "
                    "stream {}: pool {} buffer {} byte_offset {} stride {}) - mesh skipped",
                    caller,
                    range_0.pool_id, range_0.buffer_id, range_0.byte_offset, range_0.element_size,
                    stream,
                    range.pool_id, range.buffer_id, range.byte_offset, range.element_size
                );
                return false;
            }
        }
    }

    return true;
}

// Buffer_mesh::joint_bounding_boxes from the JOINTS_n / WEIGHTS_n of vertex
// data in `format` (one byte pointer per stream), by
// include_joint_influences_in_bounding_boxes(); position_at(vertex) gives
// the vertex's bind-space position. Nothing without JOINTS_0 / WEIGHTS_0.
template <typename Position_at>
void calculate_vertex_data_joint_bounding_boxes(
    const erhe::dataformat::Vertex_format& format,
    const std::span<const uint8_t* const>  stream_data,
    const std::size_t                      vertex_count,
    const Position_at&                     position_at,
    std::vector<erhe::math::Aabb>&         out_boxes
)
{
    out_boxes.clear();
    using erhe::dataformat::Vertex_attribute_usage;
    const erhe::dataformat::Attribute_stream joints_0  = format.find_attribute(Vertex_attribute_usage::joint_indices, 0);
    const erhe::dataformat::Attribute_stream weights_0 = format.find_attribute(Vertex_attribute_usage::joint_weights, 0);
    const erhe::dataformat::Attribute_stream joints_1  = format.find_attribute(Vertex_attribute_usage::joint_indices, 1);
    const erhe::dataformat::Attribute_stream weights_1 = format.find_attribute(Vertex_attribute_usage::joint_weights, 1);
    if ((joints_0.attribute == nullptr) || (weights_0.attribute == nullptr)) {
        return;
    }
    const bool has_set_1    = (joints_1.attribute != nullptr) && (weights_1.attribute != nullptr);
    const bool implicit_sum =
        erhe::dataformat::get_vertex_joint_weights_encoding(&format) == erhe::dataformat::Vertex_joint_weights_encoding::unorm16x3_implicit_sum;
    const auto read = [&format, stream_data](const erhe::dataformat::Attribute_stream& attribute, const std::size_t vertex) -> glm::vec4 {
        const std::size_t stream_index = static_cast<std::size_t>(attribute.stream - format.streams.data());
        const uint8_t*    source       = stream_data[stream_index] + attribute.attribute->offset + (vertex * attribute.stream->stride);
        float value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        erhe::dataformat::convert(source, attribute.attribute->format, &value[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
        return glm::vec4{value[0], value[1], value[2], value[3]};
    };
    const auto read_joints = [&format, stream_data](const erhe::dataformat::Attribute_stream& attribute, const std::size_t vertex) -> GEO::vec4u {
        const std::size_t stream_index = static_cast<std::size_t>(attribute.stream - format.streams.data());
        const uint8_t*    source       = stream_data[stream_index] + attribute.attribute->offset + (vertex * attribute.stream->stride);
        uint32_t value[4] = { 0u, 0u, 0u, 0u };
        erhe::dataformat::convert(source, attribute.attribute->format, &value[0], erhe::dataformat::Format::format_32_vec4_uint, 1.0f);
        return GEO::vec4u{value[0], value[1], value[2], value[3]};
    };
    for (std::size_t vertex = 0; vertex < vertex_count; ++vertex) {
        glm::vec4 w0 = read(weights_0, vertex);
        if (implicit_sum) {
            w0.w = std::max(0.0f, 1.0f - (w0.x + w0.y + w0.z));
        }
        const GEO::vec4u joints_0_value = read_joints(joints_0, vertex);
        const GEO::vec4f weights_0_value{w0.x, w0.y, w0.z, w0.w};
        GEO::vec4u joints_1_value {0, 0, 0, 0};
        GEO::vec4f weights_1_value{0.0f, 0.0f, 0.0f, 0.0f};
        if (has_set_1) {
            const glm::vec4 w1 = read(weights_1, vertex);
            joints_1_value  = read_joints(joints_1, vertex);
            weights_1_value = GEO::vec4f{w1.x, w1.y, w1.z, w1.w};
        }
        include_joint_influences_in_bounding_boxes(
            out_boxes, position_at(vertex), joints_0_value, weights_0_value,
            has_set_1 ? &joints_1_value  : nullptr,
            has_set_1 ? &weights_1_value : nullptr
        );
    }
}

// A soup holds the values of a file, which the sink format may not. A position is
// encoded before it is stored, so one out of range is an error of the caller.
void convert_attribute(
    const uint8_t* const                      src,
    const erhe::dataformat::Format            src_format,
    uint8_t* const                            sink,
    const erhe::dataformat::Vertex_attribute& sink_attribute
)
{
    if (sink_attribute.usage_type == erhe::dataformat::Vertex_attribute_usage::position) {
        erhe::dataformat::convert(src, src_format, sink, sink_attribute.format, 1.0f);
    } else {
        erhe::dataformat::convert_clamped(src, src_format, sink, sink_attribute.format);
    }
}

// The soup build with the LOD levels (and their edge-line data) already in
// `lod_indices` (empty: no chain).
[[nodiscard]] auto build_soup_buffer_mesh(
    const Triangle_soup& triangle_soup,
    const Buffer_info&   buffer_info,
    Lod_chain_indices&   lod_indices
) -> std::optional<Buffer_mesh>
{
    // TODO Use index_type from buffer_info
    //const std::size_t  sink_vertex_stride   = buffer_info.vertex_format.stride();
    const std::size_t      source_vertex_stride  = triangle_soup.vertex_format.streams.front().stride;
    const std::size_t      vertex_count          = triangle_soup.vertex_data.size() / source_vertex_stride;
    const std::size_t      index_count           = triangle_soup.index_data.size();

    Buffer_mesh  buffer_mesh;
    Buffer_range lod_edge_line_vertices{};
    Buffer_range lod_edge_line_joints  {};
    if (
        !allocate_fill_buffer_mesh(
            buffer_mesh, buffer_info, vertex_count, index_count,
            &lod_indices, lod_edge_line_vertices, lod_edge_line_joints,
            "build_buffer_mesh_from_triangle_soup()"
        )
    ) {
        return std::optional<Buffer_mesh>{};
    }
    buffer_mesh.lod_chain = make_lod_chain(buffer_mesh.triangle_fill_indices, lod_indices, lod_edge_line_vertices, lod_edge_line_joints);
    enqueue_lod_edge_lines(buffer_info, lod_indices, lod_edge_line_vertices, lod_edge_line_joints);
    buffer_mesh.has_vertex_colors =
        triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::color, 0).attribute != nullptr;

    const Buffer_range& index_range = buffer_mesh.index_buffer_range;

    // Copy indices to buffer
    if (lod_indices.is_empty()) {
        std::vector<uint8_t> sink_index_data(index_count * index_range.element_size);
        memcpy(sink_index_data.data(), triangle_soup.index_data.data(), index_count * index_range.element_size);
        buffer_info.index_buffer_sink.enqueue_index_data(index_range, std::move(sink_index_data));
    } else {
        // Level 0 is the soup's indices, the levels after it follow, packed
        // into the sink's index format.
        const std::size_t    element_size = index_range.element_size;
        const std::size_t    total_count  = index_count + lod_indices.indices.size();
        std::vector<uint8_t> sink_index_data(total_count * element_size, uint8_t{0});
        for (std::size_t i = 0; i < total_count; ++i) {
            const uint32_t value       = (i < index_count) ? triangle_soup.index_data[i] : lod_indices.indices[i - index_count];
            uint8_t* const destination = sink_index_data.data() + (i * element_size);
            switch (element_size) {
                case 1: {
                    *destination = static_cast<uint8_t>(value);
                    break;
                }
                case 2: {
                    const uint16_t value_16 = static_cast<uint16_t>(value);
                    memcpy(destination, &value_16, sizeof(value_16));
                    break;
                }
                case 4: {
                    memcpy(destination, &value, sizeof(value));
                    break;
                }
                default: {
                    ERHE_FATAL("bad index element size");
                }
            }
        }
        buffer_info.index_buffer_sink.enqueue_index_data(index_range, std::move(sink_index_data));
    }

    // Bounding volume FIRST: the sink position encoding is derived from the AABB,
    // so it has to exist before any vertex is converted. This is a self-contained
    // pass over the SOURCE positions, so moving it here costs nothing.
    const erhe::dataformat::Attribute_stream position = triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::position);
    erhe::math::Point_vector_bounding_volume_source positions{vertex_count};
    if (position.attribute != nullptr) {
        for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
            const uint8_t* src_vertex_data_base = triangle_soup.vertex_data.data();
            const uint8_t* src = src_vertex_data_base + position.attribute->offset + vertex_index * position.stream->stride;
            float pos[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            erhe::dataformat::convert(src, position.attribute->format, &pos[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
            positions.add(pos[0], pos[1], pos[2]);
        }
    }
    erhe::math::calculate_bounding_volume(positions, buffer_mesh.bounding_box, buffer_mesh.bounding_sphere);
    if (position.attribute != nullptr) {
        const uint8_t* const soup_stream_data[1] = { triangle_soup.vertex_data.data() };
        const auto position_at = [&triangle_soup, &position](const std::size_t vertex_index) -> glm::vec3 {
            const uint8_t* src = triangle_soup.vertex_data.data() + position.attribute->offset + (vertex_index * position.stream->stride);
            float pos[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            erhe::dataformat::convert(src, position.attribute->format, &pos[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
            return glm::vec3{pos[0], pos[1], pos[2]};
        };
        calculate_vertex_data_joint_bounding_boxes(triangle_soup.vertex_format, soup_stream_data, vertex_count, position_at, buffer_mesh.joint_bounding_boxes);
    }

    // UV ranges of the affine texcoord channels, for the same reason and in the
    // same order as the bounding volume above: the sink encoding is derived from
    // them, so they have to exist before any vertex is converted. Computed from
    // whichever soup this call was handed - the source soup for a base build, the
    // optimized soup for the optimized re-run - so each Buffer_mesh carries the
    // ranges its own vertices were encoded against.
    for (std::size_t channel = 0; channel < affine_texcoord_channel_count; ++channel) {
        const erhe::dataformat::Attribute_stream source_texcoord = triangle_soup.vertex_format.find_attribute(
            erhe::dataformat::Vertex_attribute_usage::tex_coord, static_cast<unsigned int>(channel)
        );
        if (source_texcoord.attribute == nullptr) {
            continue;
        }
        Texcoord_range& range = buffer_mesh.texcoord_ranges[channel];
        for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
            const uint8_t* src = triangle_soup.vertex_data.data() +
                source_texcoord.attribute->offset +
                vertex_index * source_texcoord.stream->stride;
            float uv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            erhe::dataformat::convert(src, source_texcoord.attribute->format, &uv[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
            if (!std::isfinite(uv[0]) || !std::isfinite(uv[1])) {
                continue;
            }
            range.add(glm::vec2{uv[0], uv[1]});
        }
    }
    const Texcoord_quantization texcoord_quantization = get_texcoord_quantization(buffer_mesh);
    // The affines the vertices below are encoded with, stored for the decoders.
    buffer_mesh.position_quantization = get_position_quantization(buffer_mesh.bounding_box);
    buffer_mesh.texcoord_quantization = texcoord_quantization;

    // Sink encoding. Gated on the SINK format, not the source: this function is
    // also called with a local float3-only format by Primitive_raytrace, whose
    // Cpu_buffer feeds the CPU BVH backends and must stay unquantized.
    const erhe::dataformat::Vertex_position_encoding sink_position_encoding =
        erhe::dataformat::get_vertex_position_encoding(&buffer_info.vertex_format);
    glm::vec3 position_encode_center   {0.0f, 0.0f, 0.0f};
    glm::vec3 position_encode_inv_scale{1.0f, 1.0f, 1.0f};
    if ((sink_position_encoding != erhe::dataformat::Vertex_position_encoding::passthrough) && (buffer_mesh.bounding_box.is_valid_3d())) {
        const glm::vec3 scale     = glm::vec3{buffer_mesh.position_quantization.scale};
        position_encode_center    = glm::vec3{buffer_mesh.position_quantization.offset};
        position_encode_inv_scale = glm::vec3{1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z};
    }

    // Copy and convert vertices to buffer
    for (size_t stream_index = 0, stream_end = buffer_info.vertex_format.streams.size(); stream_index < stream_end; ++stream_index) {
        const erhe::dataformat::Vertex_stream& sink_stream = buffer_info.vertex_format.streams[stream_index];
        std::vector<uint8_t> sink_vertex_data(vertex_count * sink_stream.stride);
        const std::vector<erhe::dataformat::Vertex_attribute>& attributes = sink_stream.attributes;
        uint8_t* sink_vertex_data_base = sink_vertex_data.data();
        const uint8_t* src_vertex_data_base = triangle_soup.vertex_data.data();
        for (std::size_t attribute_index = 0, attribute_index_end = attributes.size(); attribute_index < attribute_index_end; ++attribute_index) {
            const erhe::dataformat::Vertex_attribute& sink_attribute = attributes[attribute_index];
            const erhe::dataformat::Attribute_stream src = triangle_soup.vertex_format.find_attribute(
                sink_attribute.usage_type,
                static_cast<unsigned int>(sink_attribute.usage_index)
            );
            uint8_t* sink_attribute_base = sink_vertex_data_base + sink_attribute.offset;
            // The position attribute of a quantized sink needs the AABB pack applied
            // before conversion. Note convert()'s format_16_vec3_snorm sink case
            // ASSERTS on out-of-range input rather than clamping (unlike write_low3(),
            // which the Primitive_builder path uses), so an unencoded position here is
            // a fatal abort, not a silent squash.
            const bool encode_position =
                (sink_position_encoding != erhe::dataformat::Vertex_position_encoding::passthrough) &&
                (sink_attribute.usage_type == erhe::dataformat::Vertex_attribute_usage::position) &&
                (sink_attribute.usage_index == 0);
            // Loop-invariant, so check it here rather than per vertex.
            // get_vertex_position_encoding() reports snorm16x3_aabb for no other
            // position format, which is what lets the encode branch below write
            // its snorm16 triple straight into the sink.
            ERHE_VERIFY(!encode_position || (sink_attribute.format == erhe::dataformat::Format::format_16_vec3_snorm));
            // Texcoord channels 0 and 1 of a quantized sink are normalized into
            // this mesh's own per-channel UV range - an affine encode, not a pure
            // format conversion. Channel 2 (lightmap) is excluded: it is in
            // [0, 1] by construction and convert() handles it directly.
            const bool encode_texcoord =
                (sink_attribute.usage_type  == erhe::dataformat::Vertex_attribute_usage::tex_coord)  &&
                (sink_attribute.usage_index <  affine_texcoord_channel_count)                        &&
                (sink_attribute.format      == erhe::dataformat::Format::format_16_vec2_unorm);
            // Skinning influences: sorted smallest-last with the indices
            // permuted in lockstep, so both attributes read both sources.
            const bool joint_weights_are_implicit_sum =
                erhe::dataformat::get_vertex_joint_weights_encoding(&buffer_info.vertex_format) ==
                erhe::dataformat::Vertex_joint_weights_encoding::unorm16x3_implicit_sum;
            const bool encode_joint_weights = joint_weights_are_implicit_sum &&
                (sink_attribute.usage_type == erhe::dataformat::Vertex_attribute_usage::joint_weights);
            const bool encode_joint_indices = joint_weights_are_implicit_sum &&
                (sink_attribute.usage_type == erhe::dataformat::Vertex_attribute_usage::joint_indices);
            const erhe::dataformat::Attribute_stream source_joint_indices = (encode_joint_weights || encode_joint_indices)
                ? triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::joint_indices, 0)
                : erhe::dataformat::Attribute_stream{};
            const erhe::dataformat::Attribute_stream source_joint_weights = (encode_joint_weights || encode_joint_indices)
                ? triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::joint_weights, 0)
                : erhe::dataformat::Attribute_stream{};
            // The tangent slot of a quantized sink carries the whole tangent
            // frame as a quaternion, so it reads TWO source attributes.
            const bool encode_tbn =
                (sink_attribute.usage_type == erhe::dataformat::Vertex_attribute_usage::tangent) &&
                (sink_attribute.format     == erhe::dataformat::Format::format_16_vec4_sint);
            const erhe::dataformat::Attribute_stream source_normal = encode_tbn
                ? triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::normal, erhe::dataformat::normal_attribute)
                : erhe::dataformat::Attribute_stream{};
            const glm::length_t texcoord_channel = encode_texcoord
                ? static_cast<glm::length_t>(2 * sink_attribute.usage_index)
                : glm::length_t{0};
            const glm::vec2 texcoord_offset{
                texcoord_quantization.offset[texcoord_channel + 0],
                texcoord_quantization.offset[texcoord_channel + 1]
            };
            const glm::vec2 texcoord_inv_scale{
                1.0f / texcoord_quantization.scale[texcoord_channel + 0],
                1.0f / texcoord_quantization.scale[texcoord_channel + 1]
            };
            // Handled before the has-source split below, because these two sinks
            // read a PAIR of source attributes, not the one `src` resolved to.
            // Missing either leaves the sink zero-filled, which the decoder reads
            // as full influence from the first joint - what an unskinned vertex
            // of a skinned mesh means anyway.
            if (encode_joint_weights || encode_joint_indices) {
                if ((source_joint_indices.attribute != nullptr) && (source_joint_weights.attribute != nullptr)) {
                    for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
                        uint8_t* sink = sink_attribute_base + vertex_index * sink_stream.stride;
                        float indices[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        float weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        erhe::dataformat::convert(
                            src_vertex_data_base + source_joint_indices.attribute->offset + vertex_index * source_joint_indices.stream->stride,
                            source_joint_indices.attribute->format, &indices[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f
                        );
                        erhe::dataformat::convert(
                            src_vertex_data_base + source_joint_weights.attribute->offset + vertex_index * source_joint_weights.stream->stride,
                            source_joint_weights.attribute->format, &weights[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f
                        );
                        const Joint_influences influences = sort_joint_influences(
                            glm::vec4{indices[0], indices[1], indices[2], indices[3]},
                            glm::vec4{weights[0], weights[1], weights[2], weights[3]}
                        );
                        if (encode_joint_indices) {
                            std::memcpy(sink, influences.indices.data(), influences.indices.size());
                        } else {
                            const std::array<uint16_t, 3> quantized = encode_implicit_sum_joint_weights(influences.weights);
                            std::memcpy(sink, quantized.data(), quantized.size() * sizeof(uint16_t));
                        }
                    }
                }
                continue;
            }
            if (src.attribute != nullptr) {
                const uint8_t* src_attribute_base = src_vertex_data_base + src.attribute->offset;
                for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
                    uint8_t* sink = sink_attribute_base + vertex_index * sink_stream.stride;
                    const uint8_t* src_data = src_attribute_base + vertex_index * source_vertex_stride;
                    if (encode_position) {
                        float source_position[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        erhe::dataformat::convert(src_data, src.attribute->format, &source_position[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
                        // Both clamps below propagate NaN, and meshopt_quantizeSnorm()
                        // maps NaN to the AABB's -X/-Y/-Z corner instead of failing.
                        // convert() used to catch that with its own range verify, so
                        // keep the diagnostic here - matching build_vertex_position().
                        ERHE_VERIFY(
                            std::isfinite(source_position[0]) &&
                            std::isfinite(source_position[1]) &&
                            std::isfinite(source_position[2])
                        );
                        const glm::vec3 p{source_position[0], source_position[1], source_position[2]};
                        const glm::vec3 encoded = glm::clamp(
                            (p - position_encode_center) * position_encode_inv_scale,
                            glm::vec3{-1.0f},
                            glm::vec3{ 1.0f}
                        );
                        // Quantize through meshoptimizer rather than convert():
                        // the clamp above makes meshopt_quantizeSnorm() bit-identical
                        // to erhe::dataformat::float_to_snorm16() (same 32767 scale,
                        // same round-half-away-from-zero; they can only differ on
                        // input outside [-1, 1], which the clamp and the finite check
                        // above rule out).
                        const int16_t quantized[3] = {
                            static_cast<int16_t>(meshopt_quantizeSnorm(encoded.x, 16)),
                            static_cast<int16_t>(meshopt_quantizeSnorm(encoded.y, 16)),
                            static_cast<int16_t>(meshopt_quantizeSnorm(encoded.z, 16))
                        };
                        std::memcpy(sink, &quantized[0], sizeof(quantized));
                    } else if (encode_tbn) {
                        float source_tangent[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        float source_normal_value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        erhe::dataformat::convert(src_data, src.attribute->format, &source_tangent[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
                        if (source_normal.attribute != nullptr) {
                            const uint8_t* normal_src = src_vertex_data_base +
                                source_normal.attribute->offset +
                                vertex_index * source_normal.stream->stride;
                            erhe::dataformat::convert(normal_src, source_normal.attribute->format, &source_normal_value[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
                        }
                        const std::array<int16_t, 4> quantized = encode_tbn_quaternion(
                            glm::vec3{source_normal_value[0], source_normal_value[1], source_normal_value[2]},
                            glm::vec4{source_tangent[0], source_tangent[1], source_tangent[2], source_tangent[3]}
                        );
                        std::memcpy(sink, quantized.data(), quantized.size() * sizeof(int16_t));
                    } else if (encode_texcoord) {
                        float source_texcoord[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        erhe::dataformat::convert(src_data, src.attribute->format, &source_texcoord[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
                        // The clamp is what makes this safe for a non-finite or
                        // out-of-range UV: it lands on a range endpoint instead
                        // of wrapping. convert()'s unorm16 sink would assert.
                        const glm::vec2 normalized = glm::clamp(
                            (glm::vec2{source_texcoord[0], source_texcoord[1]} - texcoord_offset) * texcoord_inv_scale,
                            glm::vec2{0.0f},
                            glm::vec2{1.0f}
                        );
                        const uint16_t quantized[2] = {
                            static_cast<uint16_t>(meshopt_quantizeUnorm(normalized.x, 16)),
                            static_cast<uint16_t>(meshopt_quantizeUnorm(normalized.y, 16))
                        };
                        std::memcpy(sink, &quantized[0], sizeof(quantized));
                    } else {
                        convert_attribute(src_data, src.attribute->format, sink, sink_attribute);
                    }
                }
            } else if (encode_tbn) {
                // No source tangent, but a source normal may still be there - and
                // the encoder derives an arbitrary orthogonal tangent from it,
                // which is a usable frame. Converting a zero vec4 into the sint
                // sink instead would store a quaternion nobody encoded.
                for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
                    uint8_t* sink = sink_attribute_base + vertex_index * sink_stream.stride;
                    float source_normal_value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    if (source_normal.attribute != nullptr) {
                        const uint8_t* normal_src = src_vertex_data_base +
                            source_normal.attribute->offset +
                            vertex_index * source_normal.stream->stride;
                        erhe::dataformat::convert(normal_src, source_normal.attribute->format, &source_normal_value[0], erhe::dataformat::Format::format_32_vec4_float, 1.0f);
                    }
                    const std::array<int16_t, 4> quantized = encode_tbn_quaternion(
                        glm::vec3{source_normal_value[0], source_normal_value[1], source_normal_value[2]},
                        glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}
                    );
                    std::memcpy(sink, quantized.data(), quantized.size() * sizeof(int16_t));
                }
            } else {
                const float src_data[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
                    uint8_t* sink = sink_attribute_base + vertex_index * sink_stream.stride;
                    erhe::dataformat::convert(src_data, erhe::dataformat::Format::format_32_vec4_float, sink, sink_attribute.format, 1.0f);
                }
            }
        }
        buffer_info.vertex_buffer_sink.enqueue_vertex_data(
            buffer_mesh.vertex_buffer_ranges[stream_index],
            std::move(sink_vertex_data)
        );
    }

    return buffer_mesh;
}

} // anonymous namespace

auto extract_soup_lod_vertex_data(const Triangle_soup& triangle_soup) -> Lod_vertex_data
{
    const std::size_t              stride       = triangle_soup.vertex_format.streams.front().stride;
    const std::size_t              vertex_count = triangle_soup.vertex_data.size() / stride;
    const std::span<const uint8_t> soup_stream{triangle_soup.vertex_data.data(), triangle_soup.vertex_data.size()};
    return extract_lod_vertex_data(
        std::span<const std::span<const uint8_t>>{&soup_stream, 1},
        triangle_soup.vertex_format,
        triangle_soup.vertex_format,
        vertex_count
    );
}

auto generate_soup_lod_chain(const Triangle_soup& triangle_soup, const Lod_settings& settings, const Piece_partition* const partition, Mesh_pieces* const pieces) -> Lod_chain_indices
{
    const Lod_vertex_data lod_vertices = extract_soup_lod_vertex_data(triangle_soup);
    return generate_lod_chain(lod_vertices.get_input(), triangle_soup.index_data, settings, partition, pieces);
}

auto build_buffer_mesh_from_triangle_soup(
    const Triangle_soup& triangle_soup,
    const Buffer_info&   buffer_info,
    const Lod_settings*  lod_settings
) -> std::optional<Buffer_mesh>
{
    // The LOD levels, over the soup's own vertices (a soup is one stream);
    // their indices follow level 0 in the same index allocation.
    Lod_chain_indices lod_indices{};
    if (lod_settings != nullptr) {
        const Lod_vertex_data lod_vertices = extract_soup_lod_vertex_data(triangle_soup);
        lod_indices = generate_lod_chain(lod_vertices.get_input(), triangle_soup.index_data, *lod_settings);
        if (buffer_info.edge_line_vertex_stream != nullptr) {
            build_lod_edge_lines(lod_vertices.get_input(), lod_indices);
        }
    }
    return build_soup_buffer_mesh(triangle_soup, buffer_info, lod_indices);
}

auto build_buffer_mesh_from_triangle_soup(
    const Triangle_soup& triangle_soup,
    const Buffer_info&   buffer_info,
    Lod_chain_indices&&  stored_levels
) -> std::optional<Buffer_mesh>
{
    Lod_chain_indices lod_indices = std::move(stored_levels);
    if (!lod_indices.is_empty() && (buffer_info.edge_line_vertex_stream != nullptr)) {
        const Lod_vertex_data lod_vertices = extract_soup_lod_vertex_data(triangle_soup);
        build_lod_edge_lines(lod_vertices.get_input(), lod_indices);
    }
    return build_soup_buffer_mesh(triangle_soup, buffer_info, lod_indices);
}

auto Primitive_shape::get_mesh_facet_from_triangle(const erhe::raytrace::IGeometry* geometry, const uint32_t triangle) const -> GEO::index_t
{
    if (geometry == nullptr) {
        return GEO::NO_INDEX;
    }
    // State lock only: this is a per-frame main-thread read on the hover path.
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    if (m_raytrace.get_raytrace_geometry().get() == geometry) {
        return m_raytrace.get_mesh_facet_from_triangle(triangle);
    }
    if (m_retired_proxy_raytrace && (m_retired_proxy_raytrace->get_raytrace_geometry().get() == geometry)) {
        return m_retired_proxy_raytrace->get_mesh_facet_from_triangle(triangle);
    }
    return GEO::NO_INDEX;
}

auto Primitive_shape::get_element_mappings() const -> const Element_mappings&
{
    return m_element_mappings;
}

namespace {

[[nodiscard]] auto get_prebuilt_bvh_bytes(const erhe::raytrace::Prebuilt_bvh& bvh) -> std::size_t
{
    return
        (bvh.nodes.capacity() * sizeof(erhe::raytrace::Bvh_node_record)) +
        (bvh.tinybvh_nodes.capacity() * sizeof(erhe::raytrace::Tinybvh_node_record)) +
        (bvh.primitive_ids.capacity() * sizeof(uint32_t));
}

}

void Primitive_shape::add_memory_statistics(Shape_memory_statistics& out, std::unordered_set<const void*>& counted) const
{
    const std::lock_guard<std::mutex> build_lock{m_build_mutex};
    const std::lock_guard<std::mutex> state_lock{m_state_mutex};
    ++out.shape_count;
    if (m_geometry_published.load(std::memory_order_acquire) && m_geometry && counted.insert(m_geometry.get()).second) {
        ++out.geometry_count;
    }
    // A released soup counts while a reload of it is held by some caller.
    const std::shared_ptr<Triangle_soup> resident_soup = m_triangle_soup ? m_triangle_soup : m_reloaded_triangle_soup.lock();
    if (resident_soup && counted.insert(resident_soup.get()).second) {
        ++out.triangle_soup_count;
        out.triangle_soup_vertex_bytes += resident_soup->vertex_data.capacity();
        out.triangle_soup_index_bytes  += resident_soup->index_data.capacity() * sizeof(uint32_t);
        out.triangle_soup_lod_index_bytes += resident_soup->lod_index_data.capacity() * sizeof(uint32_t);
    }
    // Counted once per source: the optimized variant shares the render
    // shape's soup and source.
    if (m_triangle_soup_released && counted.insert(m_triangle_soup_source.get()).second) {
        ++out.triangle_soup_released_count;
    }
    out.element_mapping_bytes +=
        (m_element_mappings.triangle_to_mesh_facet            .capacity() * sizeof(uint32_t)) +
        (m_element_mappings.mesh_corner_to_vertex_buffer_index.capacity() * sizeof(uint32_t)) +
        (m_element_mappings.mesh_vertex_to_vertex_buffer_index.capacity() * sizeof(uint32_t));
    if (m_prepared_data && counted.insert(m_prepared_data.get()).second) {
        ++out.prepared_data_count;
        if (m_prepared_data->colocation.has_value()) {
            out.prepared_colocation_bytes += m_prepared_data->colocation->vertex_points.capacity() * sizeof(uint32_t);
        }
        if (m_prepared_data->bvh.has_value()) {
            out.prepared_bvh_bytes += get_prebuilt_bvh_bytes(m_prepared_data->bvh.value());
        }
    }
    if (m_stored_bvh) {
        out.stored_bvh_bytes += get_prebuilt_bvh_bytes(*m_stored_bvh);
    }
    m_raytrace.add_memory_statistics(out, counted);
    if (m_pending_raytrace) {
        m_pending_raytrace->add_memory_statistics(out, counted);
    }
    if (m_retired_proxy_raytrace) {
        m_retired_proxy_raytrace->add_memory_statistics(out, counted);
    }
}

/////////////////////////


Primitive::Primitive() = default;

Primitive::Primitive(const Primitive&) = default;
Primitive::Primitive(Primitive&&) noexcept = default;
Primitive& Primitive::operator=(const Primitive&) = default;
Primitive& Primitive::operator=(Primitive&&) noexcept = default;

Primitive::~Primitive() noexcept = default;

Primitive::Primitive(const std::shared_ptr<Triangle_soup>& triangle_soup)
    : render_shape{std::make_shared<Primitive_render_shape>(triangle_soup)}
{
}

Primitive::Primitive(const std::shared_ptr<Triangle_soup>& triangle_soup, std::shared_ptr<Prepared_primitive_data> prepared_data)
    : render_shape{std::make_shared<Primitive_render_shape>(triangle_soup, std::move(prepared_data))}
{
}

Primitive::Primitive(Buffer_mesh&& renderable_mesh)
    : render_shape{std::make_shared<Primitive_render_shape>(std::move(renderable_mesh))}
{
}

Primitive::Primitive(std::shared_ptr<const Triangle_soup_source> source, const Triangle_soup_counts counts)
    : render_shape{std::make_shared<Primitive_render_shape>(std::move(source), counts)}
{
}

auto Primitive::load_payload() -> bool
{
    return !render_shape || render_shape->load_payload();
}

void Primitive::rebind_triangle_soup_source(const std::shared_ptr<const Triangle_soup_source>& source)
{
    if (!render_shape) {
        return;
    }
    const std::shared_ptr<const Triangle_soup_source> old_source = render_shape->get_triangle_soup_source();
    if (optimized_render_shape && old_source && (optimized_render_shape->get_triangle_soup_source() == old_source)) {
        optimized_render_shape->set_triangle_soup_source(source);
    }
    render_shape->set_triangle_soup_source(source);
}

auto Primitive::detach_triangle_soup_source() -> bool
{
    if (!render_shape) {
        return true;
    }
    const std::shared_ptr<const Triangle_soup_source> old_source = render_shape->get_triangle_soup_source();
    if (optimized_render_shape && old_source && (optimized_render_shape->get_triangle_soup_source() == old_source)) {
        if (!optimized_render_shape->detach_triangle_soup_source()) {
            return false;
        }
    }
    return render_shape->detach_triangle_soup_source();
}

Primitive::Primitive(const std::shared_ptr<erhe::geometry::Geometry>& geometry)
    : render_shape{std::make_shared<Primitive_render_shape>(geometry)}
{
}

Primitive::Primitive(
    const std::shared_ptr<erhe::geometry::Geometry>& geometry,
    const Build_info&                                build_info,
    const Normal_style                               normal_style
)
    : render_shape{std::make_shared<Primitive_render_shape>(geometry)}
{
    const bool ok = make_renderable_mesh(build_info, normal_style);
    ERHE_VERIFY(ok);
}

Primitive::Primitive(
    const std::shared_ptr<erhe::geometry::Geometry>& render_geometry,
    const std::shared_ptr<erhe::geometry::Geometry>& collision_geometry
)
    : render_shape   {std::make_shared<Primitive_render_shape>(render_geometry)}
    , collision_shape{std::make_shared<Primitive_shape>(collision_geometry)}
{
    ERHE_VERIFY(render_geometry);
    ERHE_VERIFY(collision_geometry);
    ERHE_VERIFY(render_geometry != collision_geometry);
}

auto Primitive::has_renderable_triangles() const -> bool
{
    return render_shape ? render_shape->has_buffer_mesh_triangles() : false;
}

auto Primitive::has_raytrace_triangles() const -> bool
{
    if (render_shape && render_shape->has_raytrace_triangles()) {
        return true;
    }
    if (collision_shape && collision_shape->has_raytrace_triangles()) {
        return true;
    }
    return false;
}

auto Primitive::make_geometry() const -> bool
{
    if (render_shape) {
        if (render_shape->make_geometry()) {
            return true;
        }
    }
    if (collision_shape) {
        if (collision_shape->make_geometry()) {
            return true;
        }
    }
    return false;
}

auto Primitive::make_raytrace_proxy() const -> bool
{
    const std::shared_ptr<Primitive_shape> shape = get_shape_for_raytrace();
    if (!shape) {
        return false;
    }
    if (shape->has_raytrace_triangles()) {
        return true;
    }
    return shape->make_raytrace_proxy(get_bounding_box());
}

auto Primitive::has_real_raytrace() const -> bool
{
    const std::shared_ptr<Primitive_shape> shape = get_shape_for_raytrace();
    return shape && shape->has_real_raytrace();
}

auto Primitive::make_raytrace() const -> bool
{
    if (collision_shape) {
        if (collision_shape->has_raytrace_triangles()) {
            return true;
        }
        if (collision_shape->make_raytrace()) {
            return true;
        }
    }
    if (render_shape) {
        if (render_shape->has_raytrace_triangles()) {
            return true;
        }
        if (render_shape->make_raytrace()) {
            return true;
        }
    }
    return false;
}

auto Primitive::make_soup_raytrace() const -> bool
{
    const std::shared_ptr<Primitive_shape> shape = get_shape_for_raytrace();
    return shape && shape->make_soup_raytrace();
}

auto Primitive::make_renderable_mesh(const Build_info& build_info, const Normal_style normal_style) -> bool
{
    std::shared_ptr<Primitive_render_shape> optimized;

    if (!render_shape) {
        return false;
    }
    if (render_shape->has_buffer_mesh_triangles()) {
        return true;
    }
    // The variant is published here, together with the build it describes, and
    // only once it is complete - make_buffer_mesh() leaves it null unless the
    // whole optimized build succeeded.
    //
    // Assigned only when there IS one. make_buffer_mesh() also has a path that
    // never reaches the geometry builder at all (no Geometry published yet, so
    // it falls back to the triangle-soup build), and an unconditional assign
    // would let that path silently drop a variant somebody else attached -
    // outside the publish/retire discipline the rest of this file protects.
    // The primitive's own LOD request decides whether the optimized variant
    // gets a chain; the caller's build info is shared between primitives.
    const bool lod_differs = (build_info.lod_settings != lod_settings);
    std::optional<Build_info> lod_build_info{};
    if (lod_differs) {
        lod_build_info.emplace(build_info);
        lod_build_info->lod_settings = lod_settings;
    }
    if (!render_shape->make_buffer_mesh(lod_differs ? lod_build_info.value() : build_info, normal_style, &optimized)) {
        return false;
    }
    if (optimized) {
        publish_optimized_render_shape(std::move(optimized));
    }
    return true;
}

auto Primitive::release_triangle_soup() -> bool
{
    if (!render_shape) {
        return false;
    }
    const std::shared_ptr<const Triangle_soup_source> source = render_shape->get_triangle_soup_source();
    if (!source) {
        return false;
    }
    // The optimized variant of a prepared primitive is built over the same
    // core soup; it is released with the render shape and reads back from the
    // same source.
    if (optimized_render_shape && optimized_render_shape->shares_resident_triangle_soup(*render_shape)) {
        optimized_render_shape->set_triangle_soup_source(source);
        static_cast<void>(optimized_render_shape->release_triangle_soup());
    }
    return render_shape->release_triangle_soup();
}

auto Primitive::is_prepared() const -> bool
{
    return render_shape && (render_shape->get_prepared_data() != nullptr);
}

auto Primitive::has_on_demand_full_build() const -> bool
{
    return is_prepared() || (render_shape && (render_shape->get_full_build_policy() == Full_build_policy::on_demand));
}

auto Primitive::make_prepared_optimized_render_shape(const Buffer_info& buffer_info, const Lod_settings* const requested_lod_settings) const -> std::shared_ptr<Primitive_render_shape>
{
    ERHE_PROFILE_FUNCTION();

    if (!is_prepared() || !buffer_info.optimize_meshes || (buffer_info.optimized_vertex_format == nullptr)) {
        return {};
    }
    // The same Buffer_info make_prepared_meshes() builds the variant with.
    const Buffer_info optimized_buffer_info{
        .normal_style       = buffer_info.normal_style,
        .index_type         = buffer_info.index_type,
        .vertex_format      = *buffer_info.optimized_vertex_format,
        .vertex_buffer_sink = buffer_info.vertex_buffer_sink,
        .index_buffer_sink  = buffer_info.index_buffer_sink,
        .vertex_input_key   = buffer_info.optimized_vertex_input_key,
        // The LOD levels' edge lines (build_lod_edge_lines()).
        .edge_line_vertex_stream = (requested_lod_settings != nullptr) ? buffer_info.edge_line_vertex_stream : nullptr,
        .edge_line_joint_stream  = (requested_lod_settings != nullptr) ? buffer_info.edge_line_joint_stream  : nullptr
    };
    const bool                                        released = render_shape->is_triangle_soup_released();
    const std::shared_ptr<const Triangle_soup_source> source   = render_shape->get_triangle_soup_source();
    const std::shared_ptr<Triangle_soup>              core     = render_shape->get_triangle_soup();
    if (!core) {
        return {};
    }
    std::shared_ptr<Primitive_render_shape> optimized = std::make_shared<Primitive_render_shape>(core, Element_mappings{});
    // A stored chain made with the requested settings is used as it is (its
    // edge lines are built from its indices); any other request generates.
    const std::shared_ptr<const Prepared_primitive_data>& prepared_data = render_shape->get_prepared_data();
    const bool use_stored_chain =
        (requested_lod_settings != nullptr) &&
        prepared_data && prepared_data->lod.has_value() &&
        render_shape->is_prepared_data_current() &&
        (prepared_data->lod->settings == *requested_lod_settings);
    std::optional<Stored_lod_chain> stored_chain = use_stored_chain ? render_shape->load_stored_lod_chain() : std::optional<Stored_lod_chain>{};
    // The pieces describe the stored core and its stored chain: applied with
    // that chain, or without one when none is generated over the core.
    const bool apply_pieces = prepared_data && prepared_data->pieces.has_value() && render_shape->is_prepared_data_current();
    if (stored_chain.has_value()) {
        if (!optimized->make_buffer_mesh(optimized_buffer_info, std::move(stored_chain->chain))) {
            return {};
        }
        if (apply_pieces) {
            apply_mesh_pieces(optimized->get_mutable_renderable_mesh(), prepared_data->pieces.value());
        }
    } else {
        // A stored chain that does not read back builds no chain rather than
        // a generated one: a stored chain is never replaced by simplification
        // on the device that loaded it.
        const Lod_settings* const generate_settings = use_stored_chain ? nullptr : requested_lod_settings;
        if (!optimized->make_buffer_mesh(optimized_buffer_info, generate_settings)) {
            return {};
        }
        if (generate_settings != nullptr) {
            log_lod_chain(get_name(), optimized->get_renderable_mesh().lod_chain);
        } else if (apply_pieces && !prepared_data->lod.has_value()) {
            apply_mesh_pieces(optimized->get_mutable_renderable_mesh(), prepared_data->pieces.value());
        }
    }
    if (released && source) {
        // As release_triangle_soup(): the variant reads back from the same
        // source instead of keeping the read-back soup resident.
        optimized->set_triangle_soup_source(source);
        static_cast<void>(optimized->release_triangle_soup());
    }
    return optimized;
}

namespace {

// One stored variant enqueued as it is: the ranges allocated as the soup
// build allocates them, the bytes moved into the sinks.
[[nodiscard]] auto build_stored_buffer_mesh(
    Stored_vertex_variant&&      variant,
    std::vector<uint8_t>&&       indices,
    const Stored_vertex_streams& stored,
    const erhe::math::Aabb&      bounding_box,
    const erhe::math::Sphere&            bounding_sphere,
    const std::vector<erhe::math::Aabb>& joint_bounding_boxes,
    const Buffer_info&                   buffer_info,
    const Lod_chain_indices*             lod_indices,
    const Mesh_pieces*                   pieces
) -> std::optional<Buffer_mesh>
{
    if (variant.streams.size() != buffer_info.vertex_format.streams.size()) {
        return std::optional<Buffer_mesh>{};
    }
    Buffer_mesh  buffer_mesh;
    Buffer_range no_lod_edge_line_vertices{};
    Buffer_range no_lod_edge_line_joints  {};
    if (
        !allocate_fill_buffer_mesh(
            buffer_mesh, buffer_info, stored.vertex_count, stored.index_count,
            lod_indices, no_lod_edge_line_vertices, no_lod_edge_line_joints,
            "stored vertex streams build"
        )
    ) {
        return std::optional<Buffer_mesh>{};
    }
    if ((lod_indices != nullptr) && !lod_indices->is_empty()) {
        // The stored chain's levels follow level 0 in the index allocation,
        // in the sink's index format (no edge-line stream here: the levels'
        // edge lines are built with the primitive's full build).
        buffer_mesh.lod_chain = make_lod_chain(buffer_mesh.triangle_fill_indices, *lod_indices, Buffer_range{}, Buffer_range{});
        const std::size_t element_size = buffer_mesh.index_buffer_range.element_size;
        const std::size_t level_0_size = indices.size();
        indices.resize(level_0_size + (lod_indices->indices.size() * element_size));
        uint8_t* destination = indices.data() + level_0_size;
        for (const uint32_t value : lod_indices->indices) {
            switch (element_size) {
                case 2: {
                    const uint16_t value_16 = static_cast<uint16_t>(value);
                    memcpy(destination, &value_16, sizeof(value_16));
                    break;
                }
                case 4: {
                    memcpy(destination, &value, sizeof(value));
                    break;
                }
                default: {
                    ERHE_FATAL("bad index element size");
                }
            }
            destination += element_size;
        }
    }
    buffer_mesh.has_vertex_colors     = stored.has_vertex_colors;
    buffer_mesh.bounding_box          = bounding_box;
    buffer_mesh.bounding_sphere       = bounding_sphere;
    buffer_mesh.joint_bounding_boxes  = joint_bounding_boxes;
    buffer_mesh.position_quantization = stored.position_quantization;
    buffer_mesh.texcoord_quantization = stored.texcoord_quantization;
    if (pieces != nullptr) {
        apply_mesh_pieces(buffer_mesh, *pieces);
    }
    buffer_info.index_buffer_sink.enqueue_index_data(buffer_mesh.index_buffer_range, std::move(indices));
    for (std::size_t i = 0, end = variant.streams.size(); i < end; ++i) {
        buffer_info.vertex_buffer_sink.enqueue_vertex_data(buffer_mesh.vertex_buffer_ranges[i], std::move(variant.streams[i]));
    }
    return buffer_mesh;
}

} // anonymous namespace

namespace {

// The base Buffer_mesh of a deferred base variant: what the decoders and the
// bounds readers read from it, no buffers.
[[nodiscard]] auto make_base_descriptor(const Buffer_mesh& optimized, const std::size_t base_vertex_input_key) -> Buffer_mesh
{
    Buffer_mesh descriptor;
    descriptor.bounding_box          = optimized.bounding_box;
    descriptor.bounding_sphere       = optimized.bounding_sphere;
    descriptor.joint_bounding_boxes  = optimized.joint_bounding_boxes;
    descriptor.texcoord_ranges       = optimized.texcoord_ranges;
    descriptor.position_quantization = optimized.position_quantization;
    descriptor.texcoord_quantization = optimized.texcoord_quantization;
    descriptor.has_vertex_colors     = optimized.has_vertex_colors;
    descriptor.vertex_input_key      = base_vertex_input_key;
    return descriptor;
}

} // anonymous namespace

auto Primitive::make_stored_meshes(const Build_info& build_info, const Base_mesh_build base_mesh_build, std::string& out_reason) -> Stored_build_result
{
    ERHE_PROFILE_FUNCTION();

    if (!render_shape || !render_shape->is_payload_pending()) {
        out_reason = "payload not deferred";
        return Stored_build_result::declined;
    }
    const std::shared_ptr<const Triangle_soup_source> source = render_shape->get_triangle_soup_source();
    if (!source) {
        out_reason = "no source";
        return Stored_build_result::declined;
    }
    const Buffer_info& buffer_info = build_info.buffer_info;
    const bool         optimize    = buffer_info.optimize_meshes && (buffer_info.optimized_vertex_format != nullptr);
    const Stored_vertex_stream_request request{
        .base_format      = &buffer_info.vertex_format,
        .optimized_format = optimize ? buffer_info.optimized_vertex_format : nullptr,
        .index_type       = buffer_info.index_type,
        .encoding_version = vertex_encoding_version
    };
    std::unique_ptr<Stored_vertex_streams> stored = source->load_stored_vertex_streams(request, out_reason);
    if (!stored) {
        return Stored_build_result::declined;
    }
    const Triangle_soup_counts counts = render_shape->get_triangle_soup_counts();
    if ((stored->vertex_count != counts.vertex_count) || (stored->index_count != counts.index_count)) {
        out_reason = "counts differ";
        return Stored_build_result::declined;
    }

    // The bounds the soup build computes, from the same float positions.
    erhe::math::Point_vector_bounding_volume_source positions{stored->vertex_count};
    for (std::size_t i = 0; i < stored->vertex_count; ++i) {
        positions.add(stored->positions_xyz[(3 * i) + 0], stored->positions_xyz[(3 * i) + 1], stored->positions_xyz[(3 * i) + 2]);
    }
    erhe::math::Aabb   bounding_box{};
    erhe::math::Sphere bounding_sphere{};
    erhe::math::calculate_bounding_volume(positions, bounding_box, bounding_sphere);
    // The joint bounds the soup build computes: weights and joints from the
    // base streams (read also when the base variant stays deferred).
    std::vector<erhe::math::Aabb> joint_bounding_boxes;
    {
        std::vector<const uint8_t*> base_stream_data;
        for (const std::vector<uint8_t>& stream : stored->base.streams) {
            base_stream_data.push_back(stream.data());
        }
        if (base_stream_data.size() == buffer_info.vertex_format.streams.size()) {
            const std::vector<float>& positions_xyz = stored->positions_xyz;
            const auto position_at = [&positions_xyz](const std::size_t vertex) -> glm::vec3 {
                return glm::vec3{positions_xyz[(3 * vertex) + 0], positions_xyz[(3 * vertex) + 1], positions_xyz[(3 * vertex) + 2]};
            };
            calculate_vertex_data_joint_bounding_boxes(buffer_info.vertex_format, base_stream_data, stored->vertex_count, position_at, joint_bounding_boxes);
        }
    }

    // The raytrace before the indices move into the sinks.
    std::optional<Primitive_raytrace>        raytrace;
    std::shared_ptr<Prepared_primitive_data> prepared_data = stored->prepared_data;
    if (prepared_data && prepared_data->bvh.has_value()) {
        std::unique_ptr<erhe::raytrace::Prebuilt_bvh> bvh = std::make_unique<erhe::raytrace::Prebuilt_bvh>(std::move(prepared_data->bvh.value()));
        prepared_data->bvh.reset();
        const std::span<const uint32_t> indices{reinterpret_cast<const uint32_t*>(stored->indices.data()), stored->index_count};
        raytrace.emplace(std::span<const float>{stored->positions_xyz}, indices, bounding_box, bounding_sphere, std::move(bvh));
        if (!raytrace->has_raytrace_triangles() || (raytrace->get_bvh_source() != static_cast<unsigned int>(erhe::raytrace::Bvh_source::prebuilt))) {
            // As make_prepared_raytrace(): the caller takes the proxy +
            // deferred raytrace path.
            log_primitive->warn("stored vertex streams: stored BVH not used - falling back to the deferred raytrace");
            raytrace.reset();
        }
    }
    stored->positions_xyz = std::vector<float>{};

    std::optional<Buffer_mesh> optimized_mesh;
    if (stored->optimized.has_value()) {
        const Buffer_info optimized_buffer_info{
            .normal_style       = buffer_info.normal_style,
            .index_type         = buffer_info.index_type,
            .vertex_format      = *buffer_info.optimized_vertex_format,
            .vertex_buffer_sink = buffer_info.vertex_buffer_sink,
            .index_buffer_sink  = buffer_info.index_buffer_sink,
            .vertex_input_key   = buffer_info.optimized_vertex_input_key
        };
        // The stored LOD chain (ERHE_mesh_lod), used as it is.
        const std::optional<Stored_lod_chain> stored_chain = make_stored_lod_chain(prepared_data.get(), stored->lod_indices, stored->vertex_count);
        std::vector<uint8_t> optimized_indices = stored->indices; // both variants upload the shared indices
        optimized_mesh = build_stored_buffer_mesh(
            std::move(stored->optimized.value()), std::move(optimized_indices), *stored, bounding_box, bounding_sphere, joint_bounding_boxes, optimized_buffer_info,
            stored_chain.has_value() ? &stored_chain->chain : nullptr,
            (prepared_data && prepared_data->pieces.has_value()) ? &prepared_data->pieces.value() : nullptr
        );
        if (!optimized_mesh.has_value()) {
            return Stored_build_result::failed;
        }
    }
    // A deferred base variant (only beside a built optimized one) is a
    // descriptor: its streams are dropped unread by the GPU.
    const Base_mesh_build base_build = (optimized_mesh.has_value() && (base_mesh_build == Base_mesh_build::deferred))
        ? Base_mesh_build::deferred
        : Base_mesh_build::at_load;
    std::optional<Buffer_mesh> base_mesh = (base_build == Base_mesh_build::deferred)
        ? std::optional<Buffer_mesh>{make_base_descriptor(optimized_mesh.value(), buffer_info.vertex_input_key)}
        : build_stored_buffer_mesh(std::move(stored->base), std::move(stored->indices), *stored, bounding_box, bounding_sphere, joint_bounding_boxes, buffer_info, nullptr, nullptr);
    if (!base_mesh.has_value()) {
        return Stored_build_result::failed;
    }
    const bool has_stored_chain = optimized_mesh.has_value() && !optimized_mesh->lod_chain.is_empty();
    const std::optional<Lod_settings> stored_lod_settings = (prepared_data && prepared_data->lod.has_value())
        ? std::optional<Lod_settings>{prepared_data->lod->settings}
        : std::optional<Lod_settings>{};
    if (!render_shape->install_stored_build(std::move(base_mesh.value()), std::move(prepared_data), std::move(raytrace), base_build)) {
        out_reason = "payload loaded meanwhile";
        return Stored_build_result::declined;
    }
    if (optimized_mesh.has_value() && !optimized_render_shape) {
        publish_optimized_render_shape(std::make_shared<Primitive_render_shape>(std::move(optimized_mesh.value()), Element_mappings{}));
    }
    // The stored chain is the primitive's LOD request (a chain is made on
    // request only; the file carries the request with it). Without the
    // optimized variant the request is kept, as request_lod_generation()
    // keeps it with mesh optimization off; a chain that did not read back
    // leaves the primitive without a request.
    if (stored_lod_settings.has_value() && (has_stored_chain || !optimize)) {
        // lod_settings is main-thread state (no lock); written here on a loader
        // worker because the load builds the primitive before it is shared: the
        // scene insert follows the build phase (editor gltf.cpp load jobs), like
        // the optimized variant this call publishes.
        lod_settings = stored_lod_settings;
    }
    return Stored_build_result::built;
}

auto Primitive::make_prepared_optimized_buffer_mesh(Primitive_render_shape& optimized, const Buffer_info& optimized_buffer_info) -> bool
{
    // The stored LOD chain (ERHE_mesh_lod), used as it is: the variant is
    // the core packed with the levels after level 0, no simplification. The
    // stored chain is the primitive's LOD request (a chain is made on request
    // only; the file carries the request with it).
    const std::shared_ptr<const Prepared_primitive_data>& prepared_data = render_shape->get_prepared_data();
    if (!prepared_data || !prepared_data->lod.has_value()) {
        if (!optimized.make_buffer_mesh(optimized_buffer_info)) {
            return false;
        }
        if (prepared_data && prepared_data->pieces.has_value()) {
            apply_mesh_pieces(optimized.get_mutable_renderable_mesh(), prepared_data->pieces.value());
        }
        return true;
    }
    std::optional<Stored_lod_chain> stored_chain = render_shape->load_stored_lod_chain();
    if (!stored_chain.has_value()) {
        return optimized.make_buffer_mesh(optimized_buffer_info); // load_stored_lod_chain() logged why; the pieces describe the chain's levels
    }
    if (!optimized.make_buffer_mesh(optimized_buffer_info, std::move(stored_chain->chain))) {
        return false;
    }
    if (prepared_data->pieces.has_value()) {
        apply_mesh_pieces(optimized.get_mutable_renderable_mesh(), prepared_data->pieces.value());
    }
    // lod_settings is main-thread state (no lock); written here on a loader
    // worker because the load builds the primitive before it is shared: the
    // scene insert follows the build phase (editor gltf.cpp load jobs), like
    // the optimized variant this call publishes.
    lod_settings = stored_chain->settings;
    return true;
}

auto Primitive::make_prepared_meshes(const Build_info& build_info, const Base_mesh_build base_mesh_build) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (!is_prepared()) {
        return false;
    }
    if (!render_shape->has_triangle_soup()) {
        return false;
    }
    // A deferred base variant: only the optimized variant is built, beside a
    // descriptor base mesh (Base_mesh_build). A repeat call (the synchronous
    // finalize pass) finds the descriptor and builds no base either.
    const Buffer_info& deferred_info = build_info.buffer_info;
    const bool can_defer_base = deferred_info.optimize_meshes && (deferred_info.optimized_vertex_format != nullptr);
    if (render_shape->is_base_deferred() || (can_defer_base && (base_mesh_build == Base_mesh_build::deferred) && !render_shape->has_buffer_mesh_triangles())) {
        if (!optimized_render_shape) {
            const Buffer_info optimized_buffer_info{
                .normal_style       = deferred_info.normal_style,
                .index_type         = deferred_info.index_type,
                .vertex_format      = *deferred_info.optimized_vertex_format,
                .vertex_buffer_sink = deferred_info.vertex_buffer_sink,
                .index_buffer_sink  = deferred_info.index_buffer_sink,
                .vertex_input_key   = deferred_info.optimized_vertex_input_key
            };
            const std::shared_ptr<Triangle_soup> core = render_shape->get_triangle_soup();
            if (!core) {
                return false;
            }
            std::shared_ptr<Primitive_render_shape> optimized = std::make_shared<Primitive_render_shape>(core, Element_mappings{});
            if (!make_prepared_optimized_buffer_mesh(*optimized, optimized_buffer_info)) {
                return false;
            }
            static_cast<void>(render_shape->install_deferred_base_mesh(make_base_descriptor(optimized->get_renderable_mesh(), deferred_info.vertex_input_key)));
            publish_optimized_render_shape(std::move(optimized));
        }
        static_cast<void>(render_shape->make_prepared_raytrace());
        return true;
    }
    // Base: the fill-only soup build (no Geometry is published, so this is the
    // soup path of make_buffer_mesh()). Each step reads the soup only when it
    // builds, so a repeat call on a built primitive whose soup was released
    // (release_triangle_soup()) reads nothing back.
    if (!render_shape->has_buffer_mesh_triangles()) {
        if (!render_shape->make_buffer_mesh(build_info.buffer_info)) {
            return false;
        }
    }

    // Optimized variant: the core already is in meshoptimizer order, so the
    // variant is the core packed into the optimized vertex format - the same
    // Buffer_info make_optimized_render_shape() builds its variant with.
    const Buffer_info& buffer_info = build_info.buffer_info;
    if (buffer_info.optimize_meshes && (buffer_info.optimized_vertex_format != nullptr) && !optimized_render_shape) {
        const Buffer_info optimized_buffer_info{
            .normal_style       = buffer_info.normal_style,
            .index_type         = buffer_info.index_type,
            .vertex_format      = *buffer_info.optimized_vertex_format,
            .vertex_buffer_sink = buffer_info.vertex_buffer_sink,
            .index_buffer_sink  = buffer_info.index_buffer_sink,
            .vertex_input_key   = buffer_info.optimized_vertex_input_key
        };
        const std::shared_ptr<Triangle_soup> core = render_shape->get_triangle_soup();
        if (!core) {
            return false;
        }
        std::shared_ptr<Primitive_render_shape> optimized = std::make_shared<Primitive_render_shape>(core, Element_mappings{});
        if (make_prepared_optimized_buffer_mesh(*optimized, optimized_buffer_info)) {
            publish_optimized_render_shape(std::move(optimized));
        } else {
            log_primitive->warn("prepared mesh: the optimized buffer mesh did not build; rendering the source build");
        }
    } else if (!buffer_info.optimize_meshes && render_shape->get_prepared_data()->lod.has_value()) {
        // No variant to carry the chain: the request is kept, as
        // request_lod_generation() keeps it with mesh optimization off.
        // lod_settings is main-thread state (no lock); written here on a loader
        // worker because the load builds the primitive before it is shared: the
        // scene insert follows the build phase (editor gltf.cpp load jobs), like
        // the optimized variant this call publishes.
        lod_settings = render_shape->get_prepared_data()->lod->settings;
    }

    // Real raytrace from the stored BVH; without one the caller takes the
    // proxy + deferred raytrace path.
    static_cast<void>(render_shape->make_prepared_raytrace());
    return true;
}

void Primitive::publish_optimized_render_shape(std::shared_ptr<Primitive_render_shape> shape)
{
    if (optimization_hold_count > 0) {
        // A live edit is addressing the base variant in place; a shape built
        // from pre-edit data must not become visible beside it. Drop the shape
        // (its GPU ranges retire through ~Buffer_mesh) and leave the variant
        // absent - the edit's end queues a fresh optimization.
        return;
    }
    optimized_render_shape = std::move(shape);
}

void Primitive::release_optimization_hold()
{
    ERHE_VERIFY(optimization_hold_count > 0);
    --optimization_hold_count;
}

auto Primitive::make_renderable_mesh(const Buffer_info& buffer_info) const -> bool
{
    if (!render_shape) {
        return false;
    }
    return render_shape->make_buffer_mesh(buffer_info);
}

auto Primitive::get_render_shape(const Mesh_variant variant) const -> const std::shared_ptr<Primitive_render_shape>&
{
    switch (variant) {
        case Mesh_variant::original:  return render_shape;
        case Mesh_variant::optimized: return optimized_render_shape;
        default: {
            ERHE_FATAL("Bad mesh variant");
        }
    }
}

auto Primitive::has_renderable_mesh(const Mesh_variant variant) const -> bool
{
    return static_cast<bool>(get_render_shape(variant));
}

auto Primitive::get_resolved_renderable_mesh(
    const Mesh_variant  preference,
    const Primitive_mode primitive_mode
) const -> std::pair<Mesh_variant, const Buffer_mesh*>
{
    // Resolve and fetch in one step. A caller that asked "is the optimized
    // build there?" and then fetched it separately could have the answer go
    // stale in between - aborting on the fetch, or silently dropping the
    // primitive from a pass.
    if ((preference == Mesh_variant::optimized) && optimized_render_shape) {
        // The optimized build carries FILL TRIANGLES ONLY - welding merges
        // corners across facets, which is exactly what edge lines, corner
        // points, centroid points and the expanded solid-wireframe copy are
        // built per-facet to avoid. Preferring it for one of those modes would
        // hand the caller an empty range, and every caller reads that as "this
        // primitive has nothing to draw" and skips it - edge lines would simply
        // disappear. So the preference only applies to a mode the optimized
        // build actually has; everything else resolves to the original, which
        // has them all.
        const Buffer_mesh& optimized_mesh = optimized_render_shape->get_renderable_mesh();
        if (optimized_mesh.index_range(primitive_mode).index_count > 0) {
            return {Mesh_variant::optimized, &optimized_mesh};
        }
    }
    if (!render_shape) {
        return {Mesh_variant::original, nullptr};
    }
    return {Mesh_variant::original, &render_shape->get_renderable_mesh()};
}

auto Primitive::get_renderable_mesh(const Mesh_variant variant) const -> const Buffer_mesh*
{
    const std::shared_ptr<Primitive_render_shape>& shape = get_render_shape(variant);
    if (!shape) {
        return nullptr;
    }
    return &shape->get_renderable_mesh();
}

static std::string Primitive__get_name__empty{};

auto Primitive::get_name() const -> std::string_view
{
    const std::shared_ptr<erhe::geometry::Geometry>& render_geometry    = render_shape ? render_shape->get_geometry_const() : std::shared_ptr<erhe::geometry::Geometry>{};
    const std::shared_ptr<erhe::geometry::Geometry>& collision_geometry = collision_shape ? collision_shape->get_geometry_const() : std::shared_ptr<erhe::geometry::Geometry>{};
    return
        render_geometry    ? render_geometry   ->get_name() :
        collision_geometry ? collision_geometry->get_name() : Primitive__get_name__empty;
}

auto Primitive::get_bounding_box() const -> erhe::math::Aabb
{
    erhe::math::Aabb bounding_box{};
    if (render_shape) {
        // Either build's bounding box would do - welding and reordering do not
        // move vertices - but the source one is always there.
        bounding_box.include(render_shape->get_renderable_mesh().bounding_box);
    }
    if (collision_shape) {
        bounding_box.include(collision_shape->get_raytrace().get_raytrace_mesh().bounding_box);
    }
    return bounding_box;
}

auto Primitive::get_shape_for_raytrace() const -> std::shared_ptr<Primitive_shape>
{
    ERHE_VERIFY(collision_shape || render_shape );
    return collision_shape ? collision_shape : render_shape;

    // TODO Should this version be considered?
    //
    // if (collision_shape && collision_shape->has_raytrace_triangles()) {
    //     return collision_shape;
    // }
    // if (render_shape && render_shape->has_raytrace_triangles()) {
    //     return render_shape;
    // }
}

} // namespace erhe::primitive
