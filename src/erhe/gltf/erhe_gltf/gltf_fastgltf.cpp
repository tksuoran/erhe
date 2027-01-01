// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "gltf_fastgltf.hpp"
#include "gltf_animation.hpp"
#include "gltf_check.hpp"
#include "gltf_curve.hpp"
#include "gltf_item_flags.hpp"
#include "gltf_log.hpp"
#include "gltf_uid.hpp"
#include "gltf_uri.hpp"
#include "image_reduction_cache.hpp"
#include "image_transfer.hpp"

#include "erhe_buffer/ibuffer.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_file/file.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_graphics/image_loader.hpp"
#include "erhe_utility/memory_budget.hpp"
#include "erhe_file/positional_file_reader.hpp"
#include "erhe_graphics/ktx2_container.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_task/task.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_log/log_glm.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/prepared_primitive.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_primitive/stored_vertex_streams.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_raytrace/prebuilt_bvh.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_string.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/point_instancer.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_time/timer.hpp"

#include "erhe_verify/verify.hpp"

#include <simdjson.h>
#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/types.hpp>

#include <fmt/ranges.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "mikktspace/mikktspace.hpp"

#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <map>
#include <set>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <string_view>
#include <string>
#include <unordered_set>
#include <variant>
#include <vector>

using erhe::geometry::Mesh_info;
using erhe::geometry::get_mesh_info;

namespace erhe::gltf {

// glTF extras carriers for erhe-specific Material property fields that do not
// have a standard glTF representation: bxdf_model (when not isotropic and
// not unlit -- unlit rides on KHR_materials_unlit), use_circular_brushed
// _metal, circular_brushed_metal_texgen_mode, use_aniso_control, and the
// per-axis roughness_y. Round-trip preservation is import-extras-read +
// export-extras-write keyed on the glTF material index.
class Material_extras
{
public:
    std::optional<float>                                   roughness_y;
    std::optional<erhe::primitive::Bxdf_model>             bxdf_model;
    std::optional<erhe::primitive::Material_blending_mode> blending_mode;
    std::optional<bool>                                    use_circular_brushed_metal;
    std::optional<erhe::primitive::Texgen_mode>            circular_brushed_metal_texgen_mode;
    std::optional<bool>                                    use_aniso_control;
};

[[nodiscard]] auto bxdf_model_to_c_str(erhe::primitive::Bxdf_model model) -> const char*
{
    switch (model) {
        case erhe::primitive::Bxdf_model::unlit:                    return "unlit";
        case erhe::primitive::Bxdf_model::isotropic_brdf:           return "isotropic_brdf";
        case erhe::primitive::Bxdf_model::anisotropic_brdf:         return "anisotropic_brdf";
        case erhe::primitive::Bxdf_model::anisotropic_slope:        return "anisotropic_slope";
        case erhe::primitive::Bxdf_model::anisotropic_engine_ready: return "anisotropic_engine_ready";
        case erhe::primitive::Bxdf_model::leaf:                     return "leaf";
    }
    return "isotropic_brdf";
}

[[nodiscard]] auto bxdf_model_from_string(std::string_view s) -> std::optional<erhe::primitive::Bxdf_model>
{
    if (s == "unlit")                    return erhe::primitive::Bxdf_model::unlit;
    if (s == "isotropic_brdf")           return erhe::primitive::Bxdf_model::isotropic_brdf;
    if (s == "anisotropic_brdf")         return erhe::primitive::Bxdf_model::anisotropic_brdf;
    if (s == "anisotropic_slope")        return erhe::primitive::Bxdf_model::anisotropic_slope;
    if (s == "anisotropic_engine_ready") return erhe::primitive::Bxdf_model::anisotropic_engine_ready;
    if (s == "leaf")                     return erhe::primitive::Bxdf_model::leaf;
    return std::nullopt;
}

// Material_blending_mode <-> string mappings for the extras carrier.
// Only the modes that glTF's alphaMode cannot represent need to round-trip
// through extras (multiply, add, subtract, screen_door). The OPAQUE / MASK
// / BLEND counterparts use the standard alphaMode field instead.
[[nodiscard]] auto blending_mode_to_c_str(erhe::primitive::Material_blending_mode mode) -> const char*
{
    switch (mode) {
        case erhe::primitive::Material_blending_mode::opaque:      return "opaque";
        case erhe::primitive::Material_blending_mode::alpha_blend: return "alpha_blend";
        case erhe::primitive::Material_blending_mode::multiply:    return "multiply";
        case erhe::primitive::Material_blending_mode::add:         return "add";
        case erhe::primitive::Material_blending_mode::subtract:    return "subtract";
        case erhe::primitive::Material_blending_mode::screen_door: return "screen_door";
        case erhe::primitive::Material_blending_mode::alpha_test:  return "alpha_test";
    }
    return "opaque";
}

[[nodiscard]] auto blending_mode_from_string(std::string_view s) -> std::optional<erhe::primitive::Material_blending_mode>
{
    if (s == "opaque")      return erhe::primitive::Material_blending_mode::opaque;
    if (s == "alpha_blend") return erhe::primitive::Material_blending_mode::alpha_blend;
    if (s == "multiply")    return erhe::primitive::Material_blending_mode::multiply;
    if (s == "add")         return erhe::primitive::Material_blending_mode::add;
    if (s == "subtract")    return erhe::primitive::Material_blending_mode::subtract;
    if (s == "screen_door") return erhe::primitive::Material_blending_mode::screen_door;
    if (s == "alpha_test")  return erhe::primitive::Material_blending_mode::alpha_test;
    return std::nullopt;
}

[[nodiscard]] auto texgen_mode_to_c_str(const erhe::primitive::Texgen_mode mode) -> const char*
{
    return erhe::primitive::get_identifier(mode);
}

[[nodiscard]] auto texgen_mode_from_string(const std::string_view s) -> std::optional<erhe::primitive::Texgen_mode>
{
    return erhe::primitive::parse_texgen_mode(s);
}

[[nodiscard]] auto texture_channel_to_c_str(const erhe::primitive::Texture_channel channel) -> const char*
{
    switch (channel) {
        case erhe::primitive::Texture_channel::r   : return "r";
        case erhe::primitive::Texture_channel::g   : return "g";
        case erhe::primitive::Texture_channel::b   : return "b";
        case erhe::primitive::Texture_channel::a   : return "a";
        case erhe::primitive::Texture_channel::none: return "none";
    }
    return "r";
}

[[nodiscard]] auto texture_channel_from_string(const std::string_view s) -> std::optional<erhe::primitive::Texture_channel>
{
    if (s == "r")    return erhe::primitive::Texture_channel::r;
    if (s == "g")    return erhe::primitive::Texture_channel::g;
    if (s == "b")    return erhe::primitive::Texture_channel::b;
    if (s == "a")    return erhe::primitive::Texture_channel::a;
    if (s == "none") return erhe::primitive::Texture_channel::none;
    return std::nullopt;
}

[[nodiscard]] auto detail_blend_noise_space_to_c_str(const erhe::primitive::Detail_blend_noise_space space) -> const char*
{
    switch (space) {
        case erhe::primitive::Detail_blend_noise_space::world: return "world";
        case erhe::primitive::Detail_blend_noise_space::node : return "node";
    }
    return "node";
}

[[nodiscard]] auto detail_blend_noise_space_from_string(const std::string_view s) -> std::optional<erhe::primitive::Detail_blend_noise_space>
{
    if (s == "world") return erhe::primitive::Detail_blend_noise_space::world;
    if (s == "node")  return erhe::primitive::Detail_blend_noise_space::node;
    return std::nullopt;
}

[[nodiscard]] auto normalmap_encoding_to_c_str(erhe::primitive::Normalmap_encoding encoding) -> const char*
{
    switch (encoding) {
        case erhe::primitive::Normalmap_encoding::right_handed_three_channel : return "right_handed_three_channel";
        case erhe::primitive::Normalmap_encoding::right_handed_two_channel_ga: return "right_handed_two_channel_ga";
        case erhe::primitive::Normalmap_encoding::left_handed_three_channel  : return "left_handed_three_channel";
        case erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga : return "left_handed_two_channel_ga";
        case erhe::primitive::Normalmap_encoding::right_handed_two_channel_rg: return "right_handed_two_channel_rg";
        case erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg : return "left_handed_two_channel_rg";
    }
    return "right_handed_three_channel";
}

[[nodiscard]] auto normalmap_encoding_from_string(std::string_view s) -> std::optional<erhe::primitive::Normalmap_encoding>
{
    if (s == "right_handed_three_channel")  return erhe::primitive::Normalmap_encoding::right_handed_three_channel;
    if (s == "right_handed_two_channel_ga") return erhe::primitive::Normalmap_encoding::right_handed_two_channel_ga;
    if (s == "left_handed_three_channel")   return erhe::primitive::Normalmap_encoding::left_handed_three_channel;
    if (s == "left_handed_two_channel_ga")  return erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga;
    if (s == "right_handed_two_channel_rg") return erhe::primitive::Normalmap_encoding::right_handed_two_channel_rg;
    if (s == "left_handed_two_channel_rg")  return erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg;
    return std::nullopt;
}

constexpr glm::mat4 mat4_yup_from_zup{
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f,-1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f
};

[[nodiscard]] auto is_float(const fastgltf::Accessor& accessor)
{
    switch (accessor.componentType) {
        case fastgltf::ComponentType::Invalid      : return false;
        case fastgltf::ComponentType::Byte         : return accessor.normalized;
        case fastgltf::ComponentType::UnsignedByte : return accessor.normalized;
        case fastgltf::ComponentType::Short        : return accessor.normalized;
        case fastgltf::ComponentType::UnsignedShort: return accessor.normalized;
        case fastgltf::ComponentType::Int          : return accessor.normalized;
        case fastgltf::ComponentType::UnsignedInt  : return accessor.normalized;
        case fastgltf::ComponentType::Float        : return true;
        case fastgltf::ComponentType::Double       : return true;
        default: return false;
    }
}

[[nodiscard]] auto c_str(erhe::dataformat::Vertex_attribute_usage usage_type) -> const char*
{
    using namespace erhe::dataformat;
    switch (usage_type) {
        case Vertex_attribute_usage::position     : return "position";
        case Vertex_attribute_usage::tangent      : return "tangent";
        case Vertex_attribute_usage::bitangent    : return "bitangent";
        case Vertex_attribute_usage::normal       : return "normal";
        case Vertex_attribute_usage::color        : return "color";
        case Vertex_attribute_usage::joint_indices: return "joint_indices";
        case Vertex_attribute_usage::joint_weights: return "joint_weights";
        case Vertex_attribute_usage::tex_coord    : return "tex_coord";
        default: {
            ERHE_FATAL("bad vertex usage");
            return "?";
        }
    }
}

[[nodiscard]] auto c_str(fastgltf::ComponentType value) -> const char*;

// Returns Format::format_undefined when the accessor cannot be expressed as an
// erhe vertex attribute format; the caller is expected to drop the primitive.
auto to_erhe_attribute(const fastgltf::Accessor& accessor) -> erhe::dataformat::Format
{
    using namespace erhe::dataformat;
    switch (accessor.type) {
        case fastgltf::AccessorType::Scalar: {
            switch (accessor.componentType) {
                case fastgltf::ComponentType::Byte         : return accessor.normalized ? Format::format_8_scalar_snorm  : Format::format_8_scalar_sint;
                case fastgltf::ComponentType::UnsignedByte : return accessor.normalized ? Format::format_8_scalar_unorm  : Format::format_8_scalar_uint;
                case fastgltf::ComponentType::Short        : return accessor.normalized ? Format::format_16_scalar_snorm : Format::format_16_scalar_sint;
                case fastgltf::ComponentType::UnsignedShort: return accessor.normalized ? Format::format_16_scalar_unorm : Format::format_16_scalar_uint;
                case fastgltf::ComponentType::Int          : return accessor.normalized ? Format::format_32_scalar_float : Format::format_32_scalar_sint;
                case fastgltf::ComponentType::UnsignedInt  : return accessor.normalized ? Format::format_32_scalar_float : Format::format_32_scalar_uint;
                case fastgltf::ComponentType::Float        : return Format::format_32_scalar_float;
                default: break;
            }
            break;
        }
        case fastgltf::AccessorType::Vec2: {
            switch (accessor.componentType) {
                case fastgltf::ComponentType::Byte         : return accessor.normalized ? Format::format_8_vec2_snorm  : Format::format_8_vec2_sint;
                case fastgltf::ComponentType::UnsignedByte : return accessor.normalized ? Format::format_8_vec2_unorm  : Format::format_8_vec2_uint;
                case fastgltf::ComponentType::Short        : return accessor.normalized ? Format::format_16_vec2_snorm : Format::format_16_vec2_sint;
                case fastgltf::ComponentType::UnsignedShort: return accessor.normalized ? Format::format_16_vec2_unorm : Format::format_16_vec2_uint;
                case fastgltf::ComponentType::Int          : return accessor.normalized ? Format::format_32_vec2_float : Format::format_32_vec2_sint;
                case fastgltf::ComponentType::UnsignedInt  : return accessor.normalized ? Format::format_32_vec2_float : Format::format_32_vec2_uint;
                case fastgltf::ComponentType::Float        : return Format::format_32_vec2_float;
                default: break;
            }
            break;
        }
        case fastgltf::AccessorType::Vec3:{
            switch (accessor.componentType) {
                case fastgltf::ComponentType::Byte         : return accessor.normalized ? Format::format_8_vec3_snorm  : Format::format_8_vec3_sint;
                case fastgltf::ComponentType::UnsignedByte : return accessor.normalized ? Format::format_8_vec3_unorm  : Format::format_8_vec3_uint;
                case fastgltf::ComponentType::Short        : return accessor.normalized ? Format::format_16_vec3_snorm : Format::format_16_vec3_sint;
                case fastgltf::ComponentType::UnsignedShort: return accessor.normalized ? Format::format_16_vec3_unorm : Format::format_16_vec3_uint;
                case fastgltf::ComponentType::Int          : return accessor.normalized ? Format::format_32_vec3_float : Format::format_32_vec3_sint;
                case fastgltf::ComponentType::UnsignedInt  : return accessor.normalized ? Format::format_32_vec3_float : Format::format_32_vec3_uint;
                case fastgltf::ComponentType::Float        : return Format::format_32_vec3_float;
                default: break;
            }
            break;
        }
        case fastgltf::AccessorType::Vec4: {
            switch (accessor.componentType) {
                case fastgltf::ComponentType::Byte         : return accessor.normalized ? Format::format_8_vec4_snorm  : Format::format_8_vec4_sint;
                case fastgltf::ComponentType::UnsignedByte : return accessor.normalized ? Format::format_8_vec4_unorm  : Format::format_8_vec4_uint;
                case fastgltf::ComponentType::Short        : return accessor.normalized ? Format::format_16_vec4_snorm : Format::format_16_vec4_sint;
                case fastgltf::ComponentType::UnsignedShort: return accessor.normalized ? Format::format_16_vec4_unorm : Format::format_16_vec4_uint;
                case fastgltf::ComponentType::Int          : return accessor.normalized ? Format::format_32_vec4_float : Format::format_32_vec4_sint;
                case fastgltf::ComponentType::UnsignedInt  : return accessor.normalized ? Format::format_32_vec4_float : Format::format_32_vec4_uint;
                case fastgltf::ComponentType::Float        : return Format::format_32_vec4_float;
                default: break;
            }
            break;
        }
        default: {
            break;
        }
    }
    // No erhe vertex format matches this accessor - a matrix-typed vertex
    // attribute, or a component type no glTF vertex attribute may use. Report
    // it and let the caller drop the primitive; aborting the process over one
    // malformed attribute in an imported file is not the right trade.
    log_gltf->error(
        "glTF attribute accessor: unsupported accessor type {} / component type {} (normalized = {})",
        fastgltf::internal::getAccessorTypeName(accessor.type),
        c_str(accessor.componentType),
        accessor.normalized != 0
    );
    return Format::format_undefined;
}

[[nodiscard]] auto c_str(const fastgltf::AnimationInterpolation value) -> const char*
{
    switch (value) {
        case fastgltf::AnimationInterpolation::Linear:      return "Linear";
        case fastgltf::AnimationInterpolation::Step:        return "Step";
        case fastgltf::AnimationInterpolation::CubicSpline: return "CubicSpline";
        default: return "?";
    }
}

[[nodiscard]] auto c_str(const fastgltf::PrimitiveType value) -> const char*
{
    switch (value) {
        case fastgltf::PrimitiveType::Points:        return "Points";
        case fastgltf::PrimitiveType::Lines:         return "Lines";
        case fastgltf::PrimitiveType::LineLoop:      return "LineLoop";
        case fastgltf::PrimitiveType::LineStrip:     return "LineStrip";
        case fastgltf::PrimitiveType::Triangles:     return "Triangles";
        case fastgltf::PrimitiveType::TriangleStrip: return "TriangleStrip";
        case fastgltf::PrimitiveType::TriangleFan:   return "TriangleFan";
        default:                                     return "?";
    }
}

[[nodiscard]] auto c_str(const fastgltf::ComponentType value) -> const char*
{
    switch (value) {
        case fastgltf::ComponentType::Invalid:       return "Invalid";
        case fastgltf::ComponentType::Byte:          return "Byte";
        case fastgltf::ComponentType::UnsignedByte:  return "UnsignedByte";
        case fastgltf::ComponentType::Short:         return "Short";
        case fastgltf::ComponentType::UnsignedShort: return "UnsignedShort";
        case fastgltf::ComponentType::Int:           return "Int";
        case fastgltf::ComponentType::UnsignedInt:   return "UnsignedInt";
        case fastgltf::ComponentType::Float:         return "Float";
        case fastgltf::ComponentType::Double:        return "Double";
        default: return "?";
    }
}

[[nodiscard]] auto to_erhe(const fastgltf::PrimitiveType value) -> erhe::graphics::Primitive_type
{
    // TODO Not all primitive types are natively supported by metal / vulkan
    switch (value) {
        case fastgltf::PrimitiveType::Points:        return erhe::graphics::Primitive_type::point;
        case fastgltf::PrimitiveType::Lines:         return erhe::graphics::Primitive_type::line;
        case fastgltf::PrimitiveType::LineLoop:      return erhe::graphics::Primitive_type::line;
        case fastgltf::PrimitiveType::LineStrip:     return erhe::graphics::Primitive_type::line_strip;
        case fastgltf::PrimitiveType::Triangles:     return erhe::graphics::Primitive_type::triangle;
        case fastgltf::PrimitiveType::TriangleStrip: return erhe::graphics::Primitive_type::triangle_strip;
        case fastgltf::PrimitiveType::TriangleFan:   return erhe::graphics::Primitive_type::triangle;
        default:                                     return erhe::graphics::Primitive_type::point;
    }
}

// erhe::primitive::Primitive_type, which is what a Triangle_soup records - a
// different enum from the erhe::graphics one above, and the one consumers use to
// decide whether the index buffer is a triangle list.
[[nodiscard]] auto to_erhe_primitive_type(const fastgltf::PrimitiveType value) -> erhe::primitive::Primitive_type
{
    switch (value) {
        case fastgltf::PrimitiveType::Points:        return erhe::primitive::Primitive_type::points;
        case fastgltf::PrimitiveType::Lines:         return erhe::primitive::Primitive_type::lines;
        case fastgltf::PrimitiveType::LineLoop:      return erhe::primitive::Primitive_type::line_loop;
        case fastgltf::PrimitiveType::LineStrip:     return erhe::primitive::Primitive_type::line_strip;
        case fastgltf::PrimitiveType::Triangles:     return erhe::primitive::Primitive_type::triangles;
        case fastgltf::PrimitiveType::TriangleStrip: return erhe::primitive::Primitive_type::triangle_strip;
        case fastgltf::PrimitiveType::TriangleFan:   return erhe::primitive::Primitive_type::triangle_fan;
        default:                                     return erhe::primitive::Primitive_type::none;
    }
}

[[nodiscard]] auto to_erhe_wrap(const fastgltf::Wrap wrap) -> erhe::graphics::Sampler_address_mode
{
    switch (wrap) {
        case fastgltf::Wrap::ClampToEdge:    return erhe::graphics::Sampler_address_mode::clamp_to_edge;
        case fastgltf::Wrap::MirroredRepeat: return erhe::graphics::Sampler_address_mode::mirrored_repeat;
        case fastgltf::Wrap::Repeat:
        default:                             return erhe::graphics::Sampler_address_mode::repeat;
    }
}

[[nodiscard]] auto to_erhe(const fastgltf::AnimationPath value) -> erhe::scene::Animation_path
{
    switch (value) {
        case fastgltf::AnimationPath::Translation: return erhe::scene::Animation_path::TRANSLATION;
        case fastgltf::AnimationPath::Rotation:    return erhe::scene::Animation_path::ROTATION;
        case fastgltf::AnimationPath::Scale:       return erhe::scene::Animation_path::SCALE;
        default:                                   return erhe::scene::Animation_path::INVALID;
    }
}

[[nodiscard]] auto to_erhe(const fastgltf::AnimationInterpolation value) -> erhe::scene::Animation_interpolation_mode
{
    switch (value) {
        case fastgltf::AnimationInterpolation::Linear:      return erhe::scene::Animation_interpolation_mode::LINEAR;
        case fastgltf::AnimationInterpolation::Step:        return erhe::scene::Animation_interpolation_mode::STEP;
        case fastgltf::AnimationInterpolation::CubicSpline: return erhe::scene::Animation_interpolation_mode::CUBICSPLINE;
        default:                                            return erhe::scene::Animation_interpolation_mode::STEP;
    }
}

using erhe::geometry::Mesh_info;
using erhe::geometry::get_mesh_info;

[[nodiscard]] auto to_erhe(const fastgltf::LightType gltf_light_type) -> erhe::scene::Light_type
{
    switch (gltf_light_type) {
        case fastgltf::LightType::Directional: return erhe::scene::Light_type::directional;
        case fastgltf::LightType::Point:       return erhe::scene::Light_type::point;
        case fastgltf::LightType::Spot:        return erhe::scene::Light_type::spot;
        default:                               return erhe::scene::Light_type::directional;
    }
}

[[nodiscard]] auto from_erhe(const erhe::scene::Light_type erhe_light_type) -> fastgltf::LightType
{
    switch (erhe_light_type) {
        case erhe::scene::Light_type::directional: return fastgltf::LightType::Directional;
        case erhe::scene::Light_type::point:       return fastgltf::LightType::Point;
        case erhe::scene::Light_type::spot:        return fastgltf::LightType::Spot;
        default:                                   return fastgltf::LightType::Directional;
    }
}

auto Gltf_image_source::get_content_hash() const -> std::optional<erhe::hash::Content_hash>
{
    const std::lock_guard<std::mutex> lock{m_content_hash_mutex};
    return m_content_hash;
}

void Gltf_image_source::set_content_hash(const erhe::hash::Content_hash& content_hash) const
{
    const std::lock_guard<std::mutex> lock{m_content_hash_mutex};
    m_content_hash = content_hash;
}

auto Gltf_image_source::read(std::vector<std::byte>& out) const -> bool
{
    return read_prefix(get_byte_count(), out);
}

auto Gltf_image_source::read_prefix(const std::size_t max_byte_count, std::vector<std::byte>& out) const -> bool
{
    const std::size_t read_byte_count = std::min(max_byte_count, get_byte_count());
    if (is_reader_backed()) {
        out.resize(read_byte_count);
        if (!reader->read_at(reader_offset, std::span<std::byte>{out.data(), out.size()})) {
            log_gltf->error("image source: reading {} bytes at offset {} of a named buffer failed", read_byte_count, reader_offset);
            out.clear();
            return false;
        }
        return true;
    }
    if (!is_file_backed()) {
        out.assign(encoded_bytes.begin(), encoded_bytes.begin() + static_cast<std::ptrdiff_t>(read_byte_count));
        return true;
    }
    std::error_code size_error;
    std::error_code time_error;
    const std::uintmax_t                  size       = std::filesystem::file_size(file_path, size_error);
    const std::filesystem::file_time_type write_time = std::filesystem::last_write_time(file_path, time_error);
    if (size_error || time_error) {
        log_gltf->error("image source '{}': cannot read the file", file_path.string());
        return false;
    }
    if ((size != file_size) || (write_time != file_write_time)) {
        log_gltf->error("image source '{}': the file changed since it was loaded (size {} -> {}) - refused", file_path.string(), file_size, size);
        return false;
    }
    std::ifstream file{file_path, std::ios::binary};
    out.resize(read_byte_count);
    file.seekg(static_cast<std::streamoff>(file_offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(read_byte_count));
    if (!file) {
        log_gltf->error("image source '{}': reading {} bytes at offset {} failed", file_path.string(), read_byte_count, file_offset);
        out.clear();
        return false;
    }
    return true;
}

auto is_same_file(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool
{
    std::error_code error;
    const bool same = std::filesystem::equivalent(lhs, rhs, error);
    return !error && same;
}

// Sniff the media type of an encoded image stream from its magic bytes
// (Gltf_image_source retention; doc/editor/gltf_scene_roundtrip.md phase 0).
// Returns an empty string when unrecognized.
[[nodiscard]] auto sniff_image_mime_type(const std::vector<std::byte>& bytes) -> std::string
{
    const auto starts_with = [&bytes](const std::initializer_list<unsigned char> magic, const std::size_t offset = 0) -> bool {
        if (bytes.size() < (offset + magic.size())) {
            return false;
        }
        std::size_t i = offset;
        for (const unsigned char c : magic) {
            if (static_cast<unsigned char>(bytes[i]) != c) {
                return false;
            }
            ++i;
        }
        return true;
    };
    if (starts_with({0x89u, 'P', 'N', 'G'}))                                  return "image/png";
    if (starts_with({0xFFu, 0xD8u, 0xFFu}))                                   return "image/jpeg";
    if (starts_with({0xABu, 'K', 'T', 'X'}))                                  return "image/ktx2";
    if (starts_with({'R', 'I', 'F', 'F'}) && starts_with({'W', 'E', 'B', 'P'}, 8)) return "image/webp";
    if (starts_with({'D', 'D', 'S', ' '}))                                    return "image/vnd-ms.dds";
    return {};
}

// Gltf_image_source::mime_type string -> fastgltf::MimeType (export side).
[[nodiscard]] auto mime_type_from_string(const std::string& mime_type) -> fastgltf::MimeType
{
    if (mime_type == "image/png")        return fastgltf::MimeType::PNG;
    if (mime_type == "image/jpeg")       return fastgltf::MimeType::JPEG;
    if (mime_type == "image/ktx2")       return fastgltf::MimeType::KTX2;
    if (mime_type == "image/webp")       return fastgltf::MimeType::WEBP;
    if (mime_type == "image/vnd-ms.dds") return fastgltf::MimeType::DDS;
    return fastgltf::MimeType::None;
}

// The image referenced by a texture: KHR_texture_basisu / EXT_texture_webp /
// MSFT_texture_dds carry the image index on the texture's extension object
// instead of the core `source` field (e.g. OpenXR XR_FB_render_model
// controller GLBs reference their KTX2 image only through
// KHR_texture_basisu). An extension index wins over the core `source`: per
// glTF extension semantics the core index is the fallback for loaders
// without extension support, and assets like niagara_bistro pair each DDS
// image with a core .png source that does not even exist on disk.
[[nodiscard]] auto texture_image_index(const fastgltf::Texture& texture) -> std::optional<std::size_t>
{
    if (texture.basisuImageIndex.has_value()) return texture.basisuImageIndex.value();
    if (texture.webpImageIndex  .has_value()) return texture.webpImageIndex  .value();
    if (texture.ddsImageIndex   .has_value()) return texture.ddsImageIndex   .value();
    if (texture.imageIndex      .has_value()) return texture.imageIndex      .value();
    return std::nullopt;
}

// erhe Item flags that round-trip through glTF node "extras" as
// {"erhe_flags": ["<name>", ...]}. Neither glTF 2.0 core nor the glTF 2.1
// proposals (KhronosGroup/glTF#2585 and related) define per-node
// editor/authoring flags such as "exclude from external-asset
// instantiation" (see doc/reference/gltf_2_1_item_flags_comment.md), so
// erhe-specific bits ride in extras by name; unknown names are ignored on
// import so the list can grow without breaking older builds.
// LEGACY READ PATH: new files carry flags in the ERHE_node extension
// (doc/editor/gltf_scene_roundtrip.md phase 3); the extras form is still
// parsed for files written before the migration.
class Serialized_item_flag
{
public:
    uint64_t         bit;
    std::string_view name;
};

constexpr Serialized_item_flag c_serialized_item_flags[] = {
    { erhe::Item_flags::exclude_from_prefab, "exclude_from_prefab" }
};

[[nodiscard]] constexpr auto serialized_item_flags_mask() -> uint64_t
{
    uint64_t mask = 0;
    for (const Serialized_item_flag& flag : c_serialized_item_flags) {
        mask = mask | flag.bit;
    }
    return mask;
}

// The persistent (authored) Item flag helpers live in gltf_item_flags.{hpp,cpp}
// (shared with the editor-domain extension builders, e.g. ERHE_scene).

// erhe::scene::Projection::Type <-> ERHE_camera projection_type string.
[[nodiscard]] auto projection_type_name(const erhe::scene::Projection::Type type) -> const char*
{
    switch (type) {
        case erhe::scene::Projection::Type::other:                   return "other";
        case erhe::scene::Projection::Type::perspective_horizontal:  return "perspective_horizontal";
        case erhe::scene::Projection::Type::perspective_vertical:    return "perspective_vertical";
        case erhe::scene::Projection::Type::perspective:             return "perspective";
        case erhe::scene::Projection::Type::perspective_xr:          return "perspective_xr";
        case erhe::scene::Projection::Type::orthographic_horizontal: return "orthographic_horizontal";
        case erhe::scene::Projection::Type::orthographic_vertical:   return "orthographic_vertical";
        case erhe::scene::Projection::Type::orthographic:            return "orthographic";
        case erhe::scene::Projection::Type::orthographic_rectangle:  return "orthographic_rectangle";
        case erhe::scene::Projection::Type::generic_frustum:         return "generic_frustum";
        default:                                                     return "perspective_vertical";
    }
}

[[nodiscard]] auto projection_type_from_name(const std::string_view name) -> erhe::scene::Projection::Type
{
    if (name == "other")                   return erhe::scene::Projection::Type::other;
    if (name == "perspective_horizontal")  return erhe::scene::Projection::Type::perspective_horizontal;
    if (name == "perspective_vertical")    return erhe::scene::Projection::Type::perspective_vertical;
    if (name == "perspective")             return erhe::scene::Projection::Type::perspective;
    if (name == "perspective_xr")          return erhe::scene::Projection::Type::perspective_xr;
    if (name == "orthographic_horizontal") return erhe::scene::Projection::Type::orthographic_horizontal;
    if (name == "orthographic_vertical")   return erhe::scene::Projection::Type::orthographic_vertical;
    if (name == "orthographic")            return erhe::scene::Projection::Type::orthographic;
    if (name == "orthographic_rectangle")  return erhe::scene::Projection::Type::orthographic_rectangle;
    if (name == "generic_frustum")         return erhe::scene::Projection::Type::generic_frustum;
    return erhe::scene::Projection::Type::perspective_vertical;
}

// One "<prefix>flags" / "<prefix>properties" pair of a payload.
class Item_payload_half
{
public:
    std::string_view flags_key;
    std::string_view properties_key;
};

// Applies the "<prefix>flags" name arrays exactly (every persistent flag
// enabled when listed, disabled when not, unknown names ignored) and the
// "<prefix>properties" local values (D23) that a payload carries for one
// item. A payload with flags but no properties object is an older file:
// visible / shadow_cast / lightmapped are read from its flags list.
//
// Several halves reach one item - a Mesh prim is both the node and the mesh
// of an ERHE_node payload (doc/erhe/usd_compatibility_design.md C5) - so the local
// values of every half are restored before the flags of any half are
// applied: lock_edit is a seal, and a sealed item refuses every value write
// that is not writable_when_sealed (doc/erhe/property_system.md). The flags
// applied here are the non-derived ones, so no restored value is overwritten.
void apply_persistent_flags_and_properties(
    erhe::Item_base&                               item,
    const simdjson::dom::object&                   extension_object,
    const std::initializer_list<Item_payload_half> halves,
    std::vector<Unresolved_object_property>&       unresolved
)
{
    for (const Item_payload_half& half : halves) {
        simdjson::dom::object properties_object;
        if (extension_object.at_key(half.properties_key).get_object().get(properties_object) != simdjson::SUCCESS) {
            continue;
        }
        for (const simdjson::dom::key_value_pair member : properties_object) {
            std::string_view value;
            if (member.value.get_string().get(value) != simdjson::SUCCESS) {
                continue;
            }
            static_cast<void>(apply_item_local_property(item, member.key, value, unresolved));
        }
    }
    for (const Item_payload_half& half : halves) {
        simdjson::dom::array flags_array;
        if (extension_object.at_key(half.flags_key).get_array().get(flags_array) != simdjson::SUCCESS) {
            continue;
        }
        uint64_t listed_bits = 0;
        for (const simdjson::dom::element flag_element : flags_array) {
            std::string_view flag_name;
            if (flag_element.get_string().get(flag_name) != simdjson::SUCCESS) {
                continue;
            }
            listed_bits |= persistent_item_flag_from_name(flag_name);
        }
        apply_persistent_item_flags(item, listed_bits);
        simdjson::dom::object properties_object;
        if (extension_object.at_key(half.properties_key).get_object().get(properties_object) != simdjson::SUCCESS) {
            apply_legacy_derived_item_flags(item, listed_bits);
        }
    }
}

// The "user_flags" names of one entry (doc/gltf_extensions/flags.md "User flags"); false without the array.
[[nodiscard]] auto read_user_flags(const simdjson::dom::element& entry, std::vector<std::string>& out_names) -> bool
{
    simdjson::dom::array names;
    if (entry["user_flags"].get_array().get(names) != simdjson::SUCCESS) {
        return false;
    }
    for (const simdjson::dom::element element : names) {
        std::string_view name;
        if (element.get_string().get(name) == simdjson::SUCCESS) {
            out_names.emplace_back(name);
        }
    }
    return true;
}

// ERHE_item_flags (doc/gltf_extensions/ERHE_item_flags.md). After every other value of the parsed items.
void apply_item_flags_extension(const std::string& extension_json, Gltf_data& data)
{
    simdjson::dom::parser  json_parser;
    simdjson::dom::element root;
    std::uint64_t          version = 0;
    if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
        log_gltf->warn("ERHE_item_flags: invalid JSON - extension ignored");
        return;
    }
    if ((root["version"].get_uint64().get(version) != simdjson::SUCCESS) || (version != 1)) {
        log_gltf->warn("ERHE_item_flags: unsupported version {} - extension ignored", version);
        return;
    }
    std::size_t rejected_count = 0;
    const auto read_entries = [&root, &rejected_count](const char* const array_name, const char* const index_name, const std::size_t item_count, const auto& apply) {
        simdjson::dom::array entries;
        if (root[array_name].get_array().get(entries) != simdjson::SUCCESS) {
            return;
        }
        for (const simdjson::dom::element entry : entries) {
            std::uint64_t            index = 0;
            std::vector<std::string> names;
            if ((entry[index_name].get_uint64().get(index) != simdjson::SUCCESS) || (index >= item_count) || !read_user_flags(entry, names)) {
                ++rejected_count;
                continue;
            }
            apply(static_cast<std::size_t>(index), names);
        }
    };
    const auto apply_to = [](const auto& items) {
        return [&items](const std::size_t index, const std::vector<std::string>& names) {
            if (items[index]) {
                apply_item_user_flags(*items[index], names);
            }
        };
    };
    read_entries("materials",  "material",  data.materials.size(),  apply_to(data.materials));
    read_entries("animations", "animation", data.animations.size(), apply_to(data.animations));
    read_entries("skins",      "skin",      data.skins.size(),      apply_to(data.skins));
    std::vector<Gltf_decoded_image>& images = data.image_residency.decoded_images;
    read_entries("images", "image", images.size(), [&images](const std::size_t index, const std::vector<std::string>& names) {
        images[index].user_flags = names;
    });
    if (rejected_count > 0) {
        log_gltf->warn("ERHE_item_flags: {} malformed entries rejected", rejected_count);
    }
}

// The "property_node_refs" map of an ERHE_node payload
// (doc/gltf_extensions/ERHE_node.md): qualified property name -> the glTF
// node index of the item that node-held object reference names. The index
// names the copy this file carries, so it is the form that survives an
// import below an import root; the reference path in "properties" is the
// readable form and the fallback for a target outside the file's nodes.
// Applied before the "properties" map and the "flags" list, so a seal the
// flags carry lands after it; `out_resolved_names` collects the names, for
// which the path form's late by-name resolution is then dropped.
void apply_node_reference_properties(
    erhe::Item_base&                                item,
    const simdjson::dom::object&                    extension_object,
    const std::vector<std::shared_ptr<erhe::Typed>>& prims,
    std::vector<std::string>&                       out_resolved_names
)
{
    simdjson::dom::object references_object;
    if (extension_object.at_key("property_node_refs").get_object().get(references_object) != simdjson::SUCCESS) {
        return;
    }
    for (const simdjson::dom::key_value_pair member : references_object) {
        uint64_t node_index{0};
        if (member.value.get_uint64().get(node_index) != simdjson::SUCCESS) {
            continue;
        }
        if ((node_index >= prims.size()) || !prims[node_index]) {
            log_gltf->warn("'{}': property '{}' names glTF node {}, which the file does not hold", item.get_name(), member.key, node_index);
            continue;
        }
        if (apply_item_node_reference_property(item, member.key, prims[static_cast<std::size_t>(node_index)])) {
            out_resolved_names.emplace_back(member.key);
        }
    }
}

// A "properties" object is the item's complete local set: every registered
// value property of the item's own chain that holds a local value the map
// does not name is cleared, so a value the core glTF fields carried (a
// KHR_lights_punctual color) does not turn an inherited value into a local
// one on reload. Bridged and computed properties read the item's members
// and are left alone.
void clear_local_properties_not_listed(erhe::Item_base& item, const simdjson::dom::object& extension_object, const std::string_view properties_key)
{
    simdjson::dom::object properties_object;
    if (extension_object.at_key(properties_key).get_object().get(properties_object) != simdjson::SUCCESS) {
        return;
    }
    erhe::gltf::clear_local_properties_not_listed(
        item,
        [&item, &properties_object](const erhe::property::Dependency_property& property) -> bool {
            const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
            for (const simdjson::dom::key_value_pair entry : properties_object) {
                std::string_view listed_value;
                if ((entry.value.get_string().get(listed_value) == simdjson::SUCCESS) && (registry.find_for_object(item, entry.key) == &property)) {
                    return true;
                }
            }
            return false;
        }
    );
}

// The ERHE_node "overrides" array of a carrier node
// (doc/gltf_extensions/ERHE_node.md): the sparse overrides one prefab
// instance holds, recorded for the caller that attaches the instance
// content (doc/erhe/usd_compatibility_design.md X2). An entry without a "path" is
// not addressable and is dropped.
void read_instance_overrides(
    const simdjson::dom::object&                 extension_object,
    std::vector<erhe::scene::Instance_override>& out_overrides
)
{
    simdjson::dom::array overrides_array;
    if (extension_object.at_key("overrides").get_array().get(overrides_array) != simdjson::SUCCESS) {
        return;
    }
    for (const simdjson::dom::element override_element : overrides_array) {
        simdjson::dom::object override_object;
        if (override_element.get_object().get(override_object) != simdjson::SUCCESS) {
            continue;
        }
        std::string_view path;
        if (override_object.at_key("path").get_string().get(path) != simdjson::SUCCESS) {
            continue;
        }
        erhe::scene::Instance_override entry{};
        entry.relative_path = std::string{path};
        std::uint64_t clone_index{0};
        static_cast<void>(override_object.at_key("target").get_uint64().get(clone_index)); // absent: 0
        entry.clone_index = static_cast<std::size_t>(clone_index);
        simdjson::dom::object properties_object;
        if (override_object.at_key("properties").get_object().get(properties_object) == simdjson::SUCCESS) {
            for (const simdjson::dom::key_value_pair property : properties_object) {
                std::string_view text;
                if (property.value.get_string().get(text) != simdjson::SUCCESS) {
                    continue;
                }
                entry.values.push_back(
                    erhe::scene::Instance_override_value{
                        .name = std::string{property.key},
                        .text = std::string{text}
                    }
                );
            }
        }
        std::string_view material_path;
        if (override_object.at_key("material").get_string().get(material_path) == simdjson::SUCCESS) {
            entry.material_path = std::string{material_path};
        }
        std::uint64_t material_index{0};
        if (override_object.at_key("material_index").get_uint64().get(material_index) == simdjson::SUCCESS) {
            entry.material_index = static_cast<std::size_t>(material_index);
        }
        simdjson::dom::array transform_array;
        if (override_object.at_key("transform").get_array().get(transform_array) == simdjson::SUCCESS) {
            std::size_t index = 0;
            for (const simdjson::dom::element component : transform_array) {
                double value{0.0};
                if ((index >= 16) || (component.get_double().get(value) != simdjson::SUCCESS)) {
                    break;
                }
                entry.transform[static_cast<int>(index / 4)][static_cast<int>(index % 4)] = static_cast<float>(value);
                ++index;
            }
            entry.transform_overridden = (index == 16);
        }
        out_overrides.push_back(std::move(entry));
    }
}

// The ERHE_node "arcs" array of a carrier node (doc/gltf_extensions/ERHE_node.md).
[[nodiscard]] auto read_instance_arcs(
    const simdjson::dom::object& extension_object,
    const std::string&           node_name,
    const std::size_t            external_asset_count
) -> std::vector<Gltf_instance_arc>
{
    std::vector<Gltf_instance_arc> arcs;
    simdjson::dom::element         arcs_element;
    if (extension_object.at_key("arcs").get(arcs_element) != simdjson::SUCCESS) {
        return arcs;
    }
    simdjson::dom::array arcs_array;
    if (arcs_element.get_array().get(arcs_array) != simdjson::SUCCESS) {
        log_gltf->warn("node '{}': ERHE_node \"arcs\" is no array - ignored", node_name);
        return arcs;
    }
    for (const simdjson::dom::element arc_element : arcs_array) {
        simdjson::dom::object arc_object;
        std::uint64_t         external_asset_index{0};
        if (
            (arc_element.get_object().get(arc_object) != simdjson::SUCCESS) ||
            (arc_object.at_key("external_asset").get_uint64().get(external_asset_index) != simdjson::SUCCESS) ||
            (external_asset_index >= external_asset_count)
        ) {
            log_gltf->warn("node '{}': an entry of ERHE_node \"arcs\" names no external asset - it is skipped", node_name);
            continue;
        }
        Gltf_instance_arc arc{.external_asset_index = static_cast<std::size_t>(external_asset_index)};
        std::string_view  text;
        if (arc_object.at_key("prim_path").get_string().get(text) == simdjson::SUCCESS) {
            arc.prim_path = std::string{text};
        }
        if (arc_object.at_key("kind").get_string().get(text) == simdjson::SUCCESS) {
            if (text == "payload") {
                arc.kind = erhe::Composition_arc_kind::payload;
            } else if (text != "reference") {
                log_gltf->warn("node '{}': unknown kind '{}' of an arc - it is read as a reference", node_name, text);
            }
        }
        simdjson::dom::array variants_array;
        if (arc_object.at_key("variants").get_array().get(variants_array) == simdjson::SUCCESS) {
            for (const simdjson::dom::element variant_element : variants_array) {
                simdjson::dom::object variant_object;
                std::string_view      path;
                std::string_view      set_name;
                std::string_view      variant_name;
                if (
                    (variant_element.get_object().get(variant_object) != simdjson::SUCCESS) ||
                    (variant_object.at_key("path").get_string().get(path) != simdjson::SUCCESS) ||
                    (variant_object.at_key("set_name").get_string().get(set_name) != simdjson::SUCCESS) ||
                    (variant_object.at_key("variant_name").get_string().get(variant_name) != simdjson::SUCCESS)
                ) {
                    log_gltf->warn("node '{}': an entry of \"variants\" of an arc is not complete - it is skipped", node_name);
                    continue;
                }
                arc.variant_selections.push_back(
                    erhe::Composition_variant_selection{
                        .relative_path = std::string{path},
                        .set_name      = std::string{set_name},
                        .variant_name  = std::string{variant_name}
                    }
                );
            }
        }
        arcs.push_back(std::move(arc));
    }
    return arcs;
}

[[nodiscard]] auto is_number(std::string_view s) -> bool
{
    return 
        !s.empty() &&
        std::find_if(
            s.begin(), s.end(), [](unsigned char c) {
                return !std::isdigit(c);
            }
        ) == s.end();
}

[[nodiscard]] auto is_indexed_attribute(std::string_view lhs, std::string_view rhs) -> bool
{
    return lhs.starts_with(rhs) && is_number(lhs.substr(rhs.length()));
};

// The application-specific glTF attribute of the anisotropy control stream
// (custom_attribute_aniso_control), carried by prepared cores.
constexpr std::string_view c_aniso_control_attribute_name{"_ANISO_CONTROL"};

// Empty when the name ends in a number that is no attribute set index.
[[nodiscard]] auto get_attribute_index(std::string_view gltf_attribute_name) -> std::optional<std::size_t>
{
    ERHE_PROFILE_FUNCTION();

    if (gltf_attribute_name == c_aniso_control_attribute_name) {
        return erhe::dataformat::custom_attribute_aniso_control;
    }

    std::size_t last_underscore_pos = gltf_attribute_name.find_last_of("_");
    if (last_underscore_pos == std::string_view::npos) {
        return 0;
    }

    std::string_view number_part = gltf_attribute_name.substr(last_underscore_pos + 1);
    bool is_indexed = is_number(number_part);
    if (!is_indexed) {
        return 0;
    }
    uint32_t index{0};
    const std::from_chars_result result = std::from_chars(number_part.data(), number_part.data() + number_part.size(), index);
    if (result.ec != std::errc{}) {
        return {};
    }
    return index;
}

[[nodiscard]] auto to_erhe(std::string_view gltf_attribute_name) -> erhe::dataformat::Vertex_attribute_usage
{
    ERHE_PROFILE_FUNCTION();

    using Vertex_attribute_usage = erhe::dataformat::Vertex_attribute_usage;

    static constexpr std::string_view POSITION {"POSITION"};
    static constexpr std::string_view NORMAL   {"NORMAL"};
    static constexpr std::string_view TANGENT  {"TANGENT"};
    static constexpr std::string_view TEXCOORD_{"TEXCOORD_"};
    static constexpr std::string_view COLOR_   {"COLOR_"};
    static constexpr std::string_view JOINTS_  {"JOINTS_"};
    static constexpr std::string_view WEIGHTS_ {"WEIGHTS_"};
    
    if (gltf_attribute_name == POSITION) return Vertex_attribute_usage::position;
    if (gltf_attribute_name == NORMAL  ) return Vertex_attribute_usage::normal;
    if (gltf_attribute_name == TANGENT ) return Vertex_attribute_usage::tangent;
    if (is_indexed_attribute(gltf_attribute_name, TEXCOORD_)) return Vertex_attribute_usage::tex_coord;
    if (is_indexed_attribute(gltf_attribute_name, COLOR_   )) return Vertex_attribute_usage::color;
    if (is_indexed_attribute(gltf_attribute_name, JOINTS_  )) return Vertex_attribute_usage::joint_indices;
    if (is_indexed_attribute(gltf_attribute_name, WEIGHTS_ )) return Vertex_attribute_usage::joint_weights;
    return Vertex_attribute_usage::custom;
}

[[nodiscard]] auto vertex_attribute_usage_from_erhe(const erhe::dataformat::Vertex_attribute& attribute) -> std::string
{
    switch (attribute.usage_type) {
        case erhe::dataformat::Vertex_attribute_usage::position:      return "POSITION";
        case erhe::dataformat::Vertex_attribute_usage::normal:        return "NORMAL";
        case erhe::dataformat::Vertex_attribute_usage::tangent:       return "TANGENT";
        case erhe::dataformat::Vertex_attribute_usage::bitangent:     return "BITANGENT";
        case erhe::dataformat::Vertex_attribute_usage::color:         return fmt::format("COLOR_{}",    attribute.usage_index);
        case erhe::dataformat::Vertex_attribute_usage::tex_coord:     return fmt::format("TEXCOORD_{}", attribute.usage_index);
        case erhe::dataformat::Vertex_attribute_usage::joint_indices: return fmt::format("JOINTS_{}",   attribute.usage_index);
        case erhe::dataformat::Vertex_attribute_usage::joint_weights: return fmt::format("WEIGHTS_{}",  attribute.usage_index);
        case erhe::dataformat::Vertex_attribute_usage::custom: {
            return (attribute.usage_index == erhe::dataformat::custom_attribute_aniso_control) ? std::string{c_aniso_control_attribute_name} : std::string{};
        }
        default: return {};
    }
}

[[nodiscard]] auto get_accessor_type(const erhe::dataformat::Format format) -> fastgltf::AccessorType
{
    const std::size_t component_count = erhe::dataformat::get_component_count(format);
    switch (component_count) {
        case 1: return fastgltf::AccessorType::Scalar;
        case 2: return fastgltf::AccessorType::Vec2;
        case 3: return fastgltf::AccessorType::Vec3;
        case 4: return fastgltf::AccessorType::Vec4;
        default: return fastgltf::AccessorType::Invalid;
    }
}

[[nodiscard]] auto get_component_type(const erhe::dataformat::Format format) -> fastgltf::ComponentType
{
    switch (format) {
        case erhe::dataformat::Format::format_undefined               : return fastgltf::ComponentType::Invalid;
        case erhe::dataformat::Format::format_8_scalar_unorm          : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_scalar_snorm          : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_scalar_uscaled        : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_scalar_sscaled        : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_scalar_uint           : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_scalar_sint           : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec2_unorm            : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec2_snorm            : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec2_uscaled          : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec2_sscaled          : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec2_uint             : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec2_sint             : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec3_unorm            : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec3_snorm            : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec3_uscaled          : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec3_sscaled          : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec3_uint             : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec3_sint             : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec4_unorm            : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec4_snorm            : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec4_uscaled          : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec4_sscaled          : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_8_vec4_uint             : return fastgltf::ComponentType::UnsignedByte;
        case erhe::dataformat::Format::format_8_vec4_sint             : return fastgltf::ComponentType::Byte;
        case erhe::dataformat::Format::format_16_scalar_unorm         : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_scalar_snorm         : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_scalar_uscaled       : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_scalar_sscaled       : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_scalar_uint          : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_scalar_sint          : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec2_unorm           : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec2_snorm           : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec2_uscaled         : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec2_sscaled         : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec2_uint            : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec2_sint            : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec3_unorm           : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec3_snorm           : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec3_uscaled         : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec3_sscaled         : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec3_uint            : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec3_sint            : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec4_unorm           : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec4_snorm           : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec4_uscaled         : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec4_sscaled         : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_16_vec4_uint            : return fastgltf::ComponentType::UnsignedShort;
        case erhe::dataformat::Format::format_16_vec4_sint            : return fastgltf::ComponentType::Short;
        case erhe::dataformat::Format::format_32_scalar_uint          : return fastgltf::ComponentType::UnsignedInt;
        case erhe::dataformat::Format::format_32_scalar_sint          : return fastgltf::ComponentType::Int;
        case erhe::dataformat::Format::format_32_scalar_float         : return fastgltf::ComponentType::Float;
        case erhe::dataformat::Format::format_32_vec2_uint            : return fastgltf::ComponentType::UnsignedInt;
        case erhe::dataformat::Format::format_32_vec2_sint            : return fastgltf::ComponentType::Int;
        case erhe::dataformat::Format::format_32_vec2_float           : return fastgltf::ComponentType::Float;
        case erhe::dataformat::Format::format_32_vec3_uint            : return fastgltf::ComponentType::UnsignedInt;
        case erhe::dataformat::Format::format_32_vec3_sint            : return fastgltf::ComponentType::Int;
        case erhe::dataformat::Format::format_32_vec3_float           : return fastgltf::ComponentType::Float;
        case erhe::dataformat::Format::format_32_vec4_uint            : return fastgltf::ComponentType::UnsignedInt;
        case erhe::dataformat::Format::format_32_vec4_sint            : return fastgltf::ComponentType::Int;
        case erhe::dataformat::Format::format_32_vec4_float           : return fastgltf::ComponentType::Float;
        case erhe::dataformat::Format::format_packed1010102_vec4_unorm: return fastgltf::ComponentType::Invalid;
        case erhe::dataformat::Format::format_packed1010102_vec4_snorm: return fastgltf::ComponentType::Invalid;
        case erhe::dataformat::Format::format_packed1010102_vec4_uint : return fastgltf::ComponentType::Invalid;
        case erhe::dataformat::Format::format_packed1010102_vec4_sint : return fastgltf::ComponentType::Invalid;
        default: return fastgltf::ComponentType::Invalid;
    }
}

[[nodiscard]] auto get_normalized(const erhe::dataformat::Format format) -> bool
{
    switch (format) {
        case erhe::dataformat::Format::format_undefined               : return false;
        case erhe::dataformat::Format::format_8_scalar_unorm          : return true;
        case erhe::dataformat::Format::format_8_scalar_snorm          : return true;
        case erhe::dataformat::Format::format_8_scalar_uscaled        : return false;
        case erhe::dataformat::Format::format_8_scalar_sscaled        : return false;
        case erhe::dataformat::Format::format_8_scalar_uint           : return false;
        case erhe::dataformat::Format::format_8_scalar_sint           : return false;
        case erhe::dataformat::Format::format_8_vec2_unorm            : return true;
        case erhe::dataformat::Format::format_8_vec2_snorm            : return true;
        case erhe::dataformat::Format::format_8_vec2_uscaled          : return false;
        case erhe::dataformat::Format::format_8_vec2_sscaled          : return false;
        case erhe::dataformat::Format::format_8_vec2_uint             : return false;
        case erhe::dataformat::Format::format_8_vec2_sint             : return false;
        case erhe::dataformat::Format::format_8_vec3_unorm            : return true;
        case erhe::dataformat::Format::format_8_vec3_snorm            : return true;
        case erhe::dataformat::Format::format_8_vec3_uscaled          : return false;
        case erhe::dataformat::Format::format_8_vec3_sscaled          : return false;
        case erhe::dataformat::Format::format_8_vec3_uint             : return false;
        case erhe::dataformat::Format::format_8_vec3_sint             : return false;
        case erhe::dataformat::Format::format_8_vec4_unorm            : return true;
        case erhe::dataformat::Format::format_8_vec4_snorm            : return true;
        case erhe::dataformat::Format::format_8_vec4_uscaled          : return false;
        case erhe::dataformat::Format::format_8_vec4_sscaled          : return false;
        case erhe::dataformat::Format::format_8_vec4_uint             : return false;
        case erhe::dataformat::Format::format_8_vec4_sint             : return false;
        case erhe::dataformat::Format::format_16_scalar_unorm         : return true;
        case erhe::dataformat::Format::format_16_scalar_snorm         : return true;
        case erhe::dataformat::Format::format_16_scalar_uscaled       : return false;
        case erhe::dataformat::Format::format_16_scalar_sscaled       : return false;
        case erhe::dataformat::Format::format_16_scalar_uint          : return false;
        case erhe::dataformat::Format::format_16_scalar_sint          : return false;
        case erhe::dataformat::Format::format_16_scalar_float         : return false;
        case erhe::dataformat::Format::format_16_vec2_unorm           : return true;
        case erhe::dataformat::Format::format_16_vec2_snorm           : return true;
        case erhe::dataformat::Format::format_16_vec2_uscaled         : return false;
        case erhe::dataformat::Format::format_16_vec2_sscaled         : return false;
        case erhe::dataformat::Format::format_16_vec2_uint            : return false;
        case erhe::dataformat::Format::format_16_vec2_sint            : return false;
        case erhe::dataformat::Format::format_16_vec2_float           : return false;
        case erhe::dataformat::Format::format_16_vec3_unorm           : return true;
        case erhe::dataformat::Format::format_16_vec3_snorm           : return true;
        case erhe::dataformat::Format::format_16_vec3_uscaled         : return false;
        case erhe::dataformat::Format::format_16_vec3_sscaled         : return false;
        case erhe::dataformat::Format::format_16_vec3_uint            : return false;
        case erhe::dataformat::Format::format_16_vec3_sint            : return false;
        case erhe::dataformat::Format::format_16_vec3_float           : return false;
        case erhe::dataformat::Format::format_16_vec4_unorm           : return true;
        case erhe::dataformat::Format::format_16_vec4_snorm           : return true;
        case erhe::dataformat::Format::format_16_vec4_uscaled         : return false;
        case erhe::dataformat::Format::format_16_vec4_sscaled         : return false;
        case erhe::dataformat::Format::format_16_vec4_uint            : return false;
        case erhe::dataformat::Format::format_16_vec4_sint            : return false;
        case erhe::dataformat::Format::format_16_vec4_float           : return false;
        case erhe::dataformat::Format::format_32_scalar_uint          : return false;
        case erhe::dataformat::Format::format_32_scalar_sint          : return false;
        case erhe::dataformat::Format::format_32_scalar_float         : return false;
        case erhe::dataformat::Format::format_32_vec2_uint            : return false;
        case erhe::dataformat::Format::format_32_vec2_sint            : return false;
        case erhe::dataformat::Format::format_32_vec2_float           : return false;
        case erhe::dataformat::Format::format_32_vec3_uint            : return false;
        case erhe::dataformat::Format::format_32_vec3_sint            : return false;
        case erhe::dataformat::Format::format_32_vec3_float           : return false;
        case erhe::dataformat::Format::format_32_vec4_uint            : return false;
        case erhe::dataformat::Format::format_32_vec4_sint            : return false;
        case erhe::dataformat::Format::format_32_vec4_float           : return false;
        case erhe::dataformat::Format::format_packed1010102_vec4_unorm: return true;
        case erhe::dataformat::Format::format_packed1010102_vec4_snorm: return true;
        case erhe::dataformat::Format::format_packed1010102_vec4_uint : return false;
        case erhe::dataformat::Format::format_packed1010102_vec4_sint : return false;
        case erhe::dataformat::Format::format_packed111110_vec3_unorm : return false;
        default: return false;
    }
}

using Item_flags = erhe::Item_flags;

// Derived from fastgltf::copyComponentsFromAccessor()
// because I need stride
// max_element_count bounds the write: the destination is sized by the caller
// (min of the primitive's attribute accessor counts), so copying the
// accessor's full count would overflow the destination when a (malformed)
// file has mismatched attribute counts.
void copyFromAccessorWithOutStride(const fastgltf::Asset& asset, const fastgltf::Accessor& accessor, void* dest, std::size_t destStride, std::size_t max_element_count)
{
    ERHE_PROFILE_FUNCTION();

    if (bool(accessor.sparse) && (accessor.sparse->count > 0)) {
        // Copying only the base bufferView data would silently produce wrong
        // attribute values; the caller logs context. Sparse accessors are not
        // supported here.
        log_gltf->error("copyFromAccessorWithOutStride(): sparse accessors are not supported - attribute data will be incorrect");
    }

    auto* dstBytes = static_cast<std::byte*>(dest);

    auto elemSize = getElementByteSize(accessor.type, accessor.componentType);

    auto& view = asset.bufferViews[*accessor.bufferViewIndex];
    auto srcStride = view.byteStride.value_or(elemSize);

    const fastgltf::DefaultBufferDataAdapter adapter{};
    auto srcBytes = adapter(asset, *accessor.bufferViewIndex).subspan(accessor.byteOffset);

    const std::size_t count = std::min(accessor.count, max_element_count);
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(dstBytes + destStride * i, &srcBytes[srcStride * i], elemSize);
    }
}

namespace {

// fastgltf's loadGltf() rejects an empty base directory with
// fastgltf::Error::InvalidPath ("The glTF directory passed to load*GLTF is
// invalid"). A relative path with no directory component -- e.g. "scene.glb"
// resolved against the process cwd, which is how load_scene hands a companion
// .glb whose scene file lives in the working directory -- has an empty
// parent_path(). Its correct resolution base for external glTF resources is the
// current directory, so substitute "." rather than letting the whole parse fail
// (which silently drops every material and texture, leaving meshes unlit).
[[nodiscard]] auto gltf_base_directory(const std::filesystem::path& path) -> std::filesystem::path
{
    std::filesystem::path directory = path.parent_path();
    if (directory.empty()) {
        return std::filesystem::path{"."};
    }
    return directory;
}

} // namespace

// The erhe class of one glTF node, read out of its ERHE_node extension
// (doc/editor/scene_serialization.md, prim classes): `prim_class` is "Scope" or
// "Typed" - a node without the field is the default class, an Xform - and
// `prim_type_name` is the USD `typeName` token a `Typed` carries.
class Gltf_node_prim_class
{
public:
    std::string prim_class;
    std::string prim_type_name;
};

// The prepared mesh data extension payloads of one glTF primitive
// (ERHE_mesh_optimized, ERHE_mesh_topology, ERHE_raytrace_bvh; empty string
// when absent), captured by the generic extensions callback.
class Prepared_extension_json
{
public:
    std::string optimized;
    std::string topology;
    std::string bvh;
    std::string gpu_streams; // ERHE_gpu_vertex_streams
    std::string lod;         // ERHE_mesh_lod

    [[nodiscard]] auto operator==(const Prepared_extension_json&) const -> bool = default;
};

// Whether build_triangle_soup() adds a mikktspace TANGENT to a primitive
// that has normals and texture coordinates but no TANGENT.
enum class Soup_tangents : unsigned int {
    as_stored             = 0,
    generate_when_missing = 1
};

[[nodiscard]] auto has_finite_positions(const erhe::primitive::Triangle_soup& triangle_soup, const std::size_t vertex_count) -> bool
{
    const erhe::dataformat::Attribute_stream position = triangle_soup.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::position);
    if ((position.attribute == nullptr) || (position.attribute->format != erhe::dataformat::Format::format_32_vec3_float)) {
        return true; // integers are finite
    }
    const std::uint8_t* source = triangle_soup.vertex_data.data() + position.attribute->offset;
    for (std::size_t vertex = 0; vertex < vertex_count; ++vertex, source += position.stream->stride) {
        float value[3];
        std::memcpy(&value[0], source, sizeof(value));
        if (!std::isfinite(value[0]) || !std::isfinite(value[1]) || !std::isfinite(value[2])) {
            return false;
        }
    }
    return true;
}

// The triangle soup of one glTF primitive: indices as uint32, every
// attribute copied into one interleaved stream in the accessor's own format,
// a mikktspace TANGENT when `tangents` asks for one and the primitive has
// none, and an opaque white COLOR_0 when it has no color. Null, with the
// reason logged, when the primitive cannot be built. The parse and the
// triangle soup reload (Gltf_triangle_soup_source) both build through this
// function, so a reload over the same accessor bytes is bit-identical.
[[nodiscard]] auto build_triangle_soup(
    const fastgltf::Asset&     asset,
    const fastgltf::Primitive& primitive,
    const Soup_tangents        tangents
) -> std::shared_ptr<erhe::primitive::Triangle_soup>
{
    ERHE_PROFILE_FUNCTION();

    if (!primitive.indicesAccessor.has_value()) {
        return {};
    }

    std::shared_ptr<erhe::primitive::Triangle_soup> triangle_soup_shared = std::make_shared<erhe::primitive::Triangle_soup>();
    erhe::primitive::Triangle_soup& triangle_soup = *triangle_soup_shared.get();
    // Record what the indices actually describe. The class default is
    // `triangles`, so leaving this unset told every consumer that a strip,
    // fan, line or point primitive was a triangle list - and a consumer that
    // reorders triangles (the mesh optimizer) would silently scramble it.
    triangle_soup.primitive_type = to_erhe_primitive_type(primitive.type);

    // Copy indices
    const fastgltf::Accessor& indices_accessor = asset.accessors[primitive.indicesAccessor.value()];
    log_gltf->trace("index count = {}", indices_accessor.count);
    try {
        triangle_soup.index_data.resize(indices_accessor.count);
    } catch (const std::exception& e) {
        log_gltf->error("Out of memory allocating {} indices for glTF primitive: {} - primitive skipped", indices_accessor.count, e.what());
        return {};
    }
    fastgltf::iterateAccessorWithIndex<uint32_t>(
        asset,
        indices_accessor,
        [&](uint32_t index_value, std::size_t index) {
            triangle_soup.index_data[index] = index_value;
        }
    );

    // Gather attributes
    std::size_t vertex_count = std::numeric_limits<std::size_t>::max();
    triangle_soup.vertex_format.streams.emplace_back(0);
    bool generate_tangents   = (tangents == Soup_tangents::generate_when_missing);
    bool inject_vertex_color = true;
    for (std::size_t i = 0, end = primitive.attributes.size(); i < end; ++i) {
        const fastgltf::Attribute&                     gltf_attribute        = primitive.attributes[i];
        const erhe::dataformat::Vertex_attribute_usage attribute_usage_type  = to_erhe(gltf_attribute.name);
        const std::optional<std::size_t>               attribute_index_opt   = get_attribute_index(gltf_attribute.name);
        if (!attribute_index_opt.has_value()) {
            log_gltf->error("glTF primitive attribute '{}' has an unsupported number - primitive skipped", gltf_attribute.name.c_str());
            return {};
        }
        const std::size_t                              attribute_usage_index = attribute_index_opt.value();
        const fastgltf::Accessor&                      accessor              = asset.accessors[gltf_attribute.accessorIndex];
        const erhe::dataformat::Format                 format                = to_erhe_attribute(accessor);
        // to_erhe_attribute() already logged what it could not express.
        // Building the vertex format around an undefined attribute would
        // give it a zero size and desynchronize every following attribute
        // offset, so drop the whole primitive instead.
        if (format == erhe::dataformat::Format::format_undefined) {
            log_gltf->error(
                "glTF primitive attribute '{}' has an unsupported format - primitive skipped",
                gltf_attribute.name.c_str()
            );
            return {};
        }
        if (attribute_usage_type == erhe::dataformat::Vertex_attribute_usage::tangent) {
            generate_tangents = false;
        }
        if (attribute_usage_type == erhe::dataformat::Vertex_attribute_usage::color) {
            inject_vertex_color = false;
        }
        vertex_count = std::min(accessor.count, vertex_count);
        triangle_soup.vertex_format.streams.front().emplace_back(
            format,
            attribute_usage_type,
            attribute_usage_index
        );
    }
    if (primitive.attributes.empty() || (vertex_count == std::numeric_limits<std::size_t>::max())) {
        log_gltf->error("glTF primitive has no vertex attributes - primitive skipped");
        return {};
    }
    // The glTF spec requires all attribute accessors of a primitive to
    // have the same count. Proceed with the minimum (buffers are sized
    // and copies clamped to it), but report the malformed file.
    for (std::size_t i = 0, end = primitive.attributes.size(); i < end; ++i) {
        const fastgltf::Accessor& accessor = asset.accessors[primitive.attributes[i].accessorIndex];
        if (accessor.count != vertex_count) {
            log_gltf->error(
                "glTF primitive attribute '{}' accessor count {} does not match vertex count {} - clamping",
                primitive.attributes[i].name.c_str(),
                accessor.count,
                vertex_count
            );
        }
    }
    // An index past the vertex count (the glTF spec requires every
    // index to address an attribute element) would read outside the
    // vertex data; such a primitive cannot be built.
    for (const uint32_t index : triangle_soup.index_data) {
        if (index >= vertex_count) {
            log_gltf->error(
                "glTF primitive index {} is out of range for vertex count {} - primitive skipped",
                index,
                vertex_count
            );
            return {};
        }
    }
    if (generate_tangents) {
        triangle_soup.vertex_format.streams.front().emplace_back(
            erhe::dataformat::Format::format_32_vec4_float,
            erhe::dataformat::Vertex_attribute_usage::tangent,
            0
        );
        //triangle_soup.vertex_format.streams.front().emplace_back(
        //    erhe::dataformat::Format::format_32_vec3_float,
        //    erhe::dataformat::Vertex_attribute_usage::bitangent,
        //    0
        //);
    }
    if (inject_vertex_color) {
        triangle_soup.vertex_format.streams.front().emplace_back(
            erhe::dataformat::Format::format_32_vec4_float,
            erhe::dataformat::Vertex_attribute_usage::color,
            0
        );
    }
    triangle_soup.vertex_format.streams.front().finalize_stride();
    std::size_t vertex_stride = triangle_soup.vertex_format.streams.front().stride;

    ERHE_VERIFY(triangle_soup.vertex_format.streams.size() == 1);
    try {
        triangle_soup.vertex_data.resize(vertex_count * vertex_stride);
    } catch (const std::exception& e) {
        log_gltf->error(
            "Out of memory allocating {} bytes of vertex data for glTF primitive: {} - primitive skipped",
            vertex_count * vertex_stride,
            e.what()
        );
        return {};
    }
    const std::vector<erhe::dataformat::Attribute_stream> erhe_attributes = triangle_soup.vertex_format.get_attributes();

    // Gather vertex data
    for (std::size_t i = 0, end = primitive.attributes.size(); i < end; ++i) {
        const fastgltf::Attribute&                     gltf_attribute  = primitive.attributes[i];
        const erhe::dataformat::Vertex_attribute_usage attribute_usage = to_erhe(gltf_attribute.name);
        const std::size_t                              attribute_index = get_attribute_index(gltf_attribute.name).value();
        const fastgltf::Accessor&                      accessor        = asset.accessors[gltf_attribute.accessorIndex];

        const erhe::dataformat::Attribute_stream&      erhe_attribute  = erhe_attributes[i];
        ERHE_VERIFY(erhe_attribute.attribute != nullptr);
        ERHE_VERIFY(erhe_attribute.stream != nullptr);
        if (accessor.bufferViewIndex.has_value()) {
            copyFromAccessorWithOutStride(
                asset,
                accessor,
                triangle_soup.vertex_data.data() + erhe_attribute.attribute->offset,
                erhe_attribute.stream->stride,
                vertex_count
            );
        } else {
            log_gltf->warn("Attribute without accessor buffer view");
        }

        log_gltf->trace(
            "Primitive attribute[{}]: name = {}, attribute type = {}[{}], "
            "component type = {}, accessor type = {}, normalized = {}, count = {}, "
            "accessor offset = {}",
            i,
            gltf_attribute.name.c_str(),
            erhe::dataformat::c_str(attribute_usage), // semantics
            attribute_index,
            c_str(accessor.componentType),
            fastgltf::internal::getAccessorTypeName(accessor.type),
            accessor.normalized != 0,
            accessor.count,
            accessor.byteOffset
        );
    }

    if (!has_finite_positions(triangle_soup, vertex_count)) {
        log_gltf->error("glTF primitive has a position that is not a finite number - primitive skipped");
        return {};
    }

    if (generate_tangents) {
        using namespace erhe::dataformat;
        const Attribute_stream position_attribute_  = triangle_soup.vertex_format.find_attribute(Vertex_attribute_usage::position);
        const Attribute_stream normal_attribute_    = triangle_soup.vertex_format.find_attribute(Vertex_attribute_usage::normal);
        const Attribute_stream texcoord_attribute_  = triangle_soup.vertex_format.find_attribute(Vertex_attribute_usage::tex_coord);
        const Attribute_stream tangent_attribute_   = triangle_soup.vertex_format.find_attribute(Vertex_attribute_usage::tangent);

        if (
            (position_attribute_ .attribute != nullptr) &&
            (normal_attribute_   .attribute != nullptr) &&
            (texcoord_attribute_ .attribute != nullptr) &&
            (tangent_attribute_  .attribute != nullptr)
            //(bitangent_attribute_.attribute != nullptr)
        ) {
            log_gltf->info("generating tangents using mikktspace");
            // Generate tangents with mikktspace

            uint8_t* vertex_data = triangle_soup.vertex_data.data();
            class Tangent_generation_context
            {
            public:
                std::span<uint32_t> indices;
                std::size_t         vertex_count;
                std::size_t         stride;
                const std::uint8_t* position_data;
                const std::uint8_t* normal_data;
                const std::uint8_t* texcoord_data;
                std::uint8_t*       tangent_data;
                std::uint8_t*       bitangent_data;
                Format              position_format;
                Format              normal_format;
                Format              texcoord_format;
                Format              tangent_format;
                Format              bitangent_format;
            };
            Tangent_generation_context context{
                .indices          = std::span<uint32_t>{triangle_soup.index_data.data(), triangle_soup.index_data.size()},
                .vertex_count     = vertex_count,
                .stride           = position_attribute_.stream->stride,
                .position_data    = vertex_data + position_attribute_ .attribute->offset,
                .normal_data      = vertex_data + normal_attribute_   .attribute->offset,
                .texcoord_data    = vertex_data + texcoord_attribute_ .attribute->offset,
                .tangent_data     = vertex_data + tangent_attribute_  .attribute->offset,
                .bitangent_data   = nullptr,
                .position_format  = position_attribute_ .attribute->format,
                .normal_format    = normal_attribute_   .attribute->format,
                .texcoord_format  = texcoord_attribute_ .attribute->format,
                .tangent_format   = tangent_attribute_  .attribute->format,
                .bitangent_format = erhe::dataformat::Format::format_undefined
            };
            SMikkTSpaceInterface mikktspace{
                .m_getNumFaces = [](const SMikkTSpaceContext* mikk_tspace_context) -> int {
                    Tangent_generation_context* context = static_cast<Tangent_generation_context*>(mikk_tspace_context->m_pUserData);
                    return static_cast<int>(context->indices.size() / 3);
                },
                .m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, int32_t) -> int {
                    return 3;
                },
                .m_getPosition = [](const SMikkTSpaceContext* mikk_tspace_context, float posOut[], int32_t face, int32_t vert) {
                    Tangent_generation_context* context = static_cast<Tangent_generation_context*>(mikk_tspace_context->m_pUserData);
                    float value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    const uint32_t v = context->indices[face * 3 + vert];
                    const std::uint8_t* src = reinterpret_cast<const std::uint8_t*>(context->position_data + context->stride * v);
                    convert(src, context->position_format, &value[0], Format::format_32_vec4_float, 1.0f);
                    posOut[0] = value[0];
                    posOut[1] = value[1];
                    posOut[2] = value[2];
                },
                .m_getNormal = [](const SMikkTSpaceContext* mikk_tspace_context, float normOut[], int32_t face, int32_t vert) {
                    Tangent_generation_context* context = static_cast<Tangent_generation_context*>(mikk_tspace_context->m_pUserData);
                    float value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    const uint32_t v = context->indices[face * 3 + vert];
                    const std::uint8_t* src = reinterpret_cast<const std::uint8_t*>(context->normal_data + context->stride * v);
                    convert(src, context->normal_format, &value[0], Format::format_32_vec4_float, 1.0f);
                    normOut[0] = value[0];
                    normOut[1] = value[1];
                    normOut[2] = value[2];
                },
                .m_getTexCoord = [](const SMikkTSpaceContext* mikk_tspace_context, float texcOut[], int32_t face, int32_t vert) {
                    Tangent_generation_context* context = static_cast<Tangent_generation_context*>(mikk_tspace_context->m_pUserData);
                    float value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    const uint32_t v = context->indices[face * 3 + vert];
                    const std::uint8_t* src = reinterpret_cast<const std::uint8_t*>(context->texcoord_data + context->stride * v);
                    convert(src, context->texcoord_format, &value[0], Format::format_32_vec4_float, 1.0f);
                    texcOut[0] = value[0];
                    texcOut[1] = value[1];
                },
                .m_setTSpaceBasic = nullptr,
                .m_setTSpace = [](
                    const SMikkTSpaceContext* mikk_tspace_context,
                    const float               tangent[],
                    const float               /*bitangent*/[],
                    const float               /*mag_s*/,
                    const float               /*mag_t*/,
                    const tbool               is_orientation_preserving,
                    const int                 face,
                    const int                 vert
                ) {
                    Tangent_generation_context* context = static_cast<Tangent_generation_context*>(mikk_tspace_context->m_pUserData);
                    float tangent_src[4] = { tangent[0], tangent[1], tangent[2], is_orientation_preserving ? -1.0f : 1.0f };
                    const uint32_t v = context->indices[face * 3 + vert];
                    std::uint8_t* tangent_dst = reinterpret_cast<std::uint8_t*>(context->tangent_data + context->stride * v);
                    convert(tangent_src, Format::format_32_vec4_float, tangent_dst, context->tangent_format, 1.0f);
                }
            };
            const SMikkTSpaceContext mikk_tspace_context {
                .m_pInterface = &mikktspace,
                .m_pUserData  = &context
            };
            const tbool res = genTangSpaceDefault(&mikk_tspace_context);
            if (res == 0) {
                log_gltf->warn("genTangSpaceDefault() failed");
            }
        } else {
            log_gltf->info("glTF does not have tangents, and not enough attributes to generate tangents&");
        }
    }

    if (inject_vertex_color) {
        using namespace erhe::dataformat;
        const Attribute_stream color_attribute_ = triangle_soup.vertex_format.find_attribute(Vertex_attribute_usage::color);
        ERHE_VERIFY(color_attribute_.attribute != nullptr);
        const float       opaque_white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        const std::size_t stride          = color_attribute_.stream->stride;
        const auto        color_format    = color_attribute_.attribute->format;
        uint8_t*          vertex_data     = triangle_soup.vertex_data.data();
        std::uint8_t*     color_data      = vertex_data + color_attribute_.attribute->offset;
        for (std::size_t v = 0; v < vertex_count; ++v) {
            std::uint8_t* dst = reinterpret_cast<std::uint8_t*>(color_data + v * stride);
            convert(opaque_white, Format::format_32_vec4_float, dst, color_format, 1.0f);
        }
    }

    return triangle_soup_shared;
}


namespace {

[[nodiscard]] auto stamp_source_file(const std::filesystem::path& path, std::uintmax_t& out_size, std::filesystem::file_time_type& out_write_time) -> bool
{
    std::error_code size_error;
    std::error_code time_error;
    const std::uintmax_t                  size       = std::filesystem::file_size(path, size_error);
    const std::filesystem::file_time_type write_time = std::filesystem::last_write_time(path, time_error);
    if (size_error || time_error) {
        return false;
    }
    out_size       = size;
    out_write_time = write_time;
    return true;
}

} // anonymous namespace

// Where a parse read glTF buffers from: a file, stamped at the parse, or a
// named buffer (doc/erhe/gltf.md "Reading buffers by range").
class Gltf_byte_source
{
public:
    std::filesystem::path                     path;
    std::uintmax_t                            size{0};
    std::filesystem::file_time_type           write_time{};
    std::string                               uri;
    std::shared_ptr<const Gltf_buffer_reader> reader;

    [[nodiscard]] auto is_named_buffer() const -> bool { return static_cast<bool>(reader); }
    [[nodiscard]] auto describe() const -> std::string { return is_named_buffer() ? uri : path.string(); }
    // A file has its recorded size and modification time; a named buffer never changes.
    [[nodiscard]] auto is_unchanged() const -> bool
    {
        if (is_named_buffer()) {
            return true;
        }
        std::uintmax_t                  current_size{0};
        std::filesystem::file_time_type current_write_time{};
        return stamp_source_file(path, current_size, current_write_time) && (current_size == size) && (current_write_time == write_time);
    }
};

// Where one glTF buffer's bytes are: the BIN chunk of the .glb, an external
// .bin or a named external buffer, at source_offset of that byte source.
class Gltf_buffer_origin
{
public:
    std::size_t source_index {0};
    std::size_t source_offset{0};
};

// Where one bufferView of the file is: its glTF buffer and its offset in
// that buffer, as the file says. The parse reads the views it needs eagerly
// into buffers of their own and repoints them (load_eager_buffer_views()),
// so the asset no longer tells where they are in the file.
class Gltf_view_place
{
public:
    std::size_t buffer_index{0};
    std::size_t byte_offset {0};
};

// Positional reads of a load's byte sources, shared by its tasks; file handles
// live until close() (doc/erhe/gltf.md "Reading buffers by range").
class Gltf_source_files
{
public:
    explicit Gltf_source_files(std::vector<Gltf_byte_source> sources)
        : m_sources{std::move(sources)}
        , m_readers(m_sources.size())
    {
    }

    [[nodiscard]] auto read(const std::size_t source_index, const std::uint64_t offset, const std::span<std::byte> out) -> bool
    {
        if (source_index >= m_sources.size()) {
            return false;
        }
        const Gltf_byte_source& source = m_sources[source_index];
        if (source.is_named_buffer()) {
            return source.reader->read_at(offset, out);
        }
        const erhe::file::Positional_file_reader* reader = nullptr;
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            if (!m_closed) {
                std::unique_ptr<erhe::file::Positional_file_reader>& slot = m_readers[source_index];
                if (!slot) {
                    slot = std::make_unique<erhe::file::Positional_file_reader>();
                    if (!slot->open(source.path)) {
                        slot.reset();
                        return false;
                    }
                }
                ++m_reads_in_flight;
                reader = slot.get();
            }
        }
        if (reader != nullptr) {
            const bool ok = reader->read_at(offset, out);
            const std::lock_guard<std::mutex> lock{m_mutex};
            --m_reads_in_flight;
            if (m_closed && (m_reads_in_flight == 0)) {
                m_readers.clear();
            }
            return ok;
        }
        erhe::file::Positional_file_reader one_off;
        return one_off.open(source.path) && one_off.read_at(offset, out);
    }

    void close()
    {
        for (const Gltf_byte_source& source : m_sources) {
            if (source.is_named_buffer()) {
                source.reader->close();
            }
        }
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_closed = true;
        if (m_reads_in_flight == 0) {
            m_readers.clear();
        }
    }

private:
    const std::vector<Gltf_byte_source>                              m_sources;
    std::mutex                                                       m_mutex;
    std::vector<std::unique_ptr<erhe::file::Positional_file_reader>> m_readers;          // under m_mutex
    std::size_t                                                      m_reads_in_flight{0}; // under m_mutex
    bool                                                             m_closed{false};      // under m_mutex
};

// The image and file uris of a glTF JSON as written (still percent-encoded); empty: no uri.
class Gltf_json_uris
{
public:
    std::vector<std::string> images; // per glTF image
    std::vector<std::string> files;  // per glTF 2.1 files entry
};

// The buffer origins of one parsed file, shared by the triangle soup sources
// of all its primitives.
class Gltf_buffer_origins
{
public:
    std::shared_ptr<Gltf_source_files>             source_files; // read handles; set by make_source_files()
    std::vector<Gltf_byte_source>                  sources;
    std::vector<std::optional<Gltf_buffer_origin>> buffers;     // per glTF buffer; nullopt: in memory (data URI, a parse from memory)
    std::vector<Gltf_view_place>                   view_places; // per glTF bufferView, as the file has it
    Gltf_json_uris                                 json_uris;   // moved into the parser by parse_gltf()

    void make_source_files()
    {
        source_files = std::make_shared<Gltf_source_files>(sources);
    }
};

namespace {

[[nodiscard]] auto stamp_source_file(const std::filesystem::path& path, Gltf_byte_source& out) -> bool
{
    out.path = path;
    return stamp_source_file(path, out.size, out.write_time);
}

[[nodiscard]] auto read_u32_le(const std::array<unsigned char, 4>& bytes) -> uint32_t
{
    return
        static_cast<uint32_t>(bytes[0])         |
        (static_cast<uint32_t>(bytes[1]) <<  8) |
        (static_cast<uint32_t>(bytes[2]) << 16) |
        (static_cast<uint32_t>(bytes[3]) << 24);
}

// fastgltf::URI holds and writes its argument verbatim, so it gets the already encoded uri.
[[nodiscard]] auto make_fastgltf_uri(const std::string_view encoded_uri) -> fastgltf::box<fastgltf::URI>
{
    return fastgltf::box<fastgltf::URI>{fastgltf::URI{encoded_uri}};
}

void read_json_uris(const simdjson::dom::element& root, const char* const key, std::vector<std::string>& out)
{
    simdjson::dom::array array;
    if (root[key].get_array().get(array) != simdjson::SUCCESS) {
        return;
    }
    for (simdjson::dom::element element : array) {
        std::string_view uri_string;
        if (element["uri"].get_string().get(uri_string) == simdjson::SUCCESS) {
            out.emplace_back(uri_string);
        } else {
            out.emplace_back();
        }
    }
}

[[nodiscard]] auto read_gltf_json_uris(const simdjson::dom::element& root) -> Gltf_json_uris
{
    Gltf_json_uris uris;
    read_json_uris(root, "images", uris.images);
    read_json_uris(root, "files",  uris.files);
    return uris;
}

} // anonymous namespace

// The byte source of each glTF buffer `json_text` names: the BIN chunk, a
// named buffer the resolver knows or an external .bin; null for bad JSON.
[[nodiscard]] auto make_buffer_origins(
    const std::string&                               json_text,
    const std::optional<std::size_t>                 bin_chunk_offset,
    const std::filesystem::path&                     glb_path,
    const std::shared_ptr<const Gltf_buffer_reader>& glb_reader, // set: the GLB is read through it, not from glb_path
    const std::filesystem::path&                     base_directory,
    const std::size_t                                buffer_count,
    const Gltf_buffer_resolver&                      resolver
) -> std::shared_ptr<const Gltf_buffer_origins>
{
    simdjson::dom::parser  parser;
    simdjson::dom::element root;
    if (parser.parse(simdjson::padded_string{json_text}).get(root) != simdjson::SUCCESS) {
        return {};
    }
    std::shared_ptr<Gltf_buffer_origins> origins = std::make_shared<Gltf_buffer_origins>();
    origins->buffers.resize(buffer_count);
    origins->json_uris = read_gltf_json_uris(root);
    simdjson::dom::array buffers;
    if (root["buffers"].get_array().get(buffers) != simdjson::SUCCESS) {
        return origins;
    }
    std::size_t buffer_index = 0;
    for (simdjson::dom::element buffer : buffers) {
        if (buffer_index >= buffer_count) {
            break;
        }
        const std::size_t this_index = buffer_index++;
        std::string_view uri_string;
        if (buffer["uri"].get_string().get(uri_string) != simdjson::SUCCESS) {
            if ((this_index == 0) && bin_chunk_offset.has_value() && glb_reader) {
                Gltf_byte_source bin_chunk;
                bin_chunk.uri    = glb_path.string() + " (BIN chunk)";
                bin_chunk.reader = glb_reader;
                origins->sources.push_back(std::move(bin_chunk));
                origins->buffers[this_index] = Gltf_buffer_origin{.source_index = origins->sources.size() - 1, .source_offset = bin_chunk_offset.value()};
            } else if ((this_index == 0) && bin_chunk_offset.has_value()) {
                Gltf_byte_source source_file;
                if (stamp_source_file(glb_path, source_file)) {
                    origins->sources.push_back(std::move(source_file));
                    origins->buffers[this_index] = Gltf_buffer_origin{.source_index = origins->sources.size() - 1, .source_offset = bin_chunk_offset.value()};
                }
            }
            continue;
        }
        if (resolver && !uri_string.starts_with("data:")) {
            std::shared_ptr<const Gltf_buffer_reader> reader = resolver(uri_string);
            if (reader) {
                Gltf_byte_source named_buffer;
                named_buffer.uri    = std::string{uri_string};
                named_buffer.reader = std::move(reader);
                origins->sources.push_back(std::move(named_buffer));
                origins->buffers[this_index] = Gltf_buffer_origin{.source_index = origins->sources.size() - 1, .source_offset = 0};
                continue;
            }
        }
        const std::optional<std::filesystem::path> file_path = gltf_uri_to_file_path(uri_string);
        if (!file_path.has_value()) {
            continue;
        }
        Gltf_byte_source source_file;
        if (stamp_source_file(base_directory / file_path.value(), source_file)) {
            origins->sources.push_back(std::move(source_file));
            origins->buffers[this_index] = Gltf_buffer_origin{.source_index = origins->sources.size() - 1, .source_offset = 0};
        }
    }
    return origins;
}

constexpr uint32_t glb_magic      = 0x46546C67u; // "glTF"
constexpr uint32_t glb_chunk_json = 0x4E4F534Au; // "JSON"
constexpr uint32_t glb_chunk_bin  = 0x004E4942u; // "BIN\0"

// Resolves where the buffers of the glTF file at `path` live on disk: reads
// the JSON (the whole .gltf, or the JSON chunk of a .glb) for the buffer
// URIs, and the .glb chunk headers for the BIN chunk offset. Null when the
// file cannot be read or is not glTF.
[[nodiscard]] auto resolve_gltf_buffer_origins(
    const std::filesystem::path& path,
    const std::size_t            buffer_count,
    const Gltf_buffer_resolver&  resolver
) -> std::shared_ptr<const Gltf_buffer_origins>
{
    ERHE_PROFILE_FUNCTION();

    std::ifstream file{path, std::ios::binary};
    if (!file) {
        return {};
    }

    std::array<unsigned char, 4> word{};
    file.read(reinterpret_cast<char*>(word.data()), 4);
    const bool is_glb = file && (read_u32_le(word) == glb_magic);

    std::string               json_text;
    std::optional<std::size_t> bin_chunk_offset;
    if (is_glb) {
        // 12 byte header, then the JSON chunk (length, type, data), then the
        // BIN chunk (length, type, data).
        file.seekg(12);
        file.read(reinterpret_cast<char*>(word.data()), 4);
        const uint32_t json_length = read_u32_le(word);
        file.read(reinterpret_cast<char*>(word.data()), 4);
        if (!file || (read_u32_le(word) != glb_chunk_json)) {
            return {};
        }
        json_text.resize(json_length);
        file.read(json_text.data(), static_cast<std::streamsize>(json_length));
        if (!file) {
            return {};
        }
        // The BIN chunk is optional (every buffer may have a uri).
        std::array<unsigned char, 4> bin_type{};
        file.read(reinterpret_cast<char*>(word.data()), 4);
        file.read(reinterpret_cast<char*>(bin_type.data()), 4);
        if (file && (read_u32_le(bin_type) == glb_chunk_bin)) {
            bin_chunk_offset = std::size_t{12} + 8 + json_length + 8;
        }
        file.clear();
    } else {
        file.seekg(0, std::ios::end);
        const std::streamoff file_size = file.tellg();
        file.seekg(0);
        json_text.resize(static_cast<std::size_t>(file_size));
        file.read(json_text.data(), file_size);
    }
    if (!file) {
        return {};
    }
    return make_buffer_origins(json_text, bin_chunk_offset, path, {}, path.parent_path(), buffer_count, resolver);
}

// The JSON of a glTF in memory: the JSON chunk of a GLB, or the whole text; nullopt for a bad GLB.
[[nodiscard]] auto get_gltf_json_text_in_memory(const std::span<const std::byte> glb_data) -> std::optional<std::string>
{
    const auto read_word = [glb_data](const std::size_t offset) -> uint32_t {
        std::array<unsigned char, 4> word{};
        std::memcpy(word.data(), glb_data.data() + offset, 4);
        return read_u32_le(word);
    };
    if ((glb_data.size() >= 20) && (read_word(0) == glb_magic)) {
        const std::size_t json_length = read_word(12);
        if ((read_word(16) != glb_chunk_json) || ((glb_data.size() - 20) < json_length)) {
            return std::nullopt;
        }
        return std::string{reinterpret_cast<const char*>(glb_data.data() + 20), json_length};
    }
    return std::string{reinterpret_cast<const char*>(glb_data.data()), glb_data.size()};
}

// The same for a glTF parsed from memory: its BIN chunk is resident, so only
// external buffers get an origin.
[[nodiscard]] auto resolve_gltf_buffer_origins_in_memory(
    const std::span<const std::byte> glb_data,
    const std::filesystem::path&     base_directory,
    const std::size_t                buffer_count,
    const Gltf_buffer_resolver&      resolver
) -> std::shared_ptr<const Gltf_buffer_origins>
{
    const std::optional<std::string> json_text = get_gltf_json_text_in_memory(glb_data);
    if (!json_text.has_value()) {
        return {};
    }
    return make_buffer_origins(json_text.value(), std::nullopt, {}, {}, base_directory, buffer_count, resolver);
}

// The image and file uris of a glTF in memory whose buffers need no origins.
[[nodiscard]] auto read_gltf_json_uris_in_memory(const std::span<const std::byte> glb_data) -> Gltf_json_uris
{
    const std::optional<std::string> json_text = get_gltf_json_text_in_memory(glb_data);
    if (!json_text.has_value()) {
        return {};
    }
    simdjson::dom::parser  parser;
    simdjson::dom::element root;
    if (parser.parse(simdjson::padded_string{json_text.value()}).get(root) != simdjson::SUCCESS) {
        return {};
    }
    return read_gltf_json_uris(root);
}

// The same for a GLB read through a Gltf_buffer_reader: the JSON chunk read
// once more, the BIN chunk a byte source over the reader, as a file's.
[[nodiscard]] auto resolve_gltf_buffer_origins_from_reader(
    const std::shared_ptr<const Gltf_buffer_reader>& reader,
    const std::uint64_t                              glb_size,
    const std::filesystem::path&                     path,
    const std::size_t                                buffer_count,
    const Gltf_buffer_resolver&                      resolver
) -> std::shared_ptr<const Gltf_buffer_origins>
{
    std::array<std::byte, 20> header{};
    if ((glb_size < header.size()) || !reader->read_at(0, header)) {
        return {};
    }
    const auto read_word = [](const std::span<const std::byte> bytes, const std::size_t offset) -> uint32_t {
        std::array<unsigned char, 4> word{};
        std::memcpy(word.data(), bytes.data() + offset, 4);
        return read_u32_le(word);
    };
    if ((read_word(header, 0) != glb_magic) || (read_word(header, 16) != glb_chunk_json)) {
        return {};
    }
    const std::uint64_t json_length = read_word(header, 12);
    if ((glb_size - 20) < json_length) {
        return {};
    }
    std::string json_text(static_cast<std::size_t>(json_length), '\0');
    if (!reader->read_at(20, std::as_writable_bytes(std::span<char>{json_text}))) {
        return {};
    }
    // The BIN chunk is optional (every buffer may have a uri).
    std::optional<std::size_t> bin_chunk_offset;
    const std::uint64_t        bin_header_offset = 20 + json_length;
    std::array<std::byte, 8>   bin_header{};
    if (((bin_header_offset + bin_header.size()) <= glb_size) && reader->read_at(bin_header_offset, bin_header) && (read_word(bin_header, 4) == glb_chunk_bin)) {
        bin_chunk_offset = static_cast<std::size_t>(bin_header_offset + bin_header.size());
    }
    return make_buffer_origins(json_text, bin_chunk_offset, path, reader, gltf_base_directory(path), buffer_count, resolver);
}

// The prepared mesh data statistics of one parse, shared by the payloads of
// its primitives (recorded when each one is validated, during the parse or
// in a deferred load's build jobs).
class Gltf_prepared_statistics
{
public:
    std::mutex                    mutex;
    Gltf_prepared_mesh_statistics statistics;
};

// A raw bufferView a prepared mesh data extension names.
class Gltf_prepared_view
{
public:
    bool                   has_stride {false};
    std::size_t            byte_stride{0};
    std::size_t            byte_length{0};
    bool                   is_resident{false}; // resident_bytes holds the view
    std::vector<std::byte> resident_bytes;
    bool                   in_source    {false}; // byte_length bytes at source_offset of origins->sources[source_index]
    std::size_t            source_index {0};
    std::size_t            source_offset{0};
};

// Bytes validate() read from the file, kept alive while it runs.
class Gltf_prepared_read_storage
{
public:
    std::vector<std::vector<std::byte>> blocks;
};

namespace {

// 16 lowercase hexadecimal digits, most significant first.
[[nodiscard]] auto parse_hex_hash(const std::string_view text, std::uint64_t& out_value) -> bool
{
    if (text.size() != 16) {
        return false;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        std::uint64_t digit = 0;
        if ((c >= '0') && (c <= '9')) {
            digit = static_cast<std::uint64_t>(c - '0');
        } else if ((c >= 'a') && (c <= 'f')) {
            digit = static_cast<std::uint64_t>(c - 'a') + 10;
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    out_value = value;
    return true;
}

// Parses one prepared mesh data extension payload: a JSON object with
// "version": 1.
[[nodiscard]] auto parse_extension_object(
    simdjson::dom::parser& json_parser,
    const std::string&     json,
    simdjson::dom::object& out_object
) -> bool
{
    simdjson::dom::element root;
    if (json_parser.parse(simdjson::padded_string{json}).get(root) != simdjson::SUCCESS) {
        return false;
    }
    if (root.get_object().get(out_object) != simdjson::SUCCESS) {
        return false;
    }
    std::uint64_t version = 0;
    return (out_object.at_key("version").get_uint64().get(version) == simdjson::SUCCESS) && (version == 1);
}

// The raw bufferView indices a primitive's prepared mesh data names:
// ERHE_mesh_topology vertex_points and the nodes / primitive_ids of every
// ERHE_raytrace_bvh build. Malformed JSON names none (validate() rejects it).
[[nodiscard]] auto collect_prepared_view_indices(const Prepared_extension_json& json) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> indices;
    simdjson::dom::parser json_parser;
    simdjson::dom::object object;
    std::uint64_t         value{0};
    if (!json.topology.empty() && parse_extension_object(json_parser, json.topology, object)) {
        if (object.at_key("vertex_points").get_uint64().get(value) == simdjson::SUCCESS) {
            indices.push_back(value);
        }
    }
    if (!json.gpu_streams.empty() && parse_extension_object(json_parser, json.gpu_streams, object)) {
        simdjson::dom::array variants;
        if (object.at_key("variants").get_array().get(variants) == simdjson::SUCCESS) {
            for (const simdjson::dom::element variant : variants) {
                simdjson::dom::array streams;
                if (variant["streams"].get_array().get(streams) != simdjson::SUCCESS) {
                    continue;
                }
                for (const simdjson::dom::element stream : streams) {
                    if (stream["bufferView"].get_uint64().get(value) == simdjson::SUCCESS) {
                        indices.push_back(value);
                    }
                }
            }
        }
    }
    if (!json.lod.empty() && parse_extension_object(json_parser, json.lod, object)) {
        if (object.at_key("indices").get_uint64().get(value) == simdjson::SUCCESS) {
            indices.push_back(value);
        }
    }
    if (!json.bvh.empty() && parse_extension_object(json_parser, json.bvh, object)) {
        simdjson::dom::array builds;
        if (object.at_key("builds").get_array().get(builds) == simdjson::SUCCESS) {
            for (const simdjson::dom::element build_element : builds) {
                simdjson::dom::object build;
                if (build_element.get_object().get(build) != simdjson::SUCCESS) {
                    continue;
                }
                if (build.at_key("nodes").get_uint64().get(value) == simdjson::SUCCESS) {
                    indices.push_back(value);
                }
                if (build.at_key("primitive_ids").get_uint64().get(value) == simdjson::SUCCESS) {
                    indices.push_back(value);
                }
            }
        }
    }
    return indices;
}

// The accessors ERHE_gpu_vertex_streams names in its variants' attributes.
[[nodiscard]] auto collect_gpu_stream_accessor_indices(const Prepared_extension_json& json) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> indices;
    simdjson::dom::parser json_parser;
    simdjson::dom::object object;
    if (json.gpu_streams.empty() || !parse_extension_object(json_parser, json.gpu_streams, object)) {
        return indices;
    }
    simdjson::dom::array variants;
    if (object.at_key("variants").get_array().get(variants) != simdjson::SUCCESS) {
        return indices;
    }
    for (const simdjson::dom::element variant : variants) {
        simdjson::dom::object attributes;
        if (variant["attributes"].get_object().get(attributes) != simdjson::SUCCESS) {
            continue;
        }
        for (const simdjson::dom::key_value_pair attribute : attributes) {
            std::uint64_t value{0};
            if (attribute.value["accessor"].get_uint64().get(value) == simdjson::SUCCESS) {
                indices.push_back(value);
            }
        }
    }
    return indices;
}

// A float written as a C99 hexadecimal floating-point string (%a), parsed
// exactly. ERHE_gpu_vertex_streams stores its affines this way so they reach
// the decoders bit for bit.
[[nodiscard]] auto parse_hex_float(const std::string_view text, float& out_value) -> bool
{
    if ((text.size() < 3) || (text.size() > 40)) {
        return false;
    }
    const std::string terminated{text};
    char* end = nullptr;
    const double value = std::strtod(terminated.c_str(), &end);
    if ((end != terminated.c_str() + terminated.size()) || (terminated.find('x') == std::string::npos)) {
        return false;
    }
    const float narrowed = static_cast<float>(value);
    if (static_cast<double>(narrowed) != value) {
        return false; // not a float value
    }
    out_value = narrowed;
    return true;
}

// `count` hexadecimal floats from a JSON array of strings; an absent member is none.
[[nodiscard]] auto parse_hex_float_array(const simdjson::simdjson_result<simdjson::dom::element> element, const std::size_t count, float* const out_values) -> bool
{
    simdjson::dom::array array;
    if ((element.get_array().get(array) != simdjson::SUCCESS) || (array.size() != count)) {
        return false;
    }
    std::size_t i = 0;
    for (const simdjson::dom::element item : array) {
        std::string_view text;
        if ((item.get_string().get(text) != simdjson::SUCCESS) || !parse_hex_float(text, out_values[i])) {
            return false;
        }
        ++i;
    }
    return true;
}

// The `settings` of an ERHE_mesh_lod value (doc/gltf_extensions/ERHE_mesh_lod.md
// "Validation / fallback"); an empty string when they parse and are in range.
[[nodiscard]] auto read_mesh_lod_settings(const simdjson::dom::object extension_object, erhe::primitive::Lod_settings& out_settings) -> std::string
{
    simdjson::dom::object settings;
    if (extension_object.at_key("settings").get_object().get(settings) != simdjson::SUCCESS) {
        return "malformed settings";
    }
    std::uint64_t    level_count{0};
    std::string_view attributes;
    std::string_view border;
    std::string_view seams;
    std::string_view fallback;
    const auto read_float = [&settings](const char* const key, float& out_value) -> bool {
        std::string_view value_text;
        return (settings.at_key(key).get_string().get(value_text) == simdjson::SUCCESS) && parse_hex_float(value_text, out_value);
    };
    if (
        (settings.at_key("level_count").get_uint64().get(level_count) != simdjson::SUCCESS) ||
        (level_count < 2) || (level_count > erhe::primitive::max_lod_levels) ||
        !read_float("ratio",              out_settings.ratio)         ||
        !read_float("normal_weight",      out_settings.normal_weight) ||
        !read_float("color_weight",       out_settings.color_weight)  ||
        !read_float("normal_merge_angle", out_settings.normal_merge_angle) ||
        (settings.at_key("attributes").get_string().get(attributes) != simdjson::SUCCESS) ||
        (settings.at_key("border"    ).get_string().get(border    ) != simdjson::SUCCESS) ||
        (settings.at_key("seams"     ).get_string().get(seams     ) != simdjson::SUCCESS) ||
        (settings.at_key("fallback"  ).get_string().get(fallback  ) != simdjson::SUCCESS)
    ) {
        return "malformed settings";
    }
    if (
        !(out_settings.ratio > 0.0f) || !(out_settings.ratio < 1.0f) ||
        !(out_settings.normal_weight >= 0.0f) || !std::isfinite(out_settings.normal_weight) ||
        !(out_settings.color_weight  >= 0.0f) || !std::isfinite(out_settings.color_weight)  ||
        !(out_settings.normal_merge_angle >= 0.0f) || !(out_settings.normal_merge_angle <= 180.0f)
    ) {
        // The ranges an on-request generation accepts (the LOD
        // window, MCP generate_lods).
        return "settings out of range";
    }
    out_settings.level_count = static_cast<std::size_t>(level_count);
    if      (attributes == "positions_only"    ) { out_settings.attributes = erhe::primitive::Lod_attributes::positions_only;     }
    else if (attributes == "normals_and_colors") { out_settings.attributes = erhe::primitive::Lod_attributes::normals_and_colors; }
    else { return "malformed settings"; }
    if      (border == "free"  ) { out_settings.border = erhe::primitive::Lod_border::free;   }
    else if (border == "locked") { out_settings.border = erhe::primitive::Lod_border::locked; }
    else { return "malformed settings"; }
    if      (seams == "keep"      ) { out_settings.seams = erhe::primitive::Lod_seams::keep;       }
    else if (seams == "permissive") { out_settings.seams = erhe::primitive::Lod_seams::permissive; }
    else { return "malformed settings"; }
    if      (fallback == "none"  ) { out_settings.fallback = erhe::primitive::Lod_fallback::none;   }
    else if (fallback == "sloppy") { out_settings.fallback = erhe::primitive::Lod_fallback::sloppy; }
    else { return "malformed settings"; }
    return {};
}

} // anonymous namespace

// The prepared mesh data of one soup primitive, captured at the parse
// (Gltf_parser::make_prepared_payload()) and validated against the soup
// when it is loaded - during the parse, or in a deferred load's build job
// (Gltf_triangle_soup_source::load_prepared_data()). All-or-nothing per
// extension with the dependency rule (a rejected ERHE_mesh_optimized rejects
// the other two as well); every validation is counted in `statistics`.
class Gltf_prepared_payload
{
public:
    std::string                                name;
    std::string                                marker_reason;  // ERHE_mesh_optimized checks of the JSON and accessors; empty = passed
    erhe::primitive::Prepared_primitive_data   marker;         // its options, content hash, box, sphere
    std::size_t                                position_count{0};
    std::string                                topology_json;
    std::string                                bvh_json;
    std::string                                gpu_streams_json; // ERHE_gpu_vertex_streams
    std::string                                lod_json;         // ERHE_mesh_lod
    std::map<std::uint64_t, Gltf_prepared_view> views;
    std::shared_ptr<const Gltf_buffer_origins> origins;
    std::shared_ptr<Gltf_prepared_statistics>  statistics;

    // The accepted payloads, or null when ERHE_mesh_optimized is rejected
    // (the primitive then loads as a plain soup). Reads the file-backed
    // views now, with a handle of its own.
    [[nodiscard]] auto validate(const erhe::primitive::Triangle_soup& soup) const -> std::shared_ptr<erhe::primitive::Prepared_primitive_data>
    {
        const std::vector<float> positions_xyz = erhe::primitive::get_float_positions(soup);
        return validate(soup.index_data, positions_xyz, soup.lod_index_data, Validation_counting::always);
    }

    enum class Validation_counting : unsigned int {
        always,          // a soup load: every validation is counted
        accepted_only    // a stored stream load: a rejection is not counted, the soup load that follows counts it
    };

    // The checks of validate() on the core's indices and float positions.
    [[nodiscard]] auto validate(
        const std::span<const uint32_t> indices,
        const std::vector<float>&       positions_xyz,
        const std::span<const uint32_t> lod_indices,
        const Validation_counting       counting
    ) const -> std::shared_ptr<erhe::primitive::Prepared_primitive_data>
    {
        ERHE_PROFILE_FUNCTION();

        std::vector<std::string> rejections; // "<extension>: <reason>"
        const auto reject = [this, &rejections](const char* const extension, const std::string& reason, const std::string& detail) {
            log_gltf->warn(
                "prepared mesh data: primitive '{}' {} rejected: {}{}{}",
                name, extension, reason, detail.empty() ? "" : " - ", detail
            );
            rejections.push_back(fmt::format("{}: {}", extension, reason));
        };

        std::shared_ptr<erhe::primitive::Prepared_primitive_data> data = std::make_shared<erhe::primitive::Prepared_primitive_data>(marker);
        bool topology_used = false;
        bool bvh_used      = false;
        bool lod_used      = false;
        bool lod_rejected  = false;
        bool pieces_rejected = false;
        Gltf_prepared_read_storage storage;

        std::string optimized_reason = marker_reason;
        if (optimized_reason.empty() && positions_xyz.empty()) {
            optimized_reason = "POSITION, NORMAL or TANGENT is not float";
        }
        if (optimized_reason.empty() && ((positions_xyz.size() / 3) != position_count)) {
            optimized_reason = "attribute counts differ";
        }
        if (optimized_reason.empty()) {
            // Contract items 5 and 6, index range, content hash.
            optimized_reason = erhe::primitive::validate_prepared_core(indices, positions_xyz, marker.content_hash);
        }
        if (!optimized_reason.empty()) {
            reject("ERHE_mesh_optimized", optimized_reason, {});
            data.reset();
        } else {
            if (!topology_json.empty()) {
                erhe::primitive::Vertex_colocation colocation;
                const std::string reason = read_mesh_topology(storage, topology_json, positions_xyz, colocation);
                if (!reason.empty()) {
                    reject("ERHE_mesh_topology", reason, {});
                } else {
                    data->colocation = std::move(colocation);
                    topology_used = true;
                }
            }
            if (!bvh_json.empty()) {
                erhe::raytrace::Prebuilt_bvh bvh;
                std::string                  detail;
                const std::string reason = read_raytrace_bvh(storage, bvh_json, indices, positions_xyz, bvh, detail);
                if (!reason.empty()) {
                    reject("ERHE_raytrace_bvh", reason, detail);
                } else {
                    data->bvh = std::move(bvh);
                    bvh_used = true;
                }
            }
            if (!lod_json.empty()) {
                erhe::primitive::Stored_lod_chain lod;
                const std::string reason = read_mesh_lod(positions_xyz.size() / 3, lod_indices, lod);
                if (!reason.empty()) {
                    reject("ERHE_mesh_lod", reason, {});
                    lod_rejected = true;
                } else {
                    data->lod = std::move(lod);
                    lod_used = true;
                }
            }
            // The pieces tile level 0 and the accepted chain's levels
            // (doc/erhe/primitive.md "Pieces"); a rejected chain leaves
            // the pieces nothing to describe past level 0.
            if (data->pieces.has_value()) {
                std::vector<std::size_t> level_index_counts{indices.size()};
                if (data->lod.has_value()) {
                    for (const erhe::primitive::Lod_chain_indices::Level& level : data->lod->chain.levels) {
                        level_index_counts.push_back(level.index_count);
                    }
                }
                const std::string reason = erhe::primitive::validate_mesh_pieces(data->pieces.value(), level_index_counts);
                if (!reason.empty()) {
                    reject("ERHE_mesh_optimized pieces", reason, {});
                    data->pieces.reset();
                    pieces_rejected = true;
                }
            }
        }

        // A stored-streams load falls back to the soup path (which counts) for
        // a rejection of the data the streams depend on. A rejected
        // ERHE_mesh_lod drops only the chain (doc/gltf_extensions/ERHE_mesh_lod.md
        // "Validation / fallback"): the stored streams load without it and the
        // rejection is counted here, logged once by reject() above.
        // A rejected pieces member drops the pieces the same way.
        const bool only_lod_rejected = (rejections.size() == (static_cast<std::size_t>(lod_rejected) + static_cast<std::size_t>(pieces_rejected))) && (lod_rejected || pieces_rejected);
        if ((counting == Validation_counting::accepted_only) && !rejections.empty() && !only_lod_rejected) {
            return {};
        }
        if (statistics) {
            const std::lock_guard<std::mutex> lock{statistics->mutex};
            Gltf_prepared_mesh_statistics& counts = statistics->statistics;
            if (rejections.empty()) {
                ++counts.used_count;
            } else {
                ++counts.rejected_count;
                for (const std::string& rejection : rejections) {
                    ++counts.rejection_reasons[rejection];
                }
            }
            if (topology_used) {
                ++counts.topology_used_count;
            }
            if (bvh_used) {
                ++counts.bvh_used_count;
            }
            if (lod_used) {
                ++counts.lod_used_count;
            }
        }
        return data;
    }

    // ERHE_gpu_vertex_streams (doc/erhe/gltf.md "GPU vertex streams on export"
    // "Loader"): the variants matching the request, read, with the core
    // indices (read by the caller, UNSIGNED_INT) validated with the prepared
    // mesh data against the stored base positions. Null with out_reason (a
    // fixed phrase) when anything does not match; the soup path then loads.
    [[nodiscard]] auto load_stored_streams(
        const erhe::primitive::Stored_vertex_stream_request& request,
        std::vector<uint8_t>&&                               indices,
        const std::size_t                                    index_count,
        const bool                                           has_vertex_colors,
        std::string&                                         out_reason
    ) const -> std::unique_ptr<erhe::primitive::Stored_vertex_streams>
    {
        ERHE_PROFILE_FUNCTION();

        if (gpu_streams_json.empty()) {
            out_reason = "no stored streams";
            return {};
        }
        if (!marker_reason.empty()) {
            out_reason = "prepared data rejected";
            return {};
        }
        if ((request.base_format == nullptr) || (request.index_type != erhe::dataformat::Format::format_32_scalar_uint)) {
            out_reason = "index format differs";
            return {};
        }
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        if (!parse_extension_object(json_parser, gpu_streams_json, extension_object)) {
            out_reason = "malformed JSON or unsupported version";
            return {};
        }
        std::int64_t encoding_version{0};
        if ((extension_object.at_key("encoding_version").get_int64().get(encoding_version) != simdjson::SUCCESS) || (encoding_version != request.encoding_version)) {
            out_reason = "encoding version differs";
            return {};
        }
        simdjson::dom::array variants;
        if (extension_object.at_key("variants").get_array().get(variants) != simdjson::SUCCESS) {
            out_reason = "malformed variants";
            return {};
        }
        simdjson::dom::object base_variant;
        simdjson::dom::object optimized_variant;
        bool has_base      = false;
        bool has_optimized = false;
        for (const simdjson::dom::element element : variants) {
            simdjson::dom::object variant;
            std::string_view      role;
            if ((element.get_object().get(variant) != simdjson::SUCCESS) || (variant.at_key("role").get_string().get(role) != simdjson::SUCCESS)) {
                continue;
            }
            if ((role == "base") && !has_base) {
                base_variant = variant;
                has_base     = true;
            } else if ((role == "optimized") && !has_optimized) {
                optimized_variant = variant;
                has_optimized     = true;
            }
        }
        if (!has_base || !has_optimized) {
            out_reason = "missing variant";
            return {};
        }

        std::unique_ptr<erhe::primitive::Stored_vertex_streams> stored = std::make_unique<erhe::primitive::Stored_vertex_streams>();
        stored->vertex_count      = position_count;
        stored->index_count       = index_count;
        stored->has_vertex_colors = has_vertex_colors;

        // Affines of the optimized encoding, as stored; the base build of the
        // same core computes the same ones.
        simdjson::dom::object optimized_attributes;
        if (optimized_variant.at_key("attributes").get_object().get(optimized_attributes) != simdjson::SUCCESS) {
            out_reason = "malformed attributes";
            return {};
        }
        {
            simdjson::dom::element position;
            if (optimized_attributes.at_key("POSITION").get(position) == simdjson::SUCCESS) {
                float scale [3];
                float offset[3];
                if (!parse_hex_float_array(position["scale"], 3, scale) || !parse_hex_float_array(position["offset"], 3, offset)) {
                    out_reason = "malformed affine";
                    return {};
                }
                // w as get_position_quantization() writes it.
                stored->position_quantization.scale  = glm::vec4{scale [0], scale [1], scale [2], 0.0f};
                stored->position_quantization.offset = glm::vec4{offset[0], offset[1], offset[2], 0.0f};
            }
            for (int channel = 0; channel < 2; ++channel) {
                simdjson::dom::element texcoord;
                if (optimized_attributes.at_key((channel == 0) ? "TEXCOORD_0" : "TEXCOORD_1").get(texcoord) != simdjson::SUCCESS) {
                    continue;
                }
                float scale [2];
                float offset[2];
                if (!parse_hex_float_array(texcoord["scale"], 2, scale) || !parse_hex_float_array(texcoord["offset"], 2, offset)) {
                    out_reason = "malformed affine";
                    return {};
                }
                stored->texcoord_quantization.scale [(2 * channel) + 0] = scale [0];
                stored->texcoord_quantization.scale [(2 * channel) + 1] = scale [1];
                stored->texcoord_quantization.offset[(2 * channel) + 0] = offset[0];
                stored->texcoord_quantization.offset[(2 * channel) + 1] = offset[1];
            }
        }

        const auto read_variant = [&](const simdjson::dom::object& variant, const erhe::dataformat::Vertex_format& format, erhe::primitive::Stored_vertex_variant& out_variant) -> std::string {
            std::string_view signature;
            if ((variant.at_key("signature").get_string().get(signature) != simdjson::SUCCESS) || (signature != erhe::dataformat::get_vertex_format_signature(format))) {
                return "signature differs";
            }
            simdjson::dom::array streams;
            if ((variant.at_key("streams").get_array().get(streams) != simdjson::SUCCESS) || (streams.size() != format.streams.size())) {
                return "signature differs";
            }
            std::size_t stream_index = 0;
            for (const simdjson::dom::element stream : streams) {
                const std::size_t stride      = format.streams[stream_index].stride;
                const std::size_t byte_length = stride * position_count;
                std::uint64_t view_index{0};
                std::string_view fill;
                std::uint64_t fill_stride{0};
                if (stream["bufferView"].get_uint64().get(view_index) == simdjson::SUCCESS) {
                    const auto i = views.find(view_index);
                    if ((i == views.end()) || !i->second.has_stride || (i->second.byte_stride != stride) || (i->second.byte_length != byte_length)) {
                        return "stream view mismatch";
                    }
                    std::vector<uint8_t> bytes(byte_length);
                    const std::string read_reason = read_view_into(i->second, std::span<std::byte>{reinterpret_cast<std::byte*>(bytes.data()), bytes.size()});
                    if (!read_reason.empty()) {
                        return read_reason;
                    }
                    out_variant.streams.push_back(std::move(bytes));
                } else if (
                    (stream["fill"].get_string().get(fill) == simdjson::SUCCESS) && (fill == "zero") &&
                    (stream["byteStride"].get_uint64().get(fill_stride) == simdjson::SUCCESS) && (fill_stride == stride)
                ) {
                    out_variant.streams.emplace_back(byte_length, uint8_t{0});
                } else {
                    return "stream view mismatch";
                }
                ++stream_index;
            }
            return {};
        };
        std::string reason = read_variant(base_variant, *request.base_format, stored->base);
        if (!reason.empty()) {
            out_reason = "base " + reason;
            return {};
        }
        if (request.optimized_format != nullptr) {
            stored->optimized.emplace();
            reason = read_variant(optimized_variant, *request.optimized_format, stored->optimized.value());
            if (!reason.empty()) {
                out_reason = "optimized " + reason;
                return {};
            }
        }

        // Float positions of the core from the base stream that holds them.
        const erhe::dataformat::Attribute_stream position = request.base_format->find_attribute(erhe::dataformat::Vertex_attribute_usage::position, 0);
        if ((position.attribute == nullptr) || (position.attribute->format != erhe::dataformat::Format::format_32_vec3_float)) {
            out_reason = "base positions not float";
            return {};
        }
        const std::size_t           position_stream = static_cast<std::size_t>(position.stream - request.base_format->streams.data());
        const std::vector<uint8_t>& position_bytes  = stored->base.streams[position_stream];
        stored->positions_xyz.resize(3 * position_count);
        for (std::size_t i = 0; i < position_count; ++i) {
            std::memcpy(&stored->positions_xyz[3 * i], position_bytes.data() + (i * position.stream->stride) + position.attribute->offset, 3 * sizeof(float));
        }

        // The stored LOD chain's level indices, uploaded with level 0.
        if (!lod_json.empty()) {
            stored->lod_indices = read_lod_index_data();
        }
        const std::span<const uint32_t> index_span{reinterpret_cast<const uint32_t*>(indices.data()), index_count};
        stored->prepared_data = validate(index_span, stored->positions_xyz, stored->lod_indices, Validation_counting::accepted_only);
        if (!stored->prepared_data) {
            out_reason = "prepared data rejected";
            return {};
        }
        if (!stored->prepared_data->lod.has_value()) {
            stored->lod_indices = std::vector<uint32_t>{}; // a rejected chain
        }
        stored->indices = std::move(indices);
        return stored;
    }

private:
    // Reads a file-backed (or copies a resident) prepared view into `out`,
    // which has the view's size. Returns the failure reason, or empty.
    [[nodiscard]] auto read_view_into(const Gltf_prepared_view& view, const std::span<std::byte> out) const -> std::string
    {
        if (view.is_resident) {
            std::memcpy(out.data(), view.resident_bytes.data(), out.size());
            return {};
        }
        if (!view.in_source || !origins || (view.source_index >= origins->sources.size())) {
            return "buffer not loaded";
        }
        if (!origins->source_files->read(view.source_index, view.source_offset, out)) {
            return "bufferView outside its buffer";
        }
        return {};
    }

    // Raw bufferView bytes of a prepared mesh data payload: the view must
    // exist, have no byteStride, be readable and hold exactly
    // expected_byte_length bytes (doc/erhe/gltf.md "Mesh items",
    // ERHE_raytrace_bvh.md). Returns the rejection reason, or empty with
    // out_bytes set (kept alive by storage).
    [[nodiscard]] auto get_prepared_buffer_view(
        Gltf_prepared_read_storage& storage,
        const std::uint64_t         view_index,
        const std::size_t           expected_byte_length,
        std::span<const std::byte>& out_bytes
    ) const -> std::string
    {
        const auto i = views.find(view_index);
        if (i == views.end()) {
            return "bufferView out of range";
        }
        const Gltf_prepared_view& view = i->second;
        if (view.has_stride) {
            return "bufferView has byteStride";
        }
        if (view.byte_length != expected_byte_length) {
            return "bufferView byteLength mismatch";
        }
        if (view.is_resident) {
            out_bytes = std::span<const std::byte>{view.resident_bytes.data(), view.resident_bytes.size()};
            return {};
        }
        if (!view.in_source || !origins || (view.source_index >= origins->sources.size())) {
            return "buffer not loaded";
        }
        if (!origins->sources[view.source_index].is_unchanged()) {
            return "source file changed";
        }
        std::vector<std::byte>& bytes = storage.blocks.emplace_back(view.byte_length);
        if (!origins->source_files->read(view.source_index, view.source_offset, std::span<std::byte>{bytes.data(), bytes.size()})) {
            return "bufferView outside its buffer";
        }
        out_bytes = std::span<const std::byte>{bytes.data(), bytes.size()};
        return {};
    }

    // ERHE_mesh_topology (doc/erhe/gltf.md "Mesh items"
    // "Validation / fallback"); the marker is already accepted.
    [[nodiscard]] auto read_mesh_topology(
        Gltf_prepared_read_storage&         storage,
        const std::string&                  json,
        const std::span<const float>        positions_xyz,
        erhe::primitive::Vertex_colocation& out_colocation
    ) const -> std::string
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        if (!parse_extension_object(json_parser, json, extension_object)) {
            return "malformed JSON or unsupported version";
        }
        std::uint64_t point_count{0};
        std::uint64_t view_index{0};
        if (
            (extension_object.at_key("point_count").get_uint64().get(point_count) != simdjson::SUCCESS) ||
            (extension_object.at_key("vertex_points").get_uint64().get(view_index) != simdjson::SUCCESS) ||
            (point_count > std::numeric_limits<uint32_t>::max())
        ) {
            return "malformed point_count or vertex_points";
        }
        const std::size_t          vertex_count = positions_xyz.size() / 3;
        std::span<const std::byte> bytes;
        const std::string view_reason = get_prepared_buffer_view(storage, view_index, sizeof(uint32_t) * vertex_count, bytes);
        if (!view_reason.empty()) {
            return view_reason;
        }
        std::vector<uint32_t> vertex_points(vertex_count);
        std::memcpy(vertex_points.data(), bytes.data(), bytes.size());
        const std::string reason = erhe::primitive::validate_vertex_points(vertex_points, static_cast<uint32_t>(point_count), positions_xyz);
        if (!reason.empty()) {
            return reason;
        }
        out_colocation.vertex_points = std::move(vertex_points);
        out_colocation.point_count   = static_cast<uint32_t>(point_count);
        return {};
    }

    // ERHE_raytrace_bvh (doc/erhe/gltf.md "Raytrace BVH items"
    // "Validation / fallback"); the marker is already accepted. Runs the full
    // check, including erhe::raytrace::validate_prebuilt_bvh(); the detailed
    // reason of a structural rejection goes to out_detail.
    [[nodiscard]] auto read_raytrace_bvh(
        Gltf_prepared_read_storage&         storage,
        const std::string&              json,
        const std::span<const uint32_t> indices,
        const std::span<const float>    positions_xyz,
        erhe::raytrace::Prebuilt_bvh&   out_bvh,
        std::string&                    out_detail
    ) const -> std::string
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        if (!parse_extension_object(json_parser, json, extension_object)) {
            return "malformed JSON or unsupported version";
        }
        const std::size_t triangle_count = indices.size() / 3;
        std::uint64_t     stored_triangle_count{0};
        if (extension_object.at_key("triangle_count").get_uint64().get(stored_triangle_count) != simdjson::SUCCESS) {
            return "malformed triangle_count";
        }
        if (stored_triangle_count != triangle_count) {
            return "triangle_count mismatch";
        }
        std::string_view triangle_hash_text;
        std::uint64_t    stored_triangle_hash{0};
        if (
            (extension_object.at_key("triangle_hash").get_string().get(triangle_hash_text) != simdjson::SUCCESS) ||
            !parse_hex_hash(triangle_hash_text, stored_triangle_hash)
        ) {
            return "malformed triangle_hash";
        }
        const std::uint64_t triangle_hash = erhe::raytrace::compute_triangle_hash(indices, positions_xyz);
        if (stored_triangle_hash != triangle_hash) {
            return "triangle_hash mismatch";
        }

        // The first entry whose backend and library match the running
        // raytrace backend; entries of other backends are skipped.
        const std::string_view backend = erhe::raytrace::get_prebuilt_bvh_backend();
        const std::string_view library = erhe::raytrace::get_prebuilt_bvh_library();
        simdjson::dom::array builds;
        if (extension_object.at_key("builds").get_array().get(builds) != simdjson::SUCCESS) {
            return "malformed builds";
        }
        simdjson::dom::object build;
        bool                  found = false;
        if (!backend.empty()) {
            for (const simdjson::dom::element build_element : builds) {
                simdjson::dom::object candidate;
                std::string_view      candidate_backend;
                std::string_view      candidate_library;
                if (
                    (build_element.get_object().get(candidate) != simdjson::SUCCESS) ||
                    (candidate.at_key("backend").get_string().get(candidate_backend) != simdjson::SUCCESS) ||
                    (candidate.at_key("library").get_string().get(candidate_library) != simdjson::SUCCESS)
                ) {
                    continue;
                }
                if ((candidate_backend == backend) && (candidate_library == library)) {
                    build = candidate;
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            return "no build for the running backend and library";
        }

        std::string_view quality_text;
        std::uint64_t    node_count{0};
        std::uint64_t    nodes_view{0};
        std::uint64_t    primitive_ids_view{0};
        if (
            (build.at_key("quality").get_string().get(quality_text) != simdjson::SUCCESS) ||
            (build.at_key("node_count").get_uint64().get(node_count) != simdjson::SUCCESS) ||
            (build.at_key("nodes").get_uint64().get(nodes_view) != simdjson::SUCCESS) ||
            (build.at_key("primitive_ids").get_uint64().get(primitive_ids_view) != simdjson::SUCCESS) ||
            (node_count == 0) ||
            (node_count > (std::numeric_limits<uint32_t>::max() / erhe::raytrace::get_prebuilt_bvh_node_record_size(backend)))
        ) {
            return "malformed build";
        }
        erhe::raytrace::Bvh_build_quality quality{erhe::raytrace::Bvh_build_quality::high};
        if      (quality_text == "low"   ) { quality = erhe::raytrace::Bvh_build_quality::low;    }
        else if (quality_text == "medium") { quality = erhe::raytrace::Bvh_build_quality::medium; }
        else if (quality_text == "high"  ) { quality = erhe::raytrace::Bvh_build_quality::high;   }
        else {
            return "malformed build";
        }

        std::span<const std::byte> node_bytes;
        std::string view_reason = get_prepared_buffer_view(storage, nodes_view, erhe::raytrace::get_prebuilt_bvh_node_record_size(backend) * node_count, node_bytes);
        if (!view_reason.empty()) {
            return "nodes " + view_reason;
        }
        std::span<const std::byte> primitive_id_bytes;
        view_reason = get_prepared_buffer_view(storage, primitive_ids_view, sizeof(uint32_t) * triangle_count, primitive_id_bytes);
        if (!view_reason.empty()) {
            return "primitive_ids " + view_reason;
        }

        erhe::raytrace::Prebuilt_bvh bvh{};
        bvh.backend        = std::string{backend};
        bvh.library        = std::string{library};
        bvh.quality        = quality;
        bvh.triangle_hash  = stored_triangle_hash;
        bvh.triangle_count = triangle_count;
        if (!erhe::raytrace::set_prebuilt_bvh_node_bytes(bvh, node_bytes)) {
            return "malformed build";
        }
        bvh.primitive_ids.resize(triangle_count);
        std::memcpy(bvh.primitive_ids.data(), primitive_id_bytes.data(), primitive_id_bytes.size());

        const std::string structure_reason = erhe::raytrace::validate_prebuilt_bvh(
            bvh, backend, library, triangle_hash, triangle_count, erhe::raytrace::get_prebuilt_bvh_max_depth()
        );
        if (!structure_reason.empty()) {
            out_detail = structure_reason;
            return "invalid BVH structure";
        }
        out_bvh = std::move(bvh);
        return {};
    }

public:
    // ERHE_mesh_lod (doc/gltf_extensions/ERHE_mesh_lod.md "Validation /
    // fallback"); the marker is already accepted. Reads the settings and the
    // level table and checks them, with the level indices the soup or the
    // stored streams read (read_lod_index_data()), against the core's vertex
    // count. out_lod receives the settings and the level table only: the
    // indices stay with the soup (Triangle_soup::lod_index_data).
    [[nodiscard]] auto read_mesh_lod(
        const std::size_t                  vertex_count,
        const std::span<const uint32_t>    lod_indices,
        erhe::primitive::Stored_lod_chain& out_lod
    ) const -> std::string
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        if (!parse_extension_object(json_parser, lod_json, extension_object)) {
            return "malformed JSON or unsupported version";
        }
        erhe::primitive::Stored_lod_chain stored{};
        {
            const std::string settings_reason = read_mesh_lod_settings(extension_object, stored.settings);
            if (!settings_reason.empty()) {
                return settings_reason;
            }
        }
        simdjson::dom::array levels;
        if (extension_object.at_key("levels").get_array().get(levels) != simdjson::SUCCESS) {
            return "malformed levels";
        }
        std::size_t first_index = 0;
        for (const simdjson::dom::element level_element : levels) {
            std::uint64_t    index_count{0};
            std::string_view error_text;
            erhe::primitive::Lod_chain_indices::Level level{};
            if (
                (level_element["index_count"].get_uint64().get(index_count) != simdjson::SUCCESS) ||
                (level_element["error"].get_string().get(error_text) != simdjson::SUCCESS) ||
                !parse_hex_float(error_text, level.error) ||
                (index_count > std::numeric_limits<uint32_t>::max())
            ) {
                return "malformed levels";
            }
            level.first_index = first_index;
            level.index_count = static_cast<std::size_t>(index_count);
            first_index += level.index_count;
            stored.chain.levels.push_back(level);
            if (stored.chain.levels.size() >= erhe::primitive::max_lod_levels) {
                return "level count out of range";
            }
        }
        if (stored.chain.levels.size() >= stored.settings.level_count) {
            return "more levels than settings.level_count";
        }
        if (lod_indices.empty()) {
            return "indices not read";
        }
        if (lod_indices.size() != first_index) {
            return "bufferView byteLength mismatch";
        }
        stored.chain.indices.assign(lod_indices.begin(), lod_indices.end());
        const std::string reason = erhe::primitive::validate_stored_lod_chain(stored, vertex_count);
        if (!reason.empty()) {
            return reason;
        }
        stored.chain.indices = std::vector<uint32_t>{};
        out_lod = std::move(stored);
        return {};
    }

    // The ERHE_mesh_lod level indices: the raw bufferView the extension
    // names, read whole (a resident view is copied). Empty when the
    // extension is absent, malformed, or its view is not a whole number of
    // uint32 values or cannot be read; read_mesh_lod() then rejects it.
    [[nodiscard]] auto read_lod_index_data() const -> std::vector<uint32_t>
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        std::uint64_t         view_index{0};
        if (
            lod_json.empty() ||
            !parse_extension_object(json_parser, lod_json, extension_object) ||
            (extension_object.at_key("indices").get_uint64().get(view_index) != simdjson::SUCCESS)
        ) {
            return {};
        }
        const auto i = views.find(view_index);
        if ((i == views.end()) || i->second.has_stride || ((i->second.byte_length % sizeof(uint32_t)) != 0)) {
            return {};
        }
        std::vector<uint32_t> indices(i->second.byte_length / sizeof(uint32_t));
        const std::string reason = read_view_into(i->second, std::as_writable_bytes(std::span<uint32_t>{indices}));
        if (!reason.empty()) {
            log_gltf->warn("ERHE_mesh_lod: primitive '{}' level indices not read: {}", name, reason);
            return {};
        }
        return indices;
    }

    // Reads the stored chain's level indices into a soup built for this
    // payload's primitive (Triangle_soup::lod_index_data): the parse and every
    // read back of the soup read the levels with it.
    void read_lod_index_data(erhe::primitive::Triangle_soup& soup) const
    {
        if (!lod_json.empty()) {
            soup.lod_index_data = read_lod_index_data();
        }
    }

};

// Reads one glTF primitive's triangle soup back from the source file: the
// byte ranges of the bufferViews its accessors read, recorded at the parse,
// are read into a minimal fastgltf::Asset and build_triangle_soup() builds
// the soup from it as the parse did (doc/erhe/gltf.md "Triangle soup
// reload").
class Gltf_triangle_soup_source : public erhe::primitive::Triangle_soup_source
{
public:
    class View
    {
    public:
        std::size_t                source_index {0};
        std::size_t                source_offset{0};
        std::size_t                byte_length{0};
        fastgltf::optional<std::size_t> byte_stride{};
    };
    class Attribute
    {
    public:
        std::string name;
        std::size_t accessor_index{0};
    };

    std::shared_ptr<const Gltf_buffer_origins> origins;
    std::vector<View>                          views;
    std::vector<fastgltf::Accessor>            accessors; // bufferViewIndex into views
    fastgltf::PrimitiveType                    primitive_type{fastgltf::PrimitiveType::Triangles};
    std::size_t                                indices_accessor{0};
    std::vector<Attribute>                     attributes;
    Soup_tangents                              tangents{Soup_tangents::as_stored};
    std::string                                description;

    [[nodiscard]] auto describe() const -> std::string override
    {
        return description;
    }

    // The prepared mesh data payload of the primitive, validated against the
    // loaded soup (load_prepared_data()); null without prepared mesh data.
    std::shared_ptr<const Gltf_prepared_payload> prepared;

    // A deferred load's job and the reload: checks that the files are the
    // ones the parse read, then reads the ranges with handles of its own.
    [[nodiscard]] auto load() const -> std::shared_ptr<erhe::primitive::Triangle_soup> override
    {
        ERHE_PROFILE_FUNCTION();

        if (!check_files()) {
            return {};
        }
        return load_unchecked();
    }

    // The load in the parse that stamped the files moments ago: the ranges
    // read with a handle of this call's own, no stamp check. Each parse task
    // reads its own primitives, in parallel.
    [[nodiscard]] auto load_unchecked() const -> std::shared_ptr<erhe::primitive::Triangle_soup>
    {
        ERHE_PROFILE_FUNCTION();

        std::shared_ptr<erhe::primitive::Triangle_soup> soup = read_and_build(
            [this](const std::size_t source_index, const std::size_t source_offset, const std::span<std::byte> out) -> bool {
                return origins->source_files->read(source_index, source_offset, out);
            }
        );
        // The soup and its stored LOD levels are read together, at the parse
        // and at every read back of a released soup.
        if (soup && prepared) {
            prepared->read_lod_index_data(*soup);
        }
        return soup;
    }

    [[nodiscard]] auto references_file(const std::filesystem::path& path) const -> bool override
    {
        for (const Gltf_byte_source& source : origins->sources) {
            if (!source.is_named_buffer() && is_same_file(source.path, path)) {
                return true;
            }
        }
        return false;
    }

    // Gltf_parse_arguments::content_hashes
    Gltf_content_hash_load content_hashes{Gltf_content_hash_load::none};

    [[nodiscard]] auto load_content_hash(const erhe::primitive::Triangle_soup& soup) const -> std::optional<erhe::hash::Content_hash> override
    {
        if (content_hashes != Gltf_content_hash_load::compute) {
            return {};
        }
        return erhe::primitive::compute_triangle_soup_content_hash(soup);
    }

    [[nodiscard]] auto load_prepared_data(const erhe::primitive::Triangle_soup& soup) const -> std::shared_ptr<erhe::primitive::Prepared_primitive_data> override
    {
        return prepared ? prepared->validate(soup) : std::shared_ptr<erhe::primitive::Prepared_primitive_data>{};
    }

    [[nodiscard]] auto load_stored_vertex_streams(
        const erhe::primitive::Stored_vertex_stream_request& request,
        std::string&                                         out_reason
    ) const -> std::unique_ptr<erhe::primitive::Stored_vertex_streams> override
    {
        ERHE_PROFILE_FUNCTION();

        if (!prepared || prepared->gpu_streams_json.empty()) {
            out_reason = "no stored streams";
            return {};
        }
        if (indices_accessor >= accessors.size()) {
            out_reason = "malformed indices";
            return {};
        }
        const fastgltf::Accessor& index_accessor = accessors[indices_accessor];
        if (
            (index_accessor.componentType != fastgltf::ComponentType::UnsignedInt) ||
            !index_accessor.bufferViewIndex.has_value() ||
            (index_accessor.bufferViewIndex.value() >= views.size())
        ) {
            out_reason = "index format differs";
            return {};
        }
        const View& index_view = views[index_accessor.bufferViewIndex.value()];
        if (index_view.byte_stride.has_value() && (index_view.byte_stride.value() != sizeof(uint32_t))) {
            out_reason = "index format differs";
            return {};
        }
        const std::size_t index_count = index_accessor.count;
        if ((index_accessor.byteOffset + (index_count * sizeof(uint32_t))) > index_view.byte_length) {
            out_reason = "malformed indices";
            return {};
        }
        if (!check_files()) {
            out_reason = "source file changed";
            return {};
        }
        std::vector<uint8_t> indices(index_count * sizeof(uint32_t));
        if (!origins->source_files->read(
            index_view.source_index,
            index_view.source_offset + index_accessor.byteOffset,
            std::span<std::byte>{reinterpret_cast<std::byte*>(indices.data()), indices.size()}
        )) {
            out_reason = "read failed";
            return {};
        }
        bool has_vertex_colors = false;
        for (const Attribute& attribute : attributes) {
            has_vertex_colors = has_vertex_colors || (attribute.name == "COLOR_0");
        }
        return prepared->load_stored_streams(request, std::move(indices), index_count, has_vertex_colors, out_reason);
    }

    // A file must be the one the parse read: same size, same modification
    // time. Anything else may hold different bytes at the recorded ranges.
    // A named buffer does not change.
    [[nodiscard]] auto check_files() const -> bool
    {
        std::vector<bool> file_checked(origins->sources.size(), false);
        for (const View& view : views) {
            if (file_checked[view.source_index]) {
                continue;
            }
            file_checked[view.source_index] = true;
            const Gltf_byte_source& expected = origins->sources[view.source_index];
            if (expected.is_named_buffer()) {
                continue;
            }
            Gltf_byte_source current;
            if (!stamp_source_file(expected.path, current)) {
                log_gltf->error("triangle soup reload of {}: cannot read '{}' - refused", description, expected.path.string());
                return false;
            }
            if ((current.size != expected.size) || (current.write_time != expected.write_time)) {
                log_gltf->error(
                    "triangle soup reload of {}: '{}' changed since it was loaded (size {} -> {}) - refused",
                    description, expected.path.string(), expected.size, current.size
                );
                return false;
            }
        }
        return true;
    }

    // Reads the views with `read_range(source_index, source_offset, out)` into a
    // minimal asset and builds the soup.
    template <typename Read_range>
    [[nodiscard]] auto read_and_build(Read_range&& read_range) const -> std::shared_ptr<erhe::primitive::Triangle_soup>
    {
        fastgltf::Asset asset;
        for (std::size_t i = 0, end = views.size(); i < end; ++i) {
            const View& view = views[i];
            std::vector<std::byte> bytes(view.byte_length);
            if (!read_range(view.source_index, view.source_offset, std::span<std::byte>{bytes.data(), bytes.size()})) {
                log_gltf->error(
                    "triangle soup reload of {}: reading {} bytes at offset {} of '{}' failed - refused",
                    description, view.byte_length, view.source_offset, origins->sources[view.source_index].describe()
                );
                return {};
            }
            fastgltf::Buffer buffer{};
            buffer.byteLength = view.byte_length;
            buffer.data       = fastgltf::sources::Vector{.bytes = std::move(bytes), .mimeType = fastgltf::MimeType::None};
            asset.buffers.push_back(std::move(buffer));
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = i;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = view.byte_length;
            buffer_view.byteStride  = view.byte_stride;
            asset.bufferViews.push_back(std::move(buffer_view));
        }
        for (const fastgltf::Accessor& accessor : accessors) {
            asset.accessors.push_back(copy_accessor(accessor, accessor.bufferViewIndex));
        }
        fastgltf::Primitive primitive{};
        primitive.type            = primitive_type;
        primitive.indicesAccessor = indices_accessor;
        for (const Attribute& attribute : attributes) {
            primitive.attributes.emplace_back(
                fastgltf::Attribute{
                    .name          = decltype(fastgltf::Attribute::name){attribute.name.data(), attribute.name.size()},
                    .accessorIndex = attribute.accessor_index
                }
            );
        }
        return build_triangle_soup(asset, primitive, tangents);
    }

    [[nodiscard]] static auto copy_accessor(const fastgltf::Accessor& accessor, const fastgltf::optional<std::size_t> buffer_view_index) -> fastgltf::Accessor
    {
        fastgltf::Accessor copy{};
        copy.byteOffset      = accessor.byteOffset;
        copy.count           = accessor.count;
        copy.type            = accessor.type;
        copy.componentType   = accessor.componentType;
        copy.normalized      = accessor.normalized;
        copy.bufferViewIndex = buffer_view_index;
        return copy;
    }
};

// The reload source of one glTF primitive, or null when its soup cannot be
// re-read from the file: a buffer that is not in a file (data URI), a sparse
// accessor or an EXT_meshopt_compression bufferView. A primitive without a
// source keeps its soup in memory.
[[nodiscard]] auto make_gltf_triangle_soup_source(
    const fastgltf::Asset&                            asset,
    const fastgltf::Primitive&                        primitive,
    const Soup_tangents                               tangents,
    const std::shared_ptr<const Gltf_buffer_origins>& origins,
    std::string                                       description
) -> std::shared_ptr<Gltf_triangle_soup_source>
{
    if (!origins || !primitive.indicesAccessor.has_value()) {
        return {};
    }
    std::shared_ptr<Gltf_triangle_soup_source> source = std::make_shared<Gltf_triangle_soup_source>();
    source->origins        = origins;
    source->primitive_type = primitive.type;
    source->tangents       = tangents;
    source->description    = std::move(description);

    // Each source view covers only the bytes the primitive's accessors read
    // from the bufferView, not the whole view: a file may pack every mesh
    // into a handful of views (the foreign Bistro has 7 views of up to 47 MB
    // for 3852 primitives). The accessor copies are rebased onto the range.
    class Local_view
    {
    public:
        std::size_t local_index{0};
        std::size_t begin      {std::numeric_limits<std::size_t>::max()}; // byte range read, relative to the asset view
        std::size_t end        {0};
    };
    std::map<std::size_t, Local_view> local_view_of; // asset bufferView -> source view
    std::vector<std::size_t>          asset_view_of_local;
    const auto add_accessor = [&](const std::size_t accessor_index) -> std::optional<std::size_t> {
        if (accessor_index >= asset.accessors.size()) {
            return std::nullopt;
        }
        const fastgltf::Accessor& accessor = asset.accessors[accessor_index];
        if (accessor.sparse.has_value()) {
            return std::nullopt;
        }
        fastgltf::optional<std::size_t> local_view{};
        if (accessor.bufferViewIndex.has_value()) {
            const std::size_t view_index = accessor.bufferViewIndex.value();
            if (view_index >= asset.bufferViews.size()) {
                return std::nullopt;
            }
            const fastgltf::BufferView& view  = asset.bufferViews[view_index];
            const Gltf_view_place       place = (view_index < origins->view_places.size())
                ? origins->view_places[view_index]
                : Gltf_view_place{.buffer_index = view.bufferIndex, .byte_offset = view.byteOffset};
            if (view.meshoptCompression || (place.buffer_index >= origins->buffers.size()) || !origins->buffers[place.buffer_index].has_value()) {
                return std::nullopt;
            }
            const std::size_t element_size = fastgltf::getElementByteSize(accessor.type, accessor.componentType);
            const std::size_t stride       = view.byteStride.has_value() ? view.byteStride.value() : element_size;
            const std::size_t first        = accessor.byteOffset;
            const std::size_t last         = (accessor.count == 0) ? first : (first + ((accessor.count - 1) * stride) + element_size);
            if (last > view.byteLength) {
                return std::nullopt;
            }
            auto found = local_view_of.find(view_index);
            if (found == local_view_of.end()) {
                const Gltf_buffer_origin& origin = origins->buffers[place.buffer_index].value();
                source->views.push_back(
                    Gltf_triangle_soup_source::View{
                        .source_index  = origin.source_index,
                        .source_offset = origin.source_offset + place.byte_offset, // narrowed in finish_views()
                        .byte_length = 0,
                        .byte_stride = view.byteStride
                    }
                );
                asset_view_of_local.push_back(view_index);
                found = local_view_of.emplace(view_index, Local_view{.local_index = source->views.size() - 1}).first;
            }
            found->second.begin = std::min(found->second.begin, first);
            found->second.end   = std::max(found->second.end,   last);
            local_view = found->second.local_index;
        }
        source->accessors.push_back(Gltf_triangle_soup_source::copy_accessor(accessor, local_view));
        return source->accessors.size() - 1;
    };
    // Narrows each view to the byte range its accessors read and rebases the
    // accessors onto it.
    const auto finish_views = [&]() {
        for (std::size_t local = 0, end = source->views.size(); local < end; ++local) {
            const Local_view&                range = local_view_of.at(asset_view_of_local[local]);
            Gltf_triangle_soup_source::View& view  = source->views[local];
            view.source_offset += range.begin;
            view.byte_length  = range.end - range.begin;
        }
        for (fastgltf::Accessor& accessor : source->accessors) {
            if (accessor.bufferViewIndex.has_value()) {
                const Local_view& range = local_view_of.at(asset_view_of_local[accessor.bufferViewIndex.value()]);
                accessor.byteOffset -= range.begin;
            }
        }
    };

    const std::optional<std::size_t> indices = add_accessor(primitive.indicesAccessor.value());
    if (!indices.has_value()) {
        return {};
    }
    source->indices_accessor = indices.value();
    for (const fastgltf::Attribute& attribute : primitive.attributes) {
        const std::optional<std::size_t> local = add_accessor(attribute.accessorIndex);
        if (!local.has_value()) {
            return {};
        }
        source->attributes.push_back(
            Gltf_triangle_soup_source::Attribute{
                .name           = std::string{attribute.name.data(), attribute.name.size()},
                .accessor_index = local.value()
            }
        );
    }
    finish_views();
    return source;
}

namespace {

// The byte fastgltf is told to write the GLB BIN chunk to. It is never
// written: Gltf_file_stream::read() recognizes it and seeks past the chunk.
unsigned char s_skipped_glb_bin_marker{0};

} // anonymous namespace

// A glTF file stream for fastgltf that does not read the GLB BIN chunk.
// fastgltf hands the BIN chunk to the buffer map callback
// (skip_glb_bin_map_callback()) before it parses the JSON; the callback
// answers with s_skipped_glb_bin_marker, and this stream turns the read of
// the chunk into a seek. The file's buffer 0 is then a
// fastgltf::sources::CustomBuffer with no bytes, and the parse reads the
// byte ranges it needs from the file (load_eager_buffer_views(), the triangle
// soup sources). Otherwise it behaves as fastgltf::GltfFileStream.
class Gltf_file_stream : public fastgltf::GltfDataGetter
{
public:
    explicit Gltf_file_stream(const std::filesystem::path& path)
        : m_file{path, std::ios::binary}
    {
        std::error_code error;
        m_size = static_cast<std::size_t>(std::filesystem::file_size(path, error));
        if (error) {
            m_size = 0;
        }
        // GLB: 12 byte header, JSON chunk (length, type, data), BIN chunk
        // (length, type, data). Remember the BIN chunk length, so the map
        // callback only answers the chunk's own request with the marker.
        std::array<unsigned char, 20> header{};
        m_file.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
        const auto u32 = [&header](const std::size_t offset) -> uint32_t {
            return
                static_cast<uint32_t>(header[offset + 0])         |
                (static_cast<uint32_t>(header[offset + 1]) <<  8) |
                (static_cast<uint32_t>(header[offset + 2]) << 16) |
                (static_cast<uint32_t>(header[offset + 3]) << 24);
        };
        if (m_file && (u32(0) == 0x46546C67u)) { // "glTF"
            const std::size_t json_length = u32(12);
            std::array<unsigned char, 8> bin_header{};
            m_file.seekg(static_cast<std::streamoff>(20 + json_length));
            m_file.read(reinterpret_cast<char*>(bin_header.data()), 8);
            if (m_file) {
                const uint32_t bin_length = static_cast<uint32_t>(bin_header[0]) | (static_cast<uint32_t>(bin_header[1]) << 8) | (static_cast<uint32_t>(bin_header[2]) << 16) | (static_cast<uint32_t>(bin_header[3]) << 24);
                const uint32_t bin_type   = static_cast<uint32_t>(bin_header[4]) | (static_cast<uint32_t>(bin_header[5]) << 8) | (static_cast<uint32_t>(bin_header[6]) << 16) | (static_cast<uint32_t>(bin_header[7]) << 24);
                if (bin_type == 0x004E4942u) { // "BIN\0"
                    m_glb_bin_length = bin_length;
                }
            }
        }
        m_file.clear();
        m_file.seekg(0);
    }

    [[nodiscard]] auto is_open() const -> bool
    {
        return m_file.is_open();
    }

    // The BIN chunk length of a .glb that has one; nullopt otherwise.
    [[nodiscard]] auto get_glb_bin_length() const -> std::optional<std::size_t>
    {
        return m_glb_bin_length;
    }

    void read(void* ptr, const std::size_t count) override
    {
        if (ptr == &s_skipped_glb_bin_marker) {
            m_file.seekg(static_cast<std::streamoff>(count), std::ios::cur);
            return;
        }
        m_file.read(static_cast<char*>(ptr), static_cast<std::streamsize>(count));
    }

    [[nodiscard]] auto read(const std::size_t count, const std::size_t padding) -> std::span<std::byte> override
    {
        m_buffer.resize(count + padding);
        m_file.read(reinterpret_cast<char*>(m_buffer.data()), static_cast<std::streamsize>(count));
        return std::span<std::byte>(m_buffer.data(), m_buffer.size());
    }

    void reset() override
    {
        m_file.clear();
        m_file.seekg(0, std::ios::beg);
    }

    [[nodiscard]] auto bytesRead() -> std::size_t override
    {
        return static_cast<std::size_t>(m_file.tellg());
    }

    [[nodiscard]] auto totalSize() -> std::size_t override
    {
        return m_size;
    }

private:
    std::ifstream              m_file;
    std::vector<std::byte>     m_buffer;
    std::size_t                m_size{0};
    std::optional<std::size_t> m_glb_bin_length;
};

// A GLB read through a Gltf_buffer_reader (a container item) as Gltf_file_stream
// reads a file: positional reads, the BIN chunk skipped.
class Gltf_reader_stream : public fastgltf::GltfDataGetter
{
public:
    Gltf_reader_stream(std::shared_ptr<const Gltf_buffer_reader> reader, const std::uint64_t size)
        : m_reader{std::move(reader)}
        , m_size  {static_cast<std::size_t>(size)}
    {
        std::array<std::byte, 20> header{};
        if ((m_size < header.size()) || !m_reader->read_at(0, header)) {
            return;
        }
        if ((get_u32(header, 0) != glb_magic) || (get_u32(header, 16) != glb_chunk_json)) {
            return;
        }
        const std::size_t        bin_header_offset = 20 + static_cast<std::size_t>(get_u32(header, 12));
        std::array<std::byte, 8> bin_header{};
        if (((bin_header_offset + bin_header.size()) <= m_size) && m_reader->read_at(bin_header_offset, bin_header) && (get_u32(bin_header, 4) == glb_chunk_bin)) {
            m_glb_bin_length = get_u32(bin_header, 0);
        }
    }

    // The BIN chunk length of a GLB that has one; nullopt otherwise.
    [[nodiscard]] auto get_glb_bin_length() const -> std::optional<std::size_t>
    {
        return m_glb_bin_length;
    }

    // True when a read failed (fastgltf's reads return nothing to report it with).
    [[nodiscard]] auto has_failed() const -> bool
    {
        return m_failed;
    }

    void read(void* ptr, const std::size_t count) override
    {
        if (ptr == &s_skipped_glb_bin_marker) {
            m_position += count;
            return;
        }
        read_bytes(std::span<std::byte>{static_cast<std::byte*>(ptr), count});
    }

    [[nodiscard]] auto read(const std::size_t count, const std::size_t padding) -> std::span<std::byte> override
    {
        m_buffer.resize(count + padding);
        read_bytes(std::span<std::byte>{m_buffer.data(), count});
        return std::span<std::byte>(m_buffer.data(), m_buffer.size());
    }

    void reset() override
    {
        m_position = 0;
    }

    [[nodiscard]] auto bytesRead() -> std::size_t override
    {
        return m_position;
    }

    [[nodiscard]] auto totalSize() -> std::size_t override
    {
        return m_size;
    }

private:
    [[nodiscard]] static auto get_u32(const std::span<const std::byte> bytes, const std::size_t offset) -> uint32_t
    {
        return
            static_cast<uint32_t>(bytes[offset + 0])         |
            (static_cast<uint32_t>(bytes[offset + 1]) <<  8) |
            (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
            (static_cast<uint32_t>(bytes[offset + 3]) << 24);
    }

    void read_bytes(const std::span<std::byte> out)
    {
        if (out.empty()) {
            return;
        }
        if (((m_position + out.size()) > m_size) || !m_reader->read_at(m_position, out)) {
            std::fill(out.begin(), out.end(), std::byte{0});
            m_failed = true;
        }
        m_position += out.size();
    }

    std::shared_ptr<const Gltf_buffer_reader> m_reader;
    std::size_t                               m_size{0};
    std::size_t                               m_position{0};
    std::vector<std::byte>                    m_buffer;
    std::optional<std::size_t>                m_glb_bin_length;
    bool                                      m_failed{false};
};

// What skip_glb_bin_map_callback() needs: the BIN chunk length to answer and
// whether it was answered. Lives in the parser's user pointer object.
class Skip_glb_bin_state
{
public:
    std::optional<std::size_t> glb_bin_length;
    bool                       skipped{false};
};

// fastgltf buffer map callback: the first request of exactly the GLB BIN
// chunk's size is the BIN chunk (fastgltf maps it before it parses the JSON,
// so before any data URI); it gets the marker Gltf_file_stream skips. Any
// other request gets no memory, which makes fastgltf allocate as usual.
[[nodiscard]] auto skip_glb_bin_map_callback(Skip_glb_bin_state& state, const std::uint64_t buffer_size) -> fastgltf::BufferInfo
{
    if (!state.skipped && state.glb_bin_length.has_value() && (state.glb_bin_length.value() == buffer_size)) {
        state.skipped = true;
        return fastgltf::BufferInfo{.mappedMemory = &s_skipped_glb_bin_marker, .customId = 0};
    }
    return fastgltf::BufferInfo{.mappedMemory = nullptr, .customId = 0};
}

// True when the buffer's bytes are in memory: data URIs (and every buffer of
// a parse from memory). A GLB BIN chunk skipped by Gltf_file_stream
// (CustomBuffer) and an external .bin (URI, not loaded) are not.
[[nodiscard]] auto is_buffer_resident(const fastgltf::Buffer& buffer) -> bool
{
    return
        std::holds_alternative<fastgltf::sources::Array >(buffer.data) ||
        std::holds_alternative<fastgltf::sources::Vector>(buffer.data) ||
        std::holds_alternative<fastgltf::sources::ByteView>(buffer.data);
}

// The bytes of a resident buffer (is_buffer_resident()).
[[nodiscard]] auto get_resident_buffer_bytes(const fastgltf::Buffer& buffer) -> std::span<const std::byte>
{
    if (const fastgltf::sources::Array* array = std::get_if<fastgltf::sources::Array>(&buffer.data)) {
        return std::span<const std::byte>{array->bytes.data(), array->bytes.size()};
    }
    if (const fastgltf::sources::Vector* vector = std::get_if<fastgltf::sources::Vector>(&buffer.data)) {
        return std::span<const std::byte>{vector->bytes.data(), vector->bytes.size()};
    }
    if (const fastgltf::sources::ByteView* byte_view = std::get_if<fastgltf::sources::ByteView>(&buffer.data)) {
        return std::span<const std::byte>{byte_view->bytes.data(), byte_view->bytes.size()};
    }
    return {};
}

// The first bytes of a file-backed image stream (enough to sniff its media
// type); empty when the file cannot be read.
[[nodiscard]] auto read_file_head(const Gltf_image_source& source) -> std::vector<std::byte>
{
    constexpr std::size_t head_size = 80; // a KTX2 header: the mime sniff and the raw block check
    if (source.is_reader_backed()) {
        std::vector<std::byte> reader_head;
        if (!source.read_prefix(head_size, reader_head)) {
            reader_head.clear();
        }
        return reader_head;
    }
    std::vector<std::byte> head(std::min(head_size, source.byte_length));
    std::ifstream file{source.file_path, std::ios::binary};
    file.seekg(static_cast<std::streamoff>(source.file_offset));
    file.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    if (!file) {
        head.clear();
    }
    return head;
}

// Reads the bufferViews the parse reads through the asset into buffers of
// their own and repoints the views at them, leaving unread the views that
// hold nothing but triangle-soup primitive data, which the parse reads per
// primitive through Gltf_triangle_soup_source ranges, and the views of
// images, whose streams are read just in time by their decode and export
// (Gltf_image_source). So the parse never holds the whole GLB BIN chunk or
// .bin file.
//
// A primitive's data is read per primitive ("lazy") when the primitive is a
// soup primitive (not geometry-normative: no ERHE_geometry) with indices,
// and each of its index / attribute accessors has a bufferView in a buffer
// that is in a file, is not sparse and is not meshopt compressed. A view is
// left unread when every accessor on it is such a lazy accessor and no
// sparse accessor or other user (morph targets, skins, animations,
// instancing, geometry-normative primitives) reads from it; a view an image
// names is left unread when no accessor reads it. Every other view in a
// non-resident buffer is read whole: animation and skin data, ERHE_*
// payload views, and anything shared with them.
//
// Records the file places of all views in `origins.view_places` first.
// Returns false (logged) when a view that must be read cannot be.
[[nodiscard]] auto load_eager_buffer_views(
    fastgltf::Asset&                                       asset,
    Gltf_buffer_origins&                                   origins,
    const std::set<std::pair<std::size_t, std::size_t>>&   geometry_primitives,
    const std::map<std::pair<std::size_t, std::size_t>, std::vector<std::uint64_t>>& payload_views,
    const std::set<std::uint64_t>&                         payload_accessors,
    const std::set<std::size_t>&                           geometry_accessors, // what ERHE_geometry names: read through the asset
    const std::set<std::size_t>&                           geometry_views,
    std::size_t&                                           out_eager_byte_count,
    std::size_t&                                           out_lazy_view_count
) -> bool
{
    ERHE_PROFILE_FUNCTION();

    out_eager_byte_count = 0;
    out_lazy_view_count  = 0;
    origins.view_places.clear();
    origins.view_places.reserve(asset.bufferViews.size());
    for (const fastgltf::BufferView& view : asset.bufferViews) {
        origins.view_places.push_back(Gltf_view_place{.buffer_index = view.bufferIndex, .byte_offset = view.byteOffset});
    }

    const std::size_t buffer_count = asset.buffers.size();
    std::vector<bool> buffer_in_file (buffer_count, false); // has a byte source
    bool any_non_resident = false;
    for (std::size_t i = 0; i < buffer_count; ++i) {
        if (!is_buffer_resident(asset.buffers[i])) {
            any_non_resident = true;
            buffer_in_file[i] = (i < origins.buffers.size()) && origins.buffers[i].has_value();
        }
    }
    if (!any_non_resident) {
        return true;
    }

    const std::size_t accessor_count = asset.accessors.size();
    const auto lazy_capable = [&](const std::size_t accessor_index) -> bool {
        if (accessor_index >= accessor_count) {
            return false;
        }
        const fastgltf::Accessor& accessor = asset.accessors[accessor_index];
        if (accessor.sparse.has_value() || !accessor.bufferViewIndex.has_value()) {
            return false;
        }
        const std::size_t view_index = accessor.bufferViewIndex.value();
        if (view_index >= asset.bufferViews.size()) {
            return false;
        }
        const fastgltf::BufferView& view = asset.bufferViews[view_index];
        return !view.meshoptCompression && (view.bufferIndex < buffer_count) && buffer_in_file[view.bufferIndex];
    };

    // Accessors read per primitive, and accessors read through the asset.
    std::vector<bool> lazy_accessor (accessor_count, false);
    std::vector<bool> eager_accessor(accessor_count, false);
    const auto mark_eager = [&](const std::size_t accessor_index) {
        if (accessor_index < accessor_count) {
            eager_accessor[accessor_index] = true;
        }
    };
    std::vector<bool> view_payload       (asset.bufferViews.size(), false);
    std::vector<bool> view_payload_needed(asset.bufferViews.size(), false);
    for (std::size_t mesh_index = 0, mesh_end = asset.meshes.size(); mesh_index < mesh_end; ++mesh_index) {
        const fastgltf::Mesh& mesh = asset.meshes[mesh_index];
        for (std::size_t primitive_index = 0, primitive_end = mesh.primitives.size(); primitive_index < primitive_end; ++primitive_index) {
            const fastgltf::Primitive& primitive = mesh.primitives[primitive_index];
            bool lazy = primitive.indicesAccessor.has_value() && !geometry_primitives.contains({mesh_index, primitive_index});
            if (lazy) {
                lazy = lazy_capable(primitive.indicesAccessor.value());
            }
            for (const fastgltf::Attribute& attribute : primitive.attributes) {
                lazy = lazy && lazy_capable(attribute.accessorIndex);
            }
            // The raw views the primitive's prepared mesh data names are read
            // with its payload when the primitive is read per primitive.
            const auto payload = payload_views.find({mesh_index, primitive_index});
            if (payload != payload_views.end()) {
                for (const std::uint64_t view_index : payload->second) {
                    if (view_index < view_payload.size()) {
                        if (lazy) {
                            view_payload[view_index] = true;
                        } else {
                            view_payload_needed[view_index] = true;
                        }
                    }
                }
            }
            if (lazy) {
                lazy_accessor[primitive.indicesAccessor.value()] = true;
                for (const fastgltf::Attribute& attribute : primitive.attributes) {
                    lazy_accessor[attribute.accessorIndex] = true;
                }
            } else {
                if (primitive.indicesAccessor.has_value()) {
                    mark_eager(primitive.indicesAccessor.value());
                }
                for (const fastgltf::Attribute& attribute : primitive.attributes) {
                    mark_eager(attribute.accessorIndex);
                }
            }
            for (const auto& target : primitive.targets) {
                for (const fastgltf::Attribute& attribute : target) {
                    mark_eager(attribute.accessorIndex);
                }
            }
        }
    }
    for (const fastgltf::Skin& skin : asset.skins) {
        if (skin.inverseBindMatrices.has_value()) {
            mark_eager(skin.inverseBindMatrices.value());
        }
    }
    for (const fastgltf::Animation& animation : asset.animations) {
        for (const fastgltf::AnimationSampler& sampler : animation.samplers) {
            mark_eager(sampler.inputAccessor);
            mark_eager(sampler.outputAccessor);
        }
    }
    for (const fastgltf::Node& node : asset.nodes) {
        for (const fastgltf::Attribute& attribute : node.instancingAttributes) {
            mark_eager(attribute.accessorIndex);
        }
    }

    for (const std::size_t accessor_index : geometry_accessors) {
        mark_eager(accessor_index);
    }
    for (const std::size_t view_index : geometry_views) {
        view_payload_needed[view_index] = true;
    }

    // A view stays unread only when every accessor on it is lazy and
    // nothing else reads it.
    const std::size_t view_count = asset.bufferViews.size();
    std::vector<bool> view_has_lazy  (view_count, false);
    std::vector<bool> view_is_needed (view_count, false);
    for (std::size_t accessor_index = 0; accessor_index < accessor_count; ++accessor_index) {
        const fastgltf::Accessor& accessor = asset.accessors[accessor_index];
        if (accessor.sparse.has_value()) {
            if (accessor.sparse->indicesBufferView < view_count) {
                view_is_needed[accessor.sparse->indicesBufferView] = true;
            }
            if (accessor.sparse->valuesBufferView < view_count) {
                view_is_needed[accessor.sparse->valuesBufferView] = true;
            }
        }
        if (!accessor.bufferViewIndex.has_value() || (accessor.bufferViewIndex.value() >= view_count)) {
            continue;
        }
        const std::size_t view_index = accessor.bufferViewIndex.value();
        if (lazy_accessor[accessor_index] && !eager_accessor[accessor_index]) {
            view_has_lazy[view_index] = true;
        } else if (payload_accessors.contains(accessor_index) && !eager_accessor[accessor_index]) {
            // An ERHE_gpu_vertex_streams accessor: its view is read with the
            // primitive's payload.
        } else {
            // Read through the asset, or by an extension that names it.
            view_is_needed[view_index] = true;
        }
    }

    // An image stream in a file or a named buffer is read just in time (Gltf_image_source).
    std::vector<bool> view_has_image(view_count, false);
    for (const fastgltf::Image& image : asset.images) {
        const fastgltf::sources::BufferView* buffer_view = std::get_if<fastgltf::sources::BufferView>(&image.data);
        if ((buffer_view != nullptr) && (buffer_view->bufferViewIndex < view_count)) {
            view_has_image[buffer_view->bufferViewIndex] = true;
        }
    }

    for (std::size_t view_index = 0; view_index < view_count; ++view_index) {
        fastgltf::BufferView& view = asset.bufferViews[view_index];
        if ((view.bufferIndex >= buffer_count) || is_buffer_resident(asset.buffers[view.bufferIndex])) {
            continue;
        }
        if ((view_has_lazy[view_index] || view_has_image[view_index] || view_payload[view_index]) && !view_is_needed[view_index] && !view_payload_needed[view_index]) {
            ++out_lazy_view_count;
            continue;
        }
        if (!buffer_in_file[view.bufferIndex]) {
            log_gltf->error("glTF load: bufferView {} is in buffer {}, which is in no file - not readable", view_index, view.bufferIndex);
            return false;
        }
        const Gltf_buffer_origin& origin = origins.buffers[view.bufferIndex].value();
        fastgltf::static_vector<std::byte> bytes(view.byteLength);
        if (!origins.source_files->read(origin.source_index, origin.source_offset + view.byteOffset, std::span<std::byte>{bytes.data(), bytes.size()})) {
            log_gltf->error(
                "glTF load: reading bufferView {} ({} bytes at offset {} of '{}') failed",
                view_index, view.byteLength, origin.source_offset + view.byteOffset, origins.sources[origin.source_index].describe()
            );
            return false;
        }
        out_eager_byte_count += view.byteLength;
        fastgltf::Buffer buffer{};
        buffer.byteLength = view.byteLength;
        buffer.data       = fastgltf::sources::Array{.bytes = std::move(bytes), .mimeType = fastgltf::MimeType::GltfBuffer};
        view.bufferIndex  = asset.buffers.size();
        view.byteOffset   = 0;
        asset.buffers.push_back(std::move(buffer));
    }
    return true;
}

// The detail blend slot of one material as ERHE_material names it: the glTF
// texture, the texgen source and the UV transform.
class Gltf_detail_blend_texture
{
public:
    std::size_t                  texture_index{0};
    erhe::primitive::Texgen_mode texgen_mode  {erhe::primitive::Texgen_mode::uv0};
    float                        rotation     {0.0f};
    glm::vec2                    offset       {0.0f, 0.0f};
    glm::vec2                    scale        {1.0f, 1.0f};
};

class Gltf_parser
{
private:
    Gltf_data&                                     m_data_out;
    Gltf_parse_arguments                           m_arguments;
    fastgltf::Expected<fastgltf::Asset>            m_asset;
    erhe::graphics::Transcode_format_preference   m_transcode_format_preference{erhe::graphics::Transcode_format_preference::rgba8};

public:
    Gltf_parser(
        fastgltf::Expected<fastgltf::Asset>&& asset,
        Gltf_data&                            gltf_data,
        const Gltf_parse_arguments&           arguments
    )
        : m_data_out {gltf_data}
        , m_arguments{arguments}
        , m_asset    {std::move(asset)}
    {
        // The GPU target for transcoded (KTX2 / Basis Universal) images comes
        // in with the arguments: block-compressed stays 4x smaller in VRAM
        // than the old always-RGBA8 expansion, but picking it needs device
        // format support, which the caller queries on the main thread (see
        // query_gltf_device_options) so this parser touches no device at all.
        m_transcode_format_preference = m_arguments.device_options.transcode_format_preference;
        trace_info();
    }

    [[nodiscard]] auto safe_resource_name(
        std::string_view  name,
        std::string_view  resource_type,
        const std::size_t resource_index
    ) const -> std::string
    {
        if (name.empty() || name.size() == 0) {
            return fmt::format("{}-{}-{}", m_arguments.path.filename().string(), resource_type, resource_index);
        }
        return std::string{name};
    }

    // glTF 2.1 unique IDs (R6.2, doc/editor/scene_serialization.md "Unique IDs"):
    // per kind, the uid each top-level object takes - the file's, else one derived
    // from the file name, the kind and the index.
    class Object_uids
    {
    public:
        std::vector<std::string> nodes;
        std::vector<std::string> meshes;
        std::vector<std::string> materials;
        std::vector<std::string> images;
        std::vector<std::string> skins;
        std::vector<std::string> animations;
    };
    Object_uids                     m_object_uids;
    // Every uid and name of the file and every uid derived so far (one identifier namespace).
    std::unordered_set<std::string> m_uid_identifiers;

    // A derived uid unique against m_uid_identifiers: a collision retries with a numbered seed.
    [[nodiscard]] auto derive_unique_uid(const std::string& seed) -> std::string
    {
        std::string uid = make_derived_gltf_uid(seed);
        for (std::size_t attempt = 1; m_uid_identifiers.contains(uid); ++attempt) {
            uid = make_derived_gltf_uid(fmt::format("{}#{}", seed, attempt));
        }
        m_uid_identifiers.insert(uid);
        return uid;
    }

    // The seed of every uid derived for this file; the name, not the path, so it is the same on every machine.
    [[nodiscard]] auto uid_seed(const std::string_view kind, const std::size_t index) const -> std::string
    {
        return fmt::format("{}|{}|{}", erhe::file::to_string(m_arguments.path.filename()), kind, index);
    }

    void resolve_object_uids()
    {
        const auto collect = [this](const auto& objects) {
            for (const auto& object : objects) {
                if (!object.uid.empty()) {
                    m_uid_identifiers.emplace(std::string_view{object.uid});
                }
                if (!object.name.empty()) {
                    m_uid_identifiers.emplace(std::string_view{object.name});
                }
            }
        };
        collect(m_asset->accessors);
        collect(m_asset->animations);
        collect(m_asset->buffers);
        collect(m_asset->bufferViews);
        collect(m_asset->cameras);
        collect(m_asset->externalAssets);
        collect(m_asset->files);
        collect(m_asset->images);
        collect(m_asset->materials);
        collect(m_asset->meshes);
        collect(m_asset->nodes);
        collect(m_asset->samplers);
        collect(m_asset->scenes);
        collect(m_asset->skins);
        collect(m_asset->textures);

        const auto resolve = [this](const auto& objects, const std::string_view kind, std::vector<std::string>& out_uids) {
            out_uids.resize(objects.size());
            for (std::size_t i = 0, end = objects.size(); i < end; ++i) {
                out_uids[i] = objects[i].uid.empty()
                    ? derive_unique_uid(uid_seed(kind, i))
                    : std::string{std::string_view{objects[i].uid}};
            }
        };
        resolve(m_asset->nodes,      "node",      m_object_uids.nodes);
        resolve(m_asset->meshes,     "mesh",      m_object_uids.meshes);
        resolve(m_asset->materials,  "material",  m_object_uids.materials);
        resolve(m_asset->images,     "image",     m_object_uids.images);
        resolve(m_asset->skins,      "skin",      m_object_uids.skins);
        resolve(m_asset->animations, "animation", m_object_uids.animations);
    }

    static void apply_uid(const std::vector<std::string>& uids, const std::size_t index, erhe::Item_base& item)
    {
        ERHE_VERIFY(index < uids.size());
        item.set_gltf_uid(uids[index]);
    }

    void parse_and_build()
    {
        ERHE_PROFILE_FUNCTION();

        if (m_asset.error() != fastgltf::Error::None) {
            log_gltf->error("No data loaded to parse glTF");
            return;
        }

        using Clock = std::chrono::steady_clock;
        const auto elapsed_ms = [](const Clock::time_point start) -> long long {
            return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        };

        resolve_object_uids();

        log_gltf->trace("parsing files and external assets");
        parse_files_and_external_assets();

        log_gltf->trace("parsing images");
        m_data_out.images.resize(m_asset->images.size());
        m_data_out.image_sources.resize(m_asset->images.size());
        // Parallel to images: the decoded payloads whose textures a later
        // residency step creates (doc/editor/async_asset_loading_design.md step 3).
        m_data_out.image_residency.decoded_images.resize(m_asset->images.size());
        m_data_out.image_residency.transcode_format_preference = m_transcode_format_preference;
        m_data_out.image_residency.astc_support                = m_arguments.device_options.astc_support;
        m_data_out.image_residency.block_encode_format         = m_arguments.device_options.block_encode_format;
        m_data_out.image_residency.texture_byte_budget         = m_arguments.device_options.texture_byte_budget;
        m_data_out.image_residency.reduction_cache_directory   = m_arguments.device_options.texture_cache_directory;
        m_data_out.image_residency.block_compressor            = m_arguments.device_options.block_compressor;
        m_data_out.image_residency.content_hashes              = m_arguments.content_hashes;
        m_data_out.image_residency.decode_executor             = &m_arguments.executor;
        m_data_out.image_residency.parallel_decode             = m_arguments.parallel;
        const Clock::time_point image_start_time = Clock::now();
        // Retain the encoded stream of every image (in parallel when enabled); residency decodes them.
        parse_images();
        const long long image_ms = elapsed_ms(image_start_time);

        log_gltf->trace("parsing samplers");
        m_data_out.image_residency.sampler_create_infos.resize(m_asset->samplers.size() + 1);
        for (std::size_t i = 0, end = m_asset->samplers.size(); i < end; ++i) {
            parse_sampler(i);
        }
        make_default_sampler();

        const std::size_t material_count = m_asset->materials.size();
        log_gltf->trace("parsing {} materials", material_count);
        m_data_out.materials.resize(material_count);
        for (std::size_t i = 0; i < material_count; ++i) {
            parse_material(i);
        }

        const std::size_t camera_count = m_asset->cameras.size();
        log_gltf->trace("parsing {} cameras", camera_count);
        m_data_out.cameras.resize(camera_count);
        m_camera_claimed.resize(camera_count);
        for (std::size_t i = 0; i < camera_count; ++i) {
            parse_camera(i);
        }

        const std::size_t light_count = m_asset->lights.size();
        log_gltf->trace("parsing {} lights", light_count);
        m_data_out.lights.resize(light_count);
        m_light_claimed.resize(light_count);
        for (std::size_t i = 0; i < light_count; ++i) {
            parse_light(i);
        }

        const std::size_t mesh_count = m_asset->meshes.size();
        log_gltf->trace("parsing {} meshes", mesh_count);
        const Clock::time_point mesh_start_time = Clock::now();
        m_data_out.meshes.resize(mesh_count);
        m_mesh_uid_claimed.resize(mesh_count);
        m_mesh_variant_mappings.resize(mesh_count);
        for (std::size_t i = 0; i < mesh_count; ++i) {
            pre_parse_mesh(i);
        }

        if (m_arguments.parallel) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0; i < mesh_count; ++i) {
                const fastgltf::Mesh& mesh = m_asset->meshes[i];
                erhe::scene::Mesh& erhe_mesh = *m_data_out.meshes[i].get();
                taskflow.emplace(
                    [this, i, &mesh, &erhe_mesh]()
                    {
                        parse_mesh(i, mesh, erhe_mesh);
                    }
                );
            }
            erhe::task::run_and_wait(m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0; i < mesh_count; ++i) {
                parse_mesh(i, m_asset->meshes[i], *m_data_out.meshes[i].get());
            }
        }
        const long long mesh_ms = elapsed_ms(mesh_start_time);

        log_gltf->trace("parsing nodes");
        m_data_out.nodes.resize(m_asset->nodes.size());
        m_data_out.prims.resize(m_asset->nodes.size());
        m_data_out.node_external_assets.resize(m_asset->nodes.size());
        m_data_out.skins.resize(m_asset->skins.size()); // Skins are parsed just in time during node parsing
        m_skin_is_parsed.resize(m_asset->skins.size(), false);
        if (!m_asset->scenes.empty()) {
            // TODO For now, only one scene per glTF is supported.
            const fastgltf::Scene& scene = m_asset->scenes.front();
            for (std::size_t i = 0, end = scene.nodeIndices.size(); i < end; ++i) {
                parse_node(scene.nodeIndices[i], m_arguments.root_node);
            }
            for (std::size_t node_index : m_nodes_with_skin) {
                parse_node_skin(node_index);
            }
        } else {
            // TODO Make a graph and sort by depth.
            std::vector<bool> is_child(m_asset->nodes.size()); // default initialized to false
            for (std::size_t i = 0, end = m_asset->nodes.size(); i < end; ++i) {
                const fastgltf::Node& node = m_asset->nodes[i];
                for (std::size_t child_index : node.children) {
                    is_child[child_index] = true;
                }
            }
            for (std::size_t i = 0, end = m_asset->nodes.size(); i < end; ++i) {
                if (is_child[i]) {
                    continue;
                }
                parse_node(i, m_arguments.root_node);
            }
        }

        // After the node pass: the bindings name the Mesh prims the nodes
        // instantiated.
        log_gltf->trace("parsing material variants");
        parse_material_variants();

        log_gltf->trace("parsing skins");
        for (std::size_t i = 0, end = m_asset->skins.size(); i < end; ++i) {
            parse_skin(i);
        }

        log_gltf->trace("parsing animations");
        const Clock::time_point animation_start_time = Clock::now();
        // Animations are independent of each other; they read accessors and
        // the (already parsed) node vector, and write only their own slot.
        m_data_out.animations.resize(m_asset->animations.size());
        if (m_arguments.parallel && (m_asset->animations.size() > 1)) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0, end = m_asset->animations.size(); i < end; ++i) {
                taskflow.emplace([this, i]() { parse_animation(i); });
            }
            erhe::task::run_and_wait(m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0, end = m_asset->animations.size(); i < end; ++i) {
                parse_animation(i);
            }
        }
        append_extension_animation_channels();
        read_animation_ranges();
        const long long animation_ms = elapsed_ms(animation_start_time);

        log_gltf->trace("parsing physics");
        parse_physics();

        if ((image_ms > 0) || (mesh_ms > 0) || (animation_ms > 0)) {
            log_gltf->info(
                "parse timings for '{}': images {} ms, meshes {} ms, animations {} ms (parallel = {})",
                m_arguments.path.filename().string(),
                image_ms, mesh_ms, animation_ms,
                m_arguments.parallel
            );
        }
    }

private:
    // fastgltf::URI decodes before it splits, so the path comes from the uri as the JSON has it.
    [[nodiscard]] static auto get_json_file_path(const std::vector<std::string>& uris, const std::size_t index) -> std::optional<std::filesystem::path>
    {
        if (index >= uris.size()) {
            return std::nullopt;
        }
        return gltf_uri_to_file_path(uris[index]);
    }

    // glTF 2.1: top-level "files" and "externalAssets" arrays. File entries
    // with a URI are resolved against the glTF directory; entries whose bytes
    // travel inside the asset (data URIs, GLB-packed payloads) are marked
    // embedded. The referenced assets themselves are not parsed here -- that
    // (plus cross-file cycle detection) is the caller's responsibility.
    void parse_files_and_external_assets()
    {
        const std::filesystem::path base_directory = gltf_base_directory(m_arguments.path);

        m_data_out.files.resize(m_asset->files.size());
        for (std::size_t i = 0, end = m_asset->files.size(); i < end; ++i) {
            const fastgltf::File& file     = m_asset->files[i];
            Gltf_file_reference&  out_file = m_data_out.files[i];
            out_file.name      = safe_resource_name(file.name, "file", i);
            out_file.uid       = std::string{file.uid};
            out_file.mime_type = std::string{file.mimeType};
            if (std::holds_alternative<fastgltf::sources::URI>(file.data)) {
                const std::optional<std::filesystem::path> uri_path = get_json_file_path(m_json_uris.files, i);
                if (uri_path.has_value()) {
                    out_file.resolved_path = uri_path->is_absolute() ? uri_path.value() : (base_directory / uri_path.value());
                } else {
                    log_gltf->error("File '{}': uri is not a local file path", out_file.name);
                }
            } else if (!std::holds_alternative<std::monostate>(file.data)) {
                out_file.embedded = true;
            }
            log_gltf->trace(
                "File: index = {}, name = {}, mimeType = {}, path = {}, embedded = {}",
                i, out_file.name, out_file.mime_type, out_file.resolved_path.string(), out_file.embedded
            );
        }

        m_data_out.external_assets.resize(m_asset->externalAssets.size());
        for (std::size_t i = 0, end = m_asset->externalAssets.size(); i < end; ++i) {
            const fastgltf::ExternalAsset& external_asset = m_asset->externalAssets[i];
            Gltf_external_asset&           out_external_asset = m_data_out.external_assets[i];
            out_external_asset.name       = safe_resource_name(external_asset.name, "externalAsset", i);
            out_external_asset.uid        = std::string{external_asset.uid};
            out_external_asset.file_index = external_asset.fileIndex;
            log_gltf->trace("External asset: index = {}, name = {}, file = {}", i, out_external_asset.name, out_external_asset.file_index);
        }
    }

    void trace_info() const
    {
        const fastgltf::AssetInfo& asset_info = m_asset->assetInfo;
        log_gltf->trace("Asset Version:    {}", asset_info.version.asString());
        if (asset_info.minVersion.has_value()) {
            log_gltf->trace("Asset minVersion: {}", asset_info.minVersion->asString());
        }
        log_gltf->trace("Asset Copyright:  {}", asset_info.copyright);
        log_gltf->trace("Asset Generator:  {}", asset_info.generator);
        log_gltf->trace("Node Count:       {}", m_asset->nodes.size());
        log_gltf->trace("Camera Count:     {}", m_asset->cameras.size());
        log_gltf->trace("Light Count:      {}", m_asset->lights.size());
        log_gltf->trace("Material Count:   {}", m_asset->materials.size());
        log_gltf->trace("Mesh Count:       {}", m_asset->meshes.size());
        log_gltf->trace("Skin Count:       {}", m_asset->skins.size());
        log_gltf->trace("Image Count:      {}", m_asset->images.size());
        log_gltf->trace("Texture Count:    {}", m_asset->textures.size());
        log_gltf->trace("Sampler Count:    {}", m_asset->samplers.size());
        log_gltf->trace("Buffer Count:     {}", m_asset->buffers.size());
        log_gltf->trace("BufferView Count: {}", m_asset->bufferViews.size());
        log_gltf->trace("Accessor Count:   {}", m_asset->accessors.size());
        log_gltf->trace("Animation Count:  {}", m_asset->animations.size());
        log_gltf->trace("Scene Count:      {}", m_asset->scenes.size());

        for (std::size_t i = 0; i < m_asset->extensionsUsed.size(); ++i) {
            log_gltf->trace("Extension Used: {}", m_asset->extensionsUsed.at(i));
        }

        for (std::size_t i = 0; i < m_asset->extensionsRequired.size(); ++i) {
            log_gltf->trace("Extension Required: {}", m_asset->extensionsRequired.at(i));
        }
    }
    void parse_animation(const std::size_t animation_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Animation& animation = m_asset->animations[animation_index];
        const std::string animation_name = safe_resource_name(animation.name, "animation", animation_index);
        log_gltf->trace("Animation: id = {}, name = {}", animation_index, animation_name);

        auto erhe_animation = std::make_shared<erhe::scene::Animation>(animation_name);
        erhe_animation->set_source_path(m_arguments.path);
        apply_uid(m_object_uids.animations, animation_index, *erhe_animation);
        erhe_animation->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        // The animation is published into m_data_out.animations[animation_index]
        // only at the end of this function (the caller resized the vector), so
        // parallel per-animation tasks write disjoint slots.
        erhe_animation->samplers.resize(animation.samplers.size());
        for (std::size_t sampler_index = 0, end = animation.samplers.size(); sampler_index < end; ++sampler_index) {
            const fastgltf::AnimationSampler& sampler = animation.samplers[sampler_index];
            const fastgltf::Accessor& inputAccessor = m_asset->accessors[sampler.inputAccessor];
            const fastgltf::Accessor& outputAccessor = m_asset->accessors[sampler.outputAccessor];
            auto& erhe_sampler = erhe_animation->samplers[sampler_index];
            log_gltf->trace(
                "Animation `{}` sampler index = {}, "
                "input type = {}, output type = {}, "
                "interpolation = {}, "
                "input timestamp count = {}, value count = {}",
                animation_name,
                sampler_index,
                fastgltf::internal::getAccessorTypeName(inputAccessor.type),
                fastgltf::internal::getAccessorTypeName(outputAccessor.type),
                c_str(sampler.interpolation),
                inputAccessor.count,
                outputAccessor.count
            );

            erhe_sampler.interpolation_mode = to_erhe(sampler.interpolation);
            const std::size_t output_component_count = getNumComponents(outputAccessor.type);
            const std::size_t output_float_count     = outputAccessor.count * output_component_count;
            std::vector<float> timestamps(inputAccessor.count);
            std::vector<float> values   (output_float_count);
            const fastgltf::Asset& asset = m_asset.get();
            fastgltf::iterateAccessorWithIndex<float>(
                asset, inputAccessor,
                [&](float value, std::size_t idx) {
                    timestamps[idx] = value;
                }
            );

            switch (outputAccessor.type) {
                case fastgltf::AccessorType::Scalar: {
                    fastgltf::iterateAccessorWithIndex<float>(
                        asset, outputAccessor,
                        [&](float value, std::size_t idx) {
                           values[idx] = value;
                        }
                    );
                    break;
                }
                case fastgltf::AccessorType::Vec2: {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                        asset, outputAccessor,
                        [&](fastgltf::math::fvec2 value, std::size_t idx) {
                           values[idx * 2 + 0] = value.x();
                           values[idx * 2 + 1] = value.y();
                        }
                    );
                    break;
                }
                case fastgltf::AccessorType::Vec3: {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                        asset, outputAccessor,
                        [&](fastgltf::math::fvec3 value, std::size_t idx) {
                           values[idx * 3 + 0] = value.x();
                           values[idx * 3 + 1] = value.y();
                           values[idx * 3 + 2] = value.z();
                        }
                    );
                    break;
                }
                case fastgltf::AccessorType::Vec4: {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                        asset, outputAccessor,
                        [&](fastgltf::math::fvec4 value, std::size_t idx) {
                           values[idx * 4 + 0] = value.x();
                           values[idx * 4 + 1] = value.y();
                           values[idx * 4 + 2] = value.z();
                           values[idx * 4 + 3] = value.w();
                        }
                    );
                    break;
                }
                default: {
                    log_gltf->warn(
                        "Animation `{}` sampler {} has {} output, which no animated value has - its values read as zero",
                        animation_name, sampler_index, fastgltf::internal::getAccessorTypeName(outputAccessor.type)
                    );
                    break;
                }
            }

            if (!std::all_of(timestamps.begin(), timestamps.end(), [](const float time) -> bool { return std::isfinite(time); })) {
                log_gltf->warn("Animation `{}` sampler {} has a key time that is not a finite number - its channels are left out", animation_name, sampler_index);
                timestamps.clear();
                values    .clear();
            }
            erhe_sampler.set(std::move(timestamps), std::move(values));
        }
        // The sampler only the placeholder channel uses is not content.
        const auto                       extension_it        = m_animation_extensions.find(animation_index);
        const std::optional<std::size_t> placeholder_sampler = (extension_it != m_animation_extensions.end())
            ? extension_it->second.placeholder_sampler
            : std::optional<std::size_t>{};
        if (placeholder_sampler.has_value()) {
            erhe_animation->samplers.pop_back(); // validated as the last one
        }
        for (std::size_t channel_index = 0, end = animation.channels.size(); channel_index < end; ++channel_index) {
            const fastgltf::AnimationChannel& channel = animation.channels.at(channel_index);
            if (placeholder_sampler.has_value() && (channel.samplerIndex == placeholder_sampler.value())) {
                continue;
            }
            if (!channel.nodeIndex.has_value()) {
                log_gltf->warn("Animation `{}` channel {} has no target", animation_name, channel_index);
                continue;
            }
            erhe::scene::Animation_path path = to_erhe(channel.path);
            size_t target_node_index = channel.nodeIndex.value();
            const auto& target_node = m_data_out.nodes[target_node_index];
            if (!target_node) {
                log_gltf->warn("Animation `{}` channel {} targets node {}, which has no transform - skipping channel", animation_name, channel_index, target_node_index);
                continue;
            }
            log_gltf->trace(
                "Channel {} target = {}, pos = {} path = {}, sampler index = {}",
                channel_index,
                target_node->get_name(),
                target_node->position_in_world(),
                c_str(path),
                channel.samplerIndex
            );

            if (path == erhe::scene::Animation_path::INVALID) {
                // Morph-target weights are the only other glTF path, and erhe
                // has no morph-target support end to end.
                log_gltf->warn(
                    "Animation `{}` channel {} drives a path erhe does not animate - skipping channel",
                    animation_name, channel_index
                );
                continue;
            }
            const fastgltf::AnimationSampler& sampler = animation.samplers[channel.samplerIndex];
            if (erhe_animation->samplers[channel.samplerIndex].timestamps.empty()) {
                log_gltf->warn("Animation `{}` channel {} has no keys - skipping channel", animation_name, channel_index);
                continue;
            }
            erhe_animation->channels.push_back(
                erhe::scene::make_transform_channel(
                    target_node,
                    path,
                    channel.samplerIndex,
                    (sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline) ? get_component_count(path) : 0
                )
            );
        }
        m_data_out.animations[animation_index] = erhe_animation;
    }

    // Turns the ERHE_animation channels into channels of the parsed animations; runs after parse_animation() of all.
    void append_extension_animation_channels()
    {
        if (m_animation_extensions.empty()) {
            return;
        }
        std::unordered_map<std::string_view, std::shared_ptr<erhe::Item_base>> items_by_uid;
        for (std::size_t i = 0, end = m_data_out.prims.size(); i < end; ++i) {
            if (m_data_out.prims[i]) {
                items_by_uid.emplace(m_object_uids.nodes[i], m_data_out.prims[i]);
            }
        }
        for (std::size_t i = 0, end = m_data_out.materials.size(); i < end; ++i) {
            if (m_data_out.materials[i]) {
                items_by_uid.emplace(m_object_uids.materials[i], m_data_out.materials[i]);
            }
        }
        for (const auto& [animation_index, extension] : m_animation_extensions) {
            const std::shared_ptr<erhe::scene::Animation>& animation = m_data_out.animations[animation_index];
            std::string refusals;
            for (const Animation_extension_channel& channel : extension.channels) {
                if (channel.target_uid.empty()) {
                    m_data_out.unresolved_animation_channels.push_back(
                        Unresolved_animation_channel{
                            .animation     = animation,
                            .target_kind   = channel.target_path.empty() ? Animation_target_kind::scene : Animation_target_kind::path,
                            .target_path   = channel.target_path,
                            .property_name = channel.property_name,
                            .sampler_index = channel.sampler_index
                        }
                    );
                    continue;
                }
                const auto        item_it = items_by_uid.find(channel.target_uid);
                const std::string refusal = (item_it == items_by_uid.end())
                    ? std::string{"the file holds no such item"}
                    : append_property_channel(*animation, item_it->second, channel.property_name, channel.sampler_index);
                if (!refusal.empty()) {
                    refusals += fmt::format(
                        "{}'{}' of '{}' ({})",
                        refusals.empty() ? "" : ", ",
                        channel.property_name,
                        (item_it != items_by_uid.end()) ? item_it->second->get_name() : channel.target_uid,
                        refusal
                    );
                }
            }
            if (!refusals.empty()) {
                log_gltf->warn("ERHE_animation: animation '{}' loads without the channels it cannot make: {}", animation->get_name(), refusals);
            }
            animation->report_refused_channels();
        }
    }

    void read_animation_ranges()
    {
        using erhe::scene::Animation;
        for (std::size_t index = 0; index < m_data_out.animations.size(); ++index) {
            Animation& animation = *m_data_out.animations[index];
            const float default_start = animation.get_value(Animation::start_time_property);
            const float default_end   = animation.get_value(Animation::end_time_property);
            const auto extension = m_animation_extensions.find(index);
            if (
                (extension != m_animation_extensions.end()) &&
                (extension->second.start_time.has_value() || extension->second.end_time.has_value())
            ) {
                const Animation_extension& data = extension->second;
                const float start = data.start_time.value_or(std::min(default_start, data.end_time.value_or(default_end)));
                const float end   = data.end_time.value_or(std::max(default_end, start));
                if (!std::isfinite(start) || !std::isfinite(end) || (start > end)) {
                    log_gltf->warn("ERHE_animation: invalid playback range for animation '{}'", animation.get_name());
                    continue;
                }
                if (data.start_time.has_value()) {
                    animation.set_value(Animation::start_time_property, start);
                }
                if (data.end_time.has_value()) {
                    animation.set_value(Animation::end_time_property, end);
                }
                continue;
            }
            // Older files derive the initial bounds once, including samplers for deferred channels.
            float start = default_start;
            float end   = default_end;
            for (const erhe::scene::Animation_sampler& sampler : animation.samplers) {
                if (!sampler.timestamps.empty()) {
                    start = std::min(start, sampler.timestamps.front());
                    end   = std::max(end, sampler.timestamps.back());
                }
            }
            if (start != default_start) {
                animation.set_value(Animation::start_time_property, start);
            }
            if (end != default_end) {
                animation.set_value(Animation::end_time_property, end);
            }
        }
    }

    // One entry of ERHE_animation (doc/gltf_extensions/ERHE_animation.md), by animation index.
    class Animation_extension_channel
    {
    public:
        std::size_t sampler_index{0};
        std::string target_uid;    // a node or a material of the file
        std::string target_path;   // an item of the scene; with target_uid empty too, the scene item
        std::string property_name;
    };
    class Animation_extension
    {
    public:
        std::optional<std::size_t>               placeholder_sampler;
        std::optional<float>                     start_time;
        std::optional<float>                     end_time;
        std::vector<Animation_extension_channel> channels;
    };
    std::map<std::size_t, Animation_extension> m_animation_extensions;
    // CPU half of image loading, first step: record where the encoded source
    // stream is (for residency to decode from, and for byte-exact
    // re-embedding on export) - a byte range of the file, read just in time,
    // or the bytes themselves for a resident buffer (data URI, parse from
    // memory). Only the first bytes are read here, to sniff the media type.
    // Nothing is decoded here: Gltf_image_residency decodes on workers ahead
    // of the upload, under the memory budget. No GPU object is touched.
    [[nodiscard]] auto prepare_image(const std::size_t image_index, const bool linear) -> Gltf_decoded_image
    {
        ERHE_PROFILE_FUNCTION();

        Gltf_decoded_image prepared;
        prepared.requested = true;
        prepared.linear    = linear;
        prepared.uid       = m_object_uids.images[image_index];
        const fastgltf::Image& image = m_asset->images[image_index];
        prepared.name = safe_resource_name(image.name, "image", image_index);

        std::visit(
            fastgltf::visitor {
                [&](auto& arg) {
                    static_cast<void>(arg);
                    log_gltf->error("Image '{}': unsupported image source", prepared.name);
                },
                [&](const fastgltf::sources::BufferView& buffer_view_source) {
                    const std::size_t           view_index  = buffer_view_source.bufferViewIndex;
                    const fastgltf::BufferView& buffer_view = m_asset->bufferViews[view_index];
                    const fastgltf::Buffer&     buffer      = m_asset->buffers.at(buffer_view.bufferIndex);
                    prepared.source_path = m_arguments.path;
                    if (is_buffer_resident(buffer)) {
                        const std::span<const std::byte> bytes = get_resident_buffer_bytes(buffer);
                        if (bytes.size() < (buffer_view.byteOffset + buffer_view.byteLength)) {
                            log_gltf->error("Image '{}': buffer view is outside its buffer", prepared.name);
                            return;
                        }
                        const std::byte* start = bytes.data() + buffer_view.byteOffset;
                        prepared.source = std::make_shared<Gltf_image_source>();
                        prepared.source->encoded_bytes.assign(start, start + buffer_view.byteLength);
                        return;
                    }
                    // In the file: the view's place as the file has it.
                    if (!m_buffer_origins || (view_index >= m_buffer_origins->view_places.size())) {
                        log_gltf->error("Image '{}': buffer view source buffer is not loaded", prepared.name);
                        return;
                    }
                    const Gltf_view_place& place = m_buffer_origins->view_places[view_index];
                    if ((place.buffer_index >= m_buffer_origins->buffers.size()) || !m_buffer_origins->buffers[place.buffer_index].has_value()) {
                        log_gltf->error("Image '{}': buffer view source buffer is in no file", prepared.name);
                        return;
                    }
                    const Gltf_buffer_origin& origin = m_buffer_origins->buffers[place.buffer_index].value();
                    const Gltf_byte_source&   file   = m_buffer_origins->sources[origin.source_index];
                    prepared.source = std::make_shared<Gltf_image_source>();
                    if (file.is_named_buffer()) {
                        // An item: read through its reader, by range, when decoded.
                        prepared.source->reader        = file.reader;
                        prepared.source->reader_offset = origin.source_offset + place.byte_offset;
                        prepared.source->byte_length   = buffer_view.byteLength;
                        return;
                    }
                    prepared.source->file_path       = file.path;
                    prepared.source->file_offset     = origin.source_offset + place.byte_offset;
                    prepared.source->byte_length     = buffer_view.byteLength;
                    prepared.source->file_size       = file.size;
                    prepared.source->file_write_time = file.write_time;
                },
                [&](const fastgltf::sources::URI&) {
                    const std::optional<std::filesystem::path> relative_path = get_json_file_path(m_json_uris.images, image_index);
                    if (!relative_path.has_value()) {
                        log_gltf->error("Image '{}': uri is not a local file path", prepared.name);
                        return;
                    }
                    // Resolve on a copy: replace_filename() mutates in place,
                    // and m_arguments.path must keep naming the glTF file
                    // (source paths of nodes parsed later, resource names).
                    std::filesystem::path image_path = m_arguments.path;
                    image_path.replace_filename(relative_path.value());
                    const bool file_is_ok = erhe::file::check_is_existing_non_empty_regular_file("Gltf_parser::prepare_image", image_path);
                    if (!file_is_ok) {
                        return;
                    }
                    prepared.source_path = image_path;
                    Gltf_byte_source file;
                    if (stamp_source_file(image_path, file) && (file.size > 0)) {
                        prepared.source = std::make_shared<Gltf_image_source>();
                        prepared.source->file_path       = file.path;
                        prepared.source->file_offset     = 0;
                        prepared.source->byte_length     = static_cast<std::size_t>(file.size);
                        prepared.source->file_size       = file.size;
                        prepared.source->file_write_time = file.write_time;
                    }
                }
            },
            image.data
        );

        if (prepared.source) {
            const std::vector<std::byte> head = (prepared.source->is_file_backed() || prepared.source->is_reader_backed())
                ? read_file_head(*prepared.source)
                : std::vector<std::byte>{};
            const std::vector<std::byte>& bytes = (prepared.source->is_file_backed() || prepared.source->is_reader_backed()) ? head : prepared.source->encoded_bytes;
            prepared.source->mime_type = sniff_image_mime_type(bytes);
            // R1.1: raw GPU blocks are derived data; only an item document (a quest Scene item) carries them.
            const std::span<const std::uint8_t> bytes_u8{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
            if ((m_arguments.document == Gltf_document::file) && erhe::graphics::is_ktx2_raw_blocks(bytes_u8)) {
                log_gltf->error(
                    "Image '{}' of '{}': a raw block KTX2 image is raw GPU block data, derived data that is not accepted as a source - the texture has no image",
                    prepared.name, m_arguments.path.filename().string()
                );
                prepared.source.reset();
            }
        }
        if (!prepared.source) {
            // Nothing to decode: settled as a failed decode right away.
            prepared.decoded = true;
            prepared.ok      = false;
        }
        return prepared;
    }


    // Prepare every image (retain its encoded stream), in parallel when enabled; Gltf_image_residency decodes and
    // uploads. The first material slot using an image decides its properties when the file states none (R4.3).
    void parse_images()
    {
        ERHE_PROFILE_FUNCTION();

        const std::size_t image_count = m_asset->images.size();
        if (image_count == 0) {
            return;
        }

        // Every use of each image in material slot order; the first decides
        // the properties of an image the file states none for (R4.3).
        std::vector<std::vector<erhe::graphics::Texture_use>> image_uses(image_count);
        const auto mark_texture = [&](const auto& texture_info, const erhe::graphics::Texture_use_slot slot) {
            if (texture_info.textureIndex >= m_asset->textures.size()) {
                return;
            }
            const fastgltf::Texture& texture = m_asset->textures[texture_info.textureIndex];
            const std::optional<std::size_t> resolved_image_index = texture_image_index(texture);
            if (!resolved_image_index.has_value() || (resolved_image_index.value() >= image_count)) {
                return;
            }
            erhe::graphics::Texture_use use{.slot = slot};
            if (texture.samplerIndex.has_value() && (texture.samplerIndex.value() < m_asset->samplers.size())) {
                const fastgltf::Sampler& sampler = m_asset->samplers[texture.samplerIndex.value()];
                use.wrap_u = to_erhe_wrap(sampler.wrapS);
                use.wrap_v = to_erhe_wrap(sampler.wrapT);
            }
            image_uses[resolved_image_index.value()].push_back(use);
        };
        using Slot = erhe::graphics::Texture_use_slot;
        for (const fastgltf::Material& material : m_asset->materials) {
            if (material.normalTexture.has_value()) {
                mark_texture(material.normalTexture.value(), Slot::normal);
            }
            if (material.occlusionTexture.has_value()) {
                mark_texture(material.occlusionTexture.value(), Slot::occlusion);
            }
            if (material.emissiveTexture.has_value()) {
                mark_texture(material.emissiveTexture.value(), Slot::emissive);
            }
            if (material.pbrData.baseColorTexture.has_value()) {
                mark_texture(material.pbrData.baseColorTexture.value(), Slot::base_color);
            }
            if (material.pbrData.metallicRoughnessTexture.has_value()) {
                mark_texture(material.pbrData.metallicRoughnessTexture.value(), Slot::metallic_roughness);
            }
            if (material.specularGlossiness && material.specularGlossiness->diffuseTexture.has_value()) {
                mark_texture(material.specularGlossiness->diffuseTexture.value(), Slot::other_color);
            }
        }
        for (const auto& [material_index, detail_blend_texture] : m_material_detail_blend_textures) {
            fastgltf::TextureInfo texture_info{};
            texture_info.textureIndex = detail_blend_texture.texture_index;
            mark_texture(texture_info, Slot::other_data);
        }

        // An image no material uses is prepared too, with the default properties when the file states none.
        std::vector<erhe::graphics::Texture_properties> image_properties(image_count);
        std::vector<std::uint8_t>                       image_stored    (image_count, std::uint8_t{0});
        for (std::size_t i = 0; i < image_count; ++i) {
            const auto stored = m_stored_texture_properties.find(i);
            if (stored != m_stored_texture_properties.end()) {
                image_properties[i] = stored->second;
                image_stored[i]     = 1;
                continue;
            }
            const erhe::graphics::Texture_property_derivation derivation = erhe::graphics::derive_texture_properties(image_uses[i]);
            image_properties[i] = derivation.properties;
            if (derivation.first_conflict.has_value()) {
                log_gltf->info(
                    "Image '{}': used as {} first and in {} other way(s) (first {}) - its texture properties follow the first use",
                    safe_resource_name(m_asset->images[i].name, "image", i),
                    erhe::graphics::c_str(image_uses[i].front().slot),
                    derivation.conflicting_use_count,
                    erhe::graphics::c_str(image_uses[i][derivation.first_conflict.value()].slot)
                );
            }
        }
        const auto is_linear = [&image_properties](const std::size_t i) -> bool {
            return image_properties[i].transfer_function == erhe::graphics::Texture_transfer_function::linear;
        };

        // Only the encoded streams are gathered here (file reads for URI
        // images, in parallel when enabled); decoding is residency's.
        std::vector<Gltf_decoded_image>& decoded_images = m_data_out.image_residency.decoded_images;
        if (m_arguments.parallel) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0; i < image_count; ++i) {
                const bool linear = is_linear(i);
                taskflow.emplace(
                    [this, i, linear, &decoded_images]() {
                        decoded_images[i] = prepare_image(i, linear);
                    }
                );
            }
            erhe::task::run_and_wait(m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0; i < image_count; ++i) {
                decoded_images[i] = prepare_image(i, is_linear(i));
            }
        }

        for (std::size_t i = 0; i < image_count; ++i) {
            decoded_images[i].texture_properties        = image_properties[i];
            decoded_images[i].texture_properties_stored = (image_stored[i] != 0);
            m_data_out.image_sources[i] = decoded_images[i].source;
        }
    }
    // Make sure image_index is requested (its encoded stream retained). The
    // pixels and the texture come later, from Gltf_image_residency.
    void ensure_image_decoded(const std::size_t image_index, const bool linear)
    {
        Gltf_decoded_image& decoded = m_data_out.image_residency.decoded_images[image_index];
        if (decoded.requested) {
            return;
        }
        // Lazy fallback for images not covered by the up-front
        // parse_images() material-slot scan.
        ERHE_PROFILE_SCOPE("parse_image");
        log_gltf->trace("Image: image index = {}", image_index);
        const auto stored = m_stored_texture_properties.find(image_index);
        if (stored != m_stored_texture_properties.end()) {
            decoded = prepare_image(image_index, stored->second.transfer_function == erhe::graphics::Texture_transfer_function::linear);
            decoded.texture_properties        = stored->second;
            decoded.texture_properties_stored = true;
        } else {
            decoded = prepare_image(image_index, linear);
            decoded.texture_properties.transfer_function = linear ? erhe::graphics::Texture_transfer_function::linear : erhe::graphics::Texture_transfer_function::srgb;
        }
        m_data_out.image_sources[image_index] = decoded.source;
    }
    void parse_sampler(const std::size_t sampler_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Sampler& sampler = m_asset->samplers[sampler_index];
        const std::string sampler_name = safe_resource_name(sampler.name, "sampler", sampler_index);
        log_gltf->trace("Sampler: sampler index = {}, name = {}", sampler_index, sampler_name);

        erhe::graphics::Sampler_create_info create_info;
        fastgltf::Filter gl_min_filter = sampler.minFilter.has_value() ? sampler.minFilter.value() : fastgltf::Filter::LinearMipMapLinear;
        fastgltf::Filter gl_mag_filter = sampler.magFilter.has_value() ? sampler.magFilter.value() : fastgltf::Filter::Linear;
        erhe::graphics::Filter min_filter{erhe::graphics::Filter::nearest};
        erhe::graphics::Filter mag_filter{erhe::graphics::Filter::nearest};
        erhe::graphics::Sampler_mipmap_mode mipmap_mode{erhe::graphics::Sampler_mipmap_mode::not_mipmapped};
        switch (gl_min_filter) {
            default:
            case fastgltf::Filter::Nearest:              min_filter = erhe::graphics::Filter::nearest; mipmap_mode = erhe::graphics::Sampler_mipmap_mode::not_mipmapped; break;
            case fastgltf::Filter::Linear:               min_filter = erhe::graphics::Filter::linear;  mipmap_mode = erhe::graphics::Sampler_mipmap_mode::not_mipmapped; break;
            case fastgltf::Filter::NearestMipMapNearest: min_filter = erhe::graphics::Filter::nearest; mipmap_mode = erhe::graphics::Sampler_mipmap_mode::nearest; break;
            case fastgltf::Filter::LinearMipMapNearest:  min_filter = erhe::graphics::Filter::linear;  mipmap_mode = erhe::graphics::Sampler_mipmap_mode::nearest; break;
            case fastgltf::Filter::NearestMipMapLinear:  min_filter = erhe::graphics::Filter::nearest; mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear; break;
            case fastgltf::Filter::LinearMipMapLinear:   min_filter = erhe::graphics::Filter::linear;  mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear; break;
        }
        switch (gl_mag_filter) {
            default:
            case fastgltf::Filter::Nearest: mag_filter = erhe::graphics::Filter::nearest; break;
            case fastgltf::Filter::Linear:  mag_filter = erhe::graphics::Filter::linear;  break;
        }
        auto from_gl = [](const fastgltf::Wrap wrap) -> erhe::graphics::Sampler_address_mode {
            switch (wrap) {
                default:
                case fastgltf::Wrap::Repeat:         return erhe::graphics::Sampler_address_mode::repeat;
                case fastgltf::Wrap::ClampToEdge:    return erhe::graphics::Sampler_address_mode::clamp_to_edge;
                case fastgltf::Wrap::MirroredRepeat: return erhe::graphics::Sampler_address_mode::mirrored_repeat;
            }
        };

        create_info.min_filter      = min_filter;
        create_info.mag_filter      = mag_filter;
        create_info.mipmap_mode     = mipmap_mode;
        create_info.address_mode[0] = from_gl(sampler.wrapS);
        create_info.address_mode[1] = from_gl(sampler.wrapT);
        create_info.address_mode[2] = from_gl(sampler.wrapT);
        create_info.max_anisotropy  = m_arguments.device_options.max_sampler_anisotropy; // TODO
        create_info.debug_label     = erhe::utility::Debug_label{sampler_name};

        // Description only; bind_material_textures turns it into the slot's
        // Material_sampler_state.
        m_data_out.image_residency.sampler_create_infos[sampler_index] = create_info;
    }
    void make_default_sampler()
    {
        erhe::graphics::Sampler_create_info create_info;
        create_info.min_filter      = erhe::graphics::Filter::nearest;
        create_info.mag_filter      = erhe::graphics::Filter::nearest;
        create_info.mipmap_mode     = erhe::graphics::Sampler_mipmap_mode::linear;
        create_info.address_mode[0] = erhe::graphics::Sampler_address_mode::repeat;
        create_info.address_mode[1] = erhe::graphics::Sampler_address_mode::repeat;
        create_info.address_mode[2] = erhe::graphics::Sampler_address_mode::repeat;
        create_info.max_anisotropy  = 1.0f;
        create_info.debug_label     = erhe::utility::Debug_label{"glTF default samppler"};
        m_data_out.image_residency.sampler_create_infos[m_asset->samplers.size()] = create_info;
    }
    [[nodiscard]] auto is_tangent_frame_needed(const std::size_t material_index) -> bool {
        const fastgltf::Material& material = m_asset->materials[material_index];
        if (material.normalTexture.has_value()) {
            return true;
        }
        if (material.anisotropy) {
            return true;
        }
        return false;
    }
    void parse_material(const std::size_t material_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Material& material = m_asset->materials[material_index];
        const std::string material_name = safe_resource_name(material.name, "material", material_index);
        log_gltf->trace("Primitive material: id = {}, name = {}", material_index, material_name);

        erhe::primitive::Material_create_info create_info{
            .name = material_name
        };

        // The texture_reference slot is NOT filled here: the Texture does not
        // exist during the parse any more. The image binding is recorded and
        // Gltf_image_residency::bind_material_textures assigns the slot once
        // the texture is resident.
        auto apply_texture = [this, material_index](
            const fastgltf::TextureInfo&               gltf_texture_info,
            erhe::primitive::Material_texture_sampler& erhe_texture_sampler,
            const Gltf_material_texture_slot           slot,
            const bool                                 linear
        )
        {
            const fastgltf::Texture& texture = m_asset->textures[gltf_texture_info.textureIndex];
            const std::optional<std::size_t> resolved_image_index = texture_image_index(texture);
            // ONE binding record per (material, slot), carrying both the
            // image and the sampler - two records would double-assign the
            // slot and each would clear what the other set.
            Gltf_material_texture_binding binding{
                .material_index = material_index,
                .slot           = slot,
                .image_index    = Gltf_material_texture_binding::no_image,
                .sampler_index  = texture.samplerIndex.has_value()
                    ? texture.samplerIndex.value()
                    : m_asset->samplers.size() // default sampler
            };
            if (resolved_image_index.has_value()) {
                ensure_image_decoded(resolved_image_index.value(), linear);
                binding.image_index = resolved_image_index.value();
            }
            m_data_out.image_residency.material_texture_bindings.push_back(binding);
            auto to_erhe_texgen_mode = [](const std::size_t gltf_texcoord_index) {
                switch (gltf_texcoord_index) {
                    case 0: return erhe::primitive::Texgen_mode::uv0;
                    case 1: return erhe::primitive::Texgen_mode::uv1;
                    case 2: return erhe::primitive::Texgen_mode::uv2;
                    default: {
                        // Data-driven input: glTF allows any TEXCOORD_n set,
                        // erhe carries only 0..2. Degrade instead of aborting.
                        log_gltf->warn("glTF texcoord index {} > 2 not supported; using TEXCOORD_0", gltf_texcoord_index);
                        return erhe::primitive::Texgen_mode::uv0;
                    }
                }
            };
            erhe_texture_sampler.texgen_mode = to_erhe_texgen_mode(gltf_texture_info.texCoordIndex);
            if (gltf_texture_info.transform) {
                erhe_texture_sampler.rotation = gltf_texture_info.transform->rotation;
                erhe_texture_sampler.offset   = glm::vec2{gltf_texture_info.transform->uvOffset[0], gltf_texture_info.transform->uvOffset[1]};
                erhe_texture_sampler.scale    = glm::vec2{gltf_texture_info.transform->uvScale [0], gltf_texture_info.transform->uvScale [1]};
                if (gltf_texture_info.transform->texCoordIndex.has_value()) {
                    erhe_texture_sampler.texgen_mode = to_erhe_texgen_mode(gltf_texture_info.transform->texCoordIndex.value());
                }
            }
        };

        erhe::primitive::Material_values&           create_data     = create_info.values;
        erhe::primitive::Material_texture_samplers& create_samplers = create_info.data.texture_samplers;

        // KHR_materials_unlit: import the unlit flag into the bxdf_model property
        // so the editor renders the material exactly as the source glTF intended.
        // The specular-glossiness fallback below also flips bxdf_model to unlit;
        // honoring KHR_materials_unlit first means we do not need that path's
        // implicit fall-through to set it.
        if (material.unlit) {
            create_data.bxdf_model = erhe::primitive::Bxdf_model::unlit;
        }

        // Standard glTF alphaMode -> Material_blending_mode. MASK also
        // pulls alphaCutoff. Erhe-specific modes (multiply / add /
        // subtract / screen_door) ride on extras (see post-parse loop)
        // and override this default.
        switch (material.alphaMode) {
            case fastgltf::AlphaMode::Opaque:
                create_data.blending_mode = erhe::primitive::Material_blending_mode::opaque;
                break;
            case fastgltf::AlphaMode::Mask:
                create_data.blending_mode = erhe::primitive::Material_blending_mode::alpha_test;
                create_data.alpha_cutoff  = material.alphaCutoff;
                break;
            case fastgltf::AlphaMode::Blend:
                create_data.blending_mode = erhe::primitive::Material_blending_mode::alpha_blend;
                break;
        }

        // glTF material.doubleSided (default false = cull back faces).
        create_data.double_sided = material.doubleSided;

        if (material.normalTexture.has_value()) {
            apply_texture(material.normalTexture.value(), create_samplers.normal, Gltf_material_texture_slot::normal, true);
            create_data.normal_texture_scale = material.normalTexture.value().scale;
        }
        if (material.occlusionTexture.has_value()) {
            apply_texture(material.occlusionTexture.value(), create_samplers.occlusion, Gltf_material_texture_slot::occlusion, true);
            create_data.occlusion_texture_strength = material.occlusionTexture.value().strength;
        }
        create_data.emissive = material.emissiveStrength.value_or(1.0f) * glm::vec3{material.emissiveFactor[0], material.emissiveFactor[1], material.emissiveFactor[2]};
        if (material.emissiveTexture.has_value()) {
            apply_texture(material.emissiveTexture.value(), create_samplers.emissive, Gltf_material_texture_slot::emissive, false);
        } {
            const fastgltf::PBRData& pbr_data = material.pbrData;
            if (pbr_data.baseColorTexture.has_value()) {
                apply_texture(pbr_data.baseColorTexture.value(), create_samplers.base_color, Gltf_material_texture_slot::base_color, false);
            }
            if (pbr_data.metallicRoughnessTexture.has_value()) {
                apply_texture(pbr_data.metallicRoughnessTexture.value(), create_samplers.metallic_roughness, Gltf_material_texture_slot::metallic_roughness, true);
            }

            create_data.base_color = glm::vec3{
                pbr_data.baseColorFactor[0],
                pbr_data.baseColorFactor[1],
                pbr_data.baseColorFactor[2],
            };
            create_data.opacity     = pbr_data.baseColorFactor[3];
            create_data.metallic    = pbr_data.metallicFactor;
            create_data.roughness.x = std::max(pbr_data.roughnessFactor, 0.001f);
            create_data.roughness.y = std::max(pbr_data.roughnessFactor, 0.001f);

            // KHR_materials_ior: 1.5 is the default of the specification.
            create_data.ior = material.ior.value_or(1.5f);
            // KHR_materials_transmission: factor only for now
            // (transmissionTexture is not imported yet).
            if (material.transmission) {
                create_data.transmission = material.transmission->transmissionFactor;
            }
            // KHR_materials_diffuse_transmission: a thin translucent surface
            // is the leaf BxDF (doc/plans/leaf_material.md). glTF has one set
            // of reflective parameters, so the back face copies the front.
            if (material.diffuseTransmission && (material.diffuseTransmission->diffuseTransmissionFactor > 0.0f) && !material.unlit) {
                const fastgltf::MaterialDiffuseTransmission& diffuse_transmission = *material.diffuseTransmission;
                create_data.bxdf_model                 = erhe::primitive::Bxdf_model::leaf;
                create_data.diffuse_transmission       = diffuse_transmission.diffuseTransmissionFactor;
                create_data.diffuse_transmission_color = glm::vec3{
                    diffuse_transmission.diffuseTransmissionColorFactor[0],
                    diffuse_transmission.diffuseTransmissionColorFactor[1],
                    diffuse_transmission.diffuseTransmissionColorFactor[2]
                };
                create_data.back_base_color  = create_data.base_color;
                create_data.back_roughness   = create_data.roughness.x;
                create_data.back_reflectance = create_data.reflectance;
                // KHR_materials_volume: the thickness of a closed leaf.
                if (material.volume) {
                    create_data.thickness = material.volume->thicknessFactor;
                }
                if (diffuse_transmission.diffuseTransmissionTexture.has_value() || diffuse_transmission.diffuseTransmissionColorTexture.has_value()) {
                    log_gltf->info("Material '{}': KHR_materials_diffuse_transmission textures are not supported; the factors are used", material.name);
                }
            }
            log_gltf->trace(
                "Material PBR metallic roughness base color factor = {}, {}, {}, {}",
                pbr_data.baseColorFactor[0],
                pbr_data.baseColorFactor[1],
                pbr_data.baseColorFactor[2],
                pbr_data.baseColorFactor[3]
            );
            log_gltf->trace("Material PBR metallic roughness metallic factor = {}", pbr_data.metallicFactor);
            log_gltf->trace("Material PBR metallic roughness roughness factor = {}", pbr_data.roughnessFactor);
            const auto detail_blend_texture = m_material_detail_blend_textures.find(material_index);
            if ((detail_blend_texture != m_material_detail_blend_textures.end()) && (detail_blend_texture->second.texture_index < m_asset->textures.size())) {
                const Gltf_detail_blend_texture& source = detail_blend_texture->second;
                fastgltf::TextureInfo texture_info{};
                texture_info.textureIndex = source.texture_index;
                apply_texture(texture_info, create_samplers.detail_blend, Gltf_material_texture_slot::detail_blend, true);
                create_samplers.detail_blend.texgen_mode = source.texgen_mode;
                create_samplers.detail_blend.rotation    = source.rotation;
                create_samplers.detail_blend.offset      = source.offset;
                create_samplers.detail_blend.scale       = source.scale;
            }
            auto new_material = std::make_shared<erhe::primitive::Material>(create_info);
            new_material->set_source_path(m_arguments.path);
            apply_uid(m_object_uids.materials, material_index, *new_material);
            new_material->enable_flag_bits(erhe::Item_flags::show_in_ui);
            m_data_out.materials[material_index] = new_material;

        }
    }
    void parse_node_transform(const fastgltf::Node& node, const std::shared_ptr<erhe::scene::Node>& erhe_node)
    {
        ERHE_PROFILE_FUNCTION();

        std::visit(
            fastgltf::visitor {
                [&](const fastgltf::TRS& trs) {
                    const auto& t = trs.translation;
                    const auto& r = trs.rotation;
                    const auto& s = trs.scale;

                    erhe_node->node_data.transforms.parent_from_node.set_trs(
                        glm::vec3{t[0], t[1], t[2]},
                        glm::quat{r[3], r[0], r[1], r[2]}, // glm has [w x y z], gltf has [x y z w]
                        glm::vec3{s[0], s[1], s[2]}
                    );
                },
                [&](const fastgltf::math::fmat4x4 matrix) {
                    glm::mat4 glm_matrix = glm::make_mat4x4(matrix.data());
                    erhe_node->node_data.transforms.parent_from_node.set(glm_matrix);
                },
            },
            node.transform
        );
        erhe_node->update_world_from_node();
        erhe_node->handle_transform_update(erhe::scene::Node_transforms::get_next_serial());
    }
    void parse_camera(const std::size_t camera_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Camera& camera = m_asset->cameras[camera_index];
        const std::string camera_name = safe_resource_name(camera.name, "camera", camera_index);
        log_gltf->trace("Camera: camera index = {}, name = {}", camera_index, camera_name);

        auto erhe_camera = std::make_shared<erhe::scene::Camera>(camera_name);
        erhe_camera->set_source_path(m_arguments.path);
        // The glTF camera entry is not uid-stamped: a Camera is a prim, so
        // its identity is the node entry that carries it.
        m_data_out.cameras[camera_index] = erhe_camera;
        erhe_camera->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        // Built on a copy, then set as the camera's local values.
        erhe::scene::Projection  projection_value = *erhe_camera->projection();
        erhe::scene::Projection* projection       = &projection_value;

	    std::visit(
            fastgltf::visitor{
		        [&](const fastgltf::Camera::Perspective& perspective) {
                    if (perspective.aspectRatio.has_value()) {
                        log_gltf->trace("Camera.aspect_ratio:      {}", perspective.aspectRatio.value());
                    }
                    log_gltf->trace("Camera.yfov:              {}", perspective.yfov);
                    if (perspective.zfar.has_value()) {
                        log_gltf->trace("Camera.zfar:              {}", perspective.zfar.value());
                    }
                    log_gltf->trace("Camera.znear:             {}", perspective.znear);
                    projection->fov_y  = perspective.yfov;
                    projection->perspective_z_near = perspective.znear;
                    // camera.perspective.aspectRatio is optional: when it is
                    // given the camera has a fixed aspect ratio and must not
                    // adopt the viewport's. Type::perspective is the erhe
                    // projection that takes both fov angles and ignores the
                    // viewport aspect ratio, so derive the horizontal fov from
                    // the authored ratio (aspect = tan(fov_x/2) / tan(fov_y/2)).
                    if (perspective.aspectRatio.has_value() && (perspective.aspectRatio.value() > 0.0f)) {
                        projection->projection_type = erhe::scene::Projection::Type::perspective;
                        projection->fov_x = 2.0f * std::atan(
                            perspective.aspectRatio.value() * std::tan(0.5f * perspective.yfov)
                        );
                    } else {
                        projection->projection_type = erhe::scene::Projection::Type::perspective_vertical;
                    }
                    // An absent zfar means an infinite far plane. Keep z_far a
                    // usable finite depth hint for everything that reads it as
                    // a number (shadow fitting, gizmo distances, the UI
                    // slider) and let only the projection matrix go infinite.
                    if (perspective.zfar.has_value()) {
                        projection->perspective_z_far = perspective.zfar.value();
                        projection->infinite_z_far = false;
                    } else {
                        projection->infinite_z_far = true;
                    }
                },
                [&](const fastgltf::Camera::Orthographic& orthographic) {
                    log_gltf->trace("Camera.xmag:              {}", orthographic.xmag);
                    log_gltf->trace("Camera.ymag:              {}", orthographic.ymag);
                    log_gltf->trace("Camera.zfar:              {}", orthographic.zfar);
                    log_gltf->trace("Camera.znear:             {}", orthographic.znear);
                    projection->projection_type = erhe::scene::Projection::Type::orthographic;
                    // glTF xmag / ymag are half extents: the view spans
                    // [-xmag, xmag] horizontally (the reference implementation
                    // builds the projection as 1/xmag along X). erhe's
                    // ortho_width / ortho_height are full extents, so the
                    // orthographic projection uses +/- 0.5 * ortho_width.
                    projection->ortho_width         = 2.0f * orthographic.xmag;
                    projection->ortho_height        = 2.0f * orthographic.ymag;
                    projection->orthographic_z_far  = orthographic.zfar;
                    projection->orthographic_z_near = orthographic.znear;
                }
            },
            camera.camera
        );
        erhe_camera->set_projection(projection_value);
    }
    // --fix-spot-lights workaround for a broken glTF exporter: push the color
    // value to 1.0 (hue and saturation kept), force the intensity and make the
    // inner cone half as wide as the outer one. See Gltf_parse_arguments::fix_spot_lights.
    static void fix_spot_light(erhe::scene::Light& light)
    {
        float h{0.0f};
        float s{0.0f};
        float v{0.0f};
        glm::vec3 color = light.get_color();
        erhe::math::rgb_to_hsv(color.r, color.g, color.b, h, s, v);
        erhe::math::hsv_to_rgb(h, s, 1.0f, color.r, color.g, color.b);
        light.set_color(color);

        light.set_intensity(1000.0f);

        light.set_inner_spot_angle(0.5f * light.get_outer_spot_angle());

        log_gltf->info(
            "fix_spot_lights: light '{}': color = {}, intensity = {}, inner spot angle = {}, outer spot angle = {}",
            light.get_name(), light.get_color(), light.get_intensity(), light.get_inner_spot_angle(), light.get_outer_spot_angle()
        );
    }
    void parse_light(const std::size_t light_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Light& light = m_asset->lights[light_index];
        const std::string light_name = safe_resource_name(light.name, "light", light_index);
        log_gltf->trace("Light: camera index = {}, name = {}", light_index, light_name);

        auto erhe_light = std::make_shared<erhe::scene::Light>(light_name);
        erhe_light->set_source_path(m_arguments.path);
        m_data_out.lights[light_index] = erhe_light;
        erhe_light->set_color(glm::vec3{light.color[0], light.color[1], light.color[2]});
        erhe_light->set_intensity(light.intensity);
        erhe_light->set_light_type(to_erhe(light.type));
        erhe_light->set_range(light.range.has_value() ? light.range.value() : 1000.0f); // TODO KHR_lights_punctual says infinite..
        // The angles of KHR_lights_punctual are from the axis, those of Light across the cone.
        erhe_light->set_inner_spot_angle(2.0f * (light.innerConeAngle.has_value() ? light.innerConeAngle.value() : 0.0f));
        erhe_light->set_outer_spot_angle(2.0f * (light.outerConeAngle.has_value() ? light.outerConeAngle.value() : glm::pi<float>() / 4.0f));
        // TODO Sensible defaults for inner and outer cone angles
        if (m_arguments.fix_spot_lights && (erhe_light->get_light_type() == erhe::scene::Light_type::spot)) {
            fix_spot_light(*erhe_light);
        }
        erhe_light->layer_id = 0;
        erhe_light->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    }

    class Primitive_entry
    {
    public:
        std::size_t                                     index_accessor;
        std::vector<std::size_t>                        attribute_accessors;
        bool                                            tangent_frame_needed;
        Prepared_extension_json                         prepared_json;
        std::shared_ptr<erhe::primitive::Triangle_soup> triangle_soup;
        std::shared_ptr<erhe::primitive::Primitive>     primitive;
    };
    // Dedup cache slot for primitives sharing the same accessors: the first
    // parse_mesh task to claim a key builds the geometry; concurrent tasks
    // for the same key wait on `ready` instead of building a duplicate.
    // The key fields are written once, at insertion under
    // m_primitive_entries_mutex, and compared under it; the payload is
    // written by the claiming task only and read by the others after ready.
    class Primitive_entry_slot
    {
    public:
        std::size_t                                     index_accessor;
        std::vector<std::size_t>                        attribute_accessors;
        bool                                            tangent_frame_needed;
        Prepared_extension_json                         prepared_json;
        std::shared_ptr<erhe::primitive::Triangle_soup> triangle_soup;
        std::shared_ptr<erhe::primitive::Primitive>     primitive;
        std::promise<void>                              promise;
        std::shared_future<void>                        ready;
    };
    std::vector<std::shared_ptr<Primitive_entry_slot>> m_primitive_entries;
    ERHE_PROFILE_MUTEX(std::mutex, m_primitive_entries_mutex);

    auto get_primitive_geometry(
        const fastgltf::Primitive&     primitive,
        Primitive_entry&               primitive_entry,
        const bool                     tangent_frame_needed,
        const Prepared_extension_json& prepared_json,
        const erhe::primitive::Lod_settings* const lod_request,
        const std::string&             name
    )
    {
        ERHE_PROFILE_FUNCTION();

        if (!primitive.indicesAccessor.has_value()) {
            return; // TODO likely draco compressed messed
        }
        primitive_entry.index_accessor = primitive.indicesAccessor.value();
        primitive_entry.attribute_accessors.clear();
        primitive_entry.tangent_frame_needed = tangent_frame_needed;
        primitive_entry.prepared_json        = prepared_json;
        for (std::size_t i = 0, end = primitive.attributes.size(); i < end; ++i) {
            const fastgltf::Attribute& attribute = primitive.attributes[i];
            primitive_entry.attribute_accessors.push_back(attribute.accessorIndex);
        }

        std::shared_ptr<Primitive_entry_slot> slot;
        bool claimed = false;
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_primitive_entries_mutex};

            for (const auto& old_slot : m_primitive_entries) {
                if (old_slot->index_accessor != primitive_entry.index_accessor) continue;
                if (old_slot->attribute_accessors != primitive_entry.attribute_accessors) continue;
                if (old_slot->tangent_frame_needed != primitive_entry.tangent_frame_needed) continue;
                if (old_slot->prepared_json != primitive_entry.prepared_json) continue;
                // Found existing (possibly still building) entry: wait for it
                // outside the lock instead of building a duplicate.
                slot = old_slot;
                break;
            }
            if (!slot) {
                slot = std::make_shared<Primitive_entry_slot>();
                slot->index_accessor       = primitive_entry.index_accessor;
                slot->attribute_accessors  = primitive_entry.attribute_accessors;
                slot->tangent_frame_needed = primitive_entry.tangent_frame_needed;
                slot->prepared_json        = primitive_entry.prepared_json;
                slot->ready = slot->promise.get_future().share();
                m_primitive_entries.push_back(slot);
                claimed = true;
            }
        }

        if (!claimed) {
            slot->ready.wait();
            primitive_entry.triangle_soup = slot->triangle_soup;
            primitive_entry.primitive     = slot->primitive;
            return;
        }

        // This task claimed the slot; build outside the lock and publish.
        //
        // A primitive whose bytes are in a file has a Gltf_triangle_soup_source
        // over the byte ranges its accessors cover (the parse does not load
        // the buffers that hold only such data, load_eager_buffer_views());
        // its prepared mesh data goes with the source. Deferred: the
        // primitive gets the source and its counts, a build job loads the
        // payload (Primitive::load_payload()). Otherwise the soup is read
        // and the prepared data validated here. Primitives without a file
        // origin (data URI buffers, sparse accessors, a parse from memory)
        // build from the asset.
        const Soup_tangents tangents = tangent_frame_needed ? Soup_tangents::generate_when_missing : Soup_tangents::as_stored;
        std::shared_ptr<Gltf_triangle_soup_source> source;
        if (m_buffer_origins) {
            source = make_gltf_triangle_soup_source(
                m_asset.get(),
                primitive,
                tangents,
                m_buffer_origins,
                fmt::format("'{}' primitive '{}'", m_arguments.path.filename().string(), name)
            );
        }
        const std::shared_ptr<Gltf_prepared_payload> prepared_payload = !prepared_json.optimized.empty()
            ? make_prepared_payload(primitive, prepared_json, name)
            : std::shared_ptr<Gltf_prepared_payload>{};
        if (source) {
            source->prepared       = prepared_payload;
            source->content_hashes = m_arguments.content_hashes;
        }
        if (source && (m_arguments.mesh_payload == Mesh_payload_load::deferred)) {
            primitive_entry.primitive = std::make_shared<erhe::primitive::Primitive>(
                std::shared_ptr<const erhe::primitive::Triangle_soup_source>{source},
                get_primitive_counts(primitive)
            );
        } else {
            primitive_entry.triangle_soup = source
                ? source->load_unchecked()
                : build_triangle_soup(m_asset.get(), primitive, tangents);
            if (primitive_entry.triangle_soup && !source && prepared_payload) {
                prepared_payload->read_lod_index_data(*primitive_entry.triangle_soup);
            }
            if (primitive_entry.triangle_soup) {
                std::shared_ptr<erhe::primitive::Prepared_primitive_data> prepared_data = prepared_payload
                    ? prepared_payload->validate(*primitive_entry.triangle_soup)
                    : std::shared_ptr<erhe::primitive::Prepared_primitive_data>{};
                // The soup was built by this task and is not shared yet: drop
                // the levels of a chain the validation rejected.
                if (!prepared_data || !prepared_data->lod.has_value()) {
                    primitive_entry.triangle_soup->lod_index_data = std::vector<uint32_t>{};
                }
                primitive_entry.primitive = prepared_data
                    ? std::make_shared<erhe::primitive::Primitive>(primitive_entry.triangle_soup, std::move(prepared_data))
                    : std::make_shared<erhe::primitive::Primitive>(primitive_entry.triangle_soup);
                // R3.5: the content hash, while the soup is in memory (a stored one came with the prepared data).
                const std::shared_ptr<erhe::primitive::Primitive_render_shape>& render_shape = primitive_entry.primitive->render_shape;
                if (
                    (m_arguments.content_hashes == Gltf_content_hash_load::compute) &&
                    render_shape && !render_shape->get_content_hash().has_value()
                ) {
                    render_shape->set_content_hash(erhe::primitive::compute_triangle_soup_content_hash(*primitive_entry.triangle_soup));
                }
                // The reload source, before the primitive is shared: the shape
                // may then release its soup after upload and read it back.
                if (m_record_soup_sources && source && primitive_entry.primitive->render_shape) {
                    primitive_entry.primitive->render_shape->set_triangle_soup_source(std::move(source));
                }
            }
        }
        // The LOD request, before the primitive is shared (make_prepared_meshes() sets the same from a stored chain).
        if (primitive_entry.primitive && (lod_request != nullptr)) {
            primitive_entry.primitive->lod_settings = *lod_request;
        }
        slot->triangle_soup = primitive_entry.triangle_soup;
        slot->primitive     = primitive_entry.primitive;
        slot->promise.set_value();
    }

    // ERHE_geometry extension JSON per (mesh index, primitive index),
    // captured by the generic extensions parse callback and handed over
    // before parse_and_build(). Primitives listed here are
    // geometry-normative: the full erhe::geometry::Geometry is rebuilt
    // instead of the Triangle_soup path.
    std::map<std::pair<std::size_t, std::size_t>, std::string> m_primitive_geometry_extensions;
    // The prim class of the glTF nodes that name one, see make_untransformed_prim.
    std::map<std::size_t, Gltf_node_prim_class>               m_node_prim_classes;
    // The path of each glTF node carrying ERHE_curve: the node is a Curve prim.
    std::map<std::size_t, erhe::math::Curve_path>             m_node_curves;
    // The detail blend slot texture of each material whose ERHE_material
    // names one, by material index.
    std::map<std::size_t, Gltf_detail_blend_texture>          m_material_detail_blend_textures;
public:
    void set_node_curves(std::map<std::size_t, erhe::math::Curve_path>&& node_curves)
    {
        m_node_curves = std::move(node_curves);
    }
    // Read out of the captured ERHE_material payloads before the parse, so
    // parse_images() and parse_material() see the slot as a core one.
    void set_material_detail_blend_textures(std::map<std::size_t, Gltf_detail_blend_texture>&& textures)
    {
        m_material_detail_blend_textures = std::move(textures);
    }
    // The prim class of each glTF node whose ERHE_node extension names one,
    // read out of the captured extension payloads before the parse (see
    // make_untransformed_prim). Handed in by parse_gltf().
    void set_node_prim_classes(std::map<std::size_t, Gltf_node_prim_class>&& node_prim_classes)
    {
        m_node_prim_classes = std::move(node_prim_classes);
    }
    // Where the file's buffers are on disk; set when the parse records
    // triangle soup reload sources (Gltf_parse_arguments::triangle_soup_reload).
    // `record_soup_sources`: give each soup primitive its reload source
    // (Triangle_soup_reload::record). The origins themselves are used by
    // every parse from a file, to read the primitives' bytes.
    void set_buffer_origins(std::shared_ptr<const Gltf_buffer_origins> buffer_origins, const Triangle_soup_reload record_soup_sources)
    {
        m_buffer_origins      = std::move(buffer_origins);
        m_record_soup_sources = (record_soup_sources == Triangle_soup_reload::record);
    }
    void set_json_uris(Gltf_json_uris&& json_uris)
    {
        m_json_uris = std::move(json_uris);
    }
private:
    std::shared_ptr<const Gltf_buffer_origins> m_buffer_origins;
    bool                                       m_record_soup_sources{false};
    Gltf_json_uris                             m_json_uris;
    // The prepared mesh data counts of this parse, shared with the payloads.
    std::shared_ptr<Gltf_prepared_statistics>  m_prepared_statistics{std::make_shared<Gltf_prepared_statistics>()};
public:
    [[nodiscard]] auto get_prepared_statistics() const -> const std::shared_ptr<Gltf_prepared_statistics>& { return m_prepared_statistics; }
private:
    // The vertex and index counts build_triangle_soup() will give the
    // primitive: the index accessor's count and the smallest attribute count.
    [[nodiscard]] auto get_primitive_counts(const fastgltf::Primitive& primitive) const -> erhe::primitive::Triangle_soup_counts
    {
        erhe::primitive::Triangle_soup_counts counts{};
        counts.index_count  = m_asset->accessors[primitive.indicesAccessor.value()].count;
        counts.vertex_count = std::numeric_limits<std::size_t>::max();
        for (const fastgltf::Attribute& attribute : primitive.attributes) {
            counts.vertex_count = std::min(counts.vertex_count, m_asset->accessors[attribute.accessorIndex].count);
        }
        if (primitive.attributes.empty()) {
            counts.vertex_count = 0;
        }
        return counts;
    }
public:

    void set_primitive_geometry_extensions(std::map<std::pair<std::size_t, std::size_t>, std::string>&& extensions)
    {
        m_primitive_geometry_extensions = std::move(extensions);
    }

    // ERHE_texture_ktx2 (asset root; doc/erhe/gltf.md "Texture items")
    // names the raw block KTX2 image of textures that carry no core source.
    // The image index is applied as the fastgltf texture's core image index,
    // so every texture resolution path (texture_image_index) sees it. Called
    // by parse_gltf() before parse_and_build().
    void apply_texture_ktx2_extension(const std::string& extension_json)
    {
        simdjson::dom::parser  json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_texture_ktx2: invalid JSON - extension ignored");
            return;
        }
        std::uint64_t version = 0;
        if ((root["version"].get_uint64().get(version) != simdjson::SUCCESS) || (version != 1)) {
            log_gltf->warn("ERHE_texture_ktx2: unsupported version {} - extension ignored", version);
            return;
        }
        simdjson::dom::array textures;
        if (root["textures"].get_array().get(textures) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_texture_ktx2: no textures array - extension ignored");
            return;
        }
        std::size_t applied_count  = 0;
        std::size_t rejected_count = 0;
        for (simdjson::dom::element entry : textures) {
            std::uint64_t texture_index = 0;
            std::uint64_t image_index   = 0;
            if (
                (entry["texture"].get_uint64().get(texture_index) != simdjson::SUCCESS) ||
                (entry["source"].get_uint64().get(image_index) != simdjson::SUCCESS) ||
                (texture_index >= m_asset->textures.size()) ||
                (image_index >= m_asset->images.size())
            ) {
                ++rejected_count;
                continue;
            }
            m_asset->textures[static_cast<std::size_t>(texture_index)].imageIndex = static_cast<std::size_t>(image_index);
            ++applied_count;
        }
        log_gltf->info("ERHE_texture_ktx2: {} textures use raw block KTX2 images, {} entries rejected", applied_count, rejected_count);
    }

    // ERHE_texture_properties (asset root; doc/gltf_extensions/ERHE_texture_properties.md):
    // the texture properties of images, which parse_images() uses in place of
    // deriving them. Called by parse_gltf() before parse_and_build().
    std::unordered_map<std::size_t, erhe::graphics::Texture_properties> m_stored_texture_properties;
    void apply_texture_properties_extension(const std::string& extension_json)
    {
        simdjson::dom::parser  json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_texture_properties: invalid JSON - extension ignored");
            return;
        }
        std::uint64_t version = 0;
        if ((root["version"].get_uint64().get(version) != simdjson::SUCCESS) || (version != 1)) {
            log_gltf->warn("ERHE_texture_properties: unsupported version {} - extension ignored", version);
            return;
        }
        simdjson::dom::array images;
        if (root["images"].get_array().get(images) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_texture_properties: no images array - extension ignored");
            return;
        }
        std::size_t rejected_count = 0;
        for (simdjson::dom::element entry : images) {
            std::uint64_t    image_index      = 0;
            std::string_view transfer_function;
            std::string_view normal_encoding;
            bool             generate_mipmaps = true;
            std::string_view wrap_u;
            std::string_view wrap_v;
            if (
                (entry["image"].get_uint64().get(image_index)                != simdjson::SUCCESS) ||
                (entry["transfer_function"].get_string().get(transfer_function) != simdjson::SUCCESS) ||
                (entry["normal_encoding"].get_string().get(normal_encoding)   != simdjson::SUCCESS) ||
                (entry["generate_mipmaps"].get_bool().get(generate_mipmaps)   != simdjson::SUCCESS) ||
                (entry["wrap_u"].get_string().get(wrap_u)                     != simdjson::SUCCESS) ||
                (entry["wrap_v"].get_string().get(wrap_v)                     != simdjson::SUCCESS) ||
                (image_index >= m_asset->images.size())
            ) {
                ++rejected_count;
                continue;
            }
            const std::optional<erhe::graphics::Texture_transfer_function> transfer = erhe::graphics::parse_texture_transfer_function(transfer_function);
            const std::optional<erhe::graphics::Texture_normal_encoding>   normal   = erhe::graphics::parse_texture_normal_encoding(normal_encoding);
            const std::optional<erhe::graphics::Sampler_address_mode>      u        = erhe::graphics::parse_wrap_mode(wrap_u);
            const std::optional<erhe::graphics::Sampler_address_mode>      v        = erhe::graphics::parse_wrap_mode(wrap_v);
            if (!transfer.has_value() || !normal.has_value() || !u.has_value() || !v.has_value()) {
                ++rejected_count;
                continue;
            }
            m_stored_texture_properties[static_cast<std::size_t>(image_index)] = erhe::graphics::Texture_properties{
                .transfer_function = transfer.value(),
                .normal_encoding   = normal.value(),
                .generate_mipmaps  = generate_mipmaps,
                .wrap_u            = u.value(),
                .wrap_v            = v.value()
            };
        }
        if (rejected_count > 0) {
            log_gltf->warn("ERHE_texture_properties: {} entries rejected (their images derive their properties)", rejected_count);
        }
    }

    // ERHE_animation (asset root; doc/gltf_extensions/ERHE_animation.md). Called by parse_gltf() before parse_and_build().
    void read_animation_extension(const std::string& extension_json)
    {
        simdjson::dom::parser  json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_animation: invalid JSON - extension ignored");
            return;
        }
        std::uint64_t version = 0;
        if ((root["version"].get_uint64().get(version) != simdjson::SUCCESS) || (version != 1)) {
            log_gltf->warn("ERHE_animation: unsupported version {} - extension ignored", version);
            return;
        }
        simdjson::dom::array animations;
        if (root["animations"].get_array().get(animations) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_animation: no animations array - extension ignored");
            return;
        }
        std::size_t rejected_count = 0;
        for (const simdjson::dom::element entry : animations) {
            std::uint64_t        animation_index = 0;
            simdjson::dom::array channels;
            if (
                (entry["animation"].get_uint64().get(animation_index) != simdjson::SUCCESS) ||
                (entry["channels"].get_array().get(channels)          != simdjson::SUCCESS) ||
                (animation_index >= m_asset->animations.size())
            ) {
                ++rejected_count;
                continue;
            }
            Animation_extension& extension = m_animation_extensions[static_cast<std::size_t>(animation_index)];
            double seconds = 0.0;
            if (entry["start_time"].get_double().get(seconds) == simdjson::SUCCESS) {
                extension.start_time = static_cast<float>(seconds);
            }
            if (entry["end_time"].get_double().get(seconds) == simdjson::SUCCESS) {
                extension.end_time = static_cast<float>(seconds);
            }
            std::uint64_t placeholder_sampler = 0;
            if (entry["placeholder_sampler"].get_uint64().get(placeholder_sampler) == simdjson::SUCCESS) {
                if ((placeholder_sampler + 1) == m_asset->animations[animation_index].samplers.size()) {
                    extension.placeholder_sampler = static_cast<std::size_t>(placeholder_sampler);
                } else {
                    ++rejected_count;
                }
            }
            for (const simdjson::dom::element channel_element : channels) {
                std::uint64_t         sampler_index = 0;
                std::string_view      property_name;
                simdjson::dom::object target;
                if (
                    (channel_element["sampler"].get_uint64().get(sampler_index)  != simdjson::SUCCESS) ||
                    (channel_element["property"].get_string().get(property_name) != simdjson::SUCCESS) ||
                    (channel_element["target"].get_object().get(target)          != simdjson::SUCCESS)
                ) {
                    ++rejected_count;
                    continue;
                }
                Animation_extension_channel channel{
                    .sampler_index = static_cast<std::size_t>(sampler_index),
                    .target_uid    = {},
                    .target_path   = {},
                    .property_name = std::string{property_name}
                };
                std::string_view text;
                std::uint64_t    scene_index = 0;
                if ((target.at_key("uid").get_string().get(text) == simdjson::SUCCESS) && !text.empty()) {
                    channel.target_uid = std::string{text};
                } else if ((target.at_key("path").get_string().get(text) == simdjson::SUCCESS) && !text.empty()) {
                    channel.target_path = std::string{text};
                } else if ((target.at_key("scene").get_uint64().get(scene_index) != simdjson::SUCCESS) || (scene_index != 0)) {
                    ++rejected_count;
                    continue;
                }
                extension.channels.push_back(std::move(channel));
            }
        }
        if (rejected_count > 0) {
            log_gltf->warn("ERHE_animation: {} malformed entries rejected", rejected_count);
        }
    }

    // ERHE_sequences (asset root; doc/gltf_extensions/ERHE_sequences.md). Called by parse_gltf() after parse_and_build(),
    // since the clips name the parsed animations.
    void read_sequences_extension(const std::string& extension_json)
    {
        simdjson::dom::parser  json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_sequences: invalid JSON - extension ignored");
            return;
        }
        std::uint64_t version = 0;
        if ((root["version"].get_uint64().get(version) != simdjson::SUCCESS) || (version != 1)) {
            log_gltf->warn("ERHE_sequences: unsupported version {} - extension ignored", version);
            return;
        }
        simdjson::dom::array sequences;
        if (root["sequences"].get_array().get(sequences) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_sequences: no sequences array - extension ignored");
            return;
        }
        for (const simdjson::dom::element element : sequences) {
            // An entry keeps its index whatever it holds: ERHE_scene names the scene's sequence by it.
            std::string_view text;
            const bool       has_name = (element["name"].get_string().get(text) == simdjson::SUCCESS);
            erhe::scene::Loaded_animation_sequence loaded{
                .sequence    = std::make_shared<erhe::scene::Animation_sequence>(has_name ? text : std::string_view{"Sequence"}),
                .arrangement = {},
                .style_path  = {},
                .stage_path  = {}
            };
            erhe::scene::Animation_sequence& sequence = *loaded.sequence;
            sequence.set_source_path(m_arguments.path);
            sequence.enable_flag_bits(erhe::Item_flags::show_in_ui);
            if (element["style"].get_string().get(text) == simdjson::SUCCESS) {
                loaded.style_path = std::string{text};
            }
            simdjson::dom::object properties;
            if (element["properties"].get_object().get(properties) == simdjson::SUCCESS) {
                for (const simdjson::dom::key_value_pair member : properties) {
                    if (member.value.get_string().get(text) == simdjson::SUCCESS) {
                        static_cast<void>(apply_item_local_property(sequence, member.key, text, m_data_out.unresolved_object_properties));
                    }
                }
            }
            std::vector<std::string> user_flags;
            if (read_user_flags(element, user_flags)) {
                apply_item_user_flags(sequence, user_flags);
            }
            std::size_t          malformed_count = 0;
            simdjson::dom::array tracks;
            if (element["tracks"].get_array().get(tracks) == simdjson::SUCCESS) {
                for (const simdjson::dom::element track_element : tracks) {
                    erhe::scene::Animation_track track{};
                    if (track_element["name"].get_string().get(text) == simdjson::SUCCESS) {
                        track.name = std::string{text};
                    }
                    if (track_element["muted"].get_bool().get(track.muted) != simdjson::SUCCESS) {
                        track.muted = false;
                    }
                    loaded.arrangement.tracks.push_back(std::move(track));
                }
            }
            simdjson::dom::array clips;
            if (element["clips"].get_array().get(clips) == simdjson::SUCCESS) {
                for (const simdjson::dom::element clip_element : clips) {
                    erhe::scene::Animation_clip clip{};
                    std::uint64_t               track_index = 0;
                    if (
                        (clip_element["track"].get_uint64().get(track_index)        != simdjson::SUCCESS) ||
                        (clip_element["properties"].get_object().get(properties)    != simdjson::SUCCESS)
                    ) {
                        ++malformed_count;
                        continue;
                    }
                    clip.track = static_cast<std::size_t>(track_index);
                    // A clip without the member places no animation (a missing one).
                    simdjson::dom::element animation_element;
                    if (clip_element["animation"].get(animation_element) == simdjson::SUCCESS) {
                        std::uint64_t animation_index = 0;
                        if ((animation_element.get_uint64().get(animation_index) == simdjson::SUCCESS) && (animation_index < m_data_out.animations.size())) {
                            clip.animation = m_data_out.animations[static_cast<std::size_t>(animation_index)];
                        } else {
                            ++malformed_count;
                        }
                    }
                    for (const simdjson::dom::key_value_pair member : properties) {
                        if ((member.value.get_string().get(text) != simdjson::SUCCESS) || !erhe::scene::set_clip_file_value(clip, member.key, text)) {
                            ++malformed_count;
                        }
                    }
                    loaded.arrangement.clips.push_back(std::move(clip));
                }
            }
            if (malformed_count > 0) {
                log_gltf->warn("ERHE_sequences: sequence '{}' loads without {} malformed clip entries", sequence.get_name(), malformed_count);
            }
            m_data_out.sequences.push_back(std::move(loaded));
        }
    }

    // ERHE_pvs (asset root; doc/erhe/gltf.md "PVS items"): the scene's
    // potentially visible set database. Called by parse_gltf() after
    // parse_and_build(), so every column's node index resolves to the parsed
    // node and its glTF uid. A rejected extension leaves
    // Gltf_data::pvs_database null.
    void read_pvs_extension(const std::string& extension_json)
    {
        const std::string reason = parse_pvs_extension(extension_json);
        if (!reason.empty()) {
            log_gltf->warn("ERHE_pvs: {} - extension ignored", reason);
            return;
        }
        const erhe::scene::Pvs_database& database = *m_data_out.pvs_database;
        log_gltf->info(
            "ERHE_pvs: {} columns, {} x {} x {} cells, {} with a PVS, {} of {} pages stored",
            database.get_column_count(),
            database.get_header().cell_counts.x, database.get_header().cell_counts.y, database.get_header().cell_counts.z,
            database.get_cells_with_pvs(), database.get_stored_page_count(), database.get_page_count()
        );
    }

    // Returns the rejection reason, or empty with m_data_out.pvs_database set.
    [[nodiscard]] auto parse_pvs_extension(const std::string& extension_json) -> std::string
    {
        static_assert(std::endian::native == std::endian::little, "ERHE_pvs payloads are little-endian");

        simdjson::dom::parser  json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(extension_json).get(root) != simdjson::SUCCESS) {
            return "invalid JSON";
        }
        erhe::scene::Pvs_header header{};
        std::uint64_t number = 0;
        if ((root["version"].get_uint64().get(number) != simdjson::SUCCESS) || (number != erhe::scene::Pvs_header::current_version)) {
            return fmt::format("unsupported version {}", number);
        }
        std::string_view text;
        if (root["scene_id"].get_string().get(text) != simdjson::SUCCESS) {
            return "no scene_id";
        }
        header.scene_id = std::string{text};
        float grid_origin[3] = {0.0f, 0.0f, 0.0f};
        if (!parse_hex_float_array(root["grid_origin"], 3, &grid_origin[0])) {
            return "grid_origin is not three hexadecimal floats";
        }
        header.grid_origin = glm::vec3{grid_origin[0], grid_origin[1], grid_origin[2]};
        if ((root["cell_size"].get_string().get(text) != simdjson::SUCCESS) || !parse_hex_float(text, header.cell_size)) {
            return "cell_size is not a hexadecimal float";
        }
        simdjson::dom::array cell_counts;
        if ((root["cell_counts"].get_array().get(cell_counts) != simdjson::SUCCESS) || (cell_counts.size() != 3)) {
            return "cell_counts is not three integers";
        }
        {
            glm::length_t axis = 0;
            for (const simdjson::dom::element count : cell_counts) {
                if ((count.get_uint64().get(number) != simdjson::SUCCESS) || (number > 0xffffffffu)) {
                    return "cell_counts is not three integers";
                }
                header.cell_counts[axis++] = static_cast<uint32_t>(number);
            }
        }
        std::uint64_t column_count = 0;
        if (root["column_count"].get_uint64().get(column_count) != simdjson::SUCCESS) {
            return "no column_count";
        }
        simdjson::dom::object bake;
        if (root["bake"].get_object().get(bake) != simdjson::SUCCESS) {
            return "no bake object";
        }
        erhe::scene::Pvs_bake_parameters& parameters = header.bake_parameters;
        const auto read_u32 = [&bake](const std::string_view key, uint32_t& out_value) -> bool {
            std::uint64_t value = 0;
            if ((bake[key].get_uint64().get(value) != simdjson::SUCCESS) || (value > 0xffffffffu)) {
                return false;
            }
            out_value = static_cast<uint32_t>(value);
            return true;
        };
        const auto read_float = [&bake](const std::string_view key, float& out_value) -> bool {
            std::string_view value_text;
            return (bake[key].get_string().get(value_text) == simdjson::SUCCESS) && parse_hex_float(value_text, out_value);
        };
        {
            std::string_view method_text;
            if (bake["method"].get_string().get(method_text) != simdjson::SUCCESS) {
                return "bake method missing";
            }
            const std::optional<erhe::scene::Pvs_bake_method> method = erhe::scene::parse_pvs_bake_method(method_text);
            if (!method.has_value()) {
                return "bake method is not \"sampled\" or \"disocclusion\"";
            }
            parameters.method = method.value();
        }
        if (
            !read_u32  ("face_resolution",  parameters.face_resolution)  ||
            !read_u32  ("tile_size",        parameters.tile_size)        ||
            !read_u32  ("layer_count",      parameters.layer_count)      ||
            !read_float("face_fov",         parameters.face_fov)         ||
            !read_u32  ("samples_per_face", parameters.samples_per_face) ||
            !read_float("duration_seconds", header.bake_duration_seconds)
        ) {
            return "bake parameters missing or malformed";
        }
        {
            // Optional (files written before it: off).
            bool silhouette_tests = false;
            const simdjson::error_code error = bake["silhouette_tests"].get_bool().get(silhouette_tests);
            if ((error != simdjson::SUCCESS) && (error != simdjson::NO_SUCH_FIELD)) {
                return "bake silhouette_tests is not a boolean";
            }
            parameters.silhouette_tests = silhouette_tests;
        }

        simdjson::dom::array identities;
        if ((root["column_identities"].get_array().get(identities) != simdjson::SUCCESS) || (identities.size() != column_count)) {
            return "column_identities is not column_count entries";
        }
        std::vector<erhe::scene::Pvs_column> columns(static_cast<std::size_t>(column_count));
        {
            std::size_t column_index = 0;
            for (const simdjson::dom::element identity : identities) {
                simdjson::dom::array pair;
                std::uint64_t node_index      = 0;
                std::uint64_t primitive_index = 0;
                if (
                    (identity.get_array().get(pair) != simdjson::SUCCESS) || (pair.size() != 2) ||
                    (pair.at(0).get_uint64().get(node_index) != simdjson::SUCCESS) ||
                    (pair.at(1).get_uint64().get(primitive_index) != simdjson::SUCCESS) ||
                    (primitive_index > 0xffffffffu)
                ) {
                    return fmt::format("column_identities entry {} is not [node, primitive]", column_index);
                }
                if (node_index >= m_data_out.prims.size()) {
                    return fmt::format("column {} names node {}, out of range", column_index, node_index);
                }
                const std::shared_ptr<erhe::Typed>& prim = m_data_out.prims[static_cast<std::size_t>(node_index)];
                if (!prim || prim->get_gltf_uid().empty()) {
                    return fmt::format("column {} names node {}, which has no uid", column_index, node_index);
                }
                columns[column_index].node_uid        = prim->get_gltf_uid();
                columns[column_index].primitive_index = static_cast<uint32_t>(primitive_index);
                ++column_index;
            }
        }

        if (header.get_cell_count() == 0) {
            return "cell count out of range";
        }
        if (
            (root["page_size"].get_uint64().get(number) != simdjson::SUCCESS) ||
            (number == 0) || (number > erhe::scene::Pvs_header::max_page_size)
        ) {
            return "page_size is not 1 to 4";
        }
        header.page_size = static_cast<uint32_t>(number);
        // A raw bufferView of exactly `byte_length` bytes, resident.
        const auto get_view_bytes = [this, &root](const std::string_view key, const std::size_t byte_length, std::span<const std::byte>& out_bytes) -> std::string {
            std::uint64_t view_index = 0;
            if (root[key].get_uint64().get(view_index) != simdjson::SUCCESS) {
                if (byte_length == 0) {
                    out_bytes = {};
                    return {};
                }
                return fmt::format("no {} bufferView", key);
            }
            if (view_index >= m_asset->bufferViews.size()) {
                return fmt::format("{} bufferView {} out of range", key, view_index);
            }
            const fastgltf::BufferView& view = m_asset->bufferViews[static_cast<std::size_t>(view_index)];
            if (view.byteStride.has_value() || (view.byteLength != byte_length) || (view.bufferIndex >= m_asset->buffers.size())) {
                return fmt::format("{} bufferView {} has a byteStride, a byteLength other than {} or no buffer", key, view_index, byte_length);
            }
            const std::span<const std::byte> buffer_bytes = get_resident_buffer_bytes(m_asset->buffers[view.bufferIndex]);
            if ((view.byteOffset + view.byteLength) > buffer_bytes.size()) {
                return fmt::format("{} bufferView {} is not loaded", key, view_index);
            }
            out_bytes = buffer_bytes.subspan(view.byteOffset, view.byteLength);
            return {};
        };

        constexpr std::size_t column_record_size = (18 * sizeof(float)) + sizeof(uint64_t);
        std::span<const std::byte> column_bytes;
        std::string reason = get_view_bytes("columns", column_record_size * columns.size(), column_bytes);
        if (!reason.empty()) {
            return reason;
        }
        for (std::size_t i = 0, end = columns.size(); i < end; ++i) {
            const std::byte* record = column_bytes.data() + (i * column_record_size);
            std::memcpy(columns[i].world_transform.data(), record,                       12 * sizeof(float));
            std::memcpy(columns[i].world_bounds.data(),    record + (12 * sizeof(float)), 6 * sizeof(float));
            std::memcpy(&columns[i].transform_hash,        record + (18 * sizeof(float)), sizeof(uint64_t));
        }

        const glm::uvec3 page_dims  = header.get_page_dims();
        const uint64_t   page_count = static_cast<uint64_t>(page_dims.x) * page_dims.y * page_dims.z;
        std::span<const std::byte> page_bytes;
        reason = get_view_bytes("pages", static_cast<std::size_t>(page_count) * sizeof(erhe::scene::Pvs_page_entry), page_bytes);
        if (!reason.empty()) {
            return reason;
        }
        std::vector<erhe::scene::Pvs_page_entry> pages(static_cast<std::size_t>(page_count));
        std::memcpy(pages.data(), page_bytes.data(), page_bytes.size());

        std::uint64_t bit_word_count = 0;
        if (root["bit_word_count"].get_uint64().get(bit_word_count) != simdjson::SUCCESS) {
            return "no bit_word_count";
        }
        if (bit_word_count > (std::numeric_limits<uint32_t>::max() / sizeof(uint32_t))) {
            return "bit_word_count out of range";
        }
        std::span<const std::byte> bit_bytes;
        reason = get_view_bytes("bits", static_cast<std::size_t>(bit_word_count) * sizeof(uint32_t), bit_bytes);
        if (!reason.empty()) {
            return reason;
        }
        std::vector<uint32_t> bits(static_cast<std::size_t>(bit_word_count));
        if (!bits.empty()) {
            std::memcpy(bits.data(), bit_bytes.data(), bit_bytes.size());
        }

        reason = erhe::scene::Pvs_database::validate(header, columns, pages, bits);
        if (!reason.empty()) {
            return reason;
        }
        m_data_out.pvs_database = std::make_shared<erhe::scene::Pvs_database>(
            std::move(header), std::move(columns), std::move(pages), std::move(bits)
        );
        return {};
    }

    // Prepared mesh data extension payloads per (mesh index, primitive
    // index), handed in by parse_gltf() before parse_and_build() when
    // Gltf_parse_arguments::document is item.
    void set_primitive_lod_requests(std::map<std::pair<std::size_t, std::size_t>, erhe::primitive::Lod_settings>&& requests)
    {
        m_primitive_lod_requests = std::move(requests);
    }
    std::map<std::pair<std::size_t, std::size_t>, erhe::primitive::Lod_settings> m_primitive_lod_requests;
    void set_primitive_prepared_extensions(std::map<std::pair<std::size_t, std::size_t>, Prepared_extension_json>&& extensions)
    {
        m_primitive_prepared_extensions = std::move(extensions);
    }
private:
    std::map<std::pair<std::size_t, std::size_t>, Prepared_extension_json> m_primitive_prepared_extensions;
    const Prepared_extension_json                                           m_no_prepared_extensions{};

    // ERHE_mesh_optimized (doc/erhe/gltf.md "Mesh items"
    // "Validation / fallback"), the checks the JSON and the accessors decide:
    // fills the marker fields of out_data and the POSITION count. The checks
    // on the payload bytes (counts, index range, content hash) are
    // Gltf_prepared_payload::validate(). Returns the rejection reason, empty
    // when accepted so far.
    [[nodiscard]] auto read_mesh_optimized_metadata(
        const fastgltf::Primitive&                primitive,
        const std::string&                        json,
        erhe::primitive::Prepared_primitive_data& out_data,
        std::size_t&                              out_position_count
    ) const -> std::string
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::object extension_object;
        if (!parse_extension_object(json_parser, json, extension_object)) {
            return "malformed JSON or unsupported version";
        }

        erhe::primitive::Mesh_optimize_options options{};
        options.weld         = false;
        options.vertex_cache = false;
        options.overdraw     = false;
        options.vertex_fetch = false;
        simdjson::dom::array passes;
        if (extension_object.at_key("passes").get_array().get(passes) != simdjson::SUCCESS) {
            return "missing passes";
        }
        for (const simdjson::dom::element pass_element : passes) {
            std::string_view pass;
            if (pass_element.get_string().get(pass) != simdjson::SUCCESS) {
                return "unknown pass";
            }
            if      (pass == "weld_bitwise") { options.weld         = true; }
            else if (pass == "vertex_cache") { options.vertex_cache = true; }
            else if (pass == "overdraw"    ) { options.overdraw     = true; }
            else if (pass == "vertex_fetch") { options.vertex_fetch = true; }
            else {
                return "unknown pass";
            }
        }
        double overdraw_threshold = 0.0;
        if (extension_object.at_key("overdraw_threshold").get_double().get(overdraw_threshold) == simdjson::SUCCESS) {
            options.overdraw_threshold = static_cast<float>(overdraw_threshold);
        }

        std::string_view content_hash_text;
        std::uint64_t    content_hash{0};
        if (
            (extension_object.at_key("content_hash").get_string().get(content_hash_text) != simdjson::SUCCESS) ||
            !parse_hex_hash(content_hash_text, content_hash)
        ) {
            return "malformed content_hash";
        }

        simdjson::dom::object sphere_object;
        simdjson::dom::array  center_array;
        double                radius{0.0};
        if (
            (extension_object.at_key("bounding_sphere").get_object().get(sphere_object) != simdjson::SUCCESS) ||
            (sphere_object.at_key("center").get_array().get(center_array) != simdjson::SUCCESS) ||
            (center_array.size() != 3) ||
            (sphere_object.at_key("radius").get_double().get(radius) != simdjson::SUCCESS) ||
            !std::isfinite(radius) ||
            (radius < 0.0)
        ) {
            return "malformed bounding_sphere";
        }
        glm::vec3 center{0.0f};
        for (std::size_t i = 0; i < 3; ++i) {
            double value{0.0};
            if ((center_array.at(i).get_double().get(value) != simdjson::SUCCESS) || !std::isfinite(value)) {
                return "malformed bounding_sphere";
            }
            center[static_cast<glm::vec3::length_type>(i)] = static_cast<float>(value);
        }

        // pieces (doc/erhe/primitive.md "Pieces"): read here, checked
        // against the levels in validate().
        std::optional<erhe::primitive::Mesh_pieces> pieces;
        simdjson::dom::object pieces_object;
        if (extension_object.at_key("pieces").get_object().get(pieces_object) == simdjson::SUCCESS) {
            erhe::primitive::Mesh_pieces read{};
            std::string_view      max_extent_text;
            std::uint64_t         level_count{0};
            simdjson::dom::array  boxes;
            simdjson::dom::array  spans;
            if (
                (pieces_object.at_key("max_extent").get_string().get(max_extent_text) != simdjson::SUCCESS) ||
                !parse_hex_float(max_extent_text, read.max_extent) ||
                (pieces_object.at_key("level_count").get_uint64().get(level_count) != simdjson::SUCCESS) ||
                (level_count == 0) || (level_count > erhe::primitive::max_lod_levels) ||
                (pieces_object.at_key("boxes").get_array().get(boxes) != simdjson::SUCCESS) ||
                (pieces_object.at_key("spans").get_array().get(spans) != simdjson::SUCCESS) ||
                ((boxes.size() % 6) != 0) || (boxes.size() == 0) ||
                (spans.size() != (2 * level_count * (boxes.size() / 6)))
            ) {
                return "malformed pieces";
            }
            read.level_count = static_cast<std::size_t>(level_count);
            std::vector<float> box_values;
            box_values.reserve(boxes.size());
            for (const simdjson::dom::element item : boxes) {
                std::string_view text;
                float            value{0.0f};
                if ((item.get_string().get(text) != simdjson::SUCCESS) || !parse_hex_float(text, value)) {
                    return "malformed pieces";
                }
                box_values.push_back(value);
            }
            for (std::size_t i = 0, end = box_values.size() / 6; i < end; ++i) {
                read.bounding_boxes.push_back(
                    erhe::math::Aabb{
                        .min = glm::vec3{box_values[(6 * i) + 0], box_values[(6 * i) + 1], box_values[(6 * i) + 2]},
                        .max = glm::vec3{box_values[(6 * i) + 3], box_values[(6 * i) + 4], box_values[(6 * i) + 5]}
                    }
                );
            }
            std::vector<std::uint64_t> span_values;
            span_values.reserve(spans.size());
            for (const simdjson::dom::element item : spans) {
                std::uint64_t value{0};
                if ((item.get_uint64().get(value) != simdjson::SUCCESS) || (value > std::numeric_limits<uint32_t>::max())) {
                    return "malformed pieces";
                }
                span_values.push_back(value);
            }
            for (std::size_t i = 0, end = span_values.size() / 2; i < end; ++i) {
                read.spans.push_back(erhe::primitive::Piece_span{.first_index = static_cast<uint32_t>(span_values[2 * i]), .index_count = static_cast<uint32_t>(span_values[(2 * i) + 1])});
            }
            pieces = std::move(read);
        }

        // Contract items 1 and 2: TRIANGLES with indices, no morph targets,
        // float POSITION / NORMAL / TANGENT, one count for every attribute.
        if ((primitive.type != fastgltf::PrimitiveType::Triangles) || !primitive.indicesAccessor.has_value() || !primitive.targets.empty()) {
            return "not an indexed TRIANGLES primitive without targets";
        }
        const std::vector<fastgltf::Attribute>::const_iterator position_attribute = primitive.findAttribute("POSITION");
        const std::vector<fastgltf::Attribute>::const_iterator normal_attribute = primitive.findAttribute("NORMAL");
        const std::vector<fastgltf::Attribute>::const_iterator tangent_attribute = primitive.findAttribute("TANGENT");
        if (
            (position_attribute == primitive.attributes.end()) ||
            (normal_attribute   == primitive.attributes.end()) ||
            (tangent_attribute  == primitive.attributes.end())
        ) {
            return "missing POSITION, NORMAL or TANGENT";
        }
        const auto is_float_accessor = [this](const std::size_t accessor_index, const fastgltf::AccessorType type) -> bool {
            const fastgltf::Accessor& accessor = m_asset->accessors[accessor_index];
            return (accessor.type == type) && (accessor.componentType == fastgltf::ComponentType::Float) && !accessor.normalized;
        };
        if (
            !is_float_accessor(position_attribute->accessorIndex, fastgltf::AccessorType::Vec3) ||
            !is_float_accessor(normal_attribute  ->accessorIndex, fastgltf::AccessorType::Vec3) ||
            !is_float_accessor(tangent_attribute ->accessorIndex, fastgltf::AccessorType::Vec4)
        ) {
            return "POSITION, NORMAL or TANGENT is not float";
        }
        const fastgltf::Accessor& position_accessor = m_asset->accessors[position_attribute->accessorIndex];
        for (const fastgltf::Attribute& attribute : primitive.attributes) {
            if (m_asset->accessors[attribute.accessorIndex].count != position_accessor.count) {
                return "attribute counts differ";
            }
        }
        if (!position_accessor.min || !position_accessor.max || (position_accessor.min->size() < 3) || (position_accessor.max->size() < 3)) {
            return "POSITION has no min / max";
        }
        out_position_count = position_accessor.count;

        // The box comes from the POSITION accessor's required min / max.
        const auto bounds_component = [](const fastgltf::AccessorBoundsArray& bounds, const std::size_t i) -> float {
            return (bounds.type() == fastgltf::AccessorBoundsArray::BoundsType::float64)
                ? static_cast<float>(bounds.data<double>()[i])
                : static_cast<float>(bounds.data<std::int64_t>()[i]);
        };
        out_data.options          = options;
        out_data.content_hash     = content_hash;
        out_data.bounding_box.min = glm::vec3{bounds_component(*position_accessor.min, 0), bounds_component(*position_accessor.min, 1), bounds_component(*position_accessor.min, 2)};
        out_data.bounding_box.max = glm::vec3{bounds_component(*position_accessor.max, 0), bounds_component(*position_accessor.max, 1), bounds_component(*position_accessor.max, 2)};
        out_data.bounding_sphere  = erhe::math::Sphere{.center = center, .radius = static_cast<float>(radius)};
        out_data.pieces           = std::move(pieces);
        return {};
    }

    // The prepared mesh data payload of one soup primitive, validated later
    // against its soup (Gltf_prepared_payload::validate()): the marker
    // checks the JSON and the accessors decide, the extension JSON, and the
    // raw bufferViews the extensions name - their bytes when the view's
    // buffer is in memory, their place in the file otherwise.
    [[nodiscard]] auto make_prepared_payload(
        const fastgltf::Primitive&     primitive,
        const Prepared_extension_json& json,
        const std::string&             name
    ) -> std::shared_ptr<Gltf_prepared_payload>
    {
        std::shared_ptr<Gltf_prepared_payload> payload = std::make_shared<Gltf_prepared_payload>();
        payload->name          = name;
        payload->marker_reason = read_mesh_optimized_metadata(primitive, json.optimized, payload->marker, payload->position_count);
        payload->topology_json = json.topology;
        payload->bvh_json      = json.bvh;
        payload->gpu_streams_json = json.gpu_streams;
        payload->lod_json      = json.lod;
        payload->origins       = m_buffer_origins;
        payload->statistics    = m_prepared_statistics;
        for (const std::uint64_t view_index : collect_prepared_view_indices(json)) {
            if (view_index >= m_asset->bufferViews.size()) {
                continue; // validate() rejects it
            }
            const fastgltf::BufferView& buffer_view = m_asset->bufferViews[view_index];
            Gltf_prepared_view view;
            view.has_stride  = buffer_view.byteStride.has_value();
            view.byte_stride = buffer_view.byteStride.has_value() ? buffer_view.byteStride.value() : 0;
            view.byte_length = buffer_view.byteLength;
            const fastgltf::Buffer& buffer = m_asset->buffers.at(buffer_view.bufferIndex);
            if (is_buffer_resident(buffer)) {
                const std::span<const std::byte> bytes = get_resident_buffer_bytes(buffer);
                if ((buffer_view.byteOffset <= bytes.size()) && ((bytes.size() - buffer_view.byteOffset) >= buffer_view.byteLength)) {
                    view.resident_bytes.assign(bytes.data() + buffer_view.byteOffset, bytes.data() + buffer_view.byteOffset + buffer_view.byteLength);
                    view.is_resident = true;
                }
            } else if (m_buffer_origins && (view_index < m_buffer_origins->view_places.size())) {
                const Gltf_view_place& place = m_buffer_origins->view_places[view_index];
                if ((place.buffer_index < m_buffer_origins->buffers.size()) && m_buffer_origins->buffers[place.buffer_index].has_value()) {
                    const Gltf_buffer_origin& origin = m_buffer_origins->buffers[place.buffer_index].value();
                    view.source_index  = origin.source_index;
                    view.source_offset = origin.source_offset + place.byte_offset;
                    view.in_source     = true;
                }
            }
            payload->views.emplace(view_index, std::move(view));
        }
        return payload;
    }

    // Reads a uint32 accessor referenced by an ERHE_geometry field.
    [[nodiscard]] auto read_extension_u32_accessor(
        const simdjson::dom::object& extension_object,
        const char*                  key,
        std::vector<uint32_t>&       out_values
    ) -> bool
    {
        std::uint64_t accessor_index{0};
        if (extension_object.at_key(key).get_uint64().get(accessor_index) != simdjson::SUCCESS) {
            return false;
        }
        if (accessor_index >= m_asset->accessors.size()) {
            return false;
        }
        const fastgltf::Accessor& accessor = m_asset->accessors[accessor_index];
        out_values.resize(accessor.count);
        fastgltf::iterateAccessorWithIndex<uint32_t>(
            m_asset.get(), accessor,
            [&](const uint32_t value, const std::size_t index) {
                out_values[index] = value;
            }
        );
        return true;
    }

    // Rebuilds a full Geometry from a primitive carrying ERHE_geometry
    // (doc/editor/gltf_scene_roundtrip.md phase 2): POSITION accessor +
    // ring accessors + raw attribute-store buffer views. Returns null on
    // any inconsistency; the caller falls back to the Triangle_soup path.
    [[nodiscard]] auto parse_erhe_geometry_primitive(
        const fastgltf::Primitive& primitive,
        const std::string&         extension_json,
        const std::string&         name
    ) -> std::shared_ptr<erhe::primitive::Primitive>
    {
        simdjson::dom::parser json_parser;
        simdjson::dom::element root;
        if (json_parser.parse(simdjson::padded_string{extension_json}).get(root) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_geometry: primitive '{}' extension JSON does not parse", name);
            return {};
        }
        simdjson::dom::object extension_object;
        if (root.get_object().get(extension_object) != simdjson::SUCCESS) {
            log_gltf->warn("ERHE_geometry: primitive '{}' extension is not an object", name);
            return {};
        }

        erhe::geometry::Geometry_flat_data flat;
        const auto read_count = [&extension_object](const char* key, std::size_t& out_value) -> bool {
            std::uint64_t value{0};
            if (extension_object.at_key(key).get_uint64().get(value) != simdjson::SUCCESS) {
                return false;
            }
            out_value = static_cast<std::size_t>(value);
            return true;
        };
        if (
            !read_count("vertex_count", flat.vertex_count) ||
            !read_count("facet_count",  flat.facet_count)  ||
            !read_count("corner_count", flat.corner_count) ||
            !read_count("edge_count",   flat.edge_count)
        ) {
            log_gltf->warn("ERHE_geometry: primitive '{}' is missing element counts", name);
            return {};
        }

        const std::vector<fastgltf::Attribute>::const_iterator position_attribute = primitive.findAttribute("POSITION");
        if (position_attribute == primitive.attributes.cend()) {
            log_gltf->warn("ERHE_geometry: primitive '{}' has no POSITION attribute", name);
            return {};
        }
        const fastgltf::Accessor& position_accessor = m_asset->accessors[position_attribute->accessorIndex];
        if (position_accessor.count != flat.vertex_count) {
            log_gltf->warn("ERHE_geometry: primitive '{}' POSITION count does not match vertex_count", name);
            return {};
        }
        flat.positions.resize(flat.vertex_count * 3);
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            m_asset.get(), position_accessor,
            [&](const fastgltf::math::fvec3 value, const std::size_t index) {
                flat.positions[(index * 3) + 0] = value.x();
                flat.positions[(index * 3) + 1] = value.y();
                flat.positions[(index * 3) + 2] = value.z();
            }
        );

        if (
            !read_extension_u32_accessor(extension_object, "facet_vertex_counts",  flat.facet_vertex_counts) ||
            !read_extension_u32_accessor(extension_object, "facet_vertex_indices", flat.facet_vertex_indices)
        ) {
            log_gltf->warn("ERHE_geometry: primitive '{}' is missing ring accessors", name);
            return {};
        }
        if (flat.edge_count > 0) {
            if (!read_extension_u32_accessor(extension_object, "edge_vertices", flat.edge_vertex_indices)) {
                log_gltf->warn("ERHE_geometry: primitive '{}' is missing the edge_vertices accessor", name);
                return {};
            }
        }

        simdjson::dom::array attributes_array;
        if (extension_object.at_key("attributes").get_array().get(attributes_array) == simdjson::SUCCESS) {
            for (simdjson::dom::element attribute_element : attributes_array) {
                simdjson::dom::object attribute_object;
                if (attribute_element.get_object().get(attribute_object) != simdjson::SUCCESS) {
                    continue;
                }
                erhe::geometry::Geometry_attribute_record record;
                std::string_view string_value;
                std::uint64_t    number_value{0};
                if (attribute_object.at_key("name").get_string().get(string_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.name = std::string{string_value};
                if (attribute_object.at_key("element").get_string().get(string_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.element = std::string{string_value};
                if (attribute_object.at_key("element_type").get_string().get(string_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.element_type = std::string{string_value};
                if (attribute_object.at_key("element_size").get_uint64().get(number_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.element_size = static_cast<std::size_t>(number_value);
                if (attribute_object.at_key("dimension").get_uint64().get(number_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.dimension = static_cast<std::size_t>(number_value);
                if (attribute_object.at_key("item_count").get_uint64().get(number_value) != simdjson::SUCCESS) {
                    continue;
                }
                record.item_count = static_cast<std::size_t>(number_value);
                if (attribute_object.at_key("buffer_view").get_uint64().get(number_value) != simdjson::SUCCESS) {
                    continue;
                }
                if (number_value >= m_asset->bufferViews.size()) {
                    log_gltf->warn("ERHE_geometry: primitive '{}' attribute '{}' has an out-of-range buffer view", name, record.name);
                    return {};
                }
                const fastgltf::BufferView& buffer_view = m_asset->bufferViews[number_value];
                const fastgltf::Buffer&     buffer      = m_asset->buffers.at(buffer_view.bufferIndex);
                const auto* array_source = std::get_if<fastgltf::sources::Array>(&buffer.data);
                if (array_source == nullptr) {
                    log_gltf->warn("ERHE_geometry: primitive '{}' attribute '{}' buffer is not loaded", name, record.name);
                    return {};
                }
                const std::byte* start = reinterpret_cast<const std::byte*>(array_source->bytes.data()) + buffer_view.byteOffset;
                record.bytes.assign(start, start + buffer_view.byteLength);
                flat.attributes.push_back(std::move(record));
            }
        }

        simdjson::dom::array facet_tags_array;
        if (extension_object.at_key("facet_tags").get_array().get(facet_tags_array) == simdjson::SUCCESS) {
            for (simdjson::dom::element facet_tag_element : facet_tags_array) {
                std::string_view facet_tag_name;
                if (facet_tag_element.get_string().get(facet_tag_name) != simdjson::SUCCESS) {
                    log_gltf->warn("ERHE_geometry: primitive '{}' has a facet tag that is no text", name);
                    return {};
                }
                flat.facet_tag_names.emplace_back(facet_tag_name);
            }
        }

        auto geometry = std::make_shared<erhe::geometry::Geometry>(name);
        if (!erhe::geometry::geometry_from_flat_data(flat, *geometry)) {
            log_gltf->warn("ERHE_geometry: primitive '{}' flat data is inconsistent - falling back to triangles", name);
            return {};
        }
        // Deliberately NO process() here: the dump restored every derived
        // attribute (edges, centroids, smooth normals, texcoords) byte-exact
        // and facet adjacency was reconnected by geometry_from_flat_data.
        // Recomputing would overwrite the dump and break the bit-exact
        // round-trip; processing runs only for genuinely missing data
        // (finalize_imported_meshes gates on missing edges).
        // The connectivity tables are derived and not in the dump; without edges, finalize's build_edges() makes them.
        geometry->update_connectivity();
        if ((geometry->get_mesh().edges.nb() > 0) && !geometry->restore_edge_connectivity()) {
            log_gltf->warn("ERHE_geometry: primitive '{}' edges do not match its facets - falling back to triangles", name);
            return {};
        }
        return std::make_shared<erhe::primitive::Primitive>(geometry);
    }

    void parse_primitive(
        erhe::scene::Mesh&    erhe_mesh,
        const std::size_t     mesh_index,
        const fastgltf::Mesh& mesh,
        const std::size_t     primitive_index
    )
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Primitive& primitive = mesh.primitives[primitive_index];
        std::string name = fmt::format("{}[{}]", mesh.name.c_str(), primitive_index);
        const bool tangent_frame_needed = primitive.materialIndex.has_value()
            ? is_tangent_frame_needed(primitive.materialIndex.value())
            : false;
        std::shared_ptr<erhe::primitive::Material> erhe_material = primitive.materialIndex.has_value()
            ? m_data_out.materials[primitive.materialIndex.value()]
            : std::shared_ptr<erhe::primitive::Material>{};

        const auto geometry_extension_it = m_primitive_geometry_extensions.find({mesh_index, primitive_index});
        if (geometry_extension_it != m_primitive_geometry_extensions.end()) {
            std::shared_ptr<erhe::primitive::Primitive> geometry_primitive =
                parse_erhe_geometry_primitive(primitive, geometry_extension_it->second, name);
            if (geometry_primitive) {
                const std::size_t erhe_primitive_index = erhe_mesh.get_primitives().size();
                erhe_mesh.add_primitive(geometry_primitive, erhe_material);
                record_variant_mappings(mesh_index, primitive, erhe_primitive_index);
                return;
            }
        }

        const auto prepared_extension_it = m_primitive_prepared_extensions.find({mesh_index, primitive_index});
        const Prepared_extension_json& prepared_json = (prepared_extension_it != m_primitive_prepared_extensions.end())
            ? prepared_extension_it->second
            : m_no_prepared_extensions;

        Primitive_entry primitive_entry;
        const auto lod_request = m_primitive_lod_requests.find({mesh_index, primitive_index});
        get_primitive_geometry(
            primitive, primitive_entry, tangent_frame_needed, prepared_json,
            (lod_request != m_primitive_lod_requests.end()) ? &lod_request->second : nullptr,
            name
        );
        // get_primitive_geometry can produce no primitive (non-indexed
        // primitives - valid glTF - and draco-compressed content are not
        // supported): skip the primitive instead of adding a null one,
        // which would crash the first primitive walk.
        if (!primitive_entry.primitive) {
            log_gltf->error("glTF mesh '{}' primitive {}: unsupported primitive (non-indexed or geometry build failed) - skipped", mesh.name.c_str(), primitive_index);
            return;
        }
        const std::size_t erhe_primitive_index = erhe_mesh.get_primitives().size();
        erhe_mesh.add_primitive(primitive_entry.primitive, erhe_material);
        record_variant_mappings(mesh_index, primitive, erhe_primitive_index);
    }

    // KHR_materials_variants: which material one primitive maps per variant,
    // kept per glTF mesh with the erhe primitive index the parse gave it.
    // Written only by the task parsing that mesh, so the per-mesh slots need
    // no locking.
    class Primitive_variant_mappings
    {
    public:
        std::size_t                             erhe_primitive_index{0};
        std::vector<std::optional<std::size_t>> material_indices; // per variant index
    };
    std::vector<std::vector<Primitive_variant_mappings>> m_mesh_variant_mappings;
    // Every Mesh prim the parse instantiated from a glTF mesh, with the glTF
    // mesh index it came from: a glTF mesh is cloned once per instantiating
    // node, and the clones are what the variants bind materials on.
    std::vector<std::pair<std::size_t, std::shared_ptr<erhe::scene::Mesh>>> m_mesh_instances;

    void record_variant_mappings(
        const std::size_t          mesh_index,
        const fastgltf::Primitive& primitive,
        const std::size_t          erhe_primitive_index
    )
    {
        if (primitive.mappings.empty()) {
            return;
        }
        Primitive_variant_mappings record{};
        record.erhe_primitive_index = erhe_primitive_index;
        for (const fastgltf::MaterialMapping& mapping : primitive.mappings) {
            if (mapping.variantIndex >= record.material_indices.size()) {
                record.material_indices.resize(mapping.variantIndex + 1);
            }
            record.material_indices[mapping.variantIndex] = mapping.materialIndex;
        }
        m_mesh_variant_mappings[mesh_index].push_back(std::move(record));
    }

    // The asset's KHR_materials_variants list, resolved to the objects this
    // parse created (doc/erhe/usd_compatibility_design.md X4). The bindings are per
    // instantiated Mesh prim, so a glTF mesh two nodes instantiate yields a
    // binding for each - the caller's table names them by their own paths.
    void parse_material_variants()
    {
        const std::size_t variant_count = m_asset->materialVariants.size();
        if (variant_count == 0) {
            return;
        }
        m_data_out.material_variants.resize(variant_count);
        for (std::size_t variant_index = 0; variant_index < variant_count; ++variant_index) {
            m_data_out.material_variants[variant_index].name = std::string{m_asset->materialVariants[variant_index]};
        }
        std::size_t binding_count = 0;
        for (const std::pair<std::size_t, std::shared_ptr<erhe::scene::Mesh>>& instance : m_mesh_instances) {
            const std::size_t mesh_index = instance.first;
            if (!instance.second || (mesh_index >= m_mesh_variant_mappings.size())) {
                continue;
            }
            for (const Primitive_variant_mappings& record : m_mesh_variant_mappings[mesh_index]) {
                const std::size_t mapped_count = std::min(variant_count, record.material_indices.size());
                for (std::size_t variant_index = 0; variant_index < mapped_count; ++variant_index) {
                    const std::optional<std::size_t>& material_index = record.material_indices[variant_index];
                    if (!material_index.has_value()) {
                        continue; // this variant leaves the primitive its own material
                    }
                    if (material_index.value() >= m_data_out.materials.size()) {
                        log_gltf->warn(
                            "KHR_materials_variants: variant '{}' maps material {}, which the asset does not have - the mapping is dropped",
                            m_data_out.material_variants[variant_index].name, material_index.value()
                        );
                        continue;
                    }
                    Gltf_material_variant_binding binding{};
                    binding.mesh            = instance.second;
                    binding.primitive_index = record.erhe_primitive_index;
                    binding.material        = m_data_out.materials[material_index.value()];
                    m_data_out.material_variants[variant_index].bindings.push_back(std::move(binding));
                    ++binding_count;
                }
            }
        }
        log_gltf->info(
            "KHR_materials_variants: {} variants, {} material bindings",
            variant_count, binding_count
        );
    }

    // Leaves Gltf_data::skins null at the index when the skin is left out.
    std::vector<bool> m_skin_is_parsed;
    void parse_skin(const std::size_t skin_index)
    {
        ERHE_PROFILE_FUNCTION();

        if (m_skin_is_parsed[skin_index]) {
            return;
        }
        m_skin_is_parsed[skin_index] = true;

        const fastgltf::Skin& skin = m_asset->skins[skin_index];
        const std::string skin_name = safe_resource_name(skin.name, "skin", skin_index);
        if (skin.joints.empty()) {
            return; // left out by check_gltf()
        }
        // A valid file may have a skin of another scene, of which no node is here.
        for (const std::size_t joint_node_index : skin.joints) {
            if (!m_data_out.nodes[joint_node_index]) {
                log_gltf->warn(
                    "glTF skin '{}': joint node {} is not in the scene or has no transform - skin left out, its meshes are not skinned",
                    skin_name, joint_node_index
                );
                return;
            }
        }
        log_gltf->info("Skin: skin index = {}, name = {}", skin_index, skin_name);

        auto erhe_skin = std::make_shared<erhe::scene::Skin>(skin_name);
        erhe_skin->set_source_path(m_arguments.path);
        apply_uid(m_object_uids.skins, skin_index, *erhe_skin);
        m_data_out.skins[skin_index] = erhe_skin;
        erhe_skin->enable_flag_bits(
            Item_flags::content    |
            Item_flags::show_in_ui |
            Item_flags::id
        );
        erhe_skin->skin_data.joints.resize(skin.joints.size());
        erhe_skin->skin_data.inverse_bind_matrices.resize(skin.joints.size());
        for (std::size_t i = 0, end = skin.joints.size(); i < end; ++i) {
            erhe_skin->skin_data.joints[i] = m_data_out.nodes[skin.joints[i]];
        }

        // glTF `skin.skeleton` is optional and carries no skinning semantics -
        // per spec it is the closest common root of the joints hierarchy (or a
        // parent of it), offered as a "pivot point" for the skinned geometry.
        // erhe uses it as the transform target when a skinned mesh is selected,
        // because the mesh node's own transform is ignored by skinning.
        if (skin.skeleton.has_value()) {
            const std::size_t skeleton_node_index = skin.skeleton.value();
            erhe_skin->skin_data.skeleton = m_data_out.nodes.at(skeleton_node_index);
        }

        if (skin.inverseBindMatrices.has_value()) {
            const fastgltf::Accessor& inverseBindMatrixAccessor = m_asset->accessors[skin.inverseBindMatrices.value()];
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fmat4x4>(
                m_asset.get(), inverseBindMatrixAccessor,
                [&](const fastgltf::math::fmat4x4 matrix, std::size_t index) {
                    // The accessor may have more matrices than the skin has joints.
                    if (index < erhe_skin->skin_data.inverse_bind_matrices.size()) {
                        erhe_skin->skin_data.inverse_bind_matrices[index] = glm::make_mat4x4(matrix.data());
                    }
                }
            );
        }
    }
    void pre_parse_mesh(const std::size_t mesh_index)
    {
        const fastgltf::Mesh& mesh = m_asset->meshes[mesh_index];
        const std::string mesh_name = safe_resource_name(mesh.name, "mesh", mesh_index);
        auto erhe_mesh = std::make_shared<erhe::scene::Mesh>(mesh_name);
        apply_uid(m_object_uids.meshes, mesh_index, *erhe_mesh);
        m_data_out.meshes[mesh_index] = erhe_mesh;
    }
    void parse_mesh(const std::size_t mesh_index, const fastgltf::Mesh& mesh, erhe::scene::Mesh& erhe_mesh)
    {
        ERHE_PROFILE_FUNCTION();

        erhe_mesh.set_source_path(m_arguments.path);
        erhe_mesh.layer_id = m_arguments.mesh_layer_id;
        erhe_mesh.enable_flag_bits(
            Item_flags::content     |
            Item_flags::show_in_ui  |
            Item_flags::id
        );
        erhe_mesh.set_value(erhe::scene::Mesh::shadow_cast_property, true);
        for (std::size_t i = 0, end = mesh.primitives.size(); i < end; ++i) {
            parse_primitive(erhe_mesh, mesh_index, mesh, i);
        }
    }

    std::vector<std::size_t> m_nodes_with_skin;
    // Per glTF mesh: has a node clone already claimed the mesh's uid
    // (see the mesh instantiation in make_node_prim)?
    std::vector<bool> m_mesh_uid_claimed;
    // Per glTF camera / light: has a node already taken the parsed prim
    // itself (see instantiate_camera / instantiate_light)?
    std::vector<bool> m_camera_claimed;
    std::vector<bool> m_light_claimed;

    // EXT_mesh_gpu_instancing per-instance transforms of one node, decoded
    // from the extension's TRANSLATION / ROTATION / SCALE accessors. Empty
    // when the node does not use the extension.
    //
    // erhe has no GPU instancing path, so the instances are expanded into
    // child nodes (one mesh clone each) below. The extension's own wording
    // allows a renderer to fall back to this: the instance transform is a
    // local transform under the node, applied before the node's own.
    [[nodiscard]] auto parse_instance_transforms(const fastgltf::Node& node) -> std::vector<erhe::scene::Trs_transform>
    {
        std::vector<erhe::scene::Trs_transform> instances;
        if (node.instancingAttributes.empty()) {
            return instances;
        }

        // The spec requires every instancing attribute accessor to have the
        // same count; take the minimum so a malformed file cannot over-read.
        std::size_t instance_count = std::numeric_limits<std::size_t>::max();
        for (const fastgltf::Attribute& attribute : node.instancingAttributes) {
            instance_count = std::min(instance_count, m_asset->accessors[attribute.accessorIndex].count);
        }
        if ((instance_count == 0) || (instance_count == std::numeric_limits<std::size_t>::max())) {
            return instances;
        }

        std::vector<glm::vec3> translations(instance_count, glm::vec3{0.0f, 0.0f, 0.0f});
        std::vector<glm::quat> rotations   (instance_count, glm::quat{1.0f, 0.0f, 0.0f, 0.0f});
        std::vector<glm::vec3> scales      (instance_count, glm::vec3{1.0f, 1.0f, 1.0f});

        const fastgltf::Asset& asset = m_asset.get();
        for (const fastgltf::Attribute& attribute : node.instancingAttributes) {
            const fastgltf::Accessor& accessor = asset.accessors[attribute.accessorIndex];
            const std::string_view name{attribute.name.c_str(), attribute.name.size()};
            if (name == "TRANSLATION") {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, accessor,
                    [&](fastgltf::math::fvec3 value, std::size_t index) {
                        if (index < instance_count) {
                            translations[index] = glm::vec3{value.x(), value.y(), value.z()};
                        }
                    }
                );
            } else if (name == "ROTATION") {
                // fastgltf dequantizes normalized byte / short accessors,
                // which the extension allows for rotations.
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                    asset, accessor,
                    [&](fastgltf::math::fvec4 value, std::size_t index) {
                        if (index < instance_count) {
                            // glm has [w x y z], glTF has [x y z w]
                            rotations[index] = glm::normalize(glm::quat{value.w(), value.x(), value.y(), value.z()});
                        }
                    }
                );
            } else if (name == "SCALE") {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, accessor,
                    [&](fastgltf::math::fvec3 value, std::size_t index) {
                        if (index < instance_count) {
                            scales[index] = glm::vec3{value.x(), value.y(), value.z()};
                        }
                    }
                );
            } else {
                log_gltf->warn("EXT_mesh_gpu_instancing: ignoring unsupported attribute '{}'", attribute.name.c_str());
            }
        }

        instances.resize(instance_count);
        for (std::size_t i = 0; i < instance_count; ++i) {
            instances[i].set_trs(translations[i], rotations[i], scales[i]);
        }
        return instances;
    }

    // A glTF camera / light is a resource a node references, while a Camera
    // / Light prim belongs to one place in the tree. The first reference
    // takes the parsed prim itself, so the ERHE_camera pass reaches it; a
    // further reference takes a clone. An erhe-written file writes one glTF
    // camera / light per prim, so only a foreign file reaches the clone path.
    [[nodiscard]] auto instantiate_camera(const std::size_t camera_index, const std::string& name) -> std::shared_ptr<erhe::scene::Camera>
    {
        const std::shared_ptr<erhe::scene::Camera>& parsed = m_data_out.cameras[camera_index];
        if (!m_camera_claimed[camera_index]) {
            m_camera_claimed[camera_index] = true;
            parsed->set_name(name);
            return parsed;
        }
        std::shared_ptr<erhe::scene::Camera> clone = std::make_shared<erhe::scene::Camera>(*parsed, erhe::for_clone{true});
        clone->set_name(name);
        clone->set_source_path(m_arguments.path);
        clone->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        return clone;
    }

    [[nodiscard]] auto instantiate_light(const std::size_t light_index, const std::string& name) -> std::shared_ptr<erhe::scene::Light>
    {
        const std::shared_ptr<erhe::scene::Light>& parsed = m_data_out.lights[light_index];
        if (!m_light_claimed[light_index]) {
            m_light_claimed[light_index] = true;
            parsed->set_name(name);
            return parsed;
        }
        std::shared_ptr<erhe::scene::Light> clone = std::make_shared<erhe::scene::Light>(*parsed, erhe::for_clone{true});
        clone->set_name(name);
        clone->set_source_path(m_arguments.path);
        clone->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        return clone;
    }

    // A glTF node whose ERHE_node extension names a `prim_class` is a prim of
    // a class that carries no transform (doc/erhe/usd_compatibility_design.md C5):
    // a `Scope`, or the `Typed` prim a `typeName` without an erhe class
    // becomes. Its name, its place in the tree and its children are what the
    // glTF node carries; the writer gives it the identity transform and this
    // reads none.
    [[nodiscard]] auto make_untransformed_prim(
        const std::size_t                       node_index,
        const std::string&                      node_name,
        const Gltf_node_prim_class&             prim_class,
        const std::shared_ptr<erhe::Hierarchy>& parent
    ) -> std::shared_ptr<erhe::Hierarchy>
    {
        std::shared_ptr<erhe::Typed> prim = (prim_class.prim_class == "Scope")
            ? std::static_pointer_cast<erhe::Typed>(std::make_shared<erhe::Scope>(node_name))
            : std::make_shared<erhe::Typed>(node_name, prim_class.prim_type_name);
        prim->set_source_path(m_arguments.path);
        apply_uid(m_object_uids.nodes, node_index, *prim);
        prim->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        m_data_out.prims[node_index] = prim;
        prim->set_parent(parent);
        return prim;
    }

    class Open_node
    {
    public:
        std::size_t                      node_index;
        std::shared_ptr<erhe::Hierarchy> prim;
        std::size_t                      next_child{0};
    };

    // The node and everything below it, depth first. A loop, since this runs on the small stack of a worker thread.
    void parse_node(const std::size_t root_index, const std::shared_ptr<erhe::Hierarchy>& parent)
    {
        std::vector<Open_node> open_nodes;
        open_nodes.push_back(Open_node{.node_index = root_index, .prim = make_node_prim(root_index, parent)});
        while (!open_nodes.empty()) {
            Open_node&  node     = open_nodes.back();
            const auto& children = m_asset->nodes[node.node_index].children;
            if (node.next_child < children.size()) {
                const std::size_t child_index = children[node.next_child++];
                open_nodes.push_back(Open_node{.node_index = child_index, .prim = make_node_prim(child_index, node.prim)});
            } else {
                add_node_prims(node.node_index);
                open_nodes.pop_back();
            }
        }
    }

    [[nodiscard]] auto clone_mesh(const std::size_t mesh_index, const std::string& name) -> std::shared_ptr<erhe::scene::Mesh>
    {
        // Mesh needs to be cloned, because erhe currently puts skin into the mesh.
        const erhe::scene::Mesh& template_mesh = *m_data_out.meshes[mesh_index].get();
        std::shared_ptr<erhe::scene::Mesh> clone = std::make_shared<erhe::scene::Mesh>(
            template_mesh,
            erhe::for_clone{true}
        );
        clone->set_name(name);
        clone->set_source_path(m_arguments.path);
        clone->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        // KHR_materials_variants binds materials on the instantiated
        // prims, not on the template mesh.
        m_mesh_instances.emplace_back(mesh_index, clone);
        return clone;
    }

    // The prim a glTF node is, placed under its parent, without its children.
    [[nodiscard]] auto make_node_prim(const std::size_t node_index, const std::shared_ptr<erhe::Hierarchy>& parent) -> std::shared_ptr<erhe::Hierarchy>
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Node& node = m_asset->nodes[node_index];

        const std::string node_name = safe_resource_name(node.name, "node", node_index);
        log_gltf->trace("Node: node index = {}, name = {}", node_index, node.name);

        const std::map<std::size_t, Gltf_node_prim_class>::const_iterator prim_class = m_node_prim_classes.find(node_index);
        const bool declares_mesh = (prim_class != m_node_prim_classes.end()) && (prim_class->second.prim_class == "Mesh");
        if ((prim_class != m_node_prim_classes.end()) && !declares_mesh) {
            return make_untransformed_prim(node_index, node_name, prim_class->second, parent);
        }

        // EXT_mesh_gpu_instancing: the node draws its mesh once per instance
        // transform. erhe has no instanced draw path, so each instance
        // becomes a child Mesh prim carrying its own mesh clone. The
        // extension forbids combining it with a skin, and a skinned mesh
        // here would carry the skin on only one of the clones, so instancing
        // is ignored in that (invalid) case.
        std::vector<erhe::scene::Trs_transform> instances =
            (node.meshIndex.has_value() && !node.skinIndex.has_value())
                ? parse_instance_transforms(node)
                : std::vector<erhe::scene::Trs_transform>{};

        // A glTF node that carries a mesh, a camera or a light IS that prim
        // (doc/erhe/usd_compatibility_design.md C5): the glTF node's name,
        // transform and children are the prim's. A
        // node carrying two of the three is the prim of the first in the
        // order mesh > camera > light, and the others become its child prims
        // with identity transforms (doc/editor/scene_serialization.md).
        const bool node_is_mesh   = (node.meshIndex.has_value() || declares_mesh) && instances.empty();
        const bool node_is_camera = !node_is_mesh && node.cameraIndex.has_value();
        const bool node_is_light  = !node_is_mesh && !node_is_camera && node.lightIndex.has_value();
        // A node carrying ERHE_curve is a Curve prim (doc/gltf_extensions/ERHE_curve.md); the
        // writer never gives it a mesh, camera or light.
        const std::map<std::size_t, erhe::math::Curve_path>::const_iterator curve_path = m_node_curves.find(node_index);
        const bool node_is_curve  = !node_is_mesh && !node_is_camera && !node_is_light && (curve_path != m_node_curves.end());
        if ((curve_path != m_node_curves.end()) && !node_is_curve) {
            log_gltf->warn("Node '{}': ERHE_curve on a node that carries a mesh, camera or light - the curve is not read", node_name);
        }
        const auto make_curve = [&]() -> std::shared_ptr<erhe::scene::Curve> {
            std::shared_ptr<erhe::scene::Curve> curve = std::make_shared<erhe::scene::Curve>(node_name);
            curve->set_path(curve_path->second);
            return curve;
        };
        const auto make_mesh = [&]() -> std::shared_ptr<erhe::scene::Mesh> {
            if (node.meshIndex.has_value()) {
                return clone_mesh(node.meshIndex.value(), node_name);
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>(node_name);
            mesh->layer_id = m_arguments.mesh_layer_id;
            return mesh;
        };
        std::shared_ptr<erhe::scene::Xformable> erhe_node =
            node_is_mesh
                ? std::static_pointer_cast<erhe::scene::Xformable>(make_mesh())
                : node_is_camera
                    ? std::static_pointer_cast<erhe::scene::Xformable>(instantiate_camera(node.cameraIndex.value(), node_name))
                    : node_is_light
                        ? std::static_pointer_cast<erhe::scene::Xformable>(instantiate_light(node.lightIndex.value(), node_name))
                        : node_is_curve
                            ? std::static_pointer_cast<erhe::scene::Xformable>(make_curve())
                            : std::static_pointer_cast<erhe::scene::Xformable>(std::make_shared<erhe::scene::Xform>(node_name));
        erhe_node->set_source_path(m_arguments.path);
        apply_uid(m_object_uids.nodes, node_index, *erhe_node);
        erhe_node->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        m_data_out.nodes[node_index] = erhe_node;
        m_data_out.prims[node_index] = erhe_node;
        // Not world-preserving: that one leaves a skew of inverse(parent world) that set_trs() keeps.
        erhe::scene::set_prim_parent(erhe_node, parent);
        parse_node_transform(node, erhe_node);

        if (!instances.empty()) {
            m_node_instances.emplace(node_index, std::move(instances));
        }
        return erhe_node;
    }

    // The prims that follow the node's children: a further camera or light, and the instances.
    std::map<std::size_t, std::vector<erhe::scene::Trs_transform>> m_node_instances;
    void add_node_prims(const std::size_t node_index)
    {
        const std::shared_ptr<erhe::scene::Xformable>& erhe_node = m_data_out.nodes[node_index];
        if (!erhe_node) {
            return; // a prim without a transform: Gltf_data::prims has it
        }
        const fastgltf::Node& node      = m_asset->nodes[node_index];
        const std::string     node_name = safe_resource_name(node.name, "node", node_index);

        if (node.cameraIndex.has_value() && !erhe::is<erhe::scene::Camera>(erhe_node)) {
            const std::shared_ptr<erhe::scene::Camera> camera = instantiate_camera(node.cameraIndex.value(), node_name);
            camera->set_gltf_uid(derive_unique_uid(uid_seed("node_camera", node_index)));
            erhe::scene::set_prim_parent(camera, erhe_node);
        }

        if (node.lightIndex.has_value() && !erhe::is<erhe::scene::Light>(erhe_node)) {
            const std::shared_ptr<erhe::scene::Light> light = instantiate_light(node.lightIndex.value(), node_name);
            light->set_gltf_uid(derive_unique_uid(uid_seed("node_light", node_index)));
            erhe::scene::set_prim_parent(light, erhe_node);
        }
        if (node.externalAssetIndex.has_value()) {
            // glTF 2.1: this node instantiates an external asset. Only the
            // association is recorded here; instantiating the referenced
            // asset under this (otherwise empty) carrier node is the
            // caller's job (see Gltf_data::node_external_assets).
            m_data_out.node_external_assets[node_index] = node.externalAssetIndex.value();
        }
        if (node.meshIndex.has_value()) {
            const std::map<std::size_t, std::vector<erhe::scene::Trs_transform>>::const_iterator i_instances = m_node_instances.find(node_index);
            if (i_instances != m_node_instances.end()) {
                const std::vector<erhe::scene::Trs_transform>& instances = i_instances->second;
                log_gltf->info(
                    "Node '{}': EXT_mesh_gpu_instancing with {} instances - expanding into child nodes",
                    node_name, instances.size()
                );
                for (std::size_t i = 0, end = instances.size(); i < end; ++i) {
                    std::shared_ptr<erhe::scene::Mesh> instance_node = clone_mesh(
                        node.meshIndex.value(),
                        fmt::format("{} instance {}", node_name, i)
                    );
                    instance_node->set_gltf_uid(derive_unique_uid(fmt::format("{}|{}", uid_seed("node_instance", node_index), i)));
                    instance_node->Hierarchy::set_parent(erhe_node);
                    instance_node->node_data.transforms.parent_from_node = instances[i];
                    instance_node->update_world_from_node();
                    instance_node->handle_transform_update(erhe::scene::Node_transforms::get_next_serial());
                    instance_node->set_parent(erhe_node);
                }
            } else if (node.skinIndex.has_value()) {
                if (!node.instancingAttributes.empty()) {
                    log_gltf->warn(
                        "Node '{}': EXT_mesh_gpu_instancing on a skinned mesh node is not allowed - instancing ignored",
                        node_name
                    );
                }
                m_nodes_with_skin.push_back(node_index);
            }
        }
    }

    void parse_node_skin(const std::size_t node_index)
    {
        ERHE_PROFILE_FUNCTION();

        const fastgltf::Node& node = m_asset->nodes[node_index];
        const std::size_t skin_index = node.skinIndex.value();
        parse_skin(skin_index);
        std::shared_ptr<erhe::scene::Node> erhe_node = m_data_out.nodes[node_index];
        std::shared_ptr<erhe::scene::Mesh> erhe_mesh = erhe::scene::get_mesh(erhe_node.get());
        erhe_mesh->skin = m_data_out.skins[skin_index];
    }

    // Resolves a glTF node index referenced by physics data to the parsed
    // erhe node. Returns nullptr (with a warning) for nodes that were not
    // parsed (e.g. nodes outside the first scene).
    [[nodiscard]] auto resolve_physics_node(const std::size_t node_index, const char* purpose) -> std::shared_ptr<erhe::scene::Node>
    {
        if ((node_index >= m_data_out.nodes.size()) || !m_data_out.nodes[node_index]) {
            log_gltf->warn("glTF physics: {} references node {} which is not in the parsed scene - skipping", purpose, node_index);
            return {};
        }
        return m_data_out.nodes[node_index];
    }

    [[nodiscard]] static auto to_physics_combine_mode(const fastgltf::CombineMode combine_mode) -> erhe::scene::Physics_combine_mode
    {
        switch (combine_mode) {
            case fastgltf::CombineMode::Average:  return erhe::scene::Physics_combine_mode::e_average;
            case fastgltf::CombineMode::Minimum:  return erhe::scene::Physics_combine_mode::e_minimum;
            case fastgltf::CombineMode::Maximum:  return erhe::scene::Physics_combine_mode::e_maximum;
            case fastgltf::CombineMode::Multiply: return erhe::scene::Physics_combine_mode::e_multiply;
            default:                              return erhe::scene::Physics_combine_mode::e_average;
        }
    }

    // KHR_implicit_shapes planes have no erhe::scene::Physics_shape_type; their entries keep the indices aligned.
    std::unordered_set<std::size_t> m_plane_shape_indices;

    [[nodiscard]] auto to_physics_geometry(const fastgltf::Geometry& geometry, const char* purpose) -> erhe::scene::Physics_node_geometry
    {
        erhe::scene::Physics_node_geometry out{};
        if (geometry.shape.has_value()) {
            if (m_plane_shape_indices.contains(geometry.shape.value())) {
                log_gltf->warn("glTF physics: {} uses plane shape {}, which erhe does not support - the collider has no shape", purpose, geometry.shape.value());
            } else {
                out.shape_index = geometry.shape.value();
            }
        }
        if (geometry.mesh.has_value()) {
            const std::size_t mesh_index = geometry.mesh.value();
            if ((mesh_index >= m_data_out.meshes.size()) || !m_data_out.meshes[mesh_index]) {
                log_gltf->warn("glTF physics: {} references mesh {} which was not parsed - skipping", purpose, mesh_index);
            } else {
                out.mesh = m_data_out.meshes[mesh_index];
            }
        }
        out.convex_hull = geometry.convexHull;
        return out;
    }

    // Maps KHR_implicit_shapes + KHR_physics_rigid_bodies data parsed by
    // fastgltf into the plain-data erhe::scene::Physics_description carried in Gltf_data.
    // The editor performs all further mapping to erhe::physics types.
    void parse_physics()
    {
        ERHE_PROFILE_FUNCTION();

        erhe::scene::Physics_description& physics = m_data_out.physics;

        physics.shapes.reserve(m_asset->shapes.size());
        for (const fastgltf::Shape& shape : m_asset->shapes) {
            erhe::scene::Physics_shape out{};
            std::visit(
                fastgltf::visitor{
                    [&out](const fastgltf::SphereShape& sphere) {
                        out.type   = erhe::scene::Physics_shape_type::e_sphere;
                        out.radius = static_cast<float>(sphere.radius);
                    },
                    [&out](const fastgltf::BoxShape& box) {
                        out.type = erhe::scene::Physics_shape_type::e_box;
                        out.size = glm::vec3{box.size[0], box.size[1], box.size[2]};
                    },
                    [&out](const fastgltf::CapsuleShape& capsule) {
                        out.type          = erhe::scene::Physics_shape_type::e_capsule;
                        out.height        = static_cast<float>(capsule.height);
                        out.radius_bottom = static_cast<float>(capsule.radiusBottom);
                        out.radius_top    = static_cast<float>(capsule.radiusTop);
                    },
                    [&out](const fastgltf::CylinderShape& cylinder) {
                        out.type          = erhe::scene::Physics_shape_type::e_cylinder;
                        out.height        = static_cast<float>(cylinder.height);
                        out.radius_bottom = static_cast<float>(cylinder.radiusBottom);
                        out.radius_top    = static_cast<float>(cylinder.radiusTop);
                    },
                    [this, &physics](const fastgltf::PlaneShape&) {
                        m_plane_shape_indices.insert(physics.shapes.size());
                    }
                },
                shape.data
            );
            physics.shapes.push_back(out);
        }

        physics.materials.reserve(m_asset->physicsMaterials.size());
        for (const fastgltf::PhysicsMaterial& material : m_asset->physicsMaterials) {
            erhe::scene::Physics_material_description out{};
            // fastgltf physics materials carry no name; the editor synthesizes one.
            out.static_friction     = static_cast<float>(material.staticFriction);
            out.dynamic_friction    = static_cast<float>(material.dynamicFriction);
            out.restitution         = static_cast<float>(material.restitution);
            out.friction_combine    = to_physics_combine_mode(material.frictionCombine);
            out.restitution_combine = to_physics_combine_mode(material.restitutionCombine);
            physics.materials.push_back(std::move(out));
        }

        physics.collision_filters.reserve(m_asset->collisionFilters.size());
        for (const fastgltf::CollisionFilter& filter : m_asset->collisionFilters) {
            erhe::scene::Physics_collision_filter_description out{};
            for (const auto& system : filter.collisionSystems) {
                out.collision_systems.emplace_back(system.data(), system.size());
            }
            for (const auto& system : filter.collideWithSystems) {
                out.collide_with_systems.emplace_back(system.data(), system.size());
            }
            for (const auto& system : filter.notCollideWithSystems) {
                out.not_collide_with_systems.emplace_back(system.data(), system.size());
            }
            physics.collision_filters.push_back(std::move(out));
        }

        physics.joints.reserve(m_asset->physicsJoints.size());
        for (const fastgltf::PhysicsJoint& joint : m_asset->physicsJoints) {
            erhe::scene::Physics_joint_description out{};
            out.limits.reserve(joint.limits.size());
            for (const fastgltf::JointLimit& limit : joint.limits) {
                erhe::scene::Physics_joint_limit out_limit{};
                for (const uint8_t axis : limit.linearAxes) {
                    out_limit.linear_axes.push_back(static_cast<int>(axis));
                }
                for (const uint8_t axis : limit.angularAxes) {
                    out_limit.angular_axes.push_back(static_cast<int>(axis));
                }
                if (limit.min.has_value()) {
                    out_limit.min = static_cast<float>(limit.min.value());
                }
                if (limit.max.has_value()) {
                    out_limit.max = static_cast<float>(limit.max.value());
                }
                if (limit.stiffness.has_value()) {
                    out_limit.stiffness = static_cast<float>(limit.stiffness.value());
                }
                out_limit.damping = static_cast<float>(limit.damping);
                out.limits.push_back(std::move(out_limit));
            }
            out.drives.reserve(joint.drives.size());
            for (const fastgltf::JointDrive& drive : joint.drives) {
                erhe::scene::Physics_joint_drive out_drive{};
                out_drive.type = (drive.type == fastgltf::DriveType::Angular)
                    ? erhe::scene::Physics_drive_type::e_angular
                    : erhe::scene::Physics_drive_type::e_linear;
                out_drive.mode = (drive.mode == fastgltf::DriveMode::Acceleration)
                    ? erhe::scene::Physics_drive_mode::e_acceleration
                    : erhe::scene::Physics_drive_mode::e_force;
                out_drive.axis            = static_cast<int>(drive.axis);
                out_drive.max_force       = static_cast<float>(drive.maxForce);
                out_drive.position_target = static_cast<float>(drive.positionTarget);
                out_drive.velocity_target = static_cast<float>(drive.velocityTarget);
                out_drive.stiffness       = static_cast<float>(drive.stiffness);
                out_drive.damping         = static_cast<float>(drive.damping);
                out.drives.push_back(out_drive);
            }
            physics.joints.push_back(std::move(out));
        }

        for (std::size_t node_index = 0, end = m_asset->nodes.size(); node_index < end; ++node_index) {
            const fastgltf::Node& node = m_asset->nodes[node_index];
            if (!node.physicsRigidBody) {
                continue;
            }
            std::shared_ptr<erhe::scene::Node> erhe_node = resolve_physics_node(node_index, "rigid body");
            if (!erhe_node) {
                continue;
            }
            const fastgltf::PhysicsRigidBody& rigid_body = node.physicsRigidBody.value();
            erhe::scene::Physics_node_description description{};
            description.node = erhe_node;

            if (rigid_body.motion.has_value()) {
                const fastgltf::Motion& motion = rigid_body.motion.value();
                erhe::scene::Physics_node_motion out_motion{};
                out_motion.is_kinematic = motion.isKinematic;
                if (motion.mass.has_value()) {
                    out_motion.mass = static_cast<float>(motion.mass.value());
                }
                out_motion.center_of_mass = glm::vec3{motion.centerOfMass[0], motion.centerOfMass[1], motion.centerOfMass[2]};
                if (motion.inertialDiagonal.has_value()) {
                    const fastgltf::math::fvec3& d = motion.inertialDiagonal.value();
                    out_motion.inertia_diagonal = glm::vec3{d[0], d[1], d[2]};
                }
                if (motion.inertialOrientation.has_value()) {
                    const fastgltf::math::fvec4& q = motion.inertialOrientation.value();
                    out_motion.inertia_orientation = glm::quat{q[3], q[0], q[1], q[2]}; // glm has [w x y z], glTF has [x y z w]
                }
                out_motion.linear_velocity  = glm::vec3{motion.linearVelocity[0], motion.linearVelocity[1], motion.linearVelocity[2]};
                out_motion.angular_velocity = glm::vec3{motion.angularVelocity[0], motion.angularVelocity[1], motion.angularVelocity[2]};
                out_motion.gravity_factor   = static_cast<float>(motion.gravityFactor);
                description.motion = out_motion;
            }

            if (rigid_body.collider.has_value()) {
                const fastgltf::Collider& collider = rigid_body.collider.value();
                erhe::scene::Physics_node_collider out_collider{};
                out_collider.geometry = to_physics_geometry(collider.geometry, "collider geometry");
                if (collider.physicsMaterial.has_value()) {
                    out_collider.material_index = collider.physicsMaterial.value();
                }
                if (collider.collisionFilter.has_value()) {
                    out_collider.filter_index = collider.collisionFilter.value();
                }
                description.collider = std::move(out_collider);
            }

            if (rigid_body.trigger.has_value()) {
                erhe::scene::Physics_node_trigger out_trigger{};
                std::visit(
                    fastgltf::visitor{
                        [this, &out_trigger](const fastgltf::GeometryTrigger& geometry_trigger) {
                            out_trigger.geometry = to_physics_geometry(geometry_trigger.geometry, "trigger geometry");
                            if (geometry_trigger.collisionFilter.has_value()) {
                                out_trigger.filter_index = geometry_trigger.collisionFilter.value();
                            }
                        },
                        [this, &out_trigger](const fastgltf::NodeTrigger& node_trigger) {
                            for (const std::size_t trigger_node_index : node_trigger.nodes) {
                                std::shared_ptr<erhe::scene::Node> trigger_node = resolve_physics_node(trigger_node_index, "compound trigger");
                                if (trigger_node) {
                                    out_trigger.compound_nodes.push_back(std::move(trigger_node));
                                }
                            }
                        }
                    },
                    rigid_body.trigger.value()
                );
                description.trigger = std::move(out_trigger);
            }

            if (rigid_body.joint.has_value()) {
                const fastgltf::Joint& joint = rigid_body.joint.value();
                erhe::scene::Physics_node_joint out_joint{};
                out_joint.connected_node   = resolve_physics_node(joint.connectedNode, "joint connected node");
                out_joint.joint_index      = joint.joint;
                out_joint.enable_collision = joint.enableCollision;
                description.joint = std::move(out_joint);
            }

            physics.node_physics.push_back(std::move(description));
        }

        if (!physics.node_physics.empty() || !physics.shapes.empty() || !physics.materials.empty() || !physics.collision_filters.empty() || !physics.joints.empty()) {
            log_gltf->info(
                "glTF physics: {} shapes, {} materials, {} collision filters, {} joints, {} rigid body nodes",
                physics.shapes.size(),
                physics.materials.size(),
                physics.collision_filters.size(),
                physics.joints.size(),
                physics.node_physics.size()
            );
        }
    }
};

[[nodiscard]] auto format_duration(std::chrono::steady_clock::duration duration) -> std::string
{
    using namespace std::chrono;
    auto ms = duration_cast<milliseconds>(duration);
    auto s = duration_cast<seconds>(ms);
    ms -= duration_cast<milliseconds>(s);
    auto m = duration_cast<minutes>(s);
    s -= duration_cast<seconds>(m);
    auto h = duration_cast<hours>(m);
    m -= duration_cast<minutes>(h);

    const int hours = static_cast<int>(h.count());
    const int minutes = static_cast<int>(m.count());
    const int seconds = static_cast<int>(s.count());
    const int milliseconds = static_cast<int>(ms.count());
    if (hours > 0) {
        return fmt::format("{}:{:02}:{:02}.{:03}", hours, minutes, seconds, milliseconds);
    } else if (minutes) {
        return fmt::format("{}:{:02}.{:03}", minutes, seconds, milliseconds);
    } else {
        return fmt::format("{}.{:03}", seconds, milliseconds);
    }
}

// --- Gltf_image_residency: the GPU half of image loading -------------------
//
// Split out of the parse so that parse_gltf creates no GPU objects
// (doc/editor/async_asset_loading_design.md step 3). Everything below must run on a
// thread that owns image_transfer and may touch the device; everything the
// parser does may not.

// Worker decode state of one Gltf_image_residency (see the class comment in
// gltf_fastgltf.hpp). Shared with the decode tasks through a shared_ptr so a
// task never outlives what it writes into; the tasks write only here, and the
// residency thread moves finished results into Gltf_decoded_image.
enum class Gltf_image_decode_state : unsigned int
{
    waiting   = 0, // not started, or gave its turn back for lack of budget
    decoding  = 1, // a task owns the slot
    finished  = 2, // result ready for collect_decoded()
    collected = 3  // moved into Gltf_decoded_image
};

class Gltf_image_decode_slot
{
public:
    Gltf_image_decode_state    state              {Gltf_image_decode_state::waiting};
    std::size_t                known_byte_count   {0}; // decoded size, known once an open had to give its turn back
    std::size_t                reserved_byte_count{0}; // counted in m_bytes_in_flight until the upload releases it
    erhe::utility::Memory_budget_lease lease;           // reserved_byte_count bytes of the memory budget
    bool                       ok                 {false};
    erhe::graphics::Image_info info{};
    std::vector<std::uint8_t>  pixels;
};

class Gltf_image_decode_queue
{
public:
    // `budget`: the shared memory budget, or null for a budget of this
    // queue's own (sized by schedule_decodes()).
    Gltf_image_decode_queue(const std::size_t image_count, std::shared_ptr<erhe::utility::Memory_budget> budget)
        : m_slots      {image_count}
        , m_own_budget {!budget}
        , m_budget     {budget ? std::move(budget) : std::make_shared<erhe::utility::Memory_budget>(Gltf_image_residency::default_max_decoded_bytes_in_flight)}
    {
    }

    // Takes a lease of byte_count bytes for the slot when they fit the budget
    // now (or when the budget is empty: an image larger than the whole
    // budget decodes alone); false otherwise.
    [[nodiscard]] auto try_reserve_locked(Gltf_image_decode_slot& slot, const std::size_t byte_count) -> bool
    {
        erhe::utility::Memory_budget_lease lease = m_budget->try_acquire(byte_count, erhe::utility::Memory_budget_kind::image);
        if (lease.is_empty()) {
            return false;
        }
        slot.lease               = std::move(lease);
        slot.reserved_byte_count = byte_count;
        m_bytes_in_flight += byte_count;
        m_high_water_bytes = std::max(m_high_water_bytes, m_bytes_in_flight);
        return true;
    }
    void release_locked(Gltf_image_decode_slot& slot)
    {
        m_bytes_in_flight -= slot.reserved_byte_count;
        slot.reserved_byte_count = 0;
        slot.lease.reset();
    }

    std::mutex                          m_mutex;
    std::condition_variable             m_condition;
    std::vector<Gltf_image_decode_slot> m_slots;
    bool                                m_own_budget{false};
    std::shared_ptr<erhe::utility::Memory_budget> m_budget;
    std::size_t                         m_bytes_in_flight         {0}; // this residency's decoded image bytes
    std::size_t                         m_high_water_bytes        {0};
    std::size_t                         m_running_count           {0};
    std::size_t                         m_unreserved_running_count{0}; // running, size not known yet
    std::size_t                         m_largest_byte_count      {0}; // largest decoded image so far, the estimate for unknown ones
};

namespace {

[[nodiscard]] auto is_single_level_rgba8(const erhe::graphics::Image_info& info) -> bool
{
    return (info.level_count <= 1) && (info.depth <= 1) && (
        (info.format == erhe::dataformat::Format::format_8_vec4_srgb) ||
        (info.format == erhe::dataformat::Format::format_8_vec4_unorm)
    );
}

// Single-level RGBA8 gets a full (maybe encoded) mip chain; containers drop top levels.
[[nodiscard]] auto get_planned_texture_byte_count(const erhe::graphics::Image_info& info, const erhe::graphics::Image_reduction& reduction) -> std::size_t
{
    if (is_single_level_rgba8(info)) {
        return erhe::graphics::get_reduced_byte_count(info, reduction);
    }
    const int levels = std::max(1, info.level_count - reduction.downscale_levels);
    return erhe::dataformat::get_mip_chain_byte_count(
        info.format,
        static_cast<std::size_t>(std::max(1, info.width  >> reduction.downscale_levels)),
        static_cast<std::size_t>(std::max(1, info.height >> reduction.downscale_levels)),
        static_cast<std::size_t>(levels)
    );
}

// See get_planned_texture_byte_count() for what each kind of image becomes.
void apply_image_reduction(
    const erhe::graphics::Image_reduction& reduction,
    erhe::graphics::Block_compressor*      block_compressor,
    erhe::graphics::Image_info&            info,
    std::vector<std::uint8_t>&             pixels
)
{
    if (is_single_level_rgba8(info)) {
        erhe::graphics::Image_info reduced_info{};
        std::vector<std::uint8_t>  reduced_pixels;
        if (erhe::graphics::reduce_rgba8_image(info, pixels, reduction, reduced_info, reduced_pixels, block_compressor)) {
            info   = reduced_info;
            pixels = std::move(reduced_pixels);
        }
        return;
    }
    const int drop = std::min(reduction.downscale_levels, info.level_count - 1);
    std::size_t dropped_byte_count = 0;
    for (int level = 0; level < drop; ++level) {
        dropped_byte_count += erhe::dataformat::get_image_level_size_bytes(
            info.format,
            static_cast<std::size_t>(std::max(1, info.width  >> level)),
            static_cast<std::size_t>(std::max(1, info.height >> level))
        );
    }
    if ((drop <= 0) || (dropped_byte_count >= pixels.size())) {
        return;
    }
    pixels.erase(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(dropped_byte_count));
    info.width       = std::max(1, info.width  >> drop);
    info.height      = std::max(1, info.height >> drop);
    info.level_count = info.level_count - drop;
    if (!erhe::dataformat::is_block_compressed(info.format)) {
        info.row_stride = info.width * static_cast<int>(erhe::dataformat::get_format_size_bytes(info.format));
    }
}

// Body of one decode task (also run inline when decoding is serial). The
// encoded stream is read now (from the file, for a file-backed source) and
// dropped when the task ends. The header open() tells the decoded size; the
// pixels are allocated only once the decoded plus the encoded size fits the
// budget - otherwise the slot goes back to waiting with that size known, and
// schedule_decodes() restarts it when there is room.
enum class Gltf_image_header : unsigned int
{
    unchecked = 0,
    malformed
};

void run_image_decode(
    const std::shared_ptr<Gltf_image_decode_queue>& queue,
    const std::size_t                               image_index,
    const std::shared_ptr<Gltf_image_source>&       source,
    const bool                                      linear,
    const erhe::graphics::Transcode_format_preference transcode_format_preference,
    const erhe::graphics::Astc_support              astc_support,
    const erhe::graphics::Image_reduction           reduction,
    erhe::graphics::Block_compressor* const         block_compressor,
    const std::filesystem::path&                    cache_directory,
    const std::string&                              name,
    const Gltf_content_hash_load                    content_hashes,
    const Gltf_image_header                         header
)
{
    ERHE_PROFILE_FUNCTION();

    erhe::graphics::Image_loader loader;
    erhe::graphics::Image_info   info{};
    std::vector<std::byte>       encoded_bytes;
    std::size_t                  pixel_byte_count = 0;
    bool                         ok               = false;
    // Whatever fails in here, an allocation included, has to reach the code below that settles the
    // slot: process_next_image() waits for it.
    try {
        const bool read_ok = source->read(encoded_bytes);
        if (!read_ok) {
            log_gltf->error("Image '{}': reading the source stream failed", name);
        }
        // R3.5: the image's content hash, while its stream is in memory.
        if (read_ok && (content_hashes == Gltf_content_hash_load::compute) && !source->get_content_hash().has_value()) {
            source->set_content_hash(erhe::hash::Xxh3_128_hasher::hash(encoded_bytes));
        }
        const std::span<const std::uint8_t> encoded{
            reinterpret_cast<const std::uint8_t*>(encoded_bytes.data()),
            encoded_bytes.size()
        };
        ok = read_ok && (header != Gltf_image_header::malformed) && loader.open(encoded, info, linear, transcode_format_preference, erhe::graphics::Alpha_mode::premultiplied, astc_support);
        pixel_byte_count = ok ? erhe::graphics::get_image_byte_count(info) : 0;
        if (ok && (pixel_byte_count == 0)) {
            log_gltf->error("Image '{}': unsupported layout {}x{}, {} levels, {}", name, info.width, info.height, info.level_count, erhe::dataformat::c_str(info.format));
            ok = false;
        }
    } catch (const std::exception& e) {
        log_gltf->error("Image '{}': opening failed: {}", name, e.what());
        ok = false;
    }
    // The lease covers the decoded pixels plus the encoded stream (dropped
    // after the decode; the lease goes at the upload).
    const std::size_t byte_count = ok ? (pixel_byte_count + encoded_bytes.size()) : 0;
    {
        const std::lock_guard<std::mutex> lock{queue->m_mutex};
        Gltf_image_decode_slot& slot = queue->m_slots[image_index];
        if (slot.reserved_byte_count == 0) {
            --queue->m_unreserved_running_count;
            if (ok) {
                queue->m_largest_byte_count = std::max(queue->m_largest_byte_count, byte_count);
                if (!queue->try_reserve_locked(slot, byte_count)) {
                    slot.state            = Gltf_image_decode_state::waiting;
                    slot.known_byte_count = byte_count;
                    --queue->m_running_count;
                    ok = false; // not a failure: give the turn back
                }
            }
        } else {
            // Admitted with the size an earlier open reported; the same
            // stream opens to the same size.
            ERHE_VERIFY(!ok || (slot.reserved_byte_count == byte_count));
        }
        if (!ok && (slot.state == Gltf_image_decode_state::waiting)) {
            queue->m_condition.notify_all();
            loader.close();
            return;
        }
    }

    // A cache hit replaces both the decode and the encode.
    std::vector<std::uint8_t> pixels;
    try {
        const bool use_cache = ok && !cache_directory.empty() && !erhe::graphics::is_identity(reduction) && is_single_level_rgba8(info);
        Image_reduction_cache_key cache_key{};
        bool from_cache = false;
        if (use_cache) {
            cache_key = make_image_reduction_cache_key(encoded_bytes, reduction, linear);
            erhe::graphics::Image_info cached_info = info;
            if (load_reduced_image(cache_directory, cache_key, cached_info, pixels)) {
                info       = cached_info;
                from_cache = true;
            }
        }
        if (ok && !from_cache) {
            pixels.resize(pixel_byte_count);
            ok = loader.load(std::span<std::uint8_t>{pixels.data(), pixels.size()});
        }
        loader.close();
        encoded_bytes = std::vector<std::byte>{};
        if (ok && !from_cache && !erhe::graphics::is_identity(reduction)) {
            apply_image_reduction(reduction, block_compressor, info, pixels);
            if (use_cache) {
                store_reduced_image(cache_directory, cache_key, info, pixels);
            }
        }
    } catch (const std::exception& e) {
        log_gltf->error("Image '{}': {} bytes of pixels: {}", name, pixel_byte_count, e.what());
        ok = false;
    }
    if (!ok) {
        log_gltf->error("Image '{}': decode failed", name);
        pixels = std::vector<std::uint8_t>{};
    }

    {
        const std::lock_guard<std::mutex> lock{queue->m_mutex};
        Gltf_image_decode_slot& slot = queue->m_slots[image_index];
        if (!ok) {
            queue->release_locked(slot);
        }
        slot.ok     = ok;
        slot.info   = info;
        slot.pixels = std::move(pixels);
        slot.state  = Gltf_image_decode_state::finished;
        --queue->m_running_count;
    }
    queue->m_condition.notify_all();
}

} // anonymous namespace

namespace {

// Mipmap generation blits level to level, which cannot write
// block-compressed levels; a compressed image samples only the levels its
// container provides (explicit level_count wins over use_mipmaps in
// Texture_impl).
[[nodiscard]] auto needs_generated_mipmaps(
    const Gltf_decoded_image&      decoded,
    const erhe::graphics::Texture& texture
) -> bool
{
    return (texture.get_level_count() != decoded.info.level_count) &&
        !erhe::dataformat::is_block_compressed(decoded.info.format);
}

// Create the Texture for one decoded image. No pixels are moved here: this
// is the cheap half that plan 2.7 requires to have happened for EVERY image
// before publish, whatever the upload budget did.
[[nodiscard]] auto create_image_texture(
    const Gltf_decoded_image& decoded,
    erhe::graphics::Device&   graphics_device
) -> std::shared_ptr<erhe::graphics::Texture>
{
    ERHE_PROFILE_FUNCTION();

    if (!decoded.ok) {
        return {};
    }
    const erhe::graphics::Image_info& image_info = decoded.info;
    const std::string extent_error = erhe::graphics::get_texture_extent_error(image_info, graphics_device.get_info().max_texture_size);
    if (!extent_error.empty()) {
        log_gltf->error("Image '{}' has no texture: {}", decoded.name, extent_error);
        return {};
    }
    erhe::graphics::Texture_create_info texture_create_info{
        .device      = graphics_device,
        .usage_mask  =
            erhe::graphics::Image_usage_flag_bit_mask::sampled |
            erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
        .pixelformat = image_info.format,
        .use_mipmaps = true, //(image_info.level_count > 1),
        .width       = image_info.width,
        .height      = image_info.height,
        .depth       = image_info.depth,
        .level_count = image_info.level_count,
        .row_stride  = image_info.row_stride,
        .debug_label = erhe::utility::Debug_label{decoded.name},
        .memory_class = erhe::graphics::Texture_memory_class::content
    };
    const int  mipmap_count    = texture_create_info.get_texture_level_count();
    const bool generate_mipmap =
        decoded.texture_properties.generate_mipmaps &&
        (mipmap_count != image_info.level_count) &&
        !erhe::dataformat::is_block_compressed(image_info.format);
    if (generate_mipmap) {
        texture_create_info.usage_mask |= erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        texture_create_info.level_count = mipmap_count;
    }

    ERHE_VERIFY(decoded.pixels.size() >= 1);

    auto texture = std::make_shared<erhe::graphics::Texture>(graphics_device, texture_create_info);
    texture->set_source_path(decoded.source_path);
    texture->set_two_component_normal(image_info.two_component_normal);
    // A derived normal map takes its component count from the image itself.
    erhe::graphics::Texture_properties properties = decoded.texture_properties;
    if (!decoded.texture_properties_stored && (properties.normal_encoding != erhe::graphics::Texture_normal_encoding::none)) {
        properties.normal_encoding = image_info.two_component_normal
            ? erhe::graphics::Texture_normal_encoding::two_component
            : erhe::graphics::Texture_normal_encoding::three_component;
    }
    texture->set_texture_properties(properties);

    log_gltf->info(
        "Loaded image '{}': width = {}, height = {}",
        decoded.name, image_info.width, image_info.height
    );
    return texture;
}

// Publish one image's result: the Texture (possibly null for a failed
// decode) goes into Gltf_data::images, the image is marked resident so it is
// never processed again, and the decoded pixels - which dominate loading
// memory - are released.
void finish_resident_image(
    Gltf_data&                                      data,
    const std::size_t                               image_index,
    Gltf_decoded_image&                             decoded,
    const std::shared_ptr<erhe::graphics::Texture>& texture
)
{
    if (texture && !decoded.uid.empty()) {
        texture->set_gltf_uid(std::string_view{decoded.uid});
    }
    if (texture) {
        apply_item_user_flags(*texture, decoded.user_flags);
    }
    if (image_index < data.images.size()) {
        data.images[image_index] = texture;
    }
    if (!decoded.ok) {
        // A stream that does not decode is not exported either.
        decoded.source.reset();
        if (image_index < data.image_sources.size()) {
            data.image_sources[image_index].reset();
        }
    }
    decoded.resident = true;
    decoded.pixels   = std::vector<std::uint8_t>{};
}

[[nodiscard]] auto find_next_undecoded_image(const std::vector<Gltf_decoded_image>& decoded_images) -> std::size_t
{
    for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
        const Gltf_decoded_image& decoded = decoded_images[i];
        if (decoded.requested && !decoded.decoded) {
            return i;
        }
    }
    return decoded_images.size();
}

[[nodiscard]] auto get_material_texture_slot(
    const erhe::primitive::Material_texture_samplers& samplers,
    const Gltf_material_texture_slot                  slot
) -> const erhe::primitive::Material_texture_sampler&
{
    switch (slot) {
        case Gltf_material_texture_slot::metallic_roughness: return samplers.metallic_roughness;
        case Gltf_material_texture_slot::normal:             return samplers.normal;
        case Gltf_material_texture_slot::occlusion:          return samplers.occlusion;
        case Gltf_material_texture_slot::emissive:           return samplers.emissive;
        case Gltf_material_texture_slot::detail_blend:       return samplers.detail_blend;
        case Gltf_material_texture_slot::base_color:
        default:                                            return samplers.base_color;
    }
}

} // anonymous namespace

auto query_gltf_device_options(erhe::graphics::Device& graphics_device) -> Gltf_device_options
{
    Gltf_device_options options{};
    if (graphics_device.get_format_properties(erhe::dataformat::Format::format_bc7_srgb).supported) {
        options.transcode_format_preference = erhe::graphics::Transcode_format_preference::bc7;
    } else if (graphics_device.get_format_properties(erhe::dataformat::Format::format_astc_4x4_srgb).supported) {
        options.transcode_format_preference = erhe::graphics::Transcode_format_preference::astc_4x4;
    }
    // Raw ASTC KTX2 images (ERHE_texture_ktx2) carry either color space.
    if (
        graphics_device.get_format_properties(erhe::dataformat::Format::format_astc_4x4_srgb).supported &&
        graphics_device.get_format_properties(erhe::dataformat::Format::format_astc_4x4_unorm).supported
    ) {
        options.astc_support = erhe::graphics::Astc_support::native;
    }
    const auto supports_both = [&graphics_device](const erhe::dataformat::Format srgb, const erhe::dataformat::Format unorm) -> bool {
        return graphics_device.get_format_properties(srgb).supported && graphics_device.get_format_properties(unorm).supported;
    };
    if (supports_both(erhe::dataformat::Format::format_bc7_srgb, erhe::dataformat::Format::format_bc7_unorm)) {
        options.block_encode_format = erhe::graphics::Block_encode_format::bc7;
    } else if (supports_both(erhe::dataformat::Format::format_astc_4x4_srgb, erhe::dataformat::Format::format_astc_4x4_unorm)) {
        options.block_encode_format = erhe::graphics::Block_encode_format::astc_4x4;
    }
    options.max_sampler_anisotropy = graphics_device.get_info().max_texture_max_anisotropy;
    return options;
}

auto Gltf_image_residency::get_decode_queue() -> const std::shared_ptr<Gltf_image_decode_queue>&
{
    if (!m_decode_queue) {
        m_decode_queue = std::make_shared<Gltf_image_decode_queue>(decoded_images.size(), m_memory_budget);
    }
    return m_decode_queue;
}

void Gltf_image_residency::set_memory_budget(std::shared_ptr<erhe::utility::Memory_budget> budget)
{
    // The queue takes the budget when it is made, at the first decode.
    ERHE_VERIFY(!m_decode_queue);
    m_memory_budget = std::move(budget);
}

auto Gltf_image_residency::get_pending_image_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const Gltf_decoded_image& decoded : decoded_images) {
        if (decoded.requested && !decoded.resident) {
            ++count;
        }
    }
    return count;
}

auto Gltf_image_residency::get_pending_byte_count() const -> std::size_t
{
    if (!m_decode_queue) {
        return 0;
    }
    const std::lock_guard<std::mutex> lock{m_decode_queue->m_mutex};
    return m_decode_queue->m_bytes_in_flight;
}

auto Gltf_image_residency::get_pending_byte_high_water() const -> std::size_t
{
    if (!m_decode_queue) {
        return 0;
    }
    const std::lock_guard<std::mutex> lock{m_decode_queue->m_mutex};
    return m_decode_queue->m_high_water_bytes;
}

auto Gltf_image_residency::is_decode_idle() const -> bool
{
    if (!m_decode_queue) {
        return true;
    }
    const std::lock_guard<std::mutex> lock{m_decode_queue->m_mutex};
    return m_decode_queue->m_running_count == 0;
}

void Gltf_image_residency::plan_textures()
{
    if (m_texture_plan.planned) {
        return;
    }
    m_texture_plan.planned           = true;
    m_texture_plan.budget_byte_count = texture_byte_budget;
    if (texture_byte_budget == 0) {
        return;
    }
    ERHE_PROFILE_FUNCTION();

    // Headers sit at the start of the stream; the whole stream is the fallback.
    constexpr std::size_t header_prefix_byte_count = 64 * 1024;
    std::vector<std::optional<erhe::graphics::Image_info>> infos(decoded_images.size());
    std::vector<std::byte> bytes;
    for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
        Gltf_decoded_image& decoded = decoded_images[i];
        if (!decoded.requested || !decoded.source) {
            continue;
        }
        erhe::graphics::Image_loader loader;
        erhe::graphics::Image_info   info{};
        erhe::graphics::Image_prefix_result result = erhe::graphics::Image_prefix_result::needs_more;
        if (decoded.source->read_prefix(header_prefix_byte_count, bytes)) {
            const std::span<const std::uint8_t> span{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
            result = loader.probe_prefix(span, info, decoded.linear, transcode_format_preference, astc_support);
        }
        if ((result == erhe::graphics::Image_prefix_result::needs_more) && decoded.source->read_prefix(decoded.source->get_byte_count(), bytes)) {
            const std::span<const std::uint8_t> span{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
            result = loader.open(span, info, decoded.linear, transcode_format_preference, erhe::graphics::Alpha_mode::premultiplied, astc_support)
                ? erhe::graphics::Image_prefix_result::complete
                : erhe::graphics::Image_prefix_result::malformed;
            loader.close();
        }
        if (result == erhe::graphics::Image_prefix_result::complete) {
            infos[i] = info;
        }
        decoded.header_malformed = (result == erhe::graphics::Image_prefix_result::malformed);
    }
    bytes = std::vector<std::byte>{};

    std::size_t total = 0;
    for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
        if (infos[i].has_value()) {
            ++m_texture_plan.image_count;
            total += get_planned_texture_byte_count(infos[i].value(), erhe::graphics::Image_reduction{});
        }
    }
    m_texture_plan.estimated_byte_count = total;

    if (total > texture_byte_budget) {
        // Encode: 4x for RGBA8, before any detail is given up.
        if (block_encode_format != erhe::graphics::Block_encode_format::none) {
            for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
                if (infos[i].has_value() && is_single_level_rgba8(infos[i].value())) {
                    const std::size_t before = get_planned_texture_byte_count(infos[i].value(), decoded_images[i].reduction);
                    decoded_images[i].reduction.encode_format = block_encode_format;
                    total = total - before + get_planned_texture_byte_count(infos[i].value(), decoded_images[i].reduction);
                }
            }
        }
        // Downscale: halve the largest texture until the sum fits.
        constexpr int floor_extent = 256;
        while (total > texture_byte_budget) {
            std::size_t largest_index = decoded_images.size();
            std::size_t largest_bytes = 0;
            for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
                if (!infos[i].has_value()) {
                    continue;
                }
                const erhe::graphics::Image_info&      info      = infos[i].value();
                const erhe::graphics::Image_reduction& reduction = decoded_images[i].reduction;
                const int next_downscale = reduction.downscale_levels + 1;
                const bool can_halve =
                    ((std::min(info.width, info.height) >> next_downscale) >= floor_extent) &&
                    (is_single_level_rgba8(info) || (info.level_count > next_downscale));
                if (!can_halve) {
                    continue;
                }
                const std::size_t bytes_now = get_planned_texture_byte_count(info, reduction);
                if (bytes_now > largest_bytes) {
                    largest_bytes = bytes_now;
                    largest_index = i;
                }
            }
            if (largest_index == decoded_images.size()) {
                break;
            }
            erhe::graphics::Image_reduction& reduction = decoded_images[largest_index].reduction;
            ++reduction.downscale_levels;
            total = total - largest_bytes + get_planned_texture_byte_count(infos[largest_index].value(), reduction);
        }
    }

    for (const Gltf_decoded_image& decoded : decoded_images) {
        if (decoded.reduction.encode_format != erhe::graphics::Block_encode_format::none) {
            ++m_texture_plan.encoded_count;
        }
        if (decoded.reduction.downscale_levels > 0) {
            ++m_texture_plan.downscaled_count;
        }
    }
    m_texture_plan.planned_byte_count = total;
    m_texture_plan.reduced            = (m_texture_plan.encoded_count + m_texture_plan.downscaled_count) > 0;
    m_texture_plan.fits               = (total <= texture_byte_budget);
    if (m_texture_plan.reduced || !m_texture_plan.fits) {
        const auto log_level = m_texture_plan.fits ? spdlog::level::info : spdlog::level::warn;
        log_gltf->log(
            log_level,
            "Texture plan: {} images take {:.1f} MiB as loaded, budget {:.1f} MiB -> {} encoded, {} downscaled, {:.1f} MiB{}",
            m_texture_plan.image_count,
            static_cast<double>(m_texture_plan.estimated_byte_count) / (1024.0 * 1024.0),
            static_cast<double>(texture_byte_budget) / (1024.0 * 1024.0),
            m_texture_plan.encoded_count,
            m_texture_plan.downscaled_count,
            static_cast<double>(total) / (1024.0 * 1024.0),
            m_texture_plan.fits ? "" : " (does not fit at the 256 texel floor)"
        );
    }
}

void Gltf_image_residency::schedule_decodes(const std::size_t max_decoded_bytes_in_flight)
{
    plan_textures();
    if (!parallel_decode || (decode_executor == nullptr)) {
        return;
    }
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<Gltf_image_decode_queue> queue = get_decode_queue();
    const std::size_t max_running = std::max<std::size_t>(1, decode_executor->num_workers());
    const std::lock_guard<std::mutex> lock{queue->m_mutex};
    if (queue->m_own_budget) {
        queue->m_budget->set_capacity(max_decoded_bytes_in_flight);
    }
    for (std::size_t i = 0, end = decoded_images.size(); (i < end) && (queue->m_running_count < max_running); ++i) {
        const Gltf_decoded_image& decoded = decoded_images[i];
        Gltf_image_decode_slot&   slot    = queue->m_slots[i];
        if (!decoded.requested || decoded.decoded || (slot.state != Gltf_image_decode_state::waiting)) {
            continue;
        }
        if (slot.known_byte_count > 0) {
            // Size known from an open that gave its turn back: reserve now.
            if (!queue->try_reserve_locked(slot, slot.known_byte_count)) {
                break; // image order: later images wait behind this one
            }
        } else {
            // Size unknown until the task opens the header: admit while the
            // running unknowns, each estimated at the largest image so far,
            // fit the budget.
            const std::size_t estimate = queue->m_largest_byte_count * (queue->m_unreserved_running_count + 1);
            if (!queue->m_budget->would_fit(estimate)) {
                if ((queue->m_running_count > 0) || (queue->m_bytes_in_flight > 0)) {
                    break;
                }
            }
            ++queue->m_unreserved_running_count;
        }
        slot.state = Gltf_image_decode_state::decoding;
        ++queue->m_running_count;
        erhe::task::spawn(
            *decode_executor,
            [queue, i, source = decoded.source, linear = decoded.linear, preference = transcode_format_preference, astc = astc_support, reduction = decoded.reduction, compressor = block_compressor, cache = reduction_cache_directory, name = decoded.name, hashes = content_hashes, header = decoded.header_malformed ? Gltf_image_header::malformed : Gltf_image_header::unchecked]() {
                run_image_decode(queue, i, source, linear, preference, astc, reduction, compressor, cache, name, hashes, header);
            }
        );
    }
}

void Gltf_image_residency::collect_decoded()
{
    if (!m_decode_queue) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_decode_queue->m_mutex};
    for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
        Gltf_image_decode_slot& slot = m_decode_queue->m_slots[i];
        if (slot.state != Gltf_image_decode_state::finished) {
            continue;
        }
        Gltf_decoded_image& decoded = decoded_images[i];
        decoded.info    = slot.info;
        decoded.pixels  = std::move(slot.pixels);
        decoded.ok      = slot.ok;
        decoded.decoded = true;
        slot.state      = Gltf_image_decode_state::collected;
        if (!decoded.ok) {
            ++m_decode_path_counts.failed;
        } else {
            switch (decoded.info.decode_path) {
                case erhe::graphics::Image_decode_path::basis_transcoded:   ++m_decode_path_counts.basis_transcoded;   break;
                case erhe::graphics::Image_decode_path::raw_blocks:         ++m_decode_path_counts.raw_blocks;         break;
                case erhe::graphics::Image_decode_path::raw_blocks_decoded: ++m_decode_path_counts.raw_blocks_decoded; break;
                case erhe::graphics::Image_decode_path::decoded:
                default:                                                    ++m_decode_path_counts.decoded;            break;
            }
        }
    }
}

void Gltf_image_residency::decode_inline(const std::size_t image_index)
{
    const std::shared_ptr<Gltf_image_decode_queue> queue = get_decode_queue();
    {
        const std::lock_guard<std::mutex> lock{queue->m_mutex};
        Gltf_image_decode_slot& slot = queue->m_slots[image_index];
        ERHE_VERIFY(slot.state == Gltf_image_decode_state::waiting);
        slot.state = Gltf_image_decode_state::decoding;
        ++queue->m_running_count;
        ++queue->m_unreserved_running_count;
    }
    const Gltf_decoded_image& decoded = decoded_images[image_index];
    // Inline decodes run one at a time with nothing else in flight, so the
    // reservation always fits and the task never gives its turn back.
    run_image_decode(queue, image_index, decoded.source, decoded.linear, transcode_format_preference, astc_support, decoded.reduction, block_compressor, reduction_cache_directory, decoded.name, content_hashes, decoded.header_malformed ? Gltf_image_header::malformed : Gltf_image_header::unchecked);
    collect_decoded();
}

void Gltf_image_residency::release_decoded(const std::size_t image_index)
{
    if (!m_decode_queue) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_decode_queue->m_mutex};
    m_decode_queue->release_locked(m_decode_queue->m_slots[image_index]);
}

auto Gltf_image_residency::find_next_decoded_image() const -> std::size_t
{
    for (std::size_t i = 0, end = decoded_images.size(); i < end; ++i) {
        const Gltf_decoded_image& decoded = decoded_images[i];
        if (decoded.requested && decoded.decoded && !decoded.resident) {
            return i;
        }
    }
    return decoded_images.size();
}

auto Gltf_image_residency::process_next_image(
    Gltf_data&                    data,
    erhe::graphics::Device&       graphics_device,
    Image_transfer&               image_transfer,
    const std::size_t             max_decoded_bytes_in_flight
) -> bool
{
    plan_textures();
    // Blocking: wait for the decode workers (or decode inline) until an
    // image is decoded.
    std::size_t i = decoded_images.size();
    for (;;) {
        collect_decoded();
        i = find_next_decoded_image();
        if (i != decoded_images.size()) {
            break;
        }
        const std::size_t undecoded = find_next_undecoded_image(decoded_images);
        if (undecoded == decoded_images.size()) {
            return false; // nothing pending
        }
        if (!parallel_decode || (decode_executor == nullptr)) {
            decode_inline(undecoded);
            continue;
        }
        schedule_decodes(max_decoded_bytes_in_flight);
        // No decoded image is waiting, so every in-flight byte belongs to a
        // running task; when none runs, schedule_decodes() above started one.
        std::unique_lock<std::mutex> lock{m_decode_queue->m_mutex};
        m_decode_queue->m_condition.wait(
            lock,
            [this]() {
                if (m_decode_queue->m_running_count == 0) {
                    return true;
                }
                for (const Gltf_image_decode_slot& slot : m_decode_queue->m_slots) {
                    if (slot.state == Gltf_image_decode_state::finished) {
                        return true;
                    }
                }
                return false;
            }
        );
    }
    // Keep the workers busy while this image uploads.
    schedule_decodes(max_decoded_bytes_in_flight);

    Gltf_decoded_image& decoded = decoded_images[i];
    std::shared_ptr<erhe::graphics::Texture> texture = decoded.ok ? create_image_texture(decoded, graphics_device) : std::shared_ptr<erhe::graphics::Texture>{};
    if (texture) {
        image_transfer.upload(
            decoded.info,
            std::span<const std::uint8_t>{decoded.pixels.data(), decoded.pixels.size()},
            *texture.get(),
            needs_generated_mipmaps(decoded, *texture.get())
        );
    } else if (!decoded.ok) {
        log_gltf->warn("Image '{}' load failed", decoded.name);
    }
    finish_resident_image(data, i, decoded, texture);
    release_decoded(i);
    return true;
}

auto Gltf_image_residency::process_next_image_into_frame(
    Gltf_data&                      data,
    erhe::graphics::Device&         graphics_device,
    Image_transfer&                 image_transfer,
    erhe::graphics::Command_buffer& command_buffer,
    std::size_t&                    remaining_budget_bytes
) -> bool
{
    plan_textures();
    collect_decoded();
    std::size_t i = decoded_images.size();
    if (
        (m_retry_image_index < decoded_images.size()) &&
        decoded_images[m_retry_image_index].decoded &&
        !decoded_images[m_retry_image_index].resident
    ) {
        i = m_retry_image_index;
    } else {
        i = find_next_decoded_image();
    }
    if (i == decoded_images.size()) {
        if (parallel_decode && (decode_executor != nullptr)) {
            return false; // decodes still running (or nothing pending)
        }
        const std::size_t undecoded = find_next_undecoded_image(decoded_images);
        if (undecoded == decoded_images.size()) {
            return false;
        }
        decode_inline(undecoded);
        i = undecoded;
    }
    Gltf_decoded_image& decoded = decoded_images[i];

    // A failed decode has no pixels to upload but still must not be retried
    // forever, and it costs no budget.
    if (!decoded.ok) {
        log_gltf->warn("Image '{}' load failed", decoded.name);
        finish_resident_image(data, i, decoded, {});
        release_decoded(i);
        return true;
    }
    if (remaining_budget_bytes == 0) {
        return false;
    }

    // The Texture object is created before the copy is recorded, and it is
    // published into Gltf_data::images either way: plan 2.7 requires a real
    // Texture for every image by publish - only the pixels may lag.
    std::shared_ptr<erhe::graphics::Texture> texture = create_image_texture(decoded, graphics_device);
    if (!texture) {
        finish_resident_image(data, i, decoded, {});
        release_decoded(i);
        return true;
    }
    const Image_upload_result result = image_transfer.upload_into_frame(
        command_buffer,
        decoded.info,
        std::span<const std::uint8_t>{decoded.pixels.data(), decoded.pixels.size()},
        *texture.get(),
        needs_generated_mipmaps(decoded, *texture.get()),
        remaining_budget_bytes
    );
    if (result == Image_upload_result::budget_exhausted) {
        // Nothing was recorded; drop the texture and retry the whole image
        // next frame. Dropping is safe precisely because no command
        // referencing it was recorded.
        m_retry_image_index = i;
        return false;
    }
    m_retry_image_index = ~std::size_t{0};
    finish_resident_image(data, i, decoded, texture);
    release_decoded(i);
    return true;
}

void Gltf_image_residency::bind_material_textures(Gltf_data& data) const
{
    const erhe::property::Sealed_write_scope load_scope; // finishes the materials that the file locks
    for (const Gltf_material_texture_binding& binding : material_texture_bindings) {
        if (binding.material_index >= data.materials.size()) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Material>& material = data.materials[binding.material_index];
        if (!material) {
            continue;
        }
        const erhe::primitive::Material_texture_sampler& slot = get_material_texture_slot(material->get_data().texture_samplers, binding.slot);
        if (binding.image_index < data.images.size()) {
            material->set_slot_texture(slot, data.images[binding.image_index]);
        }
        if (binding.sampler_index < sampler_create_infos.size()) {
            material->set_slot_sampler(slot, erhe::primitive::sampler_state_from(sampler_create_infos[binding.sampler_index]));
        }
    }
}

void Gltf_image_residency::drain(
    Gltf_data&              data,
    erhe::graphics::Device& graphics_device,
    Image_transfer&         image_transfer,
    const std::size_t       max_decoded_bytes_in_flight
)
{
    ERHE_PROFILE_FUNCTION();
    schedule_decodes(max_decoded_bytes_in_flight);
    while (process_next_image(data, graphics_device, image_transfer, max_decoded_bytes_in_flight)) {
        // keep going
    }
    // Submit the recorded copies and wait. This used to live at the end of
    // parse_gltf; it belongs here now, because the parse records no uploads
    // at all. The reason is unchanged: the Image_transfer's transfer command
    // buffer comes from the device's per-frame pool, so a long-lived
    // Image_transfer (the example app holds one as a member) must not carry
    // a recording cb across frames.
    image_transfer.flush();
    bind_material_textures(data);
}

auto rebind_sources_to_written_file(const std::filesystem::path& path, const Gltf_export_written_layout& layout) -> Gltf_rebind_result
{
    ERHE_PROFILE_FUNCTION();

    Gltf_rebind_result result{};
    if (layout.retained_primitives.empty() && layout.source_images.empty()) {
        return result;
    }
    // The written file's JSON only (the BIN chunk is skipped), its buffer
    // origins and view places: the places parse_gltf would record.
    Gltf_file_stream   data{path};
    Skip_glb_bin_state skip_glb_bin_state{.glb_bin_length = data.get_glb_bin_length()};
    if (!data.is_open()) {
        log_gltf->error("rebind after save: cannot open '{}'", path.string());
        result.failed_count = layout.retained_primitives.size();
        return result;
    }
    // The extensions parse_gltf accepts: a required one fastgltf does not
    // know fails the parse.
    constexpr auto extensions =
        fastgltf::Extensions::EXT_mesh_gpu_instancing             |
        fastgltf::Extensions::KHR_mesh_quantization               |
        fastgltf::Extensions::EXT_meshopt_compression             |
        fastgltf::Extensions::KHR_lights_punctual                 |
        fastgltf::Extensions::EXT_texture_webp                    |
        fastgltf::Extensions::KHR_texture_transform               |
        fastgltf::Extensions::KHR_texture_basisu                  |
        fastgltf::Extensions::MSFT_texture_dds                    |
        fastgltf::Extensions::KHR_materials_pbrSpecularGlossiness |
        fastgltf::Extensions::KHR_materials_specular              |
        fastgltf::Extensions::KHR_materials_ior                   |
        fastgltf::Extensions::KHR_materials_iridescence           |
        fastgltf::Extensions::KHR_materials_volume                |
        fastgltf::Extensions::KHR_materials_transmission          |
        fastgltf::Extensions::KHR_materials_diffuse_transmission  |
        fastgltf::Extensions::KHR_materials_clearcoat             |
        fastgltf::Extensions::KHR_materials_emissive_strength     |
        fastgltf::Extensions::KHR_materials_sheen                 |
        fastgltf::Extensions::KHR_materials_variants              |
        fastgltf::Extensions::KHR_implicit_shapes                 |
        fastgltf::Extensions::KHR_physics_rigid_bodies            |
        fastgltf::Extensions::KHR_materials_unlit;
    fastgltf::Parser parser{extensions};
    parser.setUserPointer(&skip_glb_bin_state);
    if (skip_glb_bin_state.glb_bin_length.has_value()) {
        parser.setBufferAllocationCallback(
            [](const std::uint64_t buffer_size, void* user_pointer) -> fastgltf::BufferInfo {
                return skip_glb_bin_map_callback(*static_cast<Skip_glb_bin_state*>(user_pointer), buffer_size);
            }
        );
    }
    fastgltf::Expected<fastgltf::Asset> asset = parser.loadGltf(data, gltf_base_directory(path), fastgltf::Options::None);
    if (asset.error() != fastgltf::Error::None) {
        log_gltf->error("rebind after save: '{}' does not parse: {}", path.string(), fastgltf::getErrorMessage(asset.error()));
        result.failed_count = layout.retained_primitives.size();
        return result;
    }
    const std::shared_ptr<const Gltf_buffer_origins> resolved = resolve_gltf_buffer_origins(path, asset.get().buffers.size(), Gltf_buffer_resolver{});
    if (!resolved) {
        log_gltf->error("rebind after save: cannot resolve the buffers of '{}'", path.string());
        result.failed_count = layout.retained_primitives.size();
        return result;
    }
    std::shared_ptr<Gltf_buffer_origins> origins = std::make_shared<Gltf_buffer_origins>(*resolved);
    for (const fastgltf::BufferView& view : asset.get().bufferViews) {
        origins->view_places.push_back(Gltf_view_place{.buffer_index = view.bufferIndex, .byte_offset = view.byteOffset});
    }
    origins->make_source_files();
    origins->source_files->close(); // reads open the file per read: no handle stays open
    // A text .gltf's buffer file was replaced with it.
    const auto references_written_file = [&path, &origins](const erhe::primitive::Triangle_soup_source& source) -> bool {
        if (source.references_file(path)) {
            return true;
        }
        for (const Gltf_byte_source& byte_source : origins->sources) {
            if (!byte_source.is_named_buffer() && source.references_file(byte_source.path)) {
                return true;
            }
        }
        return false;
    };

    for (const Gltf_export_written_primitive& written : layout.retained_primitives) {
        const std::shared_ptr<erhe::primitive::Primitive>& primitive = written.primitive;
        if (!primitive || !primitive->render_shape) {
            continue;
        }
        const bool authoring = (written.soup == Gltf_written_soup::authoring);
        const std::shared_ptr<const erhe::primitive::Triangle_soup_source> old_source = authoring
            ? primitive->render_shape->get_authoring_soup_source()
            : primitive->render_shape->get_triangle_soup_source();
        if (!old_source || !references_written_file(*old_source)) {
            continue; // its file was not replaced
        }
        if ((written.mesh_index >= asset.get().meshes.size()) || (written.primitive_index >= asset.get().meshes[written.mesh_index].primitives.size())) {
            ++result.failed_count;
            continue;
        }
        const Gltf_triangle_soup_source* const old_gltf_source = dynamic_cast<const Gltf_triangle_soup_source*>(old_source.get());
        const Soup_tangents tangents = (old_gltf_source != nullptr) ? old_gltf_source->tangents : Soup_tangents::as_stored;
        std::shared_ptr<Gltf_triangle_soup_source> source = make_gltf_triangle_soup_source(
            asset.get(),
            asset.get().meshes[written.mesh_index].primitives[written.primitive_index],
            tangents,
            origins,
            fmt::format("'{}' mesh {} primitive {}", path.filename().string(), written.mesh_index, written.primitive_index)
        );
        if (!source) {
            ++result.failed_count;
            continue;
        }
        if (authoring) {
            primitive->render_shape->rebind_authoring_soup_source(source);
        } else {
            primitive->rebind_triangle_soup_source(source);
        }
        ++result.primitive_count;
    }

    for (const Gltf_export_written_image& written : layout.source_images) {
        if (written.image_index >= asset.get().images.size()) {
            continue;
        }
        const fastgltf::Image& image = asset.get().images[written.image_index];
        const fastgltf::sources::BufferView* buffer_view = std::get_if<fastgltf::sources::BufferView>(&image.data);
        if ((buffer_view == nullptr) || (buffer_view->bufferViewIndex >= origins->view_places.size())) {
            continue;
        }
        const Gltf_view_place& place = origins->view_places[buffer_view->bufferViewIndex];
        if ((place.buffer_index >= origins->buffers.size()) || !origins->buffers[place.buffer_index].has_value()) {
            continue;
        }
        const Gltf_buffer_origin& origin = origins->buffers[place.buffer_index].value();
        const Gltf_byte_source&   file   = origins->sources[origin.source_index];
        std::shared_ptr<Gltf_image_source> source = std::make_shared<Gltf_image_source>();
        source->file_path       = file.path;
        source->file_offset     = origin.source_offset + place.byte_offset;
        source->byte_length     = asset.get().bufferViews[buffer_view->bufferViewIndex].byteLength;
        source->file_size       = file.size;
        source->file_write_time = file.write_time;
        source->mime_type       = sniff_image_mime_type(read_file_head(*source));
        result.image_sources.emplace_back(written.texture, std::move(source));
    }
    log_gltf->info(
        "rebind after save of '{}': {} primitives and {} images point at the written file, {} primitives failed",
        path.string(), result.primitive_count, result.image_sources.size(), result.failed_count
    );
    return result;
}

void close_source_files(Gltf_data& data)
{
    if (data.source_files) {
        data.source_files->close();
    }
}

void finish_prepared_mesh_statistics(Gltf_data& data, const std::filesystem::path& path)
{
    if (!data.prepared_statistics) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock{data.prepared_statistics->mutex};
        data.prepared_mesh_statistics = data.prepared_statistics->statistics;
    }
    const Gltf_prepared_mesh_statistics& statistics = data.prepared_mesh_statistics;
    if ((statistics.ignored_count == 0) && ((statistics.used_count + statistics.rejected_count) > 0)) {
        std::string reasons;
        for (const auto& [reason, count] : statistics.rejection_reasons) {
            reasons += fmt::format("{}{}: {}", reasons.empty() ? "" : ", ", reason, count);
        }
        log_gltf->info(
            "prepared mesh data: {} used, {} rejected ({}); topology {}, BVH {}, LOD chains {} in {}",
            statistics.used_count, statistics.rejected_count, reasons,
            statistics.topology_used_count, statistics.bvh_used_count, statistics.lod_used_count,
            path.string()
        );
    }
}

namespace {

// How many bytes of each glTF buffer are there to read; nullopt for a buffer that is in no file.
[[nodiscard]] auto get_buffer_sizes(
    const fastgltf::Asset&           asset,
    const Gltf_buffer_origins* const origins,
    const Gltf_parse_arguments&      arguments
) -> std::vector<std::optional<std::uint64_t>>
{
    std::vector<std::optional<std::uint64_t>> sizes(asset.buffers.size());
    for (std::size_t i = 0, end = asset.buffers.size(); i < end; ++i) {
        const fastgltf::Buffer& buffer = asset.buffers[i];
        if (is_buffer_resident(buffer)) {
            sizes[i] = get_resident_buffer_bytes(buffer).size();
            continue;
        }
        if ((origins == nullptr) || (i >= origins->buffers.size()) || !origins->buffers[i].has_value()) {
            continue;
        }
        const Gltf_buffer_origin& origin = origins->buffers[i].value();
        const Gltf_byte_source&   source = origins->sources[origin.source_index];
        if (!source.is_named_buffer()) {
            sizes[i] = (source.size > origin.source_offset) ? (source.size - origin.source_offset) : 0;
        } else if (source.reader == arguments.glb_reader) {
            sizes[i] = (arguments.glb_size > origin.source_offset) ? (arguments.glb_size - origin.source_offset) : 0;
        } else {
            sizes[i] = buffer.byteLength; // a named buffer does not tell its size: read_at() refuses a range it does not have
        }
    }
    return sizes;
}

void log_check_warnings(const Gltf_check_result& check_result, const std::filesystem::path& path)
{
    constexpr std::size_t max_logged_count = 50;
    const std::string     file_name        = erhe::file::to_string(path.filename());
    const std::size_t     count            = check_result.warnings.size();
    for (std::size_t i = 0, end = std::min(count, max_logged_count); i < end; ++i) {
        log_gltf->warn("glTF '{}': {}", file_name, check_result.warnings[i]);
    }
    if (count > max_logged_count) {
        log_gltf->warn("glTF '{}': {} more elements are left out", file_name, count - max_logged_count);
    }
}

auto parse_gltf_file(const Gltf_parse_arguments& arguments) -> Gltf_data;

} // anonymous namespace

auto parse_gltf(const Gltf_parse_arguments& arguments) -> Gltf_data
{
    // An exception of the parse or of one of its tasks ends it as a failed parse.
    Gltf_data                        data;
    const std::optional<std::string> error = erhe::task::run_caught([&data, &arguments]() { data = parse_gltf_file(arguments); });
    if (error.has_value()) {
        Gltf_data failed;
        failed.errors.push_back(fmt::format("'{}' cannot be read: {}", arguments.path.string(), error.value()));
        log_gltf->error("glTF load error: {}", failed.errors.back());
        return failed;
    }
    return data;
}

namespace {

auto parse_gltf_file(const Gltf_parse_arguments& arguments) -> Gltf_data
{
    ERHE_PROFILE_FUNCTION();

    log_gltf->info(
        "glTF loading {}{}",
        arguments.path.string(),
        arguments.glb_reader ? " (through a reader)" : arguments.glb_data.empty() ? "" : " (from memory)"
    );

    erhe::time::Timer timer{"parse_gltf"};
    timer.begin();

    // A file is streamed, not read whole: fastgltf copies the GLB BIN chunk
    // into a buffer of its own, so reading the file into memory first would
    // hold the binary payload twice at the parse peak.
    // Gltf_file_stream does not even read the BIN chunk once: the parse
    // reads the byte ranges it needs from the file (load_eager_buffer_views()
    // and the triangle soup sources), so the payload is never held whole.
    std::unique_ptr<fastgltf::GltfDataGetter> data;
    Skip_glb_bin_state                        skip_glb_bin_state;
    const Gltf_reader_stream*                 reader_stream{nullptr};
    if (arguments.glb_reader) {
        std::unique_ptr<Gltf_reader_stream> stream = std::make_unique<Gltf_reader_stream>(arguments.glb_reader, arguments.glb_size);
        skip_glb_bin_state.glb_bin_length = stream->get_glb_bin_length();
        reader_stream = stream.get();
        data = std::move(stream);
    } else if (arguments.glb_data.empty()) {
        std::unique_ptr<Gltf_file_stream> file_stream = std::make_unique<Gltf_file_stream>(arguments.path);
        if (!file_stream->is_open()) {
            Gltf_data failed;
            failed.errors.push_back(fmt::format("cannot open '{}'", arguments.path.string()));
            log_gltf->error("glTF load error: {}", failed.errors.back());
            return failed;
        }
        skip_glb_bin_state.glb_bin_length = file_stream->get_glb_bin_length();
        data = std::move(file_stream);
    } else {
        fastgltf::Expected<fastgltf::GltfDataBuffer> buffer = fastgltf::GltfDataBuffer::FromBytes(arguments.glb_data.data(), arguments.glb_data.size());
        if (buffer.error() != fastgltf::Error::None) {
            Gltf_data failed;
            failed.errors.push_back(std::string{fastgltf::getErrorMessage(buffer.error())});
            log_gltf->error("glTF load error: {}", failed.errors.back());
            return failed;
        }
        data = std::make_unique<fastgltf::GltfDataBuffer>(std::move(buffer.get()));
    }

    constexpr auto extensions =
        fastgltf::Extensions::EXT_mesh_gpu_instancing             |
        fastgltf::Extensions::KHR_mesh_quantization               |
        fastgltf::Extensions::EXT_meshopt_compression             |
        fastgltf::Extensions::KHR_lights_punctual                 |
        fastgltf::Extensions::EXT_texture_webp                    |
        fastgltf::Extensions::KHR_texture_transform               |
        fastgltf::Extensions::KHR_texture_basisu                  |
        fastgltf::Extensions::MSFT_texture_dds                    |
        fastgltf::Extensions::KHR_materials_pbrSpecularGlossiness |
        fastgltf::Extensions::KHR_materials_specular              |
        fastgltf::Extensions::KHR_materials_ior                   |
        fastgltf::Extensions::KHR_materials_iridescence           |
        fastgltf::Extensions::KHR_materials_volume                |
        fastgltf::Extensions::KHR_materials_transmission          |
        fastgltf::Extensions::KHR_materials_diffuse_transmission  |
        fastgltf::Extensions::KHR_materials_clearcoat             |
        fastgltf::Extensions::KHR_materials_emissive_strength     |
        fastgltf::Extensions::KHR_materials_sheen                 |
        fastgltf::Extensions::KHR_materials_variants              |
        //fastgltf::Extensions::KHR_draco_mesh_compression          |
        fastgltf::Extensions::KHR_implicit_shapes                 |
        fastgltf::Extensions::KHR_physics_rigid_bodies            |
        fastgltf::Extensions::KHR_materials_unlit;
    // Collect erhe-specific extras during parsing. The parser callback
    // runs before parse_material() / parse_node(), so we accumulate into
    // per-index maps and replay each field after the standard glTF parse
    // completes. The same context also captures ERHE_* extension payloads
    // through the generic passthrough (both callbacks share userPointer).
    class Parse_extras_context
    {
    public:
        std::unordered_map<std::size_t, Material_extras> material_extras;
        std::unordered_map<std::size_t, uint64_t>        node_flags; // serialized erhe Item flags (c_serialized_item_flags)

        // Captured ERHE_* extension payloads, keyed by the future object
        // index (the callback fires before each object is appended).
        Gltf_raw_extensions                                      asset_extensions;
        std::vector<std::pair<std::size_t, Gltf_raw_extensions>> scene_extensions;
        std::vector<std::pair<std::size_t, Gltf_raw_extensions>> node_extensions;
        std::vector<std::pair<std::size_t, Gltf_raw_extensions>> camera_extensions;
        std::vector<std::pair<std::size_t, Gltf_raw_extensions>> material_extensions;
        std::vector<std::pair<std::size_t, Gltf_raw_extensions>> mesh_extensions;
        std::vector<std::pair<std::pair<std::size_t, std::size_t>, Gltf_raw_extensions>> mesh_primitive_extensions;
        Skip_glb_bin_state* skip_glb_bin_state{nullptr};
        // The callbacks get raw JSON text; values read from a parse are copied out before the next one.
        simdjson::dom::parser json_parser;

        [[nodiscard]] auto parse_object(const std::string_view json_text, simdjson::dom::object& out_object) -> bool
        {
            simdjson::dom::element element;
            if (json_parser.parse(simdjson::padded_string{json_text}).get(element) != simdjson::SUCCESS) {
                return false;
            }
            return element.get_object().get(out_object) == simdjson::SUCCESS;
        }
    };
    Parse_extras_context parse_extras_context;
    parse_extras_context.skip_glb_bin_state = &skip_glb_bin_state;

    fastgltf::Parser fastgltf_parser{extensions};
    fastgltf_parser.setUserPointer(&parse_extras_context);
    // Only for a .glb file with a BIN chunk: with a map callback set,
    // fastgltf does not load a BIN chunk the callback gives no memory for.
    if (skip_glb_bin_state.glb_bin_length.has_value()) {
        fastgltf_parser.setBufferAllocationCallback(
            [](const std::uint64_t buffer_size, void* user_pointer) -> fastgltf::BufferInfo {
                Parse_extras_context* context = static_cast<Parse_extras_context*>(user_pointer);
                return skip_glb_bin_map_callback(*context->skip_glb_bin_state, buffer_size);
            }
        );
    }
    fastgltf_parser.setExtensionsParseCallback(
        [](std::string_view extensions_json, std::size_t object_index, std::size_t sub_object_index, fastgltf::Category object_type, void* user_pointer) {
            Parse_extras_context* context = static_cast<Parse_extras_context*>(user_pointer);
            simdjson::dom::object extensions_object;
            if (!context->parse_object(extensions_json, extensions_object)) {
                return;
            }
            Gltf_raw_extensions captured;
            for (const simdjson::dom::key_value_pair& field : extensions_object) {
                const std::string_view key = field.key;
                if (!key.starts_with("ERHE_")) {
                    continue; // typed extensions keep their typed paths
                }
                std::ostringstream json_stream;
                json_stream << field.value; // simdjson dom streaming emits minified JSON
                captured.entries.emplace_back(std::string{key}, json_stream.str());
            }
            if (captured.entries.empty()) {
                return;
            }
            switch (object_type) {
                case fastgltf::Category::Asset:     context->asset_extensions = std::move(captured); break;
                case fastgltf::Category::Scenes:    context->scene_extensions   .emplace_back(object_index, std::move(captured)); break;
                case fastgltf::Category::Nodes:     context->node_extensions    .emplace_back(object_index, std::move(captured)); break;
                case fastgltf::Category::Cameras:   context->camera_extensions  .emplace_back(object_index, std::move(captured)); break;
                case fastgltf::Category::Materials: context->material_extensions.emplace_back(object_index, std::move(captured)); break;
                case fastgltf::Category::Meshes: {
                    if (sub_object_index == fastgltf::invalidSubObjectIndex) {
                        context->mesh_extensions.emplace_back(object_index, std::move(captured));
                    } else {
                        context->mesh_primitive_extensions.emplace_back(std::make_pair(object_index, sub_object_index), std::move(captured));
                    }
                    break;
                }
                default: {
                    break;
                }
            }
        }
    );
    fastgltf_parser.setExtrasParseCallback(
        [](std::string_view extras_json, std::size_t object_index, fastgltf::Category object_type, void* user_pointer) {
            if ((object_type != fastgltf::Category::Nodes) && (object_type != fastgltf::Category::Materials)) {
                return;
            }
            Parse_extras_context* context = static_cast<Parse_extras_context*>(user_pointer);
            simdjson::dom::object extras_object;
            if (!context->parse_object(extras_json, extras_object)) {
                return;
            }

            if (object_type == fastgltf::Category::Nodes) {
                simdjson::dom::element flags_element;
                if (extras_object.at_key("erhe_flags").get(flags_element) == simdjson::error_code::SUCCESS) {
                    simdjson::dom::array flags_array;
                    if (flags_element.get_array().get(flags_array) == simdjson::error_code::SUCCESS) {
                        uint64_t flag_bits = 0;
                        for (simdjson::dom::element flag_element : flags_array) {
                            std::string_view flag_name;
                            if (flag_element.get_string().get(flag_name) != simdjson::error_code::SUCCESS) {
                                continue;
                            }
                            for (const Serialized_item_flag& serialized_flag : c_serialized_item_flags) {
                                if (flag_name == serialized_flag.name) {
                                    flag_bits = flag_bits | serialized_flag.bit;
                                }
                            }
                        }
                        if (flag_bits != 0) {
                            context->node_flags[object_index] = flag_bits;
                        }
                    }
                }
                return;
            }

            if (object_type != fastgltf::Category::Materials) {
                return;
            }
            Material_extras& entry = context->material_extras[object_index];

            simdjson::dom::element roughness_y_element;
            if (extras_object.at_key("roughness_y").get(roughness_y_element) == simdjson::error_code::SUCCESS) {
                double value = 0.0;
                if (roughness_y_element.get_double().get(value) == simdjson::error_code::SUCCESS) {
                    entry.roughness_y = static_cast<float>(value);
                }
            }

            simdjson::dom::element bxdf_model_element;
            if (extras_object.at_key("bxdf_model").get(bxdf_model_element) == simdjson::error_code::SUCCESS) {
                std::string_view value;
                if (bxdf_model_element.get_string().get(value) == simdjson::error_code::SUCCESS) {
                    if (auto parsed = bxdf_model_from_string(value); parsed.has_value()) {
                        entry.bxdf_model = parsed;
                    }
                }
            }

            // erhe-specific blending modes (multiply/add/subtract/
            // screen_door) ride here; opaque/blend/mask are restored
            // from the standard alphaMode in parse_material().
            simdjson::dom::element blending_mode_element;
            if (extras_object.at_key("blending_mode").get(blending_mode_element) == simdjson::error_code::SUCCESS) {
                std::string_view value;
                if (blending_mode_element.get_string().get(value) == simdjson::error_code::SUCCESS) {
                    if (auto parsed = blending_mode_from_string(value); parsed.has_value()) {
                        entry.blending_mode = parsed;
                    }
                }
            }

            simdjson::dom::element circular_element;
            if (extras_object.at_key("use_circular_brushed_metal").get(circular_element) == simdjson::error_code::SUCCESS) {
                bool value = false;
                if (circular_element.get_bool().get(value) == simdjson::error_code::SUCCESS) {
                    entry.use_circular_brushed_metal = value;
                }
            }

            simdjson::dom::element circular_texgen_element;
            if (extras_object.at_key("circular_brushed_metal_texgen_mode").get(circular_texgen_element) == simdjson::error_code::SUCCESS) {
                std::string_view value;
                if (circular_texgen_element.get_string().get(value) == simdjson::error_code::SUCCESS) {
                    if (auto parsed = texgen_mode_from_string(value); parsed.has_value()) {
                        entry.circular_brushed_metal_texgen_mode = parsed;
                    }
                }
            }

            simdjson::dom::element aniso_element;
            if (extras_object.at_key("use_aniso_control").get(aniso_element) == simdjson::error_code::SUCCESS) {
                bool value = false;
                if (aniso_element.get_bool().get(value) == simdjson::error_code::SUCCESS) {
                    entry.use_aniso_control = value;
                }
            }
        }
    );

    // External buffers are not loaded (no Options::LoadExternalBuffers) and
    // the GLB BIN chunk is skipped (Gltf_file_stream): the parse reads byte
    // ranges from the files below.
    fastgltf::Expected<fastgltf::Asset> asset = fastgltf_parser.loadGltf(
        *data,
        gltf_base_directory(arguments.path),
        fastgltf::Options::None // TODO Consider | fastgltf::Options::DecomposeNodeMatrices
    );
    if (auto error = asset.error(); error != fastgltf::Error::None) {
        Gltf_data failed;
        failed.errors.push_back(fmt::format("parse error: {}", fastgltf::getErrorMessage(error)));
        log_gltf->error("glTF {}", failed.errors.back());
        return failed;
    }
    if ((reader_stream != nullptr) && reader_stream->has_failed()) {
        Gltf_data failed;
        failed.errors.push_back(fmt::format("cannot read '{}' through its reader", arguments.path.string()));
        log_gltf->error("glTF load error: {}", failed.errors.back());
        return failed;
    }

    // Where the buffers are (the asset names the external .bin URIs but not
    // the GLB BIN chunk offset): a parse from a file has them; a parse from
    // memory loads its own buffers as before and has origins only for the
    // named buffers the resolver gives.
    std::shared_ptr<Gltf_buffer_origins> buffer_origins;
    bool has_unloaded_buffer = false;
    for (const fastgltf::Buffer& buffer : asset.get().buffers) {
        has_unloaded_buffer = has_unloaded_buffer || !is_buffer_resident(buffer);
    }
    const bool resolve_from_memory = !arguments.glb_data.empty() && has_unloaded_buffer && static_cast<bool>(arguments.buffer_resolver);
    const bool resolve_buffers = arguments.glb_data.empty() || resolve_from_memory;
    if (resolve_buffers) {
        std::shared_ptr<const Gltf_buffer_origins> resolved =
            arguments.glb_reader ? resolve_gltf_buffer_origins_from_reader(arguments.glb_reader, arguments.glb_size, arguments.path, asset.get().buffers.size(), arguments.buffer_resolver) :
            resolve_from_memory  ? resolve_gltf_buffer_origins_in_memory(arguments.glb_data, gltf_base_directory(arguments.path), asset.get().buffers.size(), arguments.buffer_resolver) :
            resolve_gltf_buffer_origins(arguments.path, asset.get().buffers.size(), arguments.buffer_resolver);
        if (resolved) {
            buffer_origins = std::make_shared<Gltf_buffer_origins>(*resolved);
            buffer_origins->make_source_files();
        }
    }

    std::map<Gltf_primitive_key, std::string> geometry_extensions;
    for (const auto& [key, captured] : parse_extras_context.mesh_primitive_extensions) {
        for (const auto& [extension_name, extension_value] : captured.entries) {
            if (extension_name == "ERHE_geometry") {
                geometry_extensions[key] = extension_value;
            }
        }
    }

    // Everything below relies on the indices, ranges and types this checks.
    const std::vector<std::optional<std::uint64_t>> buffer_sizes = get_buffer_sizes(asset.get(), buffer_origins.get(), arguments);
    const Gltf_check_result check_result = check_gltf(asset.get(), Gltf_check_arguments{.buffer_sizes = buffer_sizes, .geometry_extensions = &geometry_extensions});
    log_check_warnings(check_result, arguments.path);
    if (!check_result.errors.empty()) {
        Gltf_data failed;
        failed.errors = check_result.errors;
        log_gltf->error("glTF '{}' is refused: {}", erhe::file::to_string(arguments.path), failed.errors.front());
        return failed;
    }
    for (const Gltf_primitive_key& key : check_result.refused_geometries) {
        geometry_extensions.erase(key);
    }

    if (resolve_buffers || has_unloaded_buffer) {
        std::set<Gltf_primitive_key> geometry_primitives;
        for (const auto& [key, extension_json] : geometry_extensions) {
            geometry_primitives.insert(key);
        }
        Gltf_buffer_origins no_origins;
        no_origins.buffers.resize(asset.get().buffers.size());
        std::size_t eager_byte_count = 0;
        std::size_t lazy_view_count  = 0;
        // The raw bufferViews the prepared mesh data extensions name, per
        // primitive (read with the primitive's payload).
        std::map<std::pair<std::size_t, std::size_t>, std::vector<std::uint64_t>> payload_views;
        // The accessors only ERHE_gpu_vertex_streams names: nothing reads
        // them through the asset.
        std::set<std::uint64_t> payload_accessors;
        for (const auto& [key, captured] : parse_extras_context.mesh_primitive_extensions) {
            if (arguments.document != Gltf_document::item) {
                break;
            }
            Prepared_extension_json json;
            for (const auto& [extension_name, extension_value] : captured.entries) {
                if (extension_name == "ERHE_mesh_topology") {
                    json.topology = extension_value;
                } else if (extension_name == "ERHE_raytrace_bvh") {
                    json.bvh = extension_value;
                } else if (extension_name == "ERHE_gpu_vertex_streams") {
                    json.gpu_streams = extension_value;
                } else if (extension_name == "ERHE_mesh_lod") {
                    json.lod = extension_value;
                }
            }
            std::vector<std::uint64_t> indices = collect_prepared_view_indices(json);
            if (!indices.empty()) {
                payload_views[key] = std::move(indices);
            }
            for (const std::uint64_t accessor_index : collect_gpu_stream_accessor_indices(json)) {
                payload_accessors.insert(accessor_index);
            }
        }
        if (!load_eager_buffer_views(asset.get(), buffer_origins ? *buffer_origins : no_origins, geometry_primitives, payload_views, payload_accessors, check_result.geometry_accessors, check_result.geometry_views, eager_byte_count, lazy_view_count)) {
            Gltf_data failed;
            failed.errors.push_back(fmt::format("cannot read the buffers of '{}'", arguments.path.string()));
            log_gltf->error("glTF load error: {}", failed.errors.back());
            return failed;
        }
        log_gltf->info(
            "glTF load '{}': {} bufferView bytes read whole, {} views read per primitive",
            arguments.path.filename().string(), eager_byte_count, lazy_view_count
        );
    }

    Gltf_data result;
    if (buffer_origins) {
        result.source_files = buffer_origins->source_files;
    }
    // Only a primitive with a byte source defers its payload.
    const bool payloads_read_in_parse = (arguments.mesh_payload != Mesh_payload_load::deferred) || (!arguments.glb_data.empty() && !buffer_origins);
    Gltf_parser erhe_parser{std::move(asset), result, arguments};
    if (buffer_origins) {
        erhe_parser.set_json_uris(std::move(buffer_origins->json_uris));
    } else if (!arguments.glb_data.empty()) {
        erhe_parser.set_json_uris(read_gltf_json_uris_in_memory(arguments.glb_data));
    }
    erhe_parser.set_buffer_origins(std::move(buffer_origins), arguments.triangle_soup_reload);

    // R12.2: a file holds authoring data alone; the derived-data extensions an earlier build wrote into one are not read.
    std::set<std::string> ignored_extensions;
    for (const auto& [extension_name, extension_value] : parse_extras_context.asset_extensions.entries) {
        if (extension_name == "ERHE_texture_ktx2") {
            if (arguments.document == Gltf_document::item) {
                erhe_parser.apply_texture_ktx2_extension(extension_value);
            } else {
                ignored_extensions.insert(extension_name);
            }
        }
        if (extension_name == "ERHE_texture_properties") {
            erhe_parser.apply_texture_properties_extension(extension_value);
        }
        if (extension_name == "ERHE_animation") {
            erhe_parser.read_animation_extension(extension_value);
        }
    }

    // Hand captured ERHE_geometry payloads to the parser: primitives
    // carrying them are geometry-normative and rebuild a full
    // erhe::geometry::Geometry instead of a Triangle_soup.
    erhe_parser.set_primitive_geometry_extensions(std::move(geometry_extensions));

    // R4.5: the LOD request of ERHE_mesh_lod is authoring data, read with or
    // without a chain and in every document.
    {
        std::map<std::pair<std::size_t, std::size_t>, erhe::primitive::Lod_settings> lod_requests;
        simdjson::dom::parser json_parser;
        for (const auto& [key, captured] : parse_extras_context.mesh_primitive_extensions) {
            for (const auto& [extension_name, extension_value] : captured.entries) {
                if (extension_name != "ERHE_mesh_lod") {
                    continue;
                }
                simdjson::dom::object         extension_object;
                erhe::primitive::Lod_settings settings{};
                if (!parse_extension_object(json_parser, extension_value, extension_object)) {
                    log_gltf->warn("glTF load '{}': ERHE_mesh_lod of mesh {} primitive {} ignored: malformed JSON or unsupported version", arguments.path.filename().string(), key.first, key.second);
                    continue;
                }
                const std::string reason = read_mesh_lod_settings(extension_object, settings);
                if (!reason.empty()) {
                    log_gltf->warn("glTF load '{}': ERHE_mesh_lod of mesh {} primitive {} ignored: {}", arguments.path.filename().string(), key.first, key.second, reason);
                    continue;
                }
                lod_requests.emplace(key, settings);
            }
        }
        erhe_parser.set_primitive_lod_requests(std::move(lod_requests));
    }

    // Hand the captured prepared mesh data payloads (ERHE_mesh_optimized,
    // ERHE_mesh_topology, ERHE_raytrace_bvh) to the parser, which validates
    // them in the per-mesh parse tasks (doc/plans/gltf_fast_load.md
    // "Loader"). A primitive without ERHE_mesh_optimized carries none.
    std::size_t prepared_ignored_count = 0;
    {
        std::map<std::pair<std::size_t, std::size_t>, Prepared_extension_json> prepared_extensions;
        for (const auto& [key, captured] : parse_extras_context.mesh_primitive_extensions) {
            Prepared_extension_json json;
            for (const auto& [extension_name, extension_value] : captured.entries) {
                if (extension_name == "ERHE_mesh_optimized") {
                    json.optimized = extension_value;
                } else if (extension_name == "ERHE_mesh_topology") {
                    json.topology = extension_value;
                } else if ((extension_name == "ERHE_raytrace_bvh") && (arguments.stored_bvh_use == Stored_bvh_use::use)) {
                    json.bvh = extension_value;
                } else if (extension_name == "ERHE_gpu_vertex_streams") {
                    json.gpu_streams = extension_value;
                } else if (extension_name == "ERHE_mesh_lod") {
                    json.lod = extension_value;
                }
            }
            if (arguments.document != Gltf_document::item) {
                for (const auto& [extension_name, extension_value] : captured.entries) {
                    static_cast<void>(extension_value);
                    if (
                        (extension_name == "ERHE_mesh_optimized") || (extension_name == "ERHE_mesh_topology") || (extension_name == "ERHE_raytrace_bvh") ||
                        (extension_name == "ERHE_gpu_vertex_streams") || ((extension_name == "ERHE_mesh_lod") && !json.lod.empty() && (json.lod.find("\"levels\"") != std::string::npos))
                    ) {
                        ignored_extensions.insert((extension_name == "ERHE_mesh_lod") ? std::string{"ERHE_mesh_lod chain"} : extension_name);
                    }
                }
                if (!json.optimized.empty()) {
                    ++prepared_ignored_count;
                }
                continue;
            }
            if (json.optimized.empty()) {
                continue;
            }
            prepared_extensions[key] = std::move(json);
        }
        erhe_parser.set_primitive_prepared_extensions(std::move(prepared_extensions));
        if (arguments.stored_bvh_use == Stored_bvh_use::ignore) {
            log_gltf->info("glTF load '{}': stored BVHs are not used (Stored_bvh_use::ignore)", arguments.path.filename().string());
        }
    }

    // Hand the prim classes the captured ERHE_node payloads name to the
    // parser: a node listed here is created as that class instead of an
    // Xform (see make_untransformed_prim).
    {
        std::map<std::size_t, Gltf_node_prim_class> node_prim_classes;
        std::map<std::size_t, erhe::math::Curve_path> node_curves;
        simdjson::dom::parser prim_class_parser;
        for (const auto& [index, captured] : parse_extras_context.node_extensions) {
            for (const auto& [extension_name, extension_value] : captured.entries) {
                if (extension_name == "ERHE_curve") {
                    erhe::math::Curve_path path{};
                    std::string            error;
                    if (erhe::gltf::curve_path_from_json(extension_value, path, error)) {
                        node_curves.emplace(index, std::move(path));
                    } else {
                        log_gltf->error("glTF load '{}': node {}: ERHE_curve does not read ({}); the node loads as an Xform", arguments.path.filename().string(), index, error);
                    }
                    continue;
                }
                if (extension_name != "ERHE_node") {
                    continue;
                }
                simdjson::dom::element root;
                if (prim_class_parser.parse(simdjson::padded_string{extension_value}).get(root) != simdjson::SUCCESS) {
                    continue;
                }
                simdjson::dom::object extension_object;
                if (root.get_object().get(extension_object) != simdjson::SUCCESS) {
                    continue;
                }
                std::string_view prim_class_name;
                if (extension_object.at_key("prim_class").get_string().get(prim_class_name) != simdjson::SUCCESS) {
                    continue;
                }
                Gltf_node_prim_class entry;
                entry.prim_class = std::string{prim_class_name};
                std::string_view prim_type_name;
                if (extension_object.at_key("prim_type_name").get_string().get(prim_type_name) == simdjson::SUCCESS) {
                    entry.prim_type_name = std::string{prim_type_name};
                }
                node_prim_classes.emplace(index, std::move(entry));
            }
        }
        erhe_parser.set_node_prim_classes(std::move(node_prim_classes));
        erhe_parser.set_node_curves(std::move(node_curves));
    }

    // The detail blend slot textures ERHE_material names (record_material_extensions).
    {
        std::map<std::size_t, Gltf_detail_blend_texture> detail_blend_textures;
        simdjson::dom::parser material_parser;
        for (const auto& [index, captured] : parse_extras_context.material_extensions) {
            for (const auto& [extension_name, extension_value] : captured.entries) {
                if (extension_name != "ERHE_material") {
                    continue;
                }
                simdjson::dom::element root;
                if (material_parser.parse(simdjson::padded_string{extension_value}).get(root) != simdjson::SUCCESS) {
                    continue;
                }
                simdjson::dom::object texture_object;
                if (root.at_key("detail_blend_texture").get_object().get(texture_object) != simdjson::SUCCESS) {
                    continue;
                }
                std::uint64_t texture_index{0};
                if (texture_object.at_key("index").get_uint64().get(texture_index) != simdjson::SUCCESS) {
                    log_gltf->warn("glTF load '{}': material {}: detail_blend_texture names no texture index", arguments.path.filename().string(), index);
                    continue;
                }
                Gltf_detail_blend_texture entry{.texture_index = static_cast<std::size_t>(texture_index)};
                std::string_view texgen_name;
                if (texture_object.at_key("texgen_mode").get_string().get(texgen_name) == simdjson::SUCCESS) {
                    if (const std::optional<erhe::primitive::Texgen_mode> parsed = texgen_mode_from_string(texgen_name); parsed.has_value()) {
                        entry.texgen_mode = parsed.value();
                    }
                }
                const auto read_number = [&texture_object](const char* key, float& out_value) {
                    double value{0.0};
                    if (texture_object.at_key(key).get_double().get(value) == simdjson::SUCCESS) {
                        out_value = static_cast<float>(value);
                    }
                };
                const auto read_vec2 = [&texture_object](const char* key, glm::vec2& out_value) {
                    simdjson::dom::array array;
                    if ((texture_object.at_key(key).get_array().get(array) != simdjson::SUCCESS) || (array.size() != 2)) {
                        return;
                    }
                    double x{0.0};
                    double y{0.0};
                    if ((array.at(0).get_double().get(x) == simdjson::SUCCESS) && (array.at(1).get_double().get(y) == simdjson::SUCCESS)) {
                        out_value = glm::vec2{static_cast<float>(x), static_cast<float>(y)};
                    }
                };
                read_number("rotation", entry.rotation);
                read_vec2  ("offset",   entry.offset);
                read_vec2  ("scale",    entry.scale);
                detail_blend_textures.emplace(index, entry);
            }
        }
        erhe_parser.set_material_detail_blend_textures(std::move(detail_blend_textures));
    }

    erhe_parser.parse_and_build();

    // ERHE_pvs resolves its column node indices to the parsed nodes' uids, ERHE_sequences its clips to the parsed animations.
    for (const auto& [extension_name, extension_value] : parse_extras_context.asset_extensions.entries) {
        if (extension_name == "ERHE_sequences") {
            erhe_parser.read_sequences_extension(extension_value);
        }
        if (extension_name == "ERHE_pvs") {
            if (arguments.document == Gltf_document::item) {
                erhe_parser.read_pvs_extension(extension_value);
            } else {
                ignored_extensions.insert(extension_name);
            }
        }
    }

    result.prepared_statistics = erhe_parser.get_prepared_statistics();
    {
        const std::lock_guard<std::mutex> lock{result.prepared_statistics->mutex};
        result.prepared_statistics->statistics.ignored_count = prepared_ignored_count;
    }
    if (!ignored_extensions.empty()) {
        std::string names;
        for (const std::string& name : ignored_extensions) {
            names += (names.empty() ? "" : ", ") + name;
        }
        log_gltf->warn(
            "glTF load '{}': derived-data extensions not read ({}; a glTF file holds authoring data alone, the primitives build from their soups)",
            arguments.path.filename().string(), names
        );
    }
    if (payloads_read_in_parse) {
        finish_prepared_mesh_statistics(result, arguments.path);
        close_source_files(result);
    }

    // Apply serialized erhe Item flags to parsed nodes (Gltf_data::nodes is
    // parallel to the glTF nodes array).
    for (const auto& [node_index, flag_bits] : parse_extras_context.node_flags) {
        if (node_index >= result.nodes.size()) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node>& node = result.nodes[node_index];
        if (node) {
            node->enable_flag_bits(flag_bits);
        }
    }

    // Transfer captured ERHE_* extension payloads into Gltf_data (the
    // per-object vectors parallel the object vectors).
    {
        result.asset_extensions = std::move(parse_extras_context.asset_extensions);
        for (auto& [scene_index, captured] : parse_extras_context.scene_extensions) {
            if (scene_index == 0) { // only one scene is parsed
                result.scene_extensions = std::move(captured);
            }
        }
        result.node_extensions.resize(result.nodes.size());
        for (auto& [index, captured] : parse_extras_context.node_extensions) {
            if (index < result.node_extensions.size()) {
                result.node_extensions[index] = std::move(captured);
            }
        }
        result.camera_extensions.resize(result.cameras.size());
        for (auto& [index, captured] : parse_extras_context.camera_extensions) {
            if (index < result.camera_extensions.size()) {
                result.camera_extensions[index] = std::move(captured);
            }
        }
        result.material_extensions.resize(result.materials.size());
        for (auto& [index, captured] : parse_extras_context.material_extensions) {
            if (index < result.material_extensions.size()) {
                result.material_extensions[index] = std::move(captured);
            }
        }
        result.mesh_extensions.resize(result.meshes.size());
        for (auto& [index, captured] : parse_extras_context.mesh_extensions) {
            if (index < result.mesh_extensions.size()) {
                result.mesh_extensions[index] = std::move(captured);
            }
        }
        result.mesh_primitive_extensions.resize(result.meshes.size());
        for (std::size_t m = 0; m < result.meshes.size(); ++m) {
            const std::size_t primitive_count = result.meshes[m] ? result.meshes[m]->get_primitives().size() : 0;
            result.mesh_primitive_extensions[m].resize(primitive_count);
        }
        for (auto& [key, captured] : parse_extras_context.mesh_primitive_extensions) {
            const auto [mesh_index, primitive_index] = key;
            if ((mesh_index < result.mesh_primitive_extensions.size()) &&
                (primitive_index < result.mesh_primitive_extensions[mesh_index].size()))
            {
                result.mesh_primitive_extensions[mesh_index][primitive_index] = std::move(captured);
            }
        }
    }

    // Apply extras data to parsed materials. bxdf_model in extras
    // overrides the KHR_materials_unlit-driven assignment from
    // parse_material when both are present (e.g. an anisotropic_brdf
    // material that also wrote bxdf_model into extras for clarity).
    for (const auto& [material_index, extras] : parse_extras_context.material_extras) {
        if (material_index >= result.materials.size()) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Material>& material = result.materials[material_index];
        if (!material) {
            continue;
        }
        if (extras.roughness_y.has_value()) {
            material->set_roughness(glm::vec2{material->get_roughness().x, extras.roughness_y.value()});
        }
        if (extras.bxdf_model.has_value()) {
            material->set_bxdf_model(extras.bxdf_model.value());
        }
        if (extras.blending_mode.has_value()) {
            material->set_blending_mode(extras.blending_mode.value());
        }
        if (extras.use_circular_brushed_metal.has_value()) {
            material->set_use_circular_brushed_metal(extras.use_circular_brushed_metal.value());
        }
        if (extras.circular_brushed_metal_texgen_mode.has_value()) {
            material->set_circular_brushed_metal_texgen_mode(extras.circular_brushed_metal_texgen_mode.value());
        }
        if (extras.use_aniso_control.has_value()) {
            material->set_use_aniso_control(extras.use_aniso_control.value());
        }
    }

    // A local value is an authored value (doc/erhe/property_system.md D32,
    // doc/erhe/usd_compatibility_design.md M4). Everything above filled the parsed
    // items field by field from the core glTF fields and the legacy extras,
    // so every one of those fields is a local value now; this pass takes
    // back the ones that merely repeat the item's default.
    const auto elide_default_valued_local_properties = [](const std::shared_ptr<erhe::Item_base>& item) {
        if (item) {
            erhe::property::clear_default_valued_local_properties(*item);
        }
    };
    // Nodes, meshes, lights and cameras are elided BEFORE the ERHE_*
    // extension pass below: their "properties" map is the authored local
    // set of an erhe-written file and must not be elided, and the typed
    // ERHE_light / ERHE_camera fields the pass writes are followed by
    // clear_local_properties_not_listed, which enforces that same map.
    {
        ERHE_PROFILE_SCOPE("elide default local values");
        for (const std::shared_ptr<erhe::Typed>&        prim   : result.prims)   { elide_default_valued_local_properties(prim);   }
        for (const std::shared_ptr<erhe::scene::Mesh>&   mesh   : result.meshes)  { elide_default_valued_local_properties(mesh);   }
        for (const std::shared_ptr<erhe::scene::Light>&  light  : result.lights)  { elide_default_valued_local_properties(light);  }
        for (const std::shared_ptr<erhe::scene::Camera>& camera : result.cameras) { elide_default_valued_local_properties(camera); }
    }

    // Apply library-domain ERHE_* extensions to the parsed objects:
    // ERHE_node / ERHE_light on nodes, ERHE_camera on cameras and
    // ERHE_material on materials (doc/editor/gltf_scene_roundtrip.md
    // phase 3). Runs after the legacy extras replay so the extensions win
    // when both are present. Editor-domain extensions stay raw in
    // Gltf_data for the editor layer.
    {
        simdjson::dom::parser extension_parser;
        const auto get_extension_object = [&extension_parser](const std::string& json, simdjson::dom::object& out_object) -> bool {
            simdjson::dom::element root;
            if (extension_parser.parse(simdjson::padded_string{json}).get(root) != simdjson::SUCCESS) {
                return false;
            }
            return root.get_object().get(out_object) == simdjson::SUCCESS;
        };
        const auto read_float = [](const simdjson::dom::object& object, const char* key, float& out_value) -> bool {
            double value{0.0};
            if (object.at_key(key).get_double().get(value) != simdjson::SUCCESS) {
                return false;
            }
            out_value = static_cast<float>(value);
            return true;
        };

        const auto read_bool = [](const simdjson::dom::object& object, const char* key, bool& out_value) -> bool {
            bool value{false};
            if (object.at_key(key).get_bool().get(value) != simdjson::SUCCESS) {
                return false;
            }
            out_value = value;
            return true;
        };

        const erhe::property::Sealed_write_scope load_scope; // ERHE_node has the lock_edit of a camera or light, whose values come after it
        for (std::size_t i = 0; i < result.node_extensions.size(); ++i) {
            // The flags and the property map belong to the prim whatever its
            // class; the mesh and light halves belong to the node a
            // transformable prim is.
            const std::shared_ptr<erhe::Typed>&       prim = result.prims[i];
            const std::shared_ptr<erhe::scene::Node>& node = result.nodes[i];
            if (!prim) {
                continue;
            }
            for (const auto& [extension_name, extension_json] : result.node_extensions[i].entries) {
                simdjson::dom::object extension_object;
                if (!get_extension_object(extension_json, extension_object)) {
                    continue;
                }
                if (extension_name == "ERHE_node") {
                    if ((i < result.node_external_assets.size()) && result.node_external_assets[i].has_value()) {
                        std::vector<erhe::scene::Instance_override> overrides;
                        read_instance_overrides(extension_object, overrides);
                        if (!overrides.empty()) {
                            result.node_instance_overrides.emplace(i, std::move(overrides));
                        }
                        std::vector<Gltf_instance_arc> arcs = read_instance_arcs(extension_object, prim->get_name(), result.external_assets.size());
                        if (!arcs.empty()) {
                            result.node_instance_arcs.emplace(i, std::move(arcs));
                        }
                    }
                    // The object references the payload resolves by glTF
                    // node index, before the halves below: the "properties"
                    // map's path form for the same name is then dropped.
                    std::vector<std::string> index_resolved_properties;
                    apply_node_reference_properties(*prim, extension_object, result.prims, index_resolved_properties);
                    // A Mesh prim is the node AND the mesh of the payload, so
                    // both halves reach it in one call and the seal lands last.
                    const std::shared_ptr<erhe::scene::Mesh> mesh = node ? erhe::scene::get_mesh(node.get()) : nullptr;
                    if (mesh.get() == prim.get()) {
                        apply_persistent_flags_and_properties(
                            *prim, extension_object,
                            {Item_payload_half{"flags", "properties"}, Item_payload_half{"mesh_flags", "mesh_properties"}},
                            result.unresolved_object_properties
                        );
                    } else {
                        apply_persistent_flags_and_properties(*prim, extension_object, {Item_payload_half{"flags", "properties"}}, result.unresolved_object_properties);
                        if (mesh) {
                            apply_persistent_flags_and_properties(*mesh, extension_object, {Item_payload_half{"mesh_flags", "mesh_properties"}}, result.unresolved_object_properties);
                        }
                    }
                    drop_unresolved_object_properties(result.unresolved_object_properties, *prim, index_resolved_properties);
                } else if ((extension_name == "ERHE_light") && node) {
                    const std::shared_ptr<erhe::scene::Light> light = erhe::scene::get_light(node.get());
                    if (light) {
                        bool bool_value{false};
                        if (extension_object.at_key("cast_shadow").get_bool().get(bool_value) == simdjson::SUCCESS) {
                            light->set_cast_shadow(bool_value);
                        }
                        if ((extension_object.at_key("infinite_range").get_bool().get(bool_value) == simdjson::SUCCESS) && bool_value) {
                            light->set_range(0.0f);
                        }
                        apply_persistent_flags_and_properties(*light, extension_object, {Item_payload_half{"flags", "properties"}}, result.unresolved_object_properties);
                        clear_local_properties_not_listed(*light, extension_object, "properties");
                    }
                }
            }
        }

        for (std::size_t i = 0; i < result.camera_extensions.size(); ++i) {
            const std::shared_ptr<erhe::scene::Camera>& camera = result.cameras[i];
            if (!camera) {
                continue;
            }
            for (const auto& [extension_name, extension_json] : result.camera_extensions[i].entries) {
                if (extension_name != "ERHE_camera") {
                    continue;
                }
                simdjson::dom::object extension_object;
                if (!get_extension_object(extension_json, extension_object)) {
                    continue;
                }
                {
                    // The explicit fields, then the "properties" map as
                    // the camera's complete local set (see the ERHE_light
                    // read above): a field the map does not name is
                    // cleared again so an inherited value survives.
                    erhe::scene::Projection  projection_value = *camera->projection();
                    erhe::scene::Projection* projection       = &projection_value;
                    std::string_view type_name;
                    if (extension_object.at_key("projection_type").get_string().get(type_name) == simdjson::SUCCESS) {
                        projection->projection_type = projection_type_from_name(type_name);
                    }
                    static_cast<void>(read_float(extension_object, "perspective_z_near",  projection->perspective_z_near));
                    static_cast<void>(read_float(extension_object, "perspective_z_far",   projection->perspective_z_far));
                    static_cast<void>(read_float(extension_object, "orthographic_z_near", projection->orthographic_z_near));
                    static_cast<void>(read_float(extension_object, "orthographic_z_far",  projection->orthographic_z_far));
                    static_cast<void>(read_float(extension_object, "fov_x",               projection->fov_x));
                    static_cast<void>(read_float(extension_object, "fov_y",               projection->fov_y));
                    static_cast<void>(read_float(extension_object, "fov_left",            projection->fov_left));
                    static_cast<void>(read_float(extension_object, "fov_right",           projection->fov_right));
                    static_cast<void>(read_float(extension_object, "fov_up",              projection->fov_up));
                    static_cast<void>(read_float(extension_object, "fov_down",            projection->fov_down));
                    static_cast<void>(read_float(extension_object, "ortho_left",          projection->ortho_left));
                    static_cast<void>(read_float(extension_object, "ortho_width",         projection->ortho_width));
                    static_cast<void>(read_float(extension_object, "ortho_bottom",        projection->ortho_bottom));
                    static_cast<void>(read_float(extension_object, "ortho_height",        projection->ortho_height));
                    static_cast<void>(read_float(extension_object, "frustum_left",        projection->frustum_left));
                    static_cast<void>(read_float(extension_object, "frustum_right",       projection->frustum_right));
                    static_cast<void>(read_float(extension_object, "frustum_bottom",      projection->frustum_bottom));
                    static_cast<void>(read_float(extension_object, "frustum_top",         projection->frustum_top));
                    static_cast<void>(read_bool (extension_object, "infinite_z_far",      projection->infinite_z_far));
                    camera->set_projection(projection_value);
                }
                float float_value{0.0f};
                if (read_float(extension_object, "exposure",            float_value)) {
                    camera->set_exposure(float_value);
                }
                if (read_float(extension_object, "shadow_range", float_value)) {
                    camera->set_shadow_range(float_value);
                }
                apply_persistent_flags_and_properties(*camera, extension_object, {Item_payload_half{"flags", "properties"}}, result.unresolved_object_properties);
                clear_local_properties_not_listed(*camera, extension_object, "properties");
            }
        }

        for (std::size_t i = 0; i < result.material_extensions.size(); ++i) {
            const std::shared_ptr<erhe::primitive::Material>& material = result.materials[i];
            if (!material) {
                continue;
            }
            for (const auto& [extension_name, extension_json] : result.material_extensions[i].entries) {
                if (extension_name != "ERHE_material") {
                    continue;
                }
                simdjson::dom::object extension_object;
                if (!get_extension_object(extension_json, extension_object)) {
                    continue;
                }
                float float_value{0.0f};
                if (read_float(extension_object, "roughness_y", float_value)) {
                    material->set_roughness(glm::vec2{material->get_roughness().x, float_value});
                }
                std::string_view string_value;
                if (extension_object.at_key("style").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (result.material_style_names.size() < result.materials.size()) {
                        result.material_style_names.resize(result.materials.size());
                    }
                    result.material_style_names[i] = std::string{string_value};
                }
                if (extension_object.at_key("bxdf_model").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = bxdf_model_from_string(string_value); parsed.has_value()) {
                        material->set_bxdf_model(parsed.value());
                    }
                }
                simdjson::dom::array back_base_color_array;
                if ((extension_object.at_key("back_base_color").get_array().get(back_base_color_array) == simdjson::SUCCESS) && (back_base_color_array.size() == 3)) {
                    glm::vec3   back_base_color{1.0f, 1.0f, 1.0f};
                    std::size_t component = 0;
                    bool        valid     = true;
                    for (const simdjson::dom::element item : back_base_color_array) {
                        double number{0.0};
                        if (item.get_double().get(number) != simdjson::SUCCESS) {
                            valid = false;
                            break;
                        }
                        back_base_color[static_cast<glm::length_t>(component++)] = static_cast<float>(number);
                    }
                    if (valid) {
                        material->set_back_base_color(back_base_color);
                    }
                }
                if (read_float(extension_object, "reflectance", float_value)) {
                    material->set_reflectance(float_value);
                }
                if (read_float(extension_object, "back_roughness", float_value)) {
                    material->set_back_roughness(float_value);
                }
                if (read_float(extension_object, "back_reflectance", float_value)) {
                    material->set_back_reflectance(float_value);
                }
                if (extension_object.at_key("blending_mode").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = blending_mode_from_string(string_value); parsed.has_value()) {
                        material->set_blending_mode(parsed.value());
                    }
                }
                bool bool_value{false};
                if (extension_object.at_key("normalmap_encoding").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = normalmap_encoding_from_string(string_value); parsed.has_value()) {
                        material->set_normalmap_encoding(parsed.value());
                    }
                }
                const auto read_channel = [&extension_object, &material](const char* key, const erhe::property::Property<erhe::primitive::Texture_channel>& property) {
                    std::string_view channel_value;
                    if (extension_object.at_key(key).get_string().get(channel_value) == simdjson::SUCCESS) {
                        if (const std::optional<erhe::primitive::Texture_channel> parsed = texture_channel_from_string(channel_value); parsed.has_value()) {
                            material->set_value(property, parsed.value());
                        }
                    }
                };
                read_channel("metallic_channel",  erhe::primitive::Material::metallic_channel_property);
                read_channel("roughness_channel", erhe::primitive::Material::roughness_channel_property);
                read_channel("occlusion_channel", erhe::primitive::Material::occlusion_channel_property);
                if (extension_object.at_key("use_circular_brushed_metal").get_bool().get(bool_value) == simdjson::SUCCESS) {
                    material->set_use_circular_brushed_metal(bool_value);
                }
                // Legacy integer key from before texgen modes; 0..2 map to uv0..uv2.
                std::uint64_t uint_value{0};
                if (extension_object.at_key("circular_brushed_metal_tex_coord").get_uint64().get(uint_value) == simdjson::SUCCESS) {
                    if (uint_value <= 2) {
                        material->set_circular_brushed_metal_texgen_mode(static_cast<erhe::primitive::Texgen_mode>(uint_value));
                    }
                }
                if (extension_object.at_key("circular_brushed_metal_texgen_mode").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = texgen_mode_from_string(string_value); parsed.has_value()) {
                        material->set_circular_brushed_metal_texgen_mode(parsed.value());
                    }
                }
                if (extension_object.at_key("use_aniso_control").get_bool().get(bool_value) == simdjson::SUCCESS) {
                    material->set_use_aniso_control(bool_value);
                }
                // Per-slot texgen modes. uv0..uv2 ride the core texCoord
                // index (already applied when the samplers were parsed);
                // only non-UV modes are carried here, overriding it.
                const auto read_sampler_texgen = [&extension_object, &material](const char* key, const erhe::primitive::Material_texture_sampler& sampler) {
                    std::string_view texgen_value;
                    if (extension_object.at_key(key).get_string().get(texgen_value) == simdjson::SUCCESS) {
                        if (const auto parsed = texgen_mode_from_string(texgen_value); parsed.has_value()) {
                            material->set_slot_texgen_mode(sampler, parsed.value());
                        }
                    }
                };
                read_sampler_texgen("base_color_texgen_mode",         material->get_data().texture_samplers.base_color);
                read_sampler_texgen("metallic_roughness_texgen_mode", material->get_data().texture_samplers.metallic_roughness);
                read_sampler_texgen("normal_texgen_mode",             material->get_data().texture_samplers.normal);
                read_sampler_texgen("occlusion_texgen_mode",          material->get_data().texture_samplers.occlusion);
                read_sampler_texgen("emissive_texgen_mode",           material->get_data().texture_samplers.emissive);

                // Detail blend values (the slot texture was read before the parse).
                if (extension_object.at_key("detail_blend").get_bool().get(bool_value) == simdjson::SUCCESS) {
                    material->set_detail_blend(bool_value);
                }
                if (extension_object.at_key("detail_blend_weight_channel").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = texture_channel_from_string(string_value); parsed.has_value()) {
                        material->set_detail_blend_weight_channel(parsed.value());
                    }
                }
                if (extension_object.at_key("detail_blend_height_channel").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = texture_channel_from_string(string_value); parsed.has_value()) {
                        material->set_detail_blend_height_channel(parsed.value());
                    }
                }
                if (read_float(extension_object, "detail_blend_height_influence", float_value)) {
                    material->set_detail_blend_height_influence(float_value);
                }
                if (read_float(extension_object, "detail_blend_transition_width", float_value)) {
                    material->set_detail_blend_transition_width(float_value);
                }
                if (read_float(extension_object, "detail_blend_noise_amount", float_value)) {
                    material->set_detail_blend_noise_amount(float_value);
                }
                if (read_float(extension_object, "detail_blend_noise_scale", float_value)) {
                    material->set_detail_blend_noise_scale(float_value);
                }
                if (extension_object.at_key("detail_blend_noise_space").get_string().get(string_value) == simdjson::SUCCESS) {
                    if (const auto parsed = detail_blend_noise_space_from_string(string_value); parsed.has_value()) {
                        material->set_detail_blend_noise_space(parsed.value());
                    }
                }
            }
        }

        // Materials are elided AFTER their extension, not before it: a
        // material carries no "properties" map, and every ERHE_material
        // field is a native carrier (Property_flags::native_gltf), so a
        // value it writes that equals the default is not an authored one
        // either. What a styled material's native fields carry is its
        // EFFECTIVE value, so a value its style supplies still imports as
        // local; only an ERHE_material that carries the material's
        // complete local set can fix that
        // (doc/plans/gltf_properties_extension.md).
        {
            ERHE_PROFILE_SCOPE("elide default local material values");
            for (const std::shared_ptr<erhe::primitive::Material>& material : result.materials) {
                elide_default_valued_local_properties(material);
            }
        }
    }

    for (const auto& [extension_name, extension_json] : result.asset_extensions.entries) {
        if (extension_name == "ERHE_item_flags") {
            apply_item_flags_extension(extension_json, result);
        }
    }

    timer.end();
    if (timer.duration().has_value()) {
        log_gltf->info("glTF loaded {} in {}", arguments.path.string(), format_duration(timer.duration().value()));
    }

    return result;
}

} // anonymous namespace

auto scan_gltf(std::filesystem::path path) -> Gltf_scan
{
    ERHE_PROFILE_FUNCTION();

    erhe::time::Timer timer{"scan_gltf"};
    timer.begin();

    Gltf_scan result;

    // Streamed with the GLB BIN chunk skipped, as in parse_gltf: the scan
    // reads no buffer data.
    Gltf_file_stream   data{path};
    Skip_glb_bin_state skip_glb_bin_state{.glb_bin_length = data.get_glb_bin_length()};
    if (!data.is_open()) {
        const std::string error_message = fmt::format("glTF load error: cannot open '{}'", path.string());
        log_gltf->error(error_message);
        result.errors.push_back(error_message);
        return result;
    }

    constexpr auto extensions =
        fastgltf::Extensions::EXT_mesh_gpu_instancing             |
        fastgltf::Extensions::KHR_mesh_quantization               |
        fastgltf::Extensions::EXT_meshopt_compression             |
        fastgltf::Extensions::KHR_lights_punctual                 |
        fastgltf::Extensions::EXT_texture_webp                    |
        fastgltf::Extensions::KHR_texture_transform               |
        fastgltf::Extensions::KHR_texture_basisu                  |
        fastgltf::Extensions::MSFT_texture_dds                    |
        fastgltf::Extensions::KHR_materials_pbrSpecularGlossiness |
        fastgltf::Extensions::KHR_materials_specular              |
        fastgltf::Extensions::KHR_materials_ior                   |
        fastgltf::Extensions::KHR_materials_iridescence           |
        fastgltf::Extensions::KHR_materials_volume                |
        fastgltf::Extensions::KHR_materials_transmission          |
        fastgltf::Extensions::KHR_materials_diffuse_transmission  |
        fastgltf::Extensions::KHR_materials_clearcoat             |
        fastgltf::Extensions::KHR_materials_emissive_strength     |
        fastgltf::Extensions::KHR_materials_sheen                 |
        //fastgltf::Extensions::KHR_draco_mesh_compression          | TODO
        fastgltf::Extensions::KHR_implicit_shapes                 |
        fastgltf::Extensions::KHR_physics_rigid_bodies            |
        fastgltf::Extensions::KHR_materials_unlit;
    fastgltf::Parser fastgltf_parser{extensions};
    fastgltf_parser.setUserPointer(&skip_glb_bin_state);
    if (skip_glb_bin_state.glb_bin_length.has_value()) {
        fastgltf_parser.setBufferAllocationCallback(
            [](const std::uint64_t buffer_size, void* user_pointer) -> fastgltf::BufferInfo {
                return skip_glb_bin_map_callback(*static_cast<Skip_glb_bin_state*>(user_pointer), buffer_size);
            }
        );
    }
    fastgltf::Expected<fastgltf::Asset> asset_expected = fastgltf_parser.loadGltf(
        data,
        gltf_base_directory(path),
        fastgltf::Options::None
    );
    if (auto error = asset_expected.error(); error != fastgltf::Error::None) {
        const std::string error_message = fmt::format("glTF parse error: {}", fastgltf::getErrorMessage(error));
        log_gltf->error(error_message);
        result.errors.push_back(error_message);
        return result;
    }

    fastgltf::Asset* asset = asset_expected.get_if();
    if (asset == nullptr) {
        const std::string error_message = "asset nullptr";
        log_gltf->error(error_message);
        result.errors.push_back(error_message);
        return result;
    }

    // What is left out is told by the parse; a scan reads no buffer.
    const Gltf_check_result check_result = check_gltf(*asset, Gltf_check_arguments{});
    if (!check_result.errors.empty()) {
        result.errors = check_result.errors;
        log_gltf->error("glTF '{}' is refused: {}", erhe::file::to_string(path), result.errors.front());
        return result;
    }

    const auto resource_name = [&](
        std::string_view  name,
        std::string_view  resource_type,
        const std::size_t resource_index
    ) -> std::string
    {
        if (name.empty() || name.size() == 0) {
            return fmt::format("{}-{}-{}", path.filename().string(), resource_type, resource_index);
        }
        return std::string{name};
    };

    for (const auto& extension : asset->extensionsUsed) {
        result.extensions_used.push_back(std::string{extension.data(), extension.size()});
    }
    for (const auto& extension : asset->extensionsRequired) {
        result.extensions_required.push_back(std::string{extension.data(), extension.size()});
    }

    result.images.resize(asset->images.size());
    result.image_uids.resize(asset->images.size());
    for (std::size_t i = 0, end = asset->images.size(); i < end; ++i) {
        result.images[i]     = resource_name(asset->images[i].name, "image", i);
        result.image_uids[i] = std::string{asset->images[i].uid};
    }

    result.samplers.resize(asset->samplers.size());
    result.sampler_uids.resize(asset->samplers.size());
    for (std::size_t i = 0, end = asset->samplers.size(); i < end; ++i) {
        result.samplers[i]     = resource_name(asset->samplers[i].name, "sampler", i);
        result.sampler_uids[i] = std::string{asset->samplers[i].uid};
    }

    result.materials.resize(asset->materials.size());
    result.material_uids.resize(asset->materials.size());
    for (std::size_t i = 0, end = asset->materials.size(); i < end; ++i) {
        result.materials[i]     = resource_name(asset->materials[i].name, "material", i);
        result.material_uids[i] = std::string{asset->materials[i].uid};
    }

    result.cameras.resize(asset->cameras.size());
    result.camera_uids.resize(asset->cameras.size());
    for (std::size_t i = 0, end = asset->cameras.size(); i < end; ++i) {
        result.cameras[i]     = resource_name(asset->cameras[i].name, "camera", i);
        result.camera_uids[i] = std::string{asset->cameras[i].uid};
    }

    for (std::size_t i = 0, end = asset->lights.size(); i < end; ++i) {
        switch (asset->lights[i].type) {
            case fastgltf::LightType::Directional: {
                result.directional_lights.push_back(resource_name(asset->lights[i].name, "directional_light", result.directional_lights.size()));
                break;
            }
            case fastgltf::LightType::Point: {
                result.point_lights.push_back(resource_name(asset->lights[i].name, "point_light", result.point_lights.size()));
                break;
            }
            case fastgltf::LightType::Spot: {
                result.spot_lights.push_back(resource_name(asset->lights[i].name, "spot_light", result.spot_lights.size()));
                break;
            }
        }
    }

    result.meshes.resize(asset->meshes.size());
    result.mesh_uids.resize(asset->meshes.size());
    for (std::size_t i = 0, end = asset->meshes.size(); i < end; ++i) {
        result.meshes[i]    = resource_name(asset->meshes[i].name, "mesh", i);
        result.mesh_uids[i] = std::string{asset->meshes[i].uid};
    }

    result.nodes.resize(asset->nodes.size());
    result.node_uids.resize(asset->nodes.size());
    for (std::size_t i = 0, end = asset->nodes.size(); i < end; ++i) {
        result.nodes[i]     = resource_name(asset->nodes[i].name, "node", i);
        result.node_uids[i] = std::string{asset->nodes[i].uid};
    }

    result.skins.resize(asset->skins.size());
    result.skin_uids.resize(asset->skins.size());
    for (std::size_t i = 0, end = asset->skins.size(); i < end; ++i) {
        result.skins[i]     = resource_name(asset->skins[i].name, "skin", i);
        result.skin_uids[i] = std::string{asset->skins[i].uid};
    }

    result.animations.resize(asset->animations.size());
    result.animation_uids.resize(asset->animations.size());
    for (std::size_t i = 0, end = asset->animations.size(); i < end; ++i) {
        result.animations[i]     = resource_name(asset->animations[i].name, "animation", i);
        result.animation_uids[i] = std::string{asset->animations[i].uid};
    }

    result.scenes.resize(asset->scenes.size());
    result.scene_uids.resize(asset->scenes.size());
    for (std::size_t i = 0, end = asset->scenes.size(); i < end; ++i) {
        result.scenes[i]     = resource_name(asset->scenes[i].name, "scene", i);
        result.scene_uids[i] = std::string{asset->scenes[i].uid};
    }

    result.files.resize(asset->files.size());
    result.file_uids.resize(asset->files.size());
    for (std::size_t i = 0, end = asset->files.size(); i < end; ++i) {
        result.files[i]     = resource_name(asset->files[i].name, "file", i);
        result.file_uids[i] = std::string{asset->files[i].uid};
    }

    result.external_assets.resize(asset->externalAssets.size());
    result.external_asset_uids.resize(asset->externalAssets.size());
    for (std::size_t i = 0, end = asset->externalAssets.size(); i < end; ++i) {
        result.external_assets[i]     = resource_name(asset->externalAssets[i].name, "externalAsset", i);
        result.external_asset_uids[i] = std::string{asset->externalAssets[i].uid};
    }

    // Combined scene-space AABB from POSITION accessor min/max (required by
    // the glTF spec) transformed through the node hierarchy. Reads only the
    // JSON - buffer data is never touched, so this stays cheap for large
    // files. See the Gltf_scan::bounding_box declaration for limitations.
    {
        const auto bounds_component = [](const fastgltf::AccessorBoundsArray& bounds, const std::size_t i) -> float {
            return (bounds.type() == fastgltf::AccessorBoundsArray::BoundsType::float64)
                ? static_cast<float>(bounds.data<double>()[i])
                : static_cast<float>(bounds.data<std::int64_t>()[i]);
        };
        erhe::math::Aabb aabb{};
        const auto include_scene = [&](const std::size_t scene_index) {
            fastgltf::iterateSceneNodes(
                *asset,
                scene_index,
                fastgltf::math::fmat4x4{},
                [&](const fastgltf::Node& node, const fastgltf::math::fmat4x4& matrix) {
                    if (!node.meshIndex.has_value() || (node.meshIndex.value() >= asset->meshes.size())) {
                        return;
                    }
                    const fastgltf::Mesh& mesh = asset->meshes[node.meshIndex.value()];
                    for (const fastgltf::Primitive& primitive : mesh.primitives) {
                        const std::vector<fastgltf::Attribute>::const_iterator position_attribute = primitive.findAttribute("POSITION");
                        if (position_attribute == primitive.attributes.cend()) {
                            continue;
                        }
                        const fastgltf::Accessor& accessor = asset->accessors[position_attribute->accessorIndex];
                        if (!accessor.min || !accessor.max || (accessor.min->size() < 3) || (accessor.max->size() < 3)) {
                            continue;
                        }
                        const erhe::math::Aabb local_aabb{
                            .min = glm::vec3{bounds_component(*accessor.min, 0), bounds_component(*accessor.min, 1), bounds_component(*accessor.min, 2)},
                            .max = glm::vec3{bounds_component(*accessor.max, 0), bounds_component(*accessor.max, 1), bounds_component(*accessor.max, 2)}
                        };
                        const glm::mat4 world_from_node = glm::make_mat4x4(matrix.data()); // both column-major float 4x4
                        aabb.include(local_aabb.transformed_by(world_from_node));
                    }
                }
            );
        };
        if (!asset->scenes.empty()) {
            if (asset->defaultScene.has_value() && (asset->defaultScene.value() < asset->scenes.size())) {
                include_scene(asset->defaultScene.value());
            } else {
                for (std::size_t i = 0, end = asset->scenes.size(); i < end; ++i) {
                    include_scene(i);
                }
            }
        }
        if (aabb.is_valid_3d()) {
            result.bounding_box = aabb;
        }
    }

    timer.end();
    if (timer.duration().has_value()) {
        log_gltf->info("glTF scanned {} in {}", path.string(), format_duration(timer.duration().value()));
    }

    return result;
}

namespace {

// A JSON string literal of `text`.
void append_json_string(std::string& out, const std::string_view text)
{
    out += '"';
    for (const char c : text) {
        if ((c == '"') || (c == '\\')) {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += fmt::format("\\u{:04x}", static_cast<unsigned int>(static_cast<unsigned char>(c)));
        } else {
            out += c;
        }
    }
    out += '"';
}

// The shortest text that parses back to `value`, always read as a double.
void append_json_double(std::string& out, const double value)
{
    const std::string text = fmt::format("{}", value);
    out += text;
    if (text.find_first_of(".eEn") == std::string::npos) {
        out += ".0";
    }
}

// What an integer member of a prepared mesh data extension indexes.
enum class Mesh_item_index : unsigned int {
    none        = 0,
    buffer_view = 1,
    accessor    = 2
};

[[nodiscard]] auto get_mesh_item_index(const std::string_view extension_name, const std::string_view key) -> Mesh_item_index
{
    if (extension_name == "ERHE_mesh_topology") {
        return (key == "vertex_points") ? Mesh_item_index::buffer_view : Mesh_item_index::none;
    }
    if (extension_name == "ERHE_raytrace_bvh") {
        return ((key == "nodes") || (key == "primitive_ids")) ? Mesh_item_index::buffer_view : Mesh_item_index::none;
    }
    if (extension_name == "ERHE_mesh_lod") {
        return (key == "indices") ? Mesh_item_index::buffer_view : Mesh_item_index::none;
    }
    if (extension_name == "ERHE_gpu_vertex_streams") {
        if (key == "bufferView") {
            return Mesh_item_index::buffer_view;
        }
        return (key == "accessor") ? Mesh_item_index::accessor : Mesh_item_index::none;
    }
    return Mesh_item_index::none;
}

// Writes `element` as JSON, moving the indices get_mesh_item_index() names
// by view_base / accessor_base; false for a malformed index.
[[nodiscard]] auto append_mesh_item_json(
    std::string&                 out,
    const simdjson::dom::element element,
    const std::string_view       extension_name,
    const std::string_view       key,
    const std::size_t            view_base,
    const std::size_t            accessor_base
) -> bool
{
    switch (element.type()) {
        case simdjson::dom::element_type::ARRAY: {
            out += '[';
            bool first = true;
            const simdjson::dom::array array = element.get_array().value_unsafe();
            for (const simdjson::dom::element child : array) {
                if (!first) {
                    out += ',';
                }
                first = false;
                if (!append_mesh_item_json(out, child, extension_name, {}, view_base, accessor_base)) {
                    return false;
                }
            }
            out += ']';
            return true;
        }
        case simdjson::dom::element_type::OBJECT: {
            out += '{';
            bool first = true;
            const simdjson::dom::object object = element.get_object().value_unsafe();
            for (const simdjson::dom::key_value_pair field : object) {
                if (!first) {
                    out += ',';
                }
                first = false;
                append_json_string(out, field.key);
                out += ':';
                if (!append_mesh_item_json(out, field.value, extension_name, field.key, view_base, accessor_base)) {
                    return false;
                }
            }
            out += '}';
            return true;
        }
        case simdjson::dom::element_type::INT64:
        case simdjson::dom::element_type::UINT64: {
            const Mesh_item_index index_kind = get_mesh_item_index(extension_name, key);
            if (index_kind == Mesh_item_index::none) {
                out += (element.type() == simdjson::dom::element_type::INT64)
                    ? fmt::format("{}", element.get_int64().value_unsafe())
                    : fmt::format("{}", element.get_uint64().value_unsafe());
                return true;
            }
            std::uint64_t index{0};
            if (element.get_uint64().get(index) != simdjson::SUCCESS) {
                return false;
            }
            out += fmt::format("{}", index + ((index_kind == Mesh_item_index::buffer_view) ? view_base : accessor_base));
            return true;
        }
        case simdjson::dom::element_type::DOUBLE: {
            append_json_double(out, element.get_double().value_unsafe());
            return true;
        }
        case simdjson::dom::element_type::STRING: {
            append_json_string(out, element.get_string().value_unsafe());
            return true;
        }
        case simdjson::dom::element_type::BOOL: {
            out += element.get_bool().value_unsafe() ? "true" : "false";
            return true;
        }
        case simdjson::dom::element_type::NULL_VALUE: {
            out += "null";
            return true;
        }
        default: {
            return false;
        }
    }
}

// Accessor bounds as a JSON array: integers for int64 bounds, doubles otherwise.
void append_bounds_json(std::string& out, const fastgltf::AccessorBoundsArray& bounds)
{
    out += '[';
    for (std::size_t i = 0, end = bounds.size(); i < end; ++i) {
        if (i > 0) {
            out += ',';
        }
        if (bounds.isType<std::int64_t>()) {
            out += fmt::format("{}", bounds.get<std::int64_t>(i));
        } else {
            append_json_double(out, bounds.get<double>(i));
        }
    }
    out += ']';
}

// Reads bounds written by append_bounds_json(); nullopt for a malformed array.
[[nodiscard]] auto read_bounds_json(const simdjson::dom::array array) -> std::optional<fastgltf::AccessorBoundsArray>
{
    bool is_float = false;
    for (const simdjson::dom::element value : array) {
        if (value.type() == simdjson::dom::element_type::DOUBLE) {
            is_float = true;
        } else if ((value.type() != simdjson::dom::element_type::INT64) && (value.type() != simdjson::dom::element_type::UINT64)) {
            return std::nullopt;
        }
    }
    fastgltf::AccessorBoundsArray bounds{
        array.size(),
        is_float ? fastgltf::AccessorBoundsArray::BoundsType::float64 : fastgltf::AccessorBoundsArray::BoundsType::int64
    };
    std::size_t i = 0;
    for (const simdjson::dom::element value : array) {
        if (is_float) {
            bounds.set<double>(i, value.get_double().value_unsafe());
        } else {
            std::int64_t integer{0};
            if (value.get_int64().get(integer) != simdjson::SUCCESS) {
                return std::nullopt;
            }
            bounds.set<std::int64_t>(i, integer);
        }
        ++i;
    }
    return bounds;
}

} // anonymous namespace

// Where write_prepared_primitive() puts the prepared BVH: in the primitive's
// ERHE_raytrace_bvh, or nowhere (a mesh item; the BVH is an item of its own).
enum class Prepared_bvh_write : unsigned int {
    extension = 0,
    omitted
};

// The per-primitive part of the exporter, shared with write_mesh_item()
// (doc/erhe/gltf.md "Mesh items").
class Gltf_primitive_writer
{
public:
    explicit Gltf_primitive_writer(const Gltf_gpu_vertex_formats* gpu_vertex_formats)
        : m_gpu_vertex_formats{gpu_vertex_formats}
    {
    }

    class Export_entry
    {
    public:
        std::size_t                      index_buffer;
        std::size_t                      index_buffer_view;
        std::size_t                      index_buffer_accessor;
        std::size_t                      vertex_buffer;
        std::size_t                      vertex_buffer_view;
        std::vector<fastgltf::Attribute> attributes;
        // ERHE_geometry extension members for geometry-normative primitives
        // (empty for triangle-soup primitives).
        std::string                      erhe_geometry_extension;
        // ERHE_mesh_optimized / ERHE_mesh_topology / ERHE_raytrace_bvh
        // members of a prepared soup primitive (empty otherwise).
        std::string                      prepared_extensions;
        // Written from the shape's retained prepared core: the accessors
        // hold the shape's soup as it is.
        bool                             retained_core{false};
        // Written as a raw soup: the shape's soup, or its authoring soup.
        bool                             raw_soup{false};
    };
    void add_index_data_source(
        Export_entry&              entry,
        std::size_t                vertex_count, 
        std::size_t                index_count, 
        std::span<const std::byte> index_data_source
    )
    {
        const std::size_t index_data_size = index_count * sizeof(uint32_t);

        entry.index_buffer = m_gltf_asset.buffers.size();
        {
            fastgltf::Buffer gltf_index_buffer{
                .byteLength = index_data_size,
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{index_data_source.begin(), index_data_source.end()},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(gltf_index_buffer));
        }

        entry.index_buffer_view = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = entry.index_buffer;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = index_data_size;
            buffer_view.target      = fastgltf::BufferTarget::ElementArrayBuffer;
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }

        fastgltf::AccessorBoundsArray min_value{1, fastgltf::AccessorBoundsArray::BoundsType::int64};
        fastgltf::AccessorBoundsArray max_value{1, fastgltf::AccessorBoundsArray::BoundsType::int64};
        max_value.set<std::int64_t>(0, static_cast<std::int64_t>(vertex_count - 1));
        min_value.set<std::int64_t>(0, 0);
        fastgltf::Accessor indices_accessor{
            .byteOffset      = 0,
            .count           = index_count,
            .normalized      = false,
            .type            = fastgltf::AccessorType::Scalar,
            .componentType   = fastgltf::ComponentType::UnsignedInt,
            .max             = {},
            .min             = {},
            .bufferViewIndex = entry.index_buffer_view,
            .sparse          = {},
            .name            = "indices"
        };
        indices_accessor.max = std::move(max_value);
        indices_accessor.min = std::move(min_value);
        entry.index_buffer_accessor = m_gltf_asset.accessors.size();
        m_gltf_asset.accessors.emplace_back(std::move(indices_accessor));
    }
    void add_index_data_source(Export_entry& entry, size_t vertex_count, const std::vector<uint32_t>& index_data_source)
    {
        const std::byte* const index_data      = reinterpret_cast<const std::byte*>(index_data_source.data());
        const std::size_t      index_count     = index_data_source.size();
        const std::size_t      index_data_size = index_count * sizeof(uint32_t);
        add_index_data_source(entry, vertex_count, index_count, std::span<const std::byte>(index_data, index_data_size));
    }
    void add_vertex_data_source(
        Export_entry&                          entry,
        std::size_t                            vertex_count,
        const erhe::dataformat::Vertex_format& vertex_format,
        std::span<const std::byte>             vertex_data_source
    )
    {
        entry.vertex_buffer = m_gltf_asset.buffers.size();
        {
            fastgltf::Buffer gltf_vertex_buffer{
                .byteLength = vertex_data_source.size_bytes(),
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{vertex_data_source.begin(), vertex_data_source.end()},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(gltf_vertex_buffer));
        }

        entry.vertex_buffer_view = m_gltf_asset.bufferViews.size();

        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = entry.vertex_buffer;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = vertex_data_source.size_bytes();
            buffer_view.byteStride  = vertex_format.streams.front().stride,
            buffer_view.target      = fastgltf::BufferTarget::ArrayBuffer;
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }

        const std::vector<erhe::dataformat::Attribute_stream>& erhe_attributes = vertex_format.get_attributes();
        for (const erhe::dataformat::Attribute_stream& erhe_attribute : erhe_attributes) {
            ERHE_VERIFY(erhe_attribute.attribute != nullptr);
            ERHE_VERIFY(erhe_attribute.stream != nullptr);
            const std::string attribute_name = vertex_attribute_usage_from_erhe(*erhe_attribute.attribute);
            if (attribute_name.empty()) {
                continue; // TODO export erhe-specific non-standard attributes?
            }

            // Scan for attribute min and max
            const std::size_t dimension = get_component_count(erhe_attribute.attribute->format);
            fastgltf::AccessorBoundsArray min_value{dimension, fastgltf::AccessorBoundsArray::BoundsType::float64};
            fastgltf::AccessorBoundsArray max_value{dimension, fastgltf::AccessorBoundsArray::BoundsType::float64};

            for (size_t c = 0; c < dimension; ++c) {
                max_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::lowest()));
                min_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::max()));
            }

            const std::byte* attribute_base_ = vertex_data_source.data() + erhe_attribute.attribute->offset;
            const std::uint8_t* attribute_base = reinterpret_cast<const std::uint8_t*>(attribute_base_);
            for (size_t i = 0; i < vertex_count; ++i) {
                float v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                const std::uint8_t* src = attribute_base + erhe_attribute.stream->stride * i;
                std::uint8_t* dst = reinterpret_cast<std::uint8_t*>(&v[0]);
                erhe::dataformat::convert(
                    src, erhe_attribute.attribute->format,
                    dst, erhe::dataformat::Format::format_32_vec4_float, 
                    1.0f
                );
                for (std::size_t c = 0; c < dimension; ++c) {
                    min_value.set<double>(c, std::min(min_value.get<double>(c), static_cast<double>(v[c])));
                    max_value.set<double>(c, std::max(max_value.get<double>(c), static_cast<double>(v[c])));
                }
            }
            fastgltf::Accessor accessor{
                .byteOffset      = erhe_attribute.attribute->offset,
                .count           = vertex_count,
                .normalized      = get_normalized    (erhe_attribute.attribute->format),
                .type            = get_accessor_type (erhe_attribute.attribute->format),
                .componentType   = get_component_type(erhe_attribute.attribute->format),
                .max             = {},
                .min             = {},
                .bufferViewIndex = entry.vertex_buffer_view,
                .sparse          = {},
                .name            = std::string{attribute_name}
            };
            accessor.max = std::move(max_value);
            accessor.min = std::move(min_value);
            const size_t accessor_index = m_gltf_asset.accessors.size();
            m_gltf_asset.accessors.emplace_back(std::move(accessor));
            std::string gltf_attribute_name{attribute_name};
            entry.attributes.emplace_back(gltf_attribute_name, accessor_index);
        }
    }
    void add_vertex_data_source(
        Export_entry&                          entry,
        std::size_t                            vertex_count,
        const erhe::dataformat::Vertex_format& vertex_format,
        const std::vector<uint8_t>&            vertex_data_source
    )
    {
        const std::byte*  vertex_data      = reinterpret_cast<const std::byte*>(vertex_data_source.data());
        const std::size_t vertex_data_size = vertex_data_source.size();
        add_vertex_data_source(entry, vertex_count, vertex_format, std::span<const std::byte>(vertex_data, vertex_data_size));
    }

    // The packed GPU vertex streams of one prepared core, both variants.
    class Gpu_stream_pack
    {
    public:
        const erhe::dataformat::Vertex_format* base_format     {nullptr};
        const erhe::dataformat::Vertex_format* optimized_format{nullptr};
        erhe::primitive::Packed_vertex_streams base;
        erhe::primitive::Packed_vertex_streams optimized;
    };

    // The prepared core as the primitive's accessors, plus the members of the
    // three extensions (doc/erhe/gltf.md "Mesh items",
    // ERHE_mesh_topology.md, ERHE_raytrace_bvh.md) with their raw bufferViews.
    // A view over one packed GPU vertex stream: its own buffer, byteStride.
    [[nodiscard]] auto add_stream_view(std::vector<uint8_t>&& bytes, const std::size_t stride) -> std::size_t
    {
        const std::size_t byte_length  = bytes.size();
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        {
            const std::byte* begin = reinterpret_cast<const std::byte*>(bytes.data());
            fastgltf::Buffer buffer{
                .byteLength = byte_length,
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{begin, begin + byte_length},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(buffer));
        }
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        fastgltf::BufferView buffer_view{};
        buffer_view.bufferIndex = buffer_index;
        buffer_view.byteOffset  = 0;
        buffer_view.byteLength  = byte_length;
        buffer_view.byteStride  = stride;
        buffer_view.target      = fastgltf::BufferTarget::ArrayBuffer;
        m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        return buffer_view_index;
    }

    enum class Accessor_bounds : unsigned int { none, min_max };

    // One accessor over a GPU stream view, with min / max when asked.
    [[nodiscard]] auto add_stream_accessor(
        const std::size_t                       view_index,
        const erhe::dataformat::Vertex_attribute& attribute,
        const std::size_t                       stride,
        const std::size_t                       vertex_count,
        const std::vector<uint8_t>&             stream_bytes,
        const Accessor_bounds                   bounds
    ) -> std::size_t
    {
        fastgltf::Accessor accessor{
            .byteOffset      = attribute.offset,
            .count           = vertex_count,
            .normalized      = get_normalized    (attribute.format),
            .type            = get_accessor_type (attribute.format),
            .componentType   = get_component_type(attribute.format),
            .max             = {},
            .min             = {},
            .bufferViewIndex = view_index,
            .sparse          = {},
            .name            = {} // unnamed: keeps the JSON (parsed whole at load) small
        };
        if (bounds == Accessor_bounds::min_max) {
            const std::size_t dimension = get_component_count(attribute.format);
            fastgltf::AccessorBoundsArray min_value{dimension, fastgltf::AccessorBoundsArray::BoundsType::float64};
            fastgltf::AccessorBoundsArray max_value{dimension, fastgltf::AccessorBoundsArray::BoundsType::float64};
            for (std::size_t c = 0; c < dimension; ++c) {
                max_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::lowest()));
                min_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::max()));
            }
            for (std::size_t i = 0; i < vertex_count; ++i) {
                float v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                erhe::dataformat::convert(
                    stream_bytes.data() + (i * stride) + attribute.offset, attribute.format,
                    &v[0], erhe::dataformat::Format::format_32_vec4_float,
                    1.0f
                );
                for (std::size_t c = 0; c < dimension; ++c) {
                    min_value.set<double>(c, std::min(min_value.get<double>(c), static_cast<double>(v[c])));
                    max_value.set<double>(c, std::max(max_value.get<double>(c), static_cast<double>(v[c])));
                }
            }
            accessor.max = std::move(max_value);
            accessor.min = std::move(min_value);
        }
        const std::size_t accessor_index = m_gltf_asset.accessors.size();
        m_gltf_asset.accessors.emplace_back(std::move(accessor));
        return accessor_index;
    }

    // The ERHE_gpu_vertex_streams name of an optimized-layout attribute;
    // empty for one the extension does not name.
    [[nodiscard]] static auto gpu_stream_attribute_name(const erhe::dataformat::Vertex_attribute& attribute) -> std::string
    {
        using usage = erhe::dataformat::Vertex_attribute_usage;
        switch (attribute.usage_type) {
            case usage::position:      return (attribute.usage_index == 0) ? std::string{"POSITION"} : std::string{};
            case usage::tangent:       return (attribute.format == erhe::dataformat::Format::format_16_vec4_sint) ? std::string{"_TBN_QUATERNION"} : std::string{"TANGENT"};
            case usage::tex_coord:     return fmt::format("TEXCOORD_{}", attribute.usage_index);
            case usage::color:         return fmt::format("COLOR_{}", attribute.usage_index);
            case usage::joint_indices: return fmt::format("JOINTS_{}", attribute.usage_index);
            case usage::joint_weights: return (attribute.format == erhe::dataformat::Format::format_16_vec3_unorm) ? std::string{"_WEIGHTS_IMPLICIT"} : fmt::format("WEIGHTS_{}", attribute.usage_index);
            case usage::normal:        return (attribute.usage_index == 0) ? std::string{"NORMAL"} : std::string{};
            default:                   return {};
        }
    }

    [[nodiscard]] static auto is_all_zero(const std::vector<uint8_t>& bytes) -> bool
    {
        return std::all_of(bytes.begin(), bytes.end(), [](const uint8_t value) { return value == 0; });
    }

    // Packs one prepared core into the layouts (thread-safe: run by the
    // parallel preparation); nullopt when the layouts cannot express it (the
    // plain core is written then).
    [[nodiscard]] static auto pack_gpu_vertex_streams(const Gltf_gpu_vertex_formats& formats, const erhe::primitive::Triangle_soup& core) -> std::optional<Gpu_stream_pack>
    {
        ERHE_PROFILE_FUNCTION();
        if (formats.index_type != erhe::dataformat::Format::format_32_scalar_uint) {
            return std::nullopt; // the core indices are UNSIGNED_INT
        }
        const bool skinned = core.vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::joint_indices, 0).attribute != nullptr;
        const erhe::dataformat::Vertex_format* base_format      = skinned ? formats.base_skinned      : formats.base;
        const erhe::dataformat::Vertex_format* optimized_format = skinned ? formats.optimized_skinned : formats.optimized;
        if ((base_format == nullptr) || (optimized_format == nullptr)) {
            return std::nullopt;
        }
        // Every core attribute must be a base layout attribute (it becomes a
        // core accessor over the base stream).
        for (const erhe::dataformat::Attribute_stream& attribute : core.vertex_format.get_attributes()) {
            const erhe::dataformat::Attribute_stream base_attribute = base_format->find_attribute(attribute.attribute->usage_type, static_cast<unsigned int>(attribute.attribute->usage_index));
            if ((base_attribute.attribute == nullptr) || vertex_attribute_usage_from_erhe(*attribute.attribute).empty()) {
                return std::nullopt;
            }
        }
        std::optional<erhe::primitive::Packed_vertex_streams> base      = erhe::primitive::pack_triangle_soup_streams(core, *base_format,      formats.index_type);
        std::optional<erhe::primitive::Packed_vertex_streams> optimized = erhe::primitive::pack_triangle_soup_streams(core, *optimized_format, formats.index_type);
        if (!base.has_value() || !optimized.has_value()) {
            return std::nullopt;
        }
        std::vector<bool> base_zero(base_format->streams.size());
        for (std::size_t i = 0; i < base_zero.size(); ++i) {
            base_zero[i] = is_all_zero(base->streams[i]);
        }
        for (const erhe::dataformat::Attribute_stream& attribute : core.vertex_format.get_attributes()) {
            const erhe::dataformat::Attribute_stream base_attribute = base_format->find_attribute(attribute.attribute->usage_type, static_cast<unsigned int>(attribute.attribute->usage_index));
            if (base_zero[static_cast<std::size_t>(base_attribute.stream - base_format->streams.data())]) {
                return std::nullopt; // a core attribute must be stored
            }
        }
        return Gpu_stream_pack{
            .base_format      = base_format,
            .optimized_format = optimized_format,
            .base             = std::move(base.value()),
            .optimized        = std::move(optimized.value())
        };
    }

    // GPU-ready vertex streams of one prepared core (ERHE_gpu_vertex_streams):
    // writes the index accessor, the base streams as the core accessors and
    // the optimized streams of `pack`, and returns the extension members.
    [[nodiscard]] auto write_gpu_vertex_streams(Export_entry& entry, const erhe::primitive::Triangle_soup& core, Gpu_stream_pack& pack) -> std::string
    {
        const Gltf_gpu_vertex_formats&               formats          = *m_gpu_vertex_formats;
        const erhe::dataformat::Vertex_format* const base_format      = pack.base_format;
        const erhe::dataformat::Vertex_format* const optimized_format = pack.optimized_format;
        erhe::primitive::Packed_vertex_streams* const base      = &pack.base;
        erhe::primitive::Packed_vertex_streams* const optimized = &pack.optimized;
        const std::size_t vertex_count = core.get_vertex_count();

        add_index_data_source(entry, vertex_count, core.index_data);

        const auto write_streams = [this](
            const erhe::dataformat::Vertex_format& format,
            std::vector<std::vector<uint8_t>>&      streams,
            std::vector<std::optional<std::size_t>>& out_views
        ) -> std::string
        {
            std::string json;
            for (std::size_t i = 0, end = format.streams.size(); i < end; ++i) {
                const std::size_t stride = format.streams[i].stride;
                if (i > 0) {
                    json += ',';
                }
                if (is_all_zero(streams[i])) {
                    out_views.push_back(std::nullopt);
                    json += fmt::format("{{\"fill\":\"zero\",\"byteStride\":{}}}", stride);
                } else {
                    // Keep the bytes for the accessors' bounds.
                    std::vector<uint8_t> copy = streams[i];
                    const std::size_t view = add_stream_view(std::move(copy), stride);
                    out_views.push_back(view);
                    json += fmt::format("{{\"bufferView\":{}}}", view);
                }
            }
            return json;
        };

        // Base: the stored streams are the core accessors' views.
        std::vector<std::optional<std::size_t>> base_views;
        const std::string base_streams_json = write_streams(*base_format, base->streams, base_views);
        for (const erhe::dataformat::Attribute_stream& attribute : core.vertex_format.get_attributes()) {
            const erhe::dataformat::Attribute_stream base_attribute = base_format->find_attribute(attribute.attribute->usage_type, static_cast<unsigned int>(attribute.attribute->usage_index));
            const std::size_t stream_index = static_cast<std::size_t>(base_attribute.stream - base_format->streams.data());
            const std::string name         = vertex_attribute_usage_from_erhe(*attribute.attribute);
            const std::size_t accessor     = add_stream_accessor(
                base_views[stream_index].value(), *base_attribute.attribute, base_attribute.stream->stride, vertex_count,
                base->streams[stream_index],
                // glTF requires min / max on POSITION only.
                (name == "POSITION") ? Accessor_bounds::min_max : Accessor_bounds::none
            );
            entry.attributes.emplace_back(std::string{name}, accessor);
        }

        // Optimized: named by the extension only.
        std::vector<std::optional<std::size_t>> optimized_views;
        const std::string optimized_streams_json = write_streams(*optimized_format, optimized->streams, optimized_views);
        std::string attributes_json;
        // Hexadecimal floats: the loader reads the affines back bit for bit.
        const auto vec_json = [](const glm::vec4& v, const std::size_t first, const std::size_t count) -> std::string {
            std::string text = "[";
            for (std::size_t c = 0; c < count; ++c) {
                text += fmt::format("{}\"{:a}\"", (c > 0) ? "," : "", v[static_cast<glm::length_t>(first + c)]);
            }
            return text + "]";
        };
        for (std::size_t stream_index = 0, end = optimized_format->streams.size(); stream_index < end; ++stream_index) {
            if (!optimized_views[stream_index].has_value()) {
                continue;
            }
            const erhe::dataformat::Vertex_stream& stream = optimized_format->streams[stream_index];
            for (const erhe::dataformat::Vertex_attribute& attribute : stream.attributes) {
                const std::string name = gpu_stream_attribute_name(attribute);
                if (name.empty()) {
                    continue;
                }
                const std::size_t accessor = add_stream_accessor(
                    optimized_views[stream_index].value(), attribute, stream.stride, vertex_count,
                    optimized->streams[stream_index], Accessor_bounds::none
                );
                std::string affine;
                if (name == "POSITION") {
                    affine = fmt::format(",\"scale\":{},\"offset\":{}", vec_json(optimized->position_quantization.scale, 0, 3), vec_json(optimized->position_quantization.offset, 0, 3));
                } else if ((name == "TEXCOORD_0") || (name == "TEXCOORD_1")) {
                    const std::size_t first = (name == "TEXCOORD_0") ? 0 : 2;
                    affine = fmt::format(",\"scale\":{},\"offset\":{}", vec_json(optimized->texcoord_quantization.scale, first, 2), vec_json(optimized->texcoord_quantization.offset, first, 2));
                }
                attributes_json += fmt::format("{}\"{}\":{{\"accessor\":{}{}}}", attributes_json.empty() ? "" : ",", name, accessor, affine);
            }
        }
        m_uses_gpu_vertex_streams = true;
        return fmt::format(
            ",\"ERHE_gpu_vertex_streams\":{{\"version\":1,\"encoding_version\":{},\"variants\":["
            "{{\"role\":\"base\",\"signature\":\"{}\",\"streams\":[{}]}},"
            "{{\"role\":\"optimized\",\"signature\":\"{}\",\"streams\":[{}],\"attributes\":{{{}}}}}]}}",
            formats.encoding_version,
            erhe::dataformat::get_vertex_format_signature(*base_format), base_streams_json,
            erhe::dataformat::get_vertex_format_signature(*optimized_format), optimized_streams_json, attributes_json
        );
    }

    void write_prepared_primitive(
        Export_entry&                                     entry,
        const erhe::primitive::Prepared_primitive_export& prepared,
        std::optional<Gpu_stream_pack>&                   gpu_stream_pack,
        const Prepared_bvh_write                          bvh_write
    )
    {
        const erhe::primitive::Triangle_soup& core = erhe::primitive::get_export_core(prepared);
        std::optional<std::string> gpu_streams_members;
        if (m_gpu_vertex_formats != nullptr) {
            if (gpu_stream_pack.has_value()) {
                gpu_streams_members = write_gpu_vertex_streams(entry, core, gpu_stream_pack.value());
            }
            if (gpu_streams_members.has_value()) {
                ++m_prepared_statistics.gpu_vertex_stream_count;
            } else {
                ++m_prepared_statistics.gpu_vertex_stream_skipped;
            }
        }
        if (!gpu_streams_members.has_value()) {
            add_index_data_source(entry, core.get_vertex_count(), core.index_data);
            add_vertex_data_source(entry, core.get_vertex_count(), core.vertex_format, core.vertex_data);
        }

        std::string passes = "\"weld_bitwise\"";
        if (prepared.options.vertex_cache) {
            passes += ",\"vertex_cache\"";
        }
        if (prepared.options.overdraw) {
            passes += ",\"overdraw\"";
        }
        if (prepared.options.vertex_fetch) {
            passes += ",\"vertex_fetch\"";
        }
        const glm::vec3& center = prepared.bounding_sphere.center;
        std::string members = fmt::format(
            "\"ERHE_mesh_optimized\":{{\"version\":1,\"passes\":[{}]{},\"content_hash\":\"{:016x}\","
            "\"bounding_sphere\":{{\"center\":[{},{},{}],\"radius\":{}}}{}}}",
            passes,
            prepared.options.overdraw ? fmt::format(",\"overdraw_threshold\":{}", prepared.options.overdraw_threshold) : std::string{},
            prepared.content_hash,
            center.x, center.y, center.z, prepared.bounding_sphere.radius,
            (prepared.pieces.has_value() && !prepared.pieces->is_empty()) ? write_mesh_pieces(prepared.pieces.value()) : std::string{}
        );

        const std::span<const uint32_t> vertex_points{prepared.vertex_points};
        const std::size_t vertex_points_view = add_raw_buffer_view(std::as_bytes(vertex_points));
        members += fmt::format(
            ",\"ERHE_mesh_topology\":{{\"version\":1,\"point_count\":{},\"vertex_points\":{}}}",
            prepared.point_count, vertex_points_view
        );

        if (prepared.bvh.has_value() && (bvh_write == Prepared_bvh_write::extension)) {
            members += ",\"ERHE_raytrace_bvh\":" + write_raytrace_bvh(prepared.bvh.value());
            m_uses_raytrace_bvh = true;
        }
        if (gpu_streams_members.has_value()) {
            members += gpu_streams_members.value();
        }
        if (prepared.lod.has_value()) {
            members += ",\"ERHE_mesh_lod\":" + write_mesh_lod(prepared.lod.value());
            m_uses_mesh_lod = true;
        }
        entry.prepared_extensions = std::move(members);
        m_uses_mesh_optimized     = true;
    }

    // The `pieces` member of ERHE_mesh_optimized (doc/erhe/gltf.md "Mesh
    // items", doc/erhe/primitive.md "Pieces"): the boxes as six hexadecimal
    // floats per piece (min xyz, max xyz) and the spans as first index and
    // index count pairs, level-major.
    [[nodiscard]] static auto write_mesh_pieces(const erhe::primitive::Mesh_pieces& pieces) -> std::string
    {
        std::string boxes;
        for (const erhe::math::Aabb& box : pieces.bounding_boxes) {
            boxes += fmt::format(
                "{}\"{:a}\",\"{:a}\",\"{:a}\",\"{:a}\",\"{:a}\",\"{:a}\"",
                boxes.empty() ? "" : ",", box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z
            );
        }
        std::string spans;
        for (const erhe::primitive::Piece_span& span : pieces.spans) {
            spans += fmt::format("{}{},{}", spans.empty() ? "" : ",", span.first_index, span.index_count);
        }
        return fmt::format(
            ",\"pieces\":{{\"max_extent\":\"{:a}\",\"level_count\":{},\"boxes\":[{}],\"spans\":[{}]}}",
            pieces.max_extent, pieces.level_count, boxes, spans
        );
    }

    // The ERHE_raytrace_bvh JSON value of a BVH, its nodes and primitive ids in raw bufferViews.
    [[nodiscard]] auto write_raytrace_bvh(const erhe::raytrace::Prebuilt_bvh& bvh) -> std::string
    {
        const std::size_t nodes_view         = add_raw_buffer_view(erhe::raytrace::get_prebuilt_bvh_node_bytes(bvh));
        const std::size_t primitive_ids_view = add_raw_buffer_view(std::as_bytes(std::span<const uint32_t>{bvh.primitive_ids}));
        return fmt::format(
            "{{\"version\":1,\"triangle_hash\":\"{:016x}\",\"triangle_count\":{},"
            "\"builds\":[{{\"backend\":\"{}\",\"library\":\"{}\",\"quality\":\"{}\",\"node_count\":{},\"nodes\":{},\"primitive_ids\":{}}}]}}",
            bvh.triangle_hash, bvh.triangle_count,
            json_escape(bvh.backend), json_escape(bvh.library), erhe::raytrace::c_str(bvh.quality),
            erhe::raytrace::get_prebuilt_bvh_node_bytes(bvh).size() / erhe::raytrace::get_prebuilt_bvh_node_record_size(bvh.backend), nodes_view, primitive_ids_view
        );
    }

    // The ERHE_mesh_lod JSON value of a chain (doc/gltf_extensions/ERHE_mesh_lod.md),
    // its indices in a raw bufferView; floats as hexadecimal literals, exact
    // to the bit.
    [[nodiscard]] auto write_mesh_lod(const erhe::primitive::Stored_lod_chain& lod) -> std::string
    {
        const std::size_t indices_view = add_raw_buffer_view(std::as_bytes(std::span<const uint32_t>{lod.chain.indices}));
        const erhe::primitive::Lod_settings& settings = lod.settings;
        std::string levels;
        for (const erhe::primitive::Lod_chain_indices::Level& level : lod.chain.levels) {
            levels += fmt::format("{}{{\"index_count\":{},\"error\":\"{:a}\"}}", levels.empty() ? "" : ",", level.index_count, level.error);
        }
        return fmt::format(
            "{{\"version\":1,\"indices\":{},\"levels\":[{}],\"settings\":{{"
            "\"level_count\":{},\"ratio\":\"{:a}\",\"attributes\":\"{}\",\"normal_weight\":\"{:a}\",\"color_weight\":\"{:a}\","
            "\"border\":\"{}\",\"seams\":\"{}\",\"fallback\":\"{}\",\"normal_merge_angle\":\"{:a}\"}}}}",
            indices_view, levels,
            settings.level_count, settings.ratio,
            (settings.attributes == erhe::primitive::Lod_attributes::positions_only) ? "positions_only" : "normals_and_colors",
            settings.normal_weight, settings.color_weight,
            (settings.border   == erhe::primitive::Lod_border::free)       ? "free"       : "locked",
            (settings.seams    == erhe::primitive::Lod_seams::permissive)  ? "permissive" : "keep",
            (settings.fallback == erhe::primitive::Lod_fallback::sloppy)   ? "sloppy"     : "none",
            settings.normal_merge_angle
        );
    }

    // The ERHE_mesh_lod JSON value of a LOD request alone (the "Request"
    // form of doc/gltf_extensions/ERHE_mesh_lod.md): a raw soup carries no chain.
    [[nodiscard]] static auto write_mesh_lod_request(const erhe::primitive::Lod_settings& settings) -> std::string
    {
        return fmt::format(
            "{{\"version\":1,\"settings\":{{"
            "\"level_count\":{},\"ratio\":\"{:a}\",\"attributes\":\"{}\",\"normal_weight\":\"{:a}\",\"color_weight\":\"{:a}\","
            "\"border\":\"{}\",\"seams\":\"{}\",\"fallback\":\"{}\",\"normal_merge_angle\":\"{:a}\"}}}}",
            settings.level_count, settings.ratio,
            (settings.attributes == erhe::primitive::Lod_attributes::positions_only) ? "positions_only" : "normals_and_colors",
            settings.normal_weight, settings.color_weight,
            (settings.border   == erhe::primitive::Lod_border::free)       ? "free"       : "locked",
            (settings.seams    == erhe::primitive::Lod_seams::permissive)  ? "permissive" : "keep",
            (settings.fallback == erhe::primitive::Lod_fallback::sloppy)   ? "sloppy"     : "none",
            settings.normal_merge_angle
        );
    }

    // Appends a raw buffer view (no accessor) holding a geogram attribute
    // store dump for the ERHE_geometry extension.
    [[nodiscard]] auto add_raw_buffer_view(const std::span<const std::byte> bytes) -> std::size_t
    {
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        {
            fastgltf::Buffer buffer{
                .byteLength = bytes.size(),
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{bytes.begin(), bytes.end()},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(buffer));
        }
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = buffer_index;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = bytes.size();
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }
        return buffer_view_index;
    }

    [[nodiscard]] static auto json_escape(const std::string& in) -> std::string
    {
        std::string out;
        out.reserve(in.size());
        for (const char c : in) {
            if ((c == '"') || (c == '\\')) {
                out += '\\';
            }
            out += c;
        }
        return out;
    }

    // ERHE_pvs members before column_identities (doc/erhe/gltf.md "PVS items"), without braces.
    [[nodiscard]] static auto make_pvs_header_members(const erhe::scene::Pvs_database& database, const std::size_t bit_word_count) -> std::string
    {
        const erhe::scene::Pvs_header&          header     = database.get_header();
        const erhe::scene::Pvs_bake_parameters& parameters = header.bake_parameters;
        return fmt::format(
            "\"version\":{},\"scene_id\":\"{}\",\"grid_origin\":[\"{:a}\",\"{:a}\",\"{:a}\"],\"cell_size\":\"{:a}\","
            "\"cell_counts\":[{},{},{}],\"page_size\":{},\"column_count\":{},\"bit_word_count\":{},"
            "\"bake\":{{\"method\":\"{}\",\"face_resolution\":{},\"tile_size\":{},\"layer_count\":{},\"face_fov\":\"{:a}\","
            "\"samples_per_face\":{},\"silhouette_tests\":{},\"duration_seconds\":\"{:a}\"}}",
            header.version, json_escape(header.scene_id),
            header.grid_origin.x, header.grid_origin.y, header.grid_origin.z, header.cell_size,
            header.cell_counts.x, header.cell_counts.y, header.cell_counts.z, header.page_size,
            database.get_columns().size(), bit_word_count,
            erhe::scene::c_str(parameters.method),
            parameters.face_resolution, parameters.tile_size, parameters.layer_count, parameters.face_fov,
            parameters.samples_per_face, parameters.silhouette_tests ? "true" : "false", header.bake_duration_seconds
        );
    }

    // The ERHE_pvs columns payload: per column its transform, bounds and transform_hash.
    [[nodiscard]] static auto make_pvs_column_bytes(const std::vector<erhe::scene::Pvs_column>& columns) -> std::vector<std::byte>
    {
        constexpr std::size_t column_record_size = (18 * sizeof(float)) + sizeof(uint64_t);
        std::vector<std::byte> column_bytes(column_record_size * columns.size());
        for (std::size_t i = 0, end = columns.size(); i < end; ++i) {
            std::byte* record = column_bytes.data() + (i * column_record_size);
            std::memcpy(record,                         columns[i].world_transform.data(), 12 * sizeof(float));
            std::memcpy(record + (12 * sizeof(float)),  columns[i].world_bounds.data(),    6 * sizeof(float));
            std::memcpy(record + (18 * sizeof(float)), &columns[i].transform_hash,         sizeof(uint64_t));
        }
        return column_bytes;
    }


    // Folds the in-memory buffers into one (4-byte aligned) and repoints the
    // views; named buffers (mesh items) follow it.
    static void combine_memory_buffers(fastgltf::Asset& asset)
    {
        const std::size_t buffer_count = asset.buffers.size();
        bool has_memory_buffer = false;
        for (const fastgltf::Buffer& buffer : asset.buffers) {
            has_memory_buffer = has_memory_buffer || std::holds_alternative<fastgltf::sources::Vector>(buffer.data);
        }
        fastgltf::sources::Vector     combined_buffer;
        std::vector<fastgltf::Buffer> named_buffers;
        std::vector<std::size_t>      buffer_indices(buffer_count, 0);
        std::vector<std::size_t>      buffer_offsets(buffer_count, 0);
        for (std::size_t i = 0; i < buffer_count; ++i) {
            fastgltf::Buffer& buffer = asset.buffers[i];
            if (!std::holds_alternative<fastgltf::sources::Vector>(buffer.data)) {
                buffer_indices[i] = (has_memory_buffer ? 1 : 0) + named_buffers.size();
                named_buffers.push_back(std::move(buffer));
                continue;
            }
            const fastgltf::sources::Vector& byte_view = std::get<fastgltf::sources::Vector>(buffer.data);
            std::span<const std::byte> source_span{byte_view.bytes.data(), byte_view.bytes.size()};

            // Padding
            std::size_t combined_buffer_size = combined_buffer.bytes.size();
            while ((combined_buffer_size & 3) != 0) {
                combined_buffer.bytes.push_back(std::byte{0});
                ++combined_buffer_size;
            }
            buffer_offsets[i] = combined_buffer_size;

            combined_buffer.bytes.insert(
                combined_buffer.bytes.end(),
                source_span.begin(),
                source_span.end()
            );
        }

        for (fastgltf::BufferView& buffer_view : asset.bufferViews) {
            std::size_t original_buffer = buffer_view.bufferIndex;
            buffer_view.bufferIndex = buffer_indices[original_buffer];
            buffer_view.byteOffset += buffer_offsets[original_buffer];
        }

        asset.buffers.clear();
        if (has_memory_buffer) {
            asset.buffers.emplace_back(combined_buffer.bytes.size(), std::move(combined_buffer));
        }
        for (fastgltf::Buffer& buffer : named_buffers) {
            asset.buffers.push_back(std::move(buffer));
        }
    }

    // The mesh item meta of the primitive `entry` holds, after
    // combine_memory_buffers() put its views into buffer 0 (the payload).
    [[nodiscard]] auto write_mesh_item_meta(const Export_entry& entry, const std::size_t payload_byte_count) const -> std::string
    {
        std::string meta = fmt::format("{{\"version\":1,\"byteLength\":{},\"bufferViews\":[", payload_byte_count);
        for (std::size_t i = 0, end = m_gltf_asset.bufferViews.size(); i < end; ++i) {
            const fastgltf::BufferView& view = m_gltf_asset.bufferViews[i];
            meta += fmt::format("{}{{\"byteOffset\":{},\"byteLength\":{}", (i > 0) ? "," : "", view.byteOffset, view.byteLength);
            if (view.byteStride.has_value()) {
                meta += fmt::format(",\"byteStride\":{}", view.byteStride.value());
            }
            if (view.target.has_value()) {
                meta += fmt::format(",\"target\":{}", static_cast<unsigned int>(view.target.value()));
            }
            meta += '}';
        }
        meta += "],\"accessors\":[";
        for (std::size_t i = 0, end = m_gltf_asset.accessors.size(); i < end; ++i) {
            const fastgltf::Accessor& accessor = m_gltf_asset.accessors[i];
            meta += fmt::format(
                "{}{{\"bufferView\":{},\"byteOffset\":{},\"componentType\":{},\"count\":{},\"type\":\"{}\"",
                (i > 0) ? "," : "",
                accessor.bufferViewIndex.value(), accessor.byteOffset,
                fastgltf::getGLComponentType(accessor.componentType), accessor.count,
                fastgltf::internal::getAccessorTypeName(accessor.type)
            );
            if (accessor.normalized) {
                meta += ",\"normalized\":true";
            }
            if (accessor.min.has_value() && accessor.max.has_value()) {
                meta += ",\"min\":";
                append_bounds_json(meta, accessor.min.value());
                meta += ",\"max\":";
                append_bounds_json(meta, accessor.max.value());
            }
            if (!accessor.name.empty()) {
                meta += ",\"name\":";
                append_json_string(meta, std::string_view{accessor.name.data(), accessor.name.size()});
            }
            meta += '}';
        }
        meta += "],\"primitive\":{\"attributes\":{";
        for (std::size_t i = 0, end = entry.attributes.size(); i < end; ++i) {
            const fastgltf::Attribute& attribute = entry.attributes[i];
            if (i > 0) {
                meta += ',';
            }
            append_json_string(meta, std::string_view{attribute.name.data(), attribute.name.size()});
            meta += fmt::format(":{}", attribute.accessorIndex);
        }
        meta += fmt::format("}},\"indices\":{},\"extensions\":{{{}}}}}}}", entry.index_buffer_accessor, entry.prepared_extensions);
        return meta;
    }

    fastgltf::Asset                       m_gltf_asset;
    const Gltf_gpu_vertex_formats* const  m_gpu_vertex_formats;
    Gltf_export_prepared_statistics       m_prepared_statistics;
    bool                                  m_uses_mesh_optimized{false}; // ERHE_mesh_optimized and ERHE_mesh_topology
    bool                                  m_uses_raytrace_bvh{false};
    bool                                  m_uses_gpu_vertex_streams{false};
    bool                                  m_uses_mesh_lod{false};
};

auto write_mesh_item(
    const erhe::primitive::Prepared_primitive_export& prepared,
    const Gltf_gpu_vertex_formats*                    gpu_vertex_formats
) -> Gltf_mesh_item
{
    ERHE_PROFILE_FUNCTION();

    Gltf_primitive_writer writer{gpu_vertex_formats};
    std::optional<Gltf_primitive_writer::Gpu_stream_pack> gpu_stream_pack;
    if (gpu_vertex_formats != nullptr) {
        gpu_stream_pack = Gltf_primitive_writer::pack_gpu_vertex_streams(*gpu_vertex_formats, erhe::primitive::get_export_core(prepared));
    }
    Gltf_primitive_writer::Export_entry entry{};
    writer.write_prepared_primitive(entry, prepared, gpu_stream_pack, Prepared_bvh_write::omitted);
    Gltf_primitive_writer::combine_memory_buffers(writer.m_gltf_asset);
    ERHE_VERIFY(writer.m_gltf_asset.buffers.size() == 1);
    fastgltf::sources::Vector& bytes = std::get<fastgltf::sources::Vector>(writer.m_gltf_asset.buffers.front().data);
    Gltf_mesh_item item;
    item.meta    = writer.write_mesh_item_meta(entry, bytes.bytes.size());
    item.payload = std::move(bytes.bytes);
    return item;
}

auto write_raytrace_bvh_item(const erhe::raytrace::Prebuilt_bvh& bvh) -> Gltf_raytrace_bvh_item
{
    ERHE_PROFILE_FUNCTION();

    Gltf_primitive_writer writer{nullptr};
    const std::string extension = writer.write_raytrace_bvh(bvh);
    Gltf_primitive_writer::combine_memory_buffers(writer.m_gltf_asset);
    ERHE_VERIFY(writer.m_gltf_asset.buffers.size() == 1);
    fastgltf::sources::Vector& bytes = std::get<fastgltf::sources::Vector>(writer.m_gltf_asset.buffers.front().data);
    std::string meta = fmt::format("{{\"version\":1,\"byteLength\":{},\"bufferViews\":[", bytes.bytes.size());
    for (std::size_t i = 0, end = writer.m_gltf_asset.bufferViews.size(); i < end; ++i) {
        const fastgltf::BufferView& view = writer.m_gltf_asset.bufferViews[i];
        meta += fmt::format("{}{{\"byteOffset\":{},\"byteLength\":{}}}", (i > 0) ? "," : "", view.byteOffset, view.byteLength);
    }
    meta += "],\"extension\":" + extension + "}";
    Gltf_raytrace_bvh_item item;
    item.meta    = std::move(meta);
    item.payload = std::move(bytes.bytes);
    return item;
}

auto write_pvs_item(const erhe::scene::Pvs_database& database) -> std::optional<Gltf_pvs_item>
{
    ERHE_PROFILE_FUNCTION();
    static_assert(std::endian::native == std::endian::little, "ERHE_pvs payloads are little-endian");

    const erhe::scene::Pvs_state state = database.get_state();
    if (state != erhe::scene::Pvs_state::ready) {
        log_gltf->info("PVS item: the database is {} - no item written", erhe::scene::c_str(state));
        return std::nullopt;
    }
    const std::vector<uint32_t>&                    bits         = database.get_bits();
    const std::vector<erhe::scene::Pvs_column>&     columns      = database.get_columns();
    const std::vector<erhe::scene::Pvs_page_entry>& pages        = database.get_pages();
    const std::vector<std::byte>                    column_bytes = Gltf_primitive_writer::make_pvs_column_bytes(columns);
    const std::span<const std::byte>                page_bytes   = std::as_bytes(std::span<const erhe::scene::Pvs_page_entry>{pages});
    const std::span<const std::byte>                bit_bytes    = std::as_bytes(std::span<const uint32_t>{bits});

    Gltf_pvs_item item;
    item.payload.reserve(column_bytes.size() + page_bytes.size() + bit_bytes.size());
    std::string ranges;
    const auto append = [&item, &ranges](const char* const name, const std::span<const std::byte> bytes) {
        if (bytes.empty()) {
            return;
        }
        ranges += fmt::format(",\"{}\":{{\"byteOffset\":{},\"byteLength\":{}}}", name, item.payload.size(), bytes.size());
        item.payload.insert(item.payload.end(), bytes.begin(), bytes.end());
    };
    append("columns", std::span<const std::byte>{column_bytes});
    append("pages",   page_bytes);
    append("bits",    bit_bytes);
    std::string column_uids;
    for (std::size_t i = 0, end = columns.size(); i < end; ++i) {
        column_uids += fmt::format("{}[\"{}\",{}]", (i > 0) ? "," : "", Gltf_primitive_writer::json_escape(columns[i].node_uid), columns[i].primitive_index);
    }
    item.meta = fmt::format(
        "{{\"version\":1,\"byteLength\":{},\"extension\":{{{}}},\"column_uids\":[{}]{}}}",
        item.payload.size(), Gltf_primitive_writer::make_pvs_header_members(database, bits.size()), column_uids, ranges
    );
    return item;
}

auto make_texture_item_meta(const std::span<const std::uint8_t> ktx2) -> std::string
{
    erhe::graphics::Ktx2_container container;
    if (!erhe::graphics::is_ktx2_raw_blocks(ktx2) || !erhe::graphics::parse_ktx2(ktx2, container)) {
        return {};
    }
    const erhe::dataformat::Format format = erhe::graphics::get_ktx2_raw_block_format(container.vk_format);
    return fmt::format(
        "{{\"version\":1,\"byteLength\":{},\"mimeType\":\"image/ktx2\",\"vkFormat\":{},\"format\":\"{}\","
        "\"width\":{},\"height\":{},\"levelCount\":{},\"supercompression\":{},\"twoComponentNormal\":{}}}",
        ktx2.size(), container.vk_format, erhe::dataformat::c_str(format),
        container.width, container.height, container.levels.size(), container.supercompression_scheme,
        erhe::graphics::is_ktx2_two_component_normal(container) ? "true" : "false"
    );
}

auto make_source_image_item_meta(const std::span<const std::uint8_t> image) -> std::string
{
    constexpr std::array<std::uint8_t, 8> png_signature{0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    const bool png  = (image.size() >= png_signature.size()) && std::equal(png_signature.begin(), png_signature.end(), image.begin());
    const bool jpeg = (image.size() >= 3) && (image[0] == 0xffu) && (image[1] == 0xd8u) && (image[2] == 0xffu);
    if (!png && !jpeg) {
        return {};
    }
    return fmt::format("{{\"version\":1,\"byteLength\":{},\"mimeType\":\"{}\"}}", image.size(), png ? "image/png" : "image/jpeg");
}

auto parse_texture_item_meta(const std::string_view meta) -> std::optional<Gltf_texture_item_meta>
{
    simdjson::dom::parser parser;
    simdjson::dom::object object;
    std::uint64_t         version{0};
    std::uint64_t         byte_length{0};
    std::string_view      mime_type;
    if (
        (parser.parse(meta.data(), meta.size()).get_object().get(object) != simdjson::SUCCESS) ||
        (object["version"].get_uint64().get(version)                     != simdjson::SUCCESS) ||
        (object["byteLength"].get_uint64().get(byte_length)              != simdjson::SUCCESS) ||
        (object["mimeType"].get_string().get(mime_type)                  != simdjson::SUCCESS) ||
        (version != 1)
    ) {
        return std::nullopt;
    }
    return Gltf_texture_item_meta{.byte_length = byte_length, .mime_type = std::string{mime_type}};
}

namespace {

[[nodiscard]] auto get_ktx2_color_space(const erhe::graphics::Texture_properties& properties) -> erhe::graphics::Ktx2_color_space
{
    return (properties.transfer_function == erhe::graphics::Texture_transfer_function::linear)
        ? erhe::graphics::Ktx2_color_space::linear
        : erhe::graphics::Ktx2_color_space::srgb;
}

[[nodiscard]] auto get_ktx2_normal_layout(const erhe::graphics::Texture_properties& properties) -> erhe::graphics::Ktx2_normal_layout
{
    return (properties.normal_encoding == erhe::graphics::Texture_normal_encoding::two_component)
        ? erhe::graphics::Ktx2_normal_layout::two_component
        : erhe::graphics::Ktx2_normal_layout::standard;
}

} // anonymous namespace

namespace {

} // anonymous namespace

class Gltf_exporter : public Gltf_primitive_writer
{
public:
    Gltf_exporter(const Gltf_export_arguments& arguments, std::string buffer_file_stem)
        : Gltf_primitive_writer{arguments.gpu_vertex_formats}
        , m_arguments       {arguments}
        , m_buffer_file_stem{std::move(buffer_file_stem)}
    {
    }

    // Reads every item the document is written from (doc/erhe/gltf.md "Exporting on a worker thread"). The scene
    // may change once this has returned: export_gltf() reads no item.
    void capture();

    [[nodiscard]] auto export_gltf() -> Gltf_export_document;

private:
    // -- What capture() reads and export_gltf() writes from ------------------
    // The pointers name items in maps, payloads and providers; their values are read by capture() alone. The mesh and
    // texture data they lead to is shared: an edit gives a mesh other primitives and leaves these as they are.

    // A texture slot that still resolves to the texture it had at the capture.
    class Captured_texture_reference final : public erhe::graphics::Texture_reference
    {
    public:
        explicit Captured_texture_reference(const erhe::graphics::Texture* texture)
            : m_texture{texture}
            , m_owner  {(texture != nullptr) ? texture->weak_from_this().lock() : std::shared_ptr<const erhe::Item_base>{}}
        {
        }
        auto get_referenced_texture() const -> const erhe::graphics::Texture* override { return m_texture; }

    private:
        const erhe::graphics::Texture*         m_texture{nullptr};
        std::shared_ptr<const erhe::Item_base> m_owner;
    };

    class Captured_material
    {
    public:
        std::shared_ptr<const erhe::primitive::Material> material;
        std::string                                      name;
        erhe::primitive::Material_values                 values;
        erhe::primitive::Material_texture_samplers       texture_samplers;
        std::optional<std::string>                       style_path;
    };

    class Captured_texture
    {
    public:
        std::shared_ptr<const erhe::Item_base>   owner; // keeps the key alive
        std::string                              name;
        erhe::graphics::Texture_properties       properties;
        std::shared_ptr<const Gltf_image_source> image_source; // null: no exportable source
    };

    class Captured_mesh
    {
    public:
        std::string                              name;
        std::vector<erhe::scene::Mesh_primitive> primitives;
        const erhe::scene::Skin*                 skin{nullptr}; // in m_skins
    };

    class Captured_skin
    {
    public:
        std::shared_ptr<const erhe::scene::Skin> skin;
        std::string                              name;
        erhe::scene::Skin_data                   data;
    };

    class Captured_camera
    {
    public:
        fastgltf::Camera camera;
        std::string      extension; // the ERHE_camera member
    };

    class Captured_light
    {
    public:
        fastgltf::Light light;
        std::string     extension; // the ERHE_light member
    };

    // One prim the file holds, with those below it.
    class Captured_prim
    {
    public:
        std::shared_ptr<const erhe::Typed>       prim;
        const erhe::scene::Node*                 node{nullptr}; // null for a class that carries no transform
        const erhe::scene::Mesh*                 mesh{nullptr}; // null too for a mesh written without its data
        std::string                              name;
        uint64_t                                 flag_bits{0};
        fastgltf::TRS                            transform{};
        std::string                              properties;       // JSON object of the local values
        std::string                              class_members;    // of ERHE_node, each with its leading comma
        std::string                              instance_members; // the same, for the kind of node this is
        std::string                              curve_path;       // the ERHE_curve value; empty for no curve
        std::vector<Item_object_reference_value> node_references;
        std::vector<erhe::scene::Instance_override> overrides; // of the instance the node carries
        std::unique_ptr<Captured_camera>         camera_data;
        std::unique_ptr<Captured_light>          light_data;
        std::vector<Captured_prim>               children;
    };

    class Captured_animation_channel
    {
    public:
        erhe::scene::Animation_channel channel;
        std::string                    target_name;
        std::string                    target_path; // of a target the file has no uid for
        std::string                    property_name;
        bool                           targets_exported_scene{false};
    };

    class Captured_animation
    {
    public:
        std::shared_ptr<const erhe::scene::Animation> animation;
        std::string                                   name;
        std::optional<float>                          local_start_time;
        std::optional<float>                          local_end_time;
        float                                         start_time{0.0f};
        float                                         end_time  {0.0f};
        float                                         first_time{0.0f};
        float                                         last_time {0.0f};
        std::vector<erhe::scene::Animation_sampler>   samplers;
        std::vector<Captured_animation_channel>       channels;
    };

    class Captured_clip
    {
    public:
        std::size_t                                   track{0};
        std::shared_ptr<const erhe::scene::Animation> animation;
        std::string                                   animation_name;
        std::string                                   properties; // JSON object
    };

    class Captured_sequence
    {
    public:
        std::string                name;
        std::string                members; // of the JSON object up to its clips
        std::vector<Captured_clip> clips;
    };

    // An item with user flags that no payload of its own holds.
    class Captured_user_flags
    {
    public:
        const erhe::Typed*               prim     {nullptr};
        const erhe::scene::Node*         node     {nullptr};
        const erhe::primitive::Material* material {nullptr};
        const erhe::graphics::Texture*   texture  {nullptr};
        const erhe::scene::Animation*    animation{nullptr};
        const erhe::scene::Skin*         skin     {nullptr};
        std::string                      name;
        std::vector<std::string>         flags;
    };

    std::vector<Captured_prim>                                               m_prims; // below the root node
    std::unordered_map<const erhe::scene::Mesh*, Captured_mesh>              m_meshes;
    std::unordered_map<const erhe::scene::Skin*, Captured_skin>              m_skins;
    std::unordered_map<const erhe::primitive::Material*, Captured_material>  m_materials;
    std::unordered_map<const erhe::graphics::Texture*, Captured_texture>     m_textures;
    std::vector<std::shared_ptr<erhe::primitive::Primitive>>                 m_unwritten_lod_primitives; // with a LOD request, of meshes the file does not hold
    std::vector<Captured_animation>                                          m_animations;
    std::vector<Captured_sequence>                                           m_sequences;
    std::vector<Captured_user_flags>                                         m_user_flags;
    std::unordered_map<const erhe::Item_base*, std::string>                  m_item_names; // of the items a log line can name

    [[nodiscard]] auto get_captured(const erhe::scene::Mesh& mesh) const -> const Captured_mesh&
    {
        const auto i = m_meshes.find(&mesh);
        ERHE_VERIFY(i != m_meshes.end());
        return i->second;
    }

    [[nodiscard]] auto get_captured(const erhe::primitive::Material& material) const -> const Captured_material&
    {
        const auto i = m_materials.find(&material);
        ERHE_VERIFY(i != m_materials.end());
        return i->second;
    }

    [[nodiscard]] auto get_captured(const erhe::graphics::Texture& texture) const -> const Captured_texture&
    {
        const auto i = m_textures.find(&texture);
        ERHE_VERIFY(i != m_textures.end());
        return i->second;
    }

    [[nodiscard]] auto get_captured_name(const erhe::Item_base* const item) const -> std::string
    {
        const auto i = m_item_names.find(item);
        return (i != m_item_names.end()) ? i->second : std::string{(item == nullptr) ? "<null>" : "<unknown>"};
    }

    void capture_name(const erhe::Item_base* const item)
    {
        if (item != nullptr) {
            m_item_names.try_emplace(item, item->get_name());
        }
    }

    void capture_texture(const erhe::graphics::Texture* const texture)
    {
        if ((texture == nullptr) || m_textures.contains(texture)) {
            return;
        }
        m_textures.emplace(
            texture,
            Captured_texture{
                .owner        = texture->weak_from_this().lock(),
                .name         = std::string{texture->get_name()},
                .properties   = texture->get_texture_properties(),
                .image_source = m_arguments.image_source_provider ? m_arguments.image_source_provider(texture) : std::shared_ptr<const Gltf_image_source>{}
            }
        );
    }

    void capture_material(const std::shared_ptr<erhe::primitive::Material>& material)
    {
        if (!material || m_materials.contains(material.get())) {
            return;
        }
        Captured_material captured{
            .material         = material,
            .name             = std::string{material->get_name()},
            .values           = material->get_authored_values(),
            .texture_samplers = material->get_data().texture_samplers,
            .style_path       = {}
        };
        for (erhe::primitive::Material_texture_sampler* const slot : {
            &captured.texture_samplers.base_color,
            &captured.texture_samplers.metallic_roughness,
            &captured.texture_samplers.normal,
            &captured.texture_samplers.occlusion,
            &captured.texture_samplers.emissive,
            &captured.texture_samplers.detail_blend
        }) {
            if (slot->texture_reference) {
                const erhe::graphics::Texture* const texture = slot->texture_reference->get_referenced_texture();
                capture_texture(texture);
                slot->texture_reference = std::make_shared<Captured_texture_reference>(texture);
            }
        }
        if (material->get_style()) {
            captured.style_path = material->get_style()->get_reference_path();
        }
        m_materials.emplace(material.get(), std::move(captured));
    }

    void capture_mesh(const erhe::scene::Mesh* const mesh)
    {
        if ((mesh == nullptr) || m_meshes.contains(mesh)) {
            return;
        }
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
            capture_material(mesh_primitive.material);
        }
        if (mesh->skin && !m_skins.contains(mesh->skin.get())) {
            const erhe::scene::Skin_data& data = mesh->skin->skin_data;
            for (const std::shared_ptr<erhe::scene::Node>& joint : data.joints) {
                capture_name(joint.get());
            }
            capture_name(data.skeleton.get());
            m_skins.emplace(mesh->skin.get(), Captured_skin{.skin = mesh->skin, .name = std::string{mesh->skin->get_name()}, .data = data});
        }
        m_meshes.emplace(mesh, Captured_mesh{.name = std::string{mesh->get_name()}, .primitives = mesh->get_primitives(), .skin = mesh->skin.get()});
    }

    // The values every written prim has.
    void capture_prim_values(const erhe::Typed& prim, Captured_prim& out)
    {
        out.name            = prim.get_name();
        out.flag_bits       = prim.get_flag_bits();
        out.properties      = item_local_properties_to_json(prim);
        out.node_references = item_local_object_references(prim);
        for (const Item_object_reference_value& reference : out.node_references) {
            capture_name(reference.target.get());
        }
        // The prim class of a prim that carries no transform
        // (doc/erhe/usd_compatibility_design.md C5): a node without the field is an
        // Xform, the class every glTF node has had. A `Typed` also names the
        // USD `typeName` token it carries.
        if (!erhe::is<erhe::scene::Node>(&prim)) {
            const bool is_scope = erhe::is<erhe::Scope>(&prim);
            out.class_members += fmt::format(",\"prim_class\":\"{}\"", is_scope ? "Scope" : "Typed");
            if (!is_scope) {
                out.class_members += fmt::format(",\"prim_type_name\":\"{}\"", prim.get_prim_type_name());
            }
        }
        if (prim.get_style()) {
            // The style item's name (doc/editor/style_library.md D4); quotes and
            // backslashes escaped, the only characters a JSON string needs.
            std::string escaped;
            for (const char c : prim.get_style()->get_reference_path()) {
                if ((c == '"') || (c == '\\')) {
                    escaped += '\\';
                }
                escaped += c;
            }
            out.class_members += fmt::format(",\"style\":\"{}\"", escaped);
        }
    }

    [[nodiscard]] auto capture_prim(const std::shared_ptr<const erhe::Typed>& prim) -> Captured_prim
    {
        Captured_prim out{};
        out.prim = prim;
        out.node = dynamic_cast<const erhe::scene::Node*>(prim.get());
        capture_prim_values(*prim, out);
        if (out.node == nullptr) {
            capture_children(*prim, out.children);
            return out;
        }
        out.transform = from_erhe(out.node->authored_parent_from_node_transform());
        if (const erhe::scene::Curve* const curve = dynamic_cast<const erhe::scene::Curve*>(out.node); curve != nullptr) {
            out.curve_path = erhe::gltf::curve_path_to_json(curve->get_path());
        }
        const bool is_carrier = m_arguments.external_assets.contains(out.node);
        if (is_carrier) {
            // The instance content is not written - the referenced file
            // supplies it - but the overrides the user made inside the
            // instance are the referencing file's own
            // (doc/erhe/usd_compatibility_design.md X2).
            out.overrides = erhe::scene::collect_instance_overrides(*out.node, m_arguments.external_assets.at(out.node).flag_overrides);
            for (const erhe::scene::Instance_override& entry : out.overrides) {
                capture_material(entry.material);
            }
        }
        if (dynamic_cast<const erhe::scene::Point_instancer*>(out.node) != nullptr) {
            add_loss(fmt::format("'{}' is a point instancer - a glTF file holds its instances alone", out.name));
        }
        if (const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(out.node); mesh != nullptr) {
            // Exclusion hook (doc/editor/gltf_scene_roundtrip.md phase 3): an
            // excluded mesh is a baked artifact rebuilt on load (graph-mesh
            // controlled) - the node exports without it (no glTF mesh, no
            // mesh_flags, no skin).
            if (m_arguments.excluded_mesh_data.contains(mesh)) {
                out.instance_members += ",\"prim_class\":\"Mesh\"";
            } else {
                out.mesh = mesh;
                capture_mesh(mesh);
            }
        }
        if (const erhe::scene::Camera* const camera = dynamic_cast<const erhe::scene::Camera*>(out.node); camera != nullptr) {
            out.camera_data = std::make_unique<Captured_camera>(capture_camera(*camera));
        }
        if (const erhe::scene::Light* const light = dynamic_cast<const erhe::scene::Light*>(out.node); light != nullptr) {
            out.light_data = std::make_unique<Captured_light>(capture_light(*light));
        }
        capture_children(*out.node, out.children, is_carrier ? Children_of::carrier : Children_of::prim);
        return out;
    }

    // The direct children the file holds. An import root on the identity path is no node of the file
    // (is_transparent_import_root), its children are in its place.
    enum class Children_of : unsigned int {
        prim    = 0,
        carrier = 1 // of an instance: without the content of its arcs, whose items have a counterpart
    };
    void capture_children(const erhe::Hierarchy& parent, std::vector<Captured_prim>& out, const Children_of children_of = Children_of::prim)
    {
        for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
            const std::shared_ptr<const erhe::Typed> prim = std::dynamic_pointer_cast<const erhe::Typed>(child);
            if (!prim || ((children_of == Children_of::carrier) && prim->get_reference())) {
                continue;
            }
            const uint64_t flag_bits = prim->get_flag_bits();
            if ((flag_bits & erhe::Item_flags::session_only) != 0) {
                // Editor session state (the default camera injected for a
                // file that authors none), not file content: the file
                // carries the cameras it authored or the user created, and
                // the next open injects the default again.
                continue;
            }
            if ((prim->get_type() & m_arguments.excluded_item_type_bits) != 0) {
                // The editor's joint prim: written as the
                // KHR_physics_rigid_bodies joint of the node whose body is
                // its first party, from the physics description, not as a
                // node of its own.
                continue;
            }
            if (erhe::is<erhe::scene::Node>(prim.get()) && is_transparent_import_root(flag_bits)) {
                capture_children(*prim, out);
                continue;
            }
            if ((flag_bits & erhe::Item_flags::render_proxy) != 0) {
                // Render proxies (lightmap piece meshes) are derived data,
                // rebuilt by their owner - never part of the file content.
                continue;
            }
            if (const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(prim.get()); mesh != nullptr) {
                // A Mesh is a prim (doc/erhe/usd_compatibility_design.md C5), so the
                // exclusion hook applies here: an excluded mesh is a baked
                // artifact its owner rebuilds on load, and writing it as a
                // transform-only node would resurrect it as an empty prim
                // beside the rebuilt one.
                if (m_arguments.excluded_meshes.contains(mesh) || ((flag_bits & m_arguments.excluded_item_flag_bits) != 0)) {
                    continue;
                }
            }
            if (((flag_bits & erhe::Item_flags::content) == 0) && !m_arguments.folders.contains(prim.get())) {
                // Item_flags::content marks scene content; everything else
                // living under the root is transient editor furniture -
                // rendertarget UI quads (hotbar / hud), tool visuals,
                // controllers - recreated by its owner every session. A
                // rendertarget mesh in particular must never reach the
                // exporter: its texture is GPU-rendered every frame with no
                // retained source image bytes to serialize.
                report_unwritten_nodes(*prim, parent);
                continue;
            }
            out.push_back(capture_prim(prim));
        }
    }

    // A prim that is no node of the file, with those below it: names each node of the user. A node without
    // Item_flags::content is one when a file brought it, as a prototype; else it is furniture of the editor.
    void report_unwritten_nodes(const erhe::Hierarchy& prim, const erhe::Hierarchy& parent)
    {
        const uint64_t flag_bits = prim.get_flag_bits();
        if ((flag_bits & (erhe::Item_flags::session_only | erhe::Item_flags::render_proxy | m_arguments.excluded_item_flag_bits)) != 0) {
            return;
        }
        if (dynamic_cast<const erhe::scene::Node*>(&prim) != nullptr) {
            if ((flag_bits & erhe::Item_flags::content) != 0) {
                add_loss(fmt::format("'{}' is in '{}', which is no node of a glTF file - it is not written", prim.get_name(), parent.get_name()));
            } else if (prim.get_source_path() != nullptr) {
                add_loss(fmt::format("'{}' in '{}' is a prototype, which a glTF file cannot hold - it is not written", prim.get_name(), parent.get_name()));
            }
            return;
        }
        for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
            report_unwritten_nodes(*child, prim);
        }
    }

    // Every kind of item, so that a new one without a place for its flags is reported.
    void capture_user_flags(const erhe::Hierarchy& item)
    {
        const uint64_t flag_bits = item.get_flag_bits();
        if ((flag_bits & (erhe::Item_flags::session_only | erhe::Item_flags::render_proxy | m_arguments.excluded_item_flag_bits)) != 0) {
            return; // made again by its owner
        }
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
        const bool is_users   = ((flag_bits & (erhe::Item_flags::content | erhe::Item_flags::show_in_ui)) != 0) || (node == &m_arguments.root_node);
        const bool is_written =
            m_arguments.items_with_written_flags.contains(&item) ||
            std::any_of(
                m_arguments.sequences.begin(), m_arguments.sequences.end(),
                [&item](const std::shared_ptr<erhe::scene::Animation_sequence>& sequence) { return sequence.get() == &item; }
            );
        if (is_users && !is_written) {
            std::vector<std::string> flags = get_item_user_flags(item);
            if (!flags.empty()) {
                m_user_flags.push_back(
                    Captured_user_flags{
                        .prim      = dynamic_cast<const erhe::Typed*>(&item),
                        .node      = node,
                        .material  = dynamic_cast<const erhe::primitive::Material*>(&item),
                        .texture   = dynamic_cast<const erhe::graphics::Texture*>(&item),
                        .animation = dynamic_cast<const erhe::scene::Animation*>(&item),
                        .skin      = dynamic_cast<const erhe::scene::Skin*>(&item),
                        .name      = item.get_name(),
                        .flags     = std::move(flags)
                    }
                );
            }
        }
        const bool is_carrier = m_arguments.external_assets.contains(node);
        for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
            if (is_carrier && child->get_reference()) {
                continue; // the "overrides" of ERHE_node
            }
            capture_user_flags(*child);
        }
    }

    // A soup has one chain, which a LOD request of any of its users asks for: the content of a prefab instance, which
    // the file does not hold, can share its soups with a written mesh.
    void capture_unwritten_lod_requests(const erhe::Hierarchy& parent)
    {
        for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
            const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(child.get());
            if (
                (mesh != nullptr) &&
                !m_meshes.contains(mesh) &&
                !m_arguments.excluded_meshes.contains(mesh) &&
                !m_arguments.excluded_mesh_data.contains(mesh) &&
                ((mesh->get_flag_bits() & m_arguments.excluded_item_flag_bits) == 0)
            ) {
                for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                    const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh_primitive.primitive;
                    if (primitive && primitive->render_shape && primitive->lod_settings.has_value()) {
                        m_unwritten_lod_primitives.push_back(primitive);
                    }
                }
            }
            capture_unwritten_lod_requests(*child);
        }
    }

    void capture_animation(const std::shared_ptr<erhe::scene::Animation>& animation)
    {
        using erhe::scene::Animation;
        Captured_animation captured{
            .animation        = animation,
            .name             = std::string{animation->get_name()},
            .local_start_time = animation->read_local_value(Animation::start_time_property),
            .local_end_time   = animation->read_local_value(Animation::end_time_property),
            .start_time       = animation->get_value(Animation::start_time_property),
            .end_time         = animation->get_value(Animation::end_time_property),
            .first_time       = animation->get_first_time(),
            .last_time        = animation->get_last_time(),
            .samplers         = animation->samplers,
            .channels         = {}
        };
        captured.channels.reserve(animation->channels.size());
        for (const erhe::scene::Animation_channel& channel : animation->channels) {
            Captured_animation_channel captured_channel{.channel = channel};
            if (channel.target && (channel.property != nullptr)) {
                const erhe::Item_base& target = *channel.target;
                captured_channel.target_name   = target.get_name();
                captured_channel.property_name = erhe::property::Property_registry::get().qualified_name(target, *channel.property);
                if (const erhe::scene::Scene* const scene = dynamic_cast<const erhe::scene::Scene*>(&target); scene != nullptr) {
                    captured_channel.targets_exported_scene = (scene->get_root_node().get() == &m_arguments.root_node);
                } else if (dynamic_cast<const erhe::scene::Node*>(&target) == nullptr) {
                    captured_channel.target_path = target.get_reference_path();
                }
            }
            captured.channels.push_back(std::move(captured_channel));
        }
        m_animations.push_back(std::move(captured));
    }

    void capture_sequence(const erhe::scene::Animation_sequence& sequence)
    {
        const erhe::scene::Animation_arrangement& arrangement = sequence.get_arrangement();
        Captured_sequence captured{.name = std::string{sequence.get_name()}, .members = {}, .clips = {}};
        std::string& members = captured.members;
        members += "{\"name\":";
        append_json_string(members, sequence.get_name());
        members += fmt::format(",\"properties\":{}", item_local_properties_to_json(sequence));
        if (sequence.get_style()) {
            members += ",\"style\":";
            append_json_string(members, sequence.get_style()->get_reference_path());
        }
        if (m_arguments.user_flags == User_flag_export::all_items) {
            const std::vector<std::string> user_flags = get_item_user_flags(sequence);
            if (!user_flags.empty()) {
                members += fmt::format(",\"user_flags\":[\"{}\"]", fmt::join(user_flags, "\",\""));
            }
        }
        members += ",\"tracks\":[";
        const char* separator = "";
        for (const erhe::scene::Animation_track& track : arrangement.tracks) {
            members += fmt::format("{}{{\"name\":", separator);
            append_json_string(members, track.name);
            members += fmt::format(",\"muted\":{}}}", track.muted);
            separator = ",";
        }
        members += "]";
        for (const erhe::scene::Animation_clip& clip : arrangement.clips) {
            Captured_clip captured_clip{.track = clip.track, .animation = clip.animation.lock(), .animation_name = {}, .properties = "{"};
            if (captured_clip.animation) {
                captured_clip.animation_name = captured_clip.animation->get_name();
            }
            const char* value_separator = "";
            erhe::scene::for_each_clip_file_value(
                clip,
                [&captured_clip, &value_separator](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
                    captured_clip.properties += value_separator;
                    append_json_string(captured_clip.properties, property.get_name());
                    captured_clip.properties += ':';
                    append_json_string(captured_clip.properties, erhe::property::to_string(property, value));
                    value_separator = ",";
                }
            );
            captured_clip.properties += "}";
            captured.clips.push_back(std::move(captured_clip));
        }
        m_sequences.push_back(std::move(captured));
    }

    void capture_physics(const erhe::scene::Physics_description& physics)
    {
        for (const erhe::scene::Physics_synthesized_collider& collider : physics.synthesized_colliders) {
            capture_mesh(collider.geometry.mesh.get());
        }
        for (const erhe::scene::Physics_node_description& description : physics.node_physics) {
            capture_name(description.node.get());
            if (description.collider.has_value()) {
                capture_mesh(description.collider->geometry.mesh.get());
            }
            if (description.trigger.has_value() && description.trigger->geometry.has_value()) {
                capture_mesh(description.trigger->geometry->mesh.get());
            }
        }
    }

    // The names the warnings about payloads and references of items outside the export give.
    void capture_payload_names()
    {
        const Gltf_export_extension_payloads& payloads = m_arguments.extension_payloads;
        for (const auto& [node, payload] : payloads.nodes) {
            capture_name(node);
        }
        for (const auto& [camera, payload] : payloads.cameras) {
            capture_name(camera);
        }
        for (const auto& [material, payload] : payloads.materials) {
            capture_name(material);
        }
        for (const auto& [mesh, payload] : payloads.meshes) {
            capture_name(mesh);
        }
        for (const auto& [key, payload] : payloads.mesh_primitives) {
            capture_name(key.first);
        }
    }

    [[nodiscard]] static auto from_erhe(const erhe::scene::Trs_transform& erhe_trs_transform) -> fastgltf::TRS
    {
        // glm quat has [w x y z], gltf has [x y z w]

        const glm::vec3 t = erhe_trs_transform.get_translation();
        const glm::quat r = erhe_trs_transform.get_rotation();
        const glm::vec3 s = erhe_trs_transform.get_scale();

        return fastgltf::TRS{
            .translation = fastgltf::math::fvec3{t.x, t.y, t.z},
            .rotation    = fastgltf::math::fquat{r[0], r[1], r[2], r[3]},
            .scale       = fastgltf::math::fvec3{s.x, s.y, s.z}
        };
    }

    // The soups the export reads, held until the export ends. A soup released
    // after upload (Primitive::release_triangle_soup()) is read back by
    // get_triangle_soup() and freed again when its last holder lets go, and
    // the export keys entries by soup address: holding them keeps one object,
    // read once, per shape for the whole export.
    std::unordered_map<const erhe::primitive::Primitive_shape*, std::shared_ptr<erhe::primitive::Triangle_soup>> m_held_soups;
    // A file of raw soups (Prepared_mesh_data::none) writes a shape's authoring
    // soup when it has one (doc/erhe/primitive.md "Authoring soup"): its own soup
    // is then a prepared core loaded in place of the source content.
    [[nodiscard]] auto get_export_soup(const erhe::primitive::Primitive_shape& shape) -> const std::shared_ptr<erhe::primitive::Triangle_soup>&
    {
        const auto i = m_held_soups.find(&shape);
        if (i != m_held_soups.end()) {
            return i->second;
        }
        if ((m_arguments.prepared_mesh_data == Prepared_mesh_data::none) && shape.has_authoring_soup()) {
            std::shared_ptr<erhe::primitive::Triangle_soup> authoring = shape.get_authoring_triangle_soup();
            if (authoring) {
                m_authoring_export_shapes.insert(&shape);
                return m_held_soups.emplace(&shape, std::move(authoring)).first->second;
            }
            log_gltf->warn("glTF export: the authoring soup of a primitive cannot be read - its loaded core is written");
        }
        return m_held_soups.emplace(&shape, shape.get_triangle_soup()).first->second;
    }
    std::unordered_set<const erhe::primitive::Primitive_shape*> m_authoring_export_shapes;

    // A mesh whose released soup does not read back fails the export: written without it, the file would lose the mesh.
    [[nodiscard]] auto read_mesh_soups(const Captured_mesh& mesh) -> bool
    {
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.primitives) {
            const erhe::primitive::Primitive_render_shape* const render_shape = mesh_primitive.primitive ? mesh_primitive.primitive->render_shape.get() : nullptr;
            if ((render_shape == nullptr) || !render_shape->has_triangle_soup() || get_export_soup(*render_shape)) {
                continue;
            }
            const std::shared_ptr<const erhe::primitive::Triangle_soup_source> source = render_shape->get_triangle_soup_source();
            fail_export(fmt::format("the triangle data of mesh '{}' cannot be read back from {}", mesh.name, source ? source->describe() : std::string{"its source"}));
            return false;
        }
        return true;
    }

    void fail_export(const std::string& error)
    {
        log_gltf->error("glTF export: {} - export failed", error);
        constexpr std::size_t c_max_told = 10;
        if (m_errors.size() < c_max_told) {
            m_errors.push_back(error);
        } else if (m_errors.size() == c_max_told) {
            m_errors.push_back("and more (see the log)");
        }
        m_export_failed = true;
    }

    [[nodiscard]] auto make_failed_document() const -> Gltf_export_document
    {
        return Gltf_export_document{.bytes = {}, .error = fmt::format("{}", fmt::join(m_errors, "; "))};
    }

    // Content of the scene that the file does not have (Gltf_export_document::lost_content).
    void add_loss(std::string text)
    {
        log_gltf->warn("glTF export: {}", text);
        m_lost_content.push_back(std::move(text));
    }

    std::unordered_map<erhe::primitive::Triangle_soup*, Export_entry> m_erhe_triangle_soup_entries;
    [[nodiscard]] auto process_triangle_soup(
        erhe::primitive::Primitive_render_shape&            render_shape,
        erhe::primitive::Triangle_soup*                     triangle_soup,
        const std::optional<erhe::primitive::Lod_settings>& lod_settings
    ) -> Export_entry
    {
        ERHE_VERIFY(triangle_soup != nullptr);

        const auto fi = m_erhe_triangle_soup_entries.find(triangle_soup);
        if (fi != m_erhe_triangle_soup_entries.end()) {
            return fi->second;
        }

        Export_entry entry{};
        const std::optional<Gltf_mesh_item_reference>& mesh_item = find_mesh_item_reference(render_shape);
        if (mesh_item.has_value()) {
            if (write_mesh_item_reference(entry, mesh_item.value())) {
                ++m_prepared_statistics.mesh_item_count;
            } else {
                m_export_failed = true;
            }
            m_erhe_triangle_soup_entries.insert({triangle_soup, entry});
            return entry;
        }
        if (m_arguments.prepared_mesh_data == Prepared_mesh_data::write) {
            std::optional<Gpu_stream_pack>            gpu_stream_pack;
            erhe::primitive::Prepare_primitive_result result = take_prepared_primitive(render_shape, triangle_soup, gpu_stream_pack);
            count_prepared_primitive(result);
            if (result.prepared.has_value()) {
                write_prepared_primitive(entry, result.prepared.value(), gpu_stream_pack, Prepared_bvh_write::extension);
                entry.retained_core = static_cast<bool>(result.prepared.value().retained_core);
                m_erhe_triangle_soup_entries.insert({triangle_soup, entry});
                return entry;
            }
            log_gltf->debug("glTF export: soup primitive written without prepared mesh data: {}", result.skip_reason);
        }
        add_index_data_source(entry, triangle_soup->get_vertex_count(), triangle_soup->index_data);
        add_vertex_data_source(entry, triangle_soup->get_vertex_count(), triangle_soup->vertex_format, triangle_soup->vertex_data);
        entry.raw_soup = true;
        // R4.5: the LOD request is authoring data; a raw soup carries it alone.
        if (lod_settings.has_value()) {
            entry.prepared_extensions = "\"ERHE_mesh_lod\":" + write_mesh_lod_request(lod_settings.value());
            m_uses_mesh_lod = true;
        }

        m_erhe_triangle_soup_entries.insert({triangle_soup, entry});
        return entry;
    }

    // The mesh item of each shape (Gltf_export_arguments::mesh_item_provider), asked once.
    std::unordered_map<const erhe::primitive::Primitive_shape*, std::optional<Gltf_mesh_item_reference>> m_mesh_item_references;
    [[nodiscard]] auto find_mesh_item_reference(const erhe::primitive::Primitive_shape& shape) -> const std::optional<Gltf_mesh_item_reference>&
    {
        const auto i = m_mesh_item_references.find(&shape);
        if (i != m_mesh_item_references.end()) {
            return i->second;
        }
        std::optional<Gltf_mesh_item_reference> reference;
        if (m_arguments.mesh_item_provider) {
            reference = m_arguments.mesh_item_provider(shape);
        }
        return m_mesh_item_references.emplace(&shape, std::move(reference)).first->second;
    }

    // A primitive from a mesh item's meta, over a buffer with the item's uri
    // (doc/erhe/gltf.md "Mesh items"); false (logged) for a malformed meta.
    [[nodiscard]] auto write_mesh_item_reference(Export_entry& entry, const Gltf_mesh_item_reference& reference) -> bool
    {
        const auto fail = [&reference](const std::string_view reason) -> bool {
            log_gltf->error("glTF export: mesh item '{}' not written: {}", reference.uri, reason);
            return false;
        };
        simdjson::dom::parser parser;
        simdjson::dom::object meta;
        std::uint64_t         version{0};
        std::uint64_t         byte_length{0};
        simdjson::dom::array  views_json;
        simdjson::dom::array  accessors_json;
        simdjson::dom::object primitive_json;
        simdjson::dom::object attributes_json;
        simdjson::dom::object extensions_json;
        std::uint64_t         indices{0};
        if (
            (parser.parse(reference.meta).get_object().get(meta)                       != simdjson::SUCCESS) ||
            (meta["version"].get_uint64().get(version)                                 != simdjson::SUCCESS) ||
            (meta["byteLength"].get_uint64().get(byte_length)                          != simdjson::SUCCESS) ||
            (meta["bufferViews"].get_array().get(views_json)                           != simdjson::SUCCESS) ||
            (meta["accessors"].get_array().get(accessors_json)                         != simdjson::SUCCESS) ||
            (meta["primitive"].get_object().get(primitive_json)                        != simdjson::SUCCESS) ||
            (primitive_json["attributes"].get_object().get(attributes_json)            != simdjson::SUCCESS) ||
            (primitive_json["indices"].get_uint64().get(indices)                       != simdjson::SUCCESS) ||
            (primitive_json["extensions"].get_object().get(extensions_json)            != simdjson::SUCCESS)
        ) {
            return fail("malformed meta");
        }
        if (version != 1) {
            return fail("unsupported meta version");
        }

        const std::size_t buffer_index  = m_gltf_asset.buffers.size();
        const std::size_t view_base     = m_gltf_asset.bufferViews.size();
        const std::size_t accessor_base = m_gltf_asset.accessors.size();
        std::vector<fastgltf::BufferView> views;
        for (const simdjson::dom::element view_json : views_json) {
            fastgltf::BufferView view{};
            std::uint64_t byte_offset{0};
            std::uint64_t view_length{0};
            std::uint64_t value{0};
            if (
                (view_json["byteOffset"].get_uint64().get(byte_offset) != simdjson::SUCCESS) ||
                (view_json["byteLength"].get_uint64().get(view_length) != simdjson::SUCCESS) ||
                (byte_offset > byte_length) || (view_length > (byte_length - byte_offset))
            ) {
                return fail("malformed bufferView");
            }
            view.bufferIndex = buffer_index;
            view.byteOffset  = static_cast<std::size_t>(byte_offset);
            view.byteLength  = static_cast<std::size_t>(view_length);
            if (view_json["byteStride"].get_uint64().get(value) == simdjson::SUCCESS) {
                view.byteStride = static_cast<std::size_t>(value);
            }
            if (view_json["target"].get_uint64().get(value) == simdjson::SUCCESS) {
                if ((value != static_cast<std::uint64_t>(fastgltf::BufferTarget::ArrayBuffer)) && (value != static_cast<std::uint64_t>(fastgltf::BufferTarget::ElementArrayBuffer))) {
                    return fail("malformed bufferView target");
                }
                view.target = static_cast<fastgltf::BufferTarget>(value);
            }
            views.push_back(std::move(view));
        }
        std::vector<fastgltf::Accessor> accessors;
        for (const simdjson::dom::element accessor_json : accessors_json) {
            std::uint64_t    view_index{0};
            std::uint64_t    byte_offset{0};
            std::uint64_t    component_type{0};
            std::uint64_t    count{0};
            std::string_view type_name;
            if (
                (accessor_json["bufferView"].get_uint64().get(view_index) != simdjson::SUCCESS) ||
                (accessor_json["byteOffset"].get_uint64().get(byte_offset) != simdjson::SUCCESS) ||
                (accessor_json["componentType"].get_uint64().get(component_type) != simdjson::SUCCESS) ||
                (accessor_json["count"].get_uint64().get(count) != simdjson::SUCCESS) ||
                (accessor_json["type"].get_string().get(type_name) != simdjson::SUCCESS) ||
                (view_index >= views.size()) ||
                (component_type > std::numeric_limits<std::uint16_t>::max())
            ) {
                return fail("malformed accessor");
            }
            fastgltf::Accessor accessor{};
            accessor.byteOffset      = static_cast<std::size_t>(byte_offset);
            accessor.count           = static_cast<std::size_t>(count);
            accessor.type            = fastgltf::internal::getAccessorType(type_name);
            accessor.componentType   = fastgltf::internal::getComponentType(static_cast<std::uint16_t>(component_type));
            accessor.bufferViewIndex = view_base + static_cast<std::size_t>(view_index);
            if ((accessor.type == fastgltf::AccessorType::Invalid) || (accessor.componentType == fastgltf::ComponentType::Invalid)) {
                return fail("malformed accessor");
            }
            bool normalized = false;
            if (accessor_json["normalized"].get_bool().get(normalized) == simdjson::SUCCESS) {
                accessor.normalized = normalized;
            }
            simdjson::dom::array min_json;
            simdjson::dom::array max_json;
            if ((accessor_json["min"].get_array().get(min_json) == simdjson::SUCCESS) && (accessor_json["max"].get_array().get(max_json) == simdjson::SUCCESS)) {
                std::optional<fastgltf::AccessorBoundsArray> min_bounds = read_bounds_json(min_json);
                std::optional<fastgltf::AccessorBoundsArray> max_bounds = read_bounds_json(max_json);
                if (min_bounds.has_value()) {
                    accessor.min = std::move(min_bounds.value());
                }
                if (max_bounds.has_value()) {
                    accessor.max = std::move(max_bounds.value());
                }
                if (!accessor.min.has_value() || !accessor.max.has_value()) {
                    return fail("malformed accessor bounds");
                }
            }
            std::string_view name;
            if (accessor_json["name"].get_string().get(name) == simdjson::SUCCESS) {
                accessor.name = std::string{name};
            }
            accessors.push_back(std::move(accessor));
        }
        if (indices >= accessors.size()) {
            return fail("malformed indices");
        }
        for (const simdjson::dom::key_value_pair attribute : attributes_json) {
            std::uint64_t accessor_index{0};
            if ((attribute.value.get_uint64().get(accessor_index) != simdjson::SUCCESS) || (accessor_index >= accessors.size())) {
                return fail("malformed attribute");
            }
            entry.attributes.emplace_back(std::string{attribute.key}, accessor_base + static_cast<std::size_t>(accessor_index));
        }
        std::string members;
        for (const simdjson::dom::key_value_pair extension : extensions_json) {
            if (!members.empty()) {
                members += ',';
            }
            append_json_string(members, extension.key);
            members += ':';
            if (!append_mesh_item_json(members, extension.value, extension.key, {}, view_base, accessor_base)) {
                return fail("malformed extension");
            }
            m_uses_raytrace_bvh       = m_uses_raytrace_bvh       || (extension.key == "ERHE_raytrace_bvh");
            m_uses_gpu_vertex_streams = m_uses_gpu_vertex_streams || (extension.key == "ERHE_gpu_vertex_streams");
            m_uses_mesh_lod           = m_uses_mesh_lod           || (extension.key == "ERHE_mesh_lod");
            m_uses_mesh_optimized     = m_uses_mesh_optimized     || (extension.key == "ERHE_mesh_optimized");
        }

        m_gltf_asset.buffers.push_back(
            fastgltf::Buffer{
                .byteLength = static_cast<std::size_t>(byte_length),
                .data       = fastgltf::sources::URI{
                    .fileByteOffset = 0,
                    .uri            = fastgltf::box<fastgltf::URI>{fastgltf::URI{reference.uri}},
                    .mimeType       = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            }
        );
        for (fastgltf::BufferView& view : views) {
            m_gltf_asset.bufferViews.push_back(std::move(view));
        }
        for (fastgltf::Accessor& accessor : accessors) {
            m_gltf_asset.accessors.push_back(std::move(accessor));
        }
        if (reference.raytrace_bvh.has_value()) {
            if (members.find("\"ERHE_raytrace_bvh\"") != std::string::npos) {
                return fail("the mesh item carries ERHE_raytrace_bvh beside a BVH item");
            }
            if (!write_raytrace_bvh_item_reference(members, reference.raytrace_bvh.value())) {
                return false;
            }
        }
        entry.index_buffer_accessor = accessor_base + static_cast<std::size_t>(indices);
        entry.prepared_extensions   = std::move(members);
        return true;
    }

    // Appends the ERHE_raytrace_bvh member of a BVH item to `members`, its
    // views over a buffer with the item's uri; false (logged) for a malformed meta.
    [[nodiscard]] auto write_raytrace_bvh_item_reference(std::string& members, const Gltf_item_reference& reference) -> bool
    {
        const auto fail = [&reference](const std::string_view reason) -> bool {
            log_gltf->error("glTF export: BVH item '{}' not written: {}", reference.uri, reason);
            return false;
        };
        simdjson::dom::parser  parser;
        simdjson::dom::object  meta;
        std::uint64_t          version{0};
        std::uint64_t          byte_length{0};
        simdjson::dom::array   views_json;
        simdjson::dom::element extension_json;
        if (
            (parser.parse(reference.meta).get_object().get(meta)    != simdjson::SUCCESS) ||
            (meta["version"].get_uint64().get(version)              != simdjson::SUCCESS) ||
            (meta["byteLength"].get_uint64().get(byte_length)       != simdjson::SUCCESS) ||
            (meta["bufferViews"].get_array().get(views_json)        != simdjson::SUCCESS) ||
            (meta["extension"].get(extension_json)                  != simdjson::SUCCESS) ||
            (extension_json.type() != simdjson::dom::element_type::OBJECT)
        ) {
            return fail("malformed meta");
        }
        if (version != 1) {
            return fail("unsupported meta version");
        }
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        const std::size_t view_base    = m_gltf_asset.bufferViews.size();
        std::vector<fastgltf::BufferView> views;
        for (const simdjson::dom::element view_json : views_json) {
            std::uint64_t byte_offset{0};
            std::uint64_t view_length{0};
            if (
                (view_json["byteOffset"].get_uint64().get(byte_offset) != simdjson::SUCCESS) ||
                (view_json["byteLength"].get_uint64().get(view_length) != simdjson::SUCCESS) ||
                (byte_offset > byte_length) || (view_length > (byte_length - byte_offset))
            ) {
                return fail("malformed bufferView");
            }
            fastgltf::BufferView view{};
            view.bufferIndex = buffer_index;
            view.byteOffset  = static_cast<std::size_t>(byte_offset);
            view.byteLength  = static_cast<std::size_t>(view_length);
            views.push_back(std::move(view));
        }
        std::string member = members.empty() ? std::string{"\"ERHE_raytrace_bvh\":"} : std::string{",\"ERHE_raytrace_bvh\":"};
        if (!append_mesh_item_json(member, extension_json, "ERHE_raytrace_bvh", {}, view_base, 0)) {
            return fail("malformed extension");
        }
        m_gltf_asset.buffers.push_back(
            fastgltf::Buffer{
                .byteLength = static_cast<std::size_t>(byte_length),
                .data       = fastgltf::sources::URI{
                    .fileByteOffset = 0,
                    .uri            = fastgltf::box<fastgltf::URI>{fastgltf::URI{reference.uri}},
                    .mimeType       = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            }
        );
        for (fastgltf::BufferView& view : views) {
            m_gltf_asset.bufferViews.push_back(std::move(view));
        }
        members += member;
        m_uses_raytrace_bvh = true;
        return true;
    }

    // A baked mesh primitive: its world-space core, never shared.
    [[nodiscard]] auto process_world_baked_soup(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) -> Export_entry
    {
        const auto it = m_baked_primitives.find({&mesh, primitive_index});
        ERHE_VERIFY((it != m_baked_primitives.end()) && it->second.result.prepared.has_value()); // is_world_bake_ready()
        Export_entry entry{};
        count_prepared_primitive(it->second.result);
        write_prepared_primitive(entry, it->second.result.prepared.value(), it->second.gpu_stream_pack, Prepared_bvh_write::extension);
        ++m_prepared_statistics.world_bake_primitive_count;
        return entry;
    }

    // Prepared mesh data (doc/plans/gltf_fast_load.md "Exporter"): every
    // unique soup primitive of the export is prepared up front, in parallel
    // on the executor, and written by process_triangle_soup(). A soup the
    // up-front walk did not reach (a physics collider mesh) is prepared when
    // it is written.
    std::unordered_map<erhe::primitive::Triangle_soup*, erhe::primitive::Prepare_primitive_result> m_prepared_primitives;
    std::unordered_map<erhe::primitive::Triangle_soup*, std::optional<Gpu_stream_pack>>           m_gpu_stream_packs; // packed by the preparation
    std::map<std::pair<std::size_t, std::size_t>, std::string>                                     m_prepared_primitive_extensions;
    std::string                                                                                    m_pvs_extension; // ERHE_pvs JSON value, empty for none

    // A soup to prepare: its shape and the LOD request of a primitive
    // sharing it (the first one with a request).
    class Soup_export_shape
    {
    public:
        erhe::primitive::Primitive_render_shape*     render_shape{nullptr};
        std::optional<erhe::primitive::Lod_settings> lod_settings;
        bool                                         unbaked_user{false}; // a mesh writes it as it is (LOD chain, GPU streams needed)
        bool                                         baked_user  {false}; // a world-baked mesh bakes a copy of its core
    };

    // A baked mesh's primitive (Gltf_export_world_bake): its own copy of the
    // shape's prepared core, transformed into world space.
    class Baked_primitive
    {
    public:
        erhe::primitive::Prepare_primitive_result result;
        std::optional<Gpu_stream_pack>            gpu_stream_pack;
    };
    std::map<std::pair<const erhe::scene::Mesh*, std::size_t>, Baked_primitive> m_baked_primitives;
    decltype(fastgltf::Node::children)                                            m_world_space_node_indices; // the baked mesh nodes, children of the world space node

    [[nodiscard]] auto find_world_bake(const erhe::scene::Mesh* mesh) const -> const glm::mat4*
    {
        if ((m_arguments.world_bake == nullptr) || (mesh == nullptr)) {
            return nullptr;
        }
        const auto it = m_arguments.world_bake->baked_meshes.find(mesh);
        return (it != m_arguments.world_bake->baked_meshes.end()) ? &it->second : nullptr;
    }

    // The World-space mesh item of each baked mesh primitive (Gltf_export_arguments::world_mesh_item_provider), asked once.
    std::map<std::pair<const erhe::scene::Mesh*, std::size_t>, std::optional<Gltf_mesh_item_reference>> m_world_mesh_item_references;
    [[nodiscard]] auto find_world_mesh_item_reference(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) -> const std::optional<Gltf_mesh_item_reference>&
    {
        const std::pair<const erhe::scene::Mesh*, std::size_t> key{&mesh, primitive_index};
        const auto i = m_world_mesh_item_references.find(key);
        if (i != m_world_mesh_item_references.end()) {
            return i->second;
        }
        std::optional<Gltf_mesh_item_reference> reference;
        if (m_arguments.world_mesh_item_provider) {
            reference = m_arguments.world_mesh_item_provider(mesh, primitive_index);
        }
        return m_world_mesh_item_references.emplace(key, std::move(reference)).first->second;
    }

    // Every primitive of the baked mesh has a World-space mesh item.
    [[nodiscard]] auto has_world_mesh_items(const erhe::scene::Mesh& mesh) -> bool
    {
        if (!m_arguments.world_mesh_item_provider) {
            return false;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = get_captured(mesh).primitives;
        bool any = false;
        for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
            const erhe::primitive::Primitive* const primitive = primitives[i].primitive.get();
            if ((primitive == nullptr) || !primitive->render_shape) {
                continue;
            }
            if (!find_world_mesh_item_reference(mesh, i).has_value()) {
                return false;
            }
            any = true;
        }
        return any;
    }

    // A baked mesh primitive from its World-space mesh item.
    [[nodiscard]] auto process_world_mesh_item(const Gltf_mesh_item_reference& reference) -> Export_entry
    {
        Export_entry entry{};
        if (write_mesh_item_reference(entry, reference)) {
            ++m_prepared_statistics.world_mesh_item_count;
            ++m_prepared_statistics.world_bake_primitive_count;
        } else {
            m_export_failed = true;
        }
        return entry;
    }

    // Every soup primitive of the baked mesh prepared and baked, or every primitive with a World-space mesh item.
    [[nodiscard]] auto is_world_bake_ready(const erhe::scene::Mesh& mesh) -> bool
    {
        if (has_world_mesh_items(mesh)) {
            return true;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = get_captured(mesh).primitives;
        for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
            const erhe::primitive::Primitive* const primitive = primitives[i].primitive.get();
            if ((primitive == nullptr) || !primitive->render_shape) {
                continue;
            }
            const auto it = m_baked_primitives.find({&mesh, i});
            if ((it == m_baked_primitives.end()) || !it->second.result.prepared.has_value()) {
                return false;
            }
        }
        return true;
    }

    // The render shapes of the exported meshes, each once, in walk order,
    // with the first LOD request seen for it.
    void collect_render_shapes(
        const std::vector<Captured_prim>&                         prims,
        std::vector<Soup_export_shape>&                           out_shapes,
        std::unordered_map<const erhe::primitive::Primitive_render_shape*, std::size_t>& shape_indices
    )
    {
        for (const Captured_prim& prim : prims) {
            const erhe::scene::Mesh* const mesh = prim.mesh;
            if (mesh != nullptr) {
                for (const erhe::scene::Mesh_primitive& mesh_primitive : get_captured(*mesh).primitives) {
                    erhe::primitive::Primitive_render_shape* const render_shape =
                        mesh_primitive.primitive ? mesh_primitive.primitive->render_shape.get() : nullptr;
                    if (render_shape == nullptr) {
                        continue;
                    }
                    const bool unbaked = (find_world_bake(mesh) == nullptr);
                    // A baked mesh written from World-space mesh items bakes no copy.
                    const bool baked   = !unbaked && !has_world_mesh_items(*mesh);
                    const auto [it, inserted] = shape_indices.try_emplace(render_shape, out_shapes.size());
                    if (inserted) {
                        out_shapes.push_back(Soup_export_shape{.render_shape = render_shape, .lod_settings = mesh_primitive.primitive->lod_settings, .unbaked_user = unbaked, .baked_user = baked});
                    } else {
                        if (!out_shapes[it->second].lod_settings.has_value()) {
                            out_shapes[it->second].lod_settings = mesh_primitive.primitive->lod_settings;
                        }
                        out_shapes[it->second].unbaked_user = out_shapes[it->second].unbaked_user || unbaked;
                        out_shapes[it->second].baked_user   = out_shapes[it->second].baked_user   || baked;
                    }
                }
            }
            collect_render_shapes(prim.children, out_shapes, shape_indices);
        }
    }

    // Each exported shape keyed by its soup. A soup released after upload is
    // read back from its file here, in parallel on the executor, and held.
    void collect_soup_shapes(std::unordered_map<erhe::primitive::Triangle_soup*, Soup_export_shape>& out_shapes)
    {
        std::vector<Soup_export_shape> shapes;
        {
            std::unordered_map<const erhe::primitive::Primitive_render_shape*, std::size_t> shape_indices;
            collect_render_shapes(m_prims, shapes, shape_indices);
            for (const std::shared_ptr<erhe::primitive::Primitive>& primitive : m_unwritten_lod_primitives) {
                erhe::primitive::Primitive_render_shape* const render_shape = primitive->render_shape.get();
                const auto [it, inserted] = shape_indices.try_emplace(render_shape, shapes.size());
                if (inserted) {
                    shapes.push_back(Soup_export_shape{.render_shape = render_shape, .lod_settings = primitive->lod_settings, .unbaked_user = false, .baked_user = false});
                } else if (!shapes[it->second].lod_settings.has_value()) {
                    shapes[it->second].lod_settings = primitive->lod_settings;
                }
            }
        }
        Gltf_export_progress* const progress = m_arguments.progress;
        if (progress != nullptr) {
            progress->begin_stage(Gltf_export_stage::mesh_data, shapes.size());
        }
        std::vector<std::shared_ptr<erhe::primitive::Triangle_soup>> soups(shapes.size());
        const auto read = [&shapes, &soups, progress](const std::size_t i) {
            soups[i] = shapes[i].render_shape->get_triangle_soup();
            if (progress != nullptr) {
                progress->advance();
            }
        };
        if ((m_arguments.executor != nullptr) && (shapes.size() > 1)) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0, end = shapes.size(); i < end; ++i) {
                taskflow.emplace([&read, i]() { read(i); });
            }
            erhe::task::run_and_wait(*m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0, end = shapes.size(); i < end; ++i) {
                read(i);
            }
        }
        // Same result as a serial walk: the last shape of a shared soup is its
        // entry's shape, the first LOD request seen is kept.
        for (std::size_t i = 0, end = shapes.size(); i < end; ++i) {
            const std::shared_ptr<erhe::primitive::Triangle_soup>& soup = m_held_soups.emplace(shapes[i].render_shape, std::move(soups[i])).first->second;
            if (!soup) {
                continue;
            }
            Soup_export_shape& entry = out_shapes[soup.get()];
            // An unwritten shape has no user here and stands for the soup only when no written one does.
            if ((entry.render_shape == nullptr) || shapes[i].unbaked_user || shapes[i].baked_user) {
                entry.render_shape = shapes[i].render_shape;
            }
            if (!entry.lod_settings.has_value()) {
                entry.lod_settings = shapes[i].lod_settings;
            }
            entry.unbaked_user = entry.unbaked_user || shapes[i].unbaked_user;
            entry.baked_user   = entry.baked_user   || shapes[i].baked_user;
        }
        if (m_arguments.default_lod_settings.has_value()) {
            for (auto& [soup, entry] : out_shapes) {
                if (!entry.lod_settings.has_value()) {
                    entry.lod_settings = m_arguments.default_lod_settings;
                }
            }
        }
    }

    void prepare_soup_primitives()
    {
        if (m_arguments.prepared_mesh_data != Prepared_mesh_data::write) {
            return;
        }
        ERHE_PROFILE_FUNCTION();
        const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();

        std::unordered_map<erhe::primitive::Triangle_soup*, Soup_export_shape> shapes;
        collect_soup_shapes(shapes);
        // A shape written against a mesh item is prepared only for a baked mesh's copy.
        std::vector<std::pair<erhe::primitive::Triangle_soup*, Soup_export_shape>> work;
        work.reserve(shapes.size());
        for (const std::pair<erhe::primitive::Triangle_soup* const, Soup_export_shape>& shape : shapes) {
            if (!shape.second.unbaked_user && !shape.second.baked_user) {
                continue; // drawn only by baked meshes written from World-space mesh items
            }
            if (find_mesh_item_reference(*shape.second.render_shape).has_value()) {
                if (!shape.second.baked_user) {
                    continue;
                }
                Soup_export_shape baked_only = shape.second;
                baked_only.unbaked_user = false;
                work.emplace_back(shape.first, baked_only);
                continue;
            }
            work.emplace_back(shape.first, shape.second);
        }
        std::vector<erhe::primitive::Prepare_primitive_result> results(work.size());
        // With gpu_vertex_formats each task also packs its core's GPU
        // vertex streams (ERHE_gpu_vertex_streams).
        std::vector<std::optional<Gpu_stream_pack>> packs(work.size());
        std::vector<double>                         pack_ms(work.size(), 0.0);
        const Gltf_gpu_vertex_formats* const        gpu_formats = m_arguments.gpu_vertex_formats;
        Gltf_export_progress* const                 progress    = m_arguments.progress;
        if (progress != nullptr) {
            progress->begin_stage(Gltf_export_stage::meshes, work.size());
        }
        // ERHE_mesh_lod: the chains of primitives with a LOD request
        // (make_export_lod_chain()), counted by how they were obtained.
        std::vector<erhe::primitive::Export_lod_source> lod_sources(work.size(), erhe::primitive::Export_lod_source::none);
        std::vector<double>                             lod_ms(work.size(), 0.0);
        const auto prepare = [&work, &results, &packs, &pack_ms, &lod_sources, &lod_ms, gpu_formats, progress](const std::size_t i) {
            results[i] = erhe::primitive::prepare_primitive_for_export(*work[i].second.render_shape);
            if (!work[i].second.unbaked_user) {
                // Only baked meshes use it: each bakes a copy (prepare_world_baked_primitives()).
                if (progress != nullptr) {
                    progress->advance();
                }
                return;
            }
            if (work[i].second.lod_settings.has_value() && results[i].prepared.has_value()) {
                const std::chrono::steady_clock::time_point lod_start = std::chrono::steady_clock::now();
                lod_sources[i] = erhe::primitive::make_export_lod_chain(results[i].prepared.value(), *work[i].second.render_shape, work[i].second.lod_settings.value());
                lod_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lod_start).count();
            }
            if ((gpu_formats != nullptr) && results[i].prepared.has_value()) {
                const std::chrono::steady_clock::time_point pack_start = std::chrono::steady_clock::now();
                packs[i] = pack_gpu_vertex_streams(*gpu_formats, erhe::primitive::get_export_core(results[i].prepared.value()));
                pack_ms[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pack_start).count();
            }
            if (progress != nullptr) {
                progress->advance();
            }
        };
        if ((m_arguments.executor != nullptr) && (work.size() > 1)) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0, end = work.size(); i < end; ++i) {
                taskflow.emplace([&prepare, i]() { prepare(i); });
            }
            erhe::task::run_and_wait(*m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0, end = work.size(); i < end; ++i) {
                prepare(i);
            }
        }
        for (std::size_t i = 0, end = work.size(); i < end; ++i) {
            m_prepared_primitives.emplace(work[i].first, std::move(results[i]));
            if (work[i].second.lod_settings.has_value() && work[i].second.unbaked_user) { // baked copies count in prepare_world_baked_primitives()
                switch (lod_sources[i]) {
                    case erhe::primitive::Export_lod_source::stored:    ++m_prepared_statistics.lod_stored_count;    break;
                    case erhe::primitive::Export_lod_source::generated: ++m_prepared_statistics.lod_generated_count; break;
                    default:                                            ++m_prepared_statistics.lod_none_count;      break;
                }
                m_prepared_statistics.lod_ms += lod_ms[i]; // summed task time
            }
            if (gpu_formats != nullptr) {
                m_gpu_stream_packs.emplace(work[i].first, std::move(packs[i]));
                m_prepared_statistics.gpu_vertex_stream_ms += pack_ms[i]; // summed task time
            }
        }
        prepare_world_baked_primitives();
        m_prepared_statistics.preparation_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count();
    }

    // Per baked mesh primitive: a copy of the shape's prepared core moved
    // into world space, its LOD chain generated over the baked core and its
    // GPU streams packed (in parallel on the executor).
    void prepare_world_baked_primitives()
    {
        if (m_arguments.world_bake == nullptr) {
            return;
        }
        ERHE_PROFILE_FUNCTION();
        class Item
        {
        public:
            const erhe::scene::Mesh*                       mesh{nullptr};
            std::size_t                                    primitive_index{0};
            const erhe::primitive::Prepared_primitive_export* base{nullptr};
            const erhe::primitive::Primitive_render_shape*    shape{nullptr};
            glm::mat4                                      transform{1.0f};
            std::optional<erhe::primitive::Lod_settings>   lod_settings;
        };
        std::vector<Item> items;
        for (const auto& [mesh, transform] : m_arguments.world_bake->baked_meshes) {
            if (has_world_mesh_items(*mesh)) {
                continue;
            }
            const std::vector<erhe::scene::Mesh_primitive>& primitives = get_captured(*mesh).primitives;
            for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
                const erhe::primitive::Primitive* const primitive = primitives[i].primitive.get();
                if ((primitive == nullptr) || !primitive->render_shape) {
                    continue;
                }
                const auto held = m_held_soups.find(primitive->render_shape.get());
                if ((held == m_held_soups.end()) || !held->second) {
                    continue;
                }
                const auto base = m_prepared_primitives.find(held->second.get());
                if ((base == m_prepared_primitives.end()) || !base->second.prepared.has_value()) {
                    continue;
                }
                items.push_back(Item{
                    .mesh            = mesh,
                    .primitive_index = i,
                    .base            = &base->second.prepared.value(),
                    .shape           = primitive->render_shape.get(),
                    .transform       = transform,
                    .lod_settings    = primitive->lod_settings.has_value() ? primitive->lod_settings : m_arguments.default_lod_settings
                });
            }
        }
        std::vector<Baked_primitive>                    baked(items.size());
        std::vector<erhe::primitive::Export_lod_source> lod_sources(items.size(), erhe::primitive::Export_lod_source::none);
        const Gltf_gpu_vertex_formats* const            gpu_formats = m_arguments.gpu_vertex_formats;
        const auto bake = [&items, &baked, &lod_sources, gpu_formats](const std::size_t i) {
            erhe::primitive::Prepared_primitive_export prepared = *items[i].base;
            static_cast<void>(erhe::primitive::bake_prepared_primitive_transform(prepared, items[i].transform));
            if (items[i].lod_settings.has_value()) {
                // The baked core is not the retained one, so no stored chain applies.
                lod_sources[i] = erhe::primitive::make_export_lod_chain(prepared, *items[i].shape, items[i].lod_settings.value());
            }
            if (gpu_formats != nullptr) {
                baked[i].gpu_stream_pack = pack_gpu_vertex_streams(*gpu_formats, erhe::primitive::get_export_core(prepared));
            }
            baked[i].result.prepared = std::move(prepared);
        };
        if ((m_arguments.executor != nullptr) && (items.size() > 1)) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0, end = items.size(); i < end; ++i) {
                taskflow.emplace([&bake, i]() { bake(i); });
            }
            erhe::task::run_and_wait(*m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0, end = items.size(); i < end; ++i) {
                bake(i);
            }
        }
        for (std::size_t i = 0, end = items.size(); i < end; ++i) {
            if (items[i].lod_settings.has_value()) {
                switch (lod_sources[i]) {
                    case erhe::primitive::Export_lod_source::generated: ++m_prepared_statistics.lod_generated_count; break;
                    default:                                            ++m_prepared_statistics.lod_none_count;      break;
                }
            }
            m_baked_primitives.emplace(std::pair{items[i].mesh, items[i].primitive_index}, std::move(baked[i]));
        }
    }

    [[nodiscard]] auto take_prepared_primitive(
        erhe::primitive::Primitive_render_shape& render_shape,
        erhe::primitive::Triangle_soup*          triangle_soup,
        std::optional<Gpu_stream_pack>&          out_gpu_stream_pack
    ) -> erhe::primitive::Prepare_primitive_result
    {
        const auto it = m_prepared_primitives.find(triangle_soup);
        if (it != m_prepared_primitives.end()) {
            erhe::primitive::Prepare_primitive_result result = std::move(it->second);
            m_prepared_primitives.erase(it);
            const auto pack = m_gpu_stream_packs.find(triangle_soup);
            if (pack != m_gpu_stream_packs.end()) {
                out_gpu_stream_pack = std::move(pack->second);
                m_gpu_stream_packs.erase(pack);
            }
            return result;
        }
        const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
        erhe::primitive::Prepare_primitive_result result = erhe::primitive::prepare_primitive_for_export(render_shape);
        m_prepared_statistics.preparation_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count();
        if ((m_arguments.gpu_vertex_formats != nullptr) && result.prepared.has_value()) {
            const std::chrono::steady_clock::time_point pack_start = std::chrono::steady_clock::now();
            out_gpu_stream_pack = pack_gpu_vertex_streams(*m_arguments.gpu_vertex_formats, erhe::primitive::get_export_core(result.prepared.value()));
            m_prepared_statistics.gpu_vertex_stream_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pack_start).count();
        }
        return result;
    }

    void count_prepared_primitive(const erhe::primitive::Prepare_primitive_result& result)
    {
        if (!result.prepared.has_value()) {
            ++m_prepared_statistics.skipped_count;
            ++m_prepared_statistics.skip_reasons[result.skip_reason];
            return;
        }
        const erhe::primitive::Prepared_primitive_export& prepared = result.prepared.value();
        ++m_prepared_statistics.prepared_count;
        if (prepared.retained_core) {
            ++m_prepared_statistics.retained_count;
        }
        m_prepared_statistics.dropped_degenerate_triangles += prepared.dropped_degenerate_triangle_count;
        switch (prepared.bvh_source) {
            case erhe::primitive::Prepared_bvh_source::reused:  ++m_prepared_statistics.bvh_reused_count;  break;
            case erhe::primitive::Prepared_bvh_source::rebuilt: ++m_prepared_statistics.bvh_rebuilt_count; break;
            case erhe::primitive::Prepared_bvh_source::stored:  ++m_prepared_statistics.bvh_stored_count;  break;
            default:                                            ++m_prepared_statistics.bvh_none_count;    break;
        }
    }

    // Appends one tightly packed uint32 scalar accessor (own buffer + view).
    [[nodiscard]] auto add_u32_accessor(const std::span<const uint32_t> values, const std::string_view name) -> std::size_t
    {
        const std::size_t byte_length  = values.size_bytes();
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        {
            const std::byte* bytes = reinterpret_cast<const std::byte*>(values.data());
            fastgltf::Buffer buffer{
                .byteLength = byte_length,
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{bytes, bytes + byte_length},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(buffer));
        }
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = buffer_index;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = byte_length;
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }
        fastgltf::Accessor accessor{
            .byteOffset      = 0,
            .count           = values.size(),
            .normalized      = false,
            .type            = fastgltf::AccessorType::Scalar,
            .componentType   = fastgltf::ComponentType::UnsignedInt,
            .max             = {},
            .min             = {},
            .bufferViewIndex = buffer_view_index,
            .sparse          = {},
            .name            = std::string{name}
        };
        const std::size_t accessor_index = m_gltf_asset.accessors.size();
        m_gltf_asset.accessors.emplace_back(std::move(accessor));
        return accessor_index;
    }

    // ERHE_pvs against a PVS item (write_pvs_item()): the meta's column uids
    // resolved to this export's node indices and its payload ranges as views
    // of the item's buffer. Empty (logged) when the meta does not parse or a
    // column uid names no exported node.
    [[nodiscard]] auto write_pvs_item_extension(const Gltf_item_reference& item) -> std::string
    {
        const auto fail = [&item](const std::string_view reason) -> std::string {
            log_gltf->error("glTF export: PVS item '{}' not written: {} - ERHE_pvs not written", item.uri, reason);
            return {};
        };
        simdjson::dom::parser  parser;
        simdjson::dom::object  meta;
        simdjson::dom::object  extension;
        simdjson::dom::array   column_uids;
        std::uint64_t          version    {0};
        std::uint64_t          byte_length{0};
        if (
            (parser.parse(item.meta.data(), item.meta.size()).get_object().get(meta) != simdjson::SUCCESS) ||
            (meta["version"].get_uint64().get(version)                               != simdjson::SUCCESS) || (version != 1) ||
            (meta["byteLength"].get_uint64().get(byte_length)                        != simdjson::SUCCESS) ||
            (meta["extension"].get_object().get(extension)                           != simdjson::SUCCESS) ||
            (meta["column_uids"].get_array().get(column_uids)                        != simdjson::SUCCESS)
        ) {
            return fail("malformed meta");
        }
        std::unordered_map<std::string, std::size_t> node_index_by_uid;
        for (const auto& [node, node_index] : m_erhe_node_to_gltf_node_index) {
            const std::string& uid = node->get_gltf_uid();
            if (!uid.empty()) {
                node_index_by_uid.emplace(uid, node_index);
            }
        }
        std::string identities;
        std::size_t column_index = 0;
        for (const simdjson::dom::element entry : column_uids) {
            simdjson::dom::array pair;
            std::string_view     uid;
            std::uint64_t        primitive_index{0};
            if (
                (entry.get_array().get(pair) != simdjson::SUCCESS) || (pair.size() != 2) ||
                (pair.at(0).get_string().get(uid) != simdjson::SUCCESS) ||
                (pair.at(1).get_uint64().get(primitive_index) != simdjson::SUCCESS)
            ) {
                return fail(fmt::format("column {} is not [uid, primitive]", column_index));
            }
            const auto it = node_index_by_uid.find(std::string{uid});
            if (it == node_index_by_uid.end()) {
                return fail(fmt::format("column {} names node uid '{}', which is not in the exported asset", column_index, uid));
            }
            identities += fmt::format("{}[{},{}]", (column_index > 0) ? "," : "", it->second, primitive_index);
            ++column_index;
        }

        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        m_gltf_asset.buffers.push_back(
            fastgltf::Buffer{
                .byteLength = static_cast<std::size_t>(byte_length),
                .data       = fastgltf::sources::URI{
                    .fileByteOffset = 0,
                    .uri            = fastgltf::box<fastgltf::URI>{fastgltf::URI{item.uri}},
                    .mimeType       = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            }
        );
        std::string views;
        for (const char* const name : {"columns", "pages", "bits"}) {
            simdjson::dom::object range;
            std::uint64_t         offset{0};
            std::uint64_t         length{0};
            if (meta[name].get_object().get(range) != simdjson::SUCCESS) {
                continue; // an empty payload has no view
            }
            if (
                (range["byteOffset"].get_uint64().get(offset) != simdjson::SUCCESS) ||
                (range["byteLength"].get_uint64().get(length) != simdjson::SUCCESS) ||
                ((offset + length) > byte_length) || (length == 0)
            ) {
                return fail(fmt::format("the {} range is malformed", name));
            }
            const std::size_t view_index = m_gltf_asset.bufferViews.size();
            fastgltf::BufferView view{};
            view.bufferIndex = buffer_index;
            view.byteOffset  = static_cast<std::size_t>(offset);
            view.byteLength  = static_cast<std::size_t>(length);
            m_gltf_asset.bufferViews.emplace_back(std::move(view));
            views += fmt::format(",\"{}\":{}", name, view_index);
        }
        std::string extension_json = simdjson::minify(extension);
        if (extension_json.empty() || (extension_json.back() != '}')) {
            return fail("malformed extension");
        }
        extension_json.pop_back();
        return fmt::format("{},\"column_identities\":[{}]{}}}", extension_json, identities, views);
    }

    // Geometry-normative primitive export (doc/editor/gltf_scene_roundtrip.md
    // phase 2): POSITION over geogram vertices (glTF vertex i == geogram
    // vertex i), facet-fan TRIANGLES for stock viewers, and the
    // ERHE_geometry extension carrying polygon rings (accessors) plus the
    // raw geogram attribute dump (buffer views) for a bit-exact reload.
    // Vertex-element attributes that map to standard glTF semantics are
    // dual-listed as core attributes over the same bytes.
    std::unordered_map<erhe::geometry::Geometry*, Export_entry> m_erhe_geometry_entries;
    // A geometry-normative primitive: against its mesh item when the provider
    // has one (the derived triangles, doc/erhe/gltf.md "Mesh items"), else ERHE_geometry.
    std::unordered_map<const erhe::primitive::Primitive_shape*, Export_entry> m_geometry_item_entries;
    [[nodiscard]] auto process_geometry_shape(const erhe::primitive::Primitive_shape& shape, erhe::geometry::Geometry* geometry) -> Export_entry
    {
        const std::optional<Gltf_mesh_item_reference>& mesh_item = find_mesh_item_reference(shape);
        if (!mesh_item.has_value()) {
            return process_geometry(geometry);
        }
        const auto fi = m_geometry_item_entries.find(&shape);
        if (fi != m_geometry_item_entries.end()) {
            return fi->second;
        }
        Export_entry entry{};
        if (write_mesh_item_reference(entry, mesh_item.value())) {
            ++m_prepared_statistics.mesh_item_count;
        } else {
            m_export_failed = true;
        }
        m_geometry_item_entries.insert({&shape, entry});
        return entry;
    }

    // JOINTS_n / WEIGHTS_n of a Geometry's vertices: glTF requires set 0 on
    // every primitive of a skinned node. The weights share the dump's bytes.
    void add_geometry_influences(
        Export_entry&                             entry,
        const erhe::geometry::Geometry_flat_data& flat,
        const std::vector<std::size_t>&           attribute_views
    )
    {
        const auto find_vertex_record = [&flat](const std::string_view name) -> std::optional<std::size_t> {
            for (std::size_t i = 0, end = flat.attributes.size(); i < end; ++i) {
                const erhe::geometry::Geometry_attribute_record& record = flat.attributes[i];
                if ((record.element == "vertex") && (record.name == name)) {
                    return i;
                }
            }
            return std::nullopt;
        };
        // An influence attribute that some vertex has a value of; the bytes of a vertex without one are zero.
        const auto find_influence_record = [&flat, &find_vertex_record](const std::string& name) -> std::optional<std::size_t> {
            const std::optional<std::size_t> present = find_vertex_record("present_" + name);
            const std::optional<std::size_t> index   = find_vertex_record(name);
            if (!present.has_value() || !index.has_value()) {
                return std::nullopt;
            }
            const std::vector<std::byte>& present_bytes = flat.attributes[present.value()].bytes;
            const bool has_value = std::any_of(present_bytes.begin(), present_bytes.end(), [](const std::byte value) { return value != std::byte{0}; });
            ERHE_VERIFY(flat.attributes[index.value()].bytes.size() == (flat.vertex_count * 4 * sizeof(uint32_t)));
            return has_value ? index : std::nullopt;
        };

        const std::array<std::pair<const char*, const char*>, 2> sets{{
            {erhe::geometry::c_joint_indices_0, erhe::geometry::c_joint_weights_0},
            {erhe::geometry::c_joint_indices_1, erhe::geometry::c_joint_weights_1}
        }};
        for (std::size_t set = 0; set < sets.size(); ++set) {
            const std::optional<std::size_t> joints  = find_influence_record(sets[set].first);
            const std::optional<std::size_t> weights = find_influence_record(sets[set].second);
            if (!joints.has_value() || !weights.has_value()) {
                return; // glTF numbers the sets without a gap
            }
            // glTF joint indices are 8 or 16 bits wide.
            const std::vector<std::byte>& wide_bytes = flat.attributes[joints.value()].bytes;
            std::vector<uint8_t>          narrow_bytes(flat.vertex_count * 4 * sizeof(uint16_t));
            for (std::size_t i = 0, end = flat.vertex_count * 4; i < end; ++i) {
                uint32_t wide{0};
                std::memcpy(&wide, wide_bytes.data() + (i * sizeof(uint32_t)), sizeof(uint32_t));
                if (wide > std::numeric_limits<uint16_t>::max()) {
                    add_loss(fmt::format("a vertex of a mesh names joint {}, the last one of glTF is {} - the mesh is written without its joint set {}", wide, std::numeric_limits<uint16_t>::max(), set));
                    return;
                }
                const uint16_t narrow = static_cast<uint16_t>(wide);
                std::memcpy(narrow_bytes.data() + (i * sizeof(uint16_t)), &narrow, sizeof(uint16_t));
            }
            // Set 0 of a vertex without weights: the first influence has all of it (doc/erhe/primitive.md "Skinning weights").
            std::size_t weight_view = attribute_views[weights.value()];
            if (set == 0) {
                std::vector<std::byte> filled_bytes = flat.attributes[weights.value()].bytes;
                bool                   is_filled    = false;
                for (std::size_t vertex = 0; vertex < flat.vertex_count; ++vertex) {
                    std::array<float, 4> values;
                    std::memcpy(values.data(), filled_bytes.data() + (vertex * sizeof(values)), sizeof(values));
                    if (std::all_of(values.begin(), values.end(), [](const float value) { return value == 0.0f; })) {
                        values[0] = 1.0f;
                        std::memcpy(filled_bytes.data() + (vertex * sizeof(values)), values.data(), sizeof(values));
                        is_filled = true;
                    }
                }
                if (is_filled) {
                    weight_view = add_raw_buffer_view(std::span<const std::byte>{filled_bytes});
                }
            }
            constexpr std::size_t joint_stride = 4 * sizeof(uint16_t);
            const std::size_t     joint_view   = add_stream_view(std::move(narrow_bytes), joint_stride);
            const auto add_attribute = [this, &entry, &flat](const std::string& name, const std::size_t view, const fastgltf::ComponentType component_type) {
                entry.attributes.emplace_back(std::string{name}, m_gltf_asset.accessors.size());
                m_gltf_asset.accessors.emplace_back(
                    fastgltf::Accessor{
                        .byteOffset      = 0,
                        .count           = flat.vertex_count,
                        .normalized      = false,
                        .type            = fastgltf::AccessorType::Vec4,
                        .componentType   = component_type,
                        .max             = {},
                        .min             = {},
                        .bufferViewIndex = view,
                        .sparse          = {},
                        .name            = std::string{name}
                    }
                );
            };
            add_attribute(fmt::format("JOINTS_{}",  set), joint_view,  fastgltf::ComponentType::UnsignedShort);
            add_attribute(fmt::format("WEIGHTS_{}", set), weight_view, fastgltf::ComponentType::Float);
        }
    }

    [[nodiscard]] auto process_geometry(erhe::geometry::Geometry* geometry) -> Export_entry
    {
        ERHE_VERIFY(geometry != nullptr);

        const auto fi = m_erhe_geometry_entries.find(geometry);
        if (fi != m_erhe_geometry_entries.end()) {
            return fi->second;
        }

        const erhe::geometry::Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*geometry);
        ERHE_VERIFY(flat.vertex_count > 0);

        Export_entry entry{};
        {
            const std::byte* index_bytes = reinterpret_cast<const std::byte*>(flat.triangle_indices.data());
            add_index_data_source(
                entry,
                flat.vertex_count,
                flat.triangle_indices.size(),
                std::span<const std::byte>{index_bytes, flat.triangle_indices.size() * sizeof(uint32_t)}
            );
        }
        const std::size_t position_accessor = add_float_accessor(
            std::span<const float>{flat.positions.data(), flat.positions.size()},
            fastgltf::AccessorType::Vec3,
            flat.vertex_count,
            true, // POSITION requires min/max
            "POSITION"
        );
        entry.attributes.emplace_back(std::string{"POSITION"}, position_accessor);

        const std::size_t facet_vertex_counts_accessor  = add_u32_accessor(flat.facet_vertex_counts,  "facet_vertex_counts");
        const std::size_t facet_vertex_indices_accessor = add_u32_accessor(flat.facet_vertex_indices, "facet_vertex_indices");
        std::optional<std::size_t> edge_vertices_accessor{};
        if (!flat.edge_vertex_indices.empty()) {
            edge_vertices_accessor = add_u32_accessor(flat.edge_vertex_indices, "edge_vertices");
        }

        std::string json = fmt::format(
            "\"ERHE_geometry\":{{\"vertex_count\":{},\"facet_count\":{},\"corner_count\":{},\"edge_count\":{}"
            ",\"facet_vertex_counts\":{},\"facet_vertex_indices\":{}",
            flat.vertex_count, flat.facet_count, flat.corner_count, flat.edge_count,
            facet_vertex_counts_accessor, facet_vertex_indices_accessor
        );
        if (edge_vertices_accessor.has_value()) {
            json += fmt::format(",\"edge_vertices\":{}", edge_vertices_accessor.value());
        }
        json += ",\"attributes\":[";

        // The flat dump contains every ALLOCATED geogram attribute; the
        // parallel "present_<name>" bool records tell which elements hold a
        // value (unset elements are zero bytes). Dual-listing may only use
        // fully-present vertex attributes: glTF requires e.g. unit-length
        // NORMAL for every element of the accessor.
        const auto vertex_attribute_fully_present = [&flat](const std::string& attribute_name) -> bool {
            const std::string present_name = "present_" + attribute_name;
            for (const erhe::geometry::Geometry_attribute_record& present_record : flat.attributes) {
                if ((present_record.element == "vertex") && (present_record.name == present_name)) {
                    if (present_record.bytes.empty()) {
                        return false;
                    }
                    for (const std::byte value : present_record.bytes) {
                        if (value == std::byte{0}) {
                            return false;
                        }
                    }
                    return true;
                }
            }
            return false;
        };

        bool dual_listed_normal = false;
        const char* separator = "";
        std::vector<std::size_t> attribute_views; // parallel to flat.attributes
        attribute_views.reserve(flat.attributes.size());
        for (const erhe::geometry::Geometry_attribute_record& record : flat.attributes) {
            const std::byte* record_bytes = record.bytes.data();
            const std::size_t buffer_view_index = add_raw_buffer_view(
                std::span<const std::byte>{record_bytes, record.bytes.size()}
            );
            attribute_views.push_back(buffer_view_index);
            json += fmt::format(
                "{}{{\"name\":\"{}\",\"element\":\"{}\",\"element_type\":\"{}\",\"element_size\":{},\"dimension\":{},\"item_count\":{},\"buffer_view\":{}}}",
                separator,
                json_escape(record.name), json_escape(record.element), json_escape(record.element_type),
                record.element_size, record.dimension, record.item_count, buffer_view_index
            );
            separator = ",";

            // Dual-list smooth vertex normals as core NORMAL (same bytes,
            // one extra accessor) so stock viewers get smooth shading;
            // prefer authored "normal" over computed "normal_smooth".
            const bool is_vertex_vec3f =
                (record.element == "vertex") &&
                (record.element_type == "vec3f") &&
                (record.item_count == flat.vertex_count) &&
                ((record.element_size * record.dimension) == (3 * sizeof(float)));
            if (
                is_vertex_vec3f &&
                ((record.name == "normal") || (!dual_listed_normal && (record.name == "normal_smooth"))) &&
                vertex_attribute_fully_present(record.name)
            ) {
                fastgltf::Accessor normal_accessor{
                    .byteOffset      = 0,
                    .count           = flat.vertex_count,
                    .normalized      = false,
                    .type            = fastgltf::AccessorType::Vec3,
                    .componentType   = fastgltf::ComponentType::Float,
                    .max             = {},
                    .min             = {},
                    .bufferViewIndex = buffer_view_index,
                    .sparse          = {},
                    .name            = "NORMAL"
                };
                const std::size_t normal_accessor_index = m_gltf_asset.accessors.size();
                m_gltf_asset.accessors.emplace_back(std::move(normal_accessor));
                if (record.name == "normal") {
                    // Authored normals win: replace a previously dual-listed
                    // normal_smooth entry.
                    for (auto& attribute : entry.attributes) {
                        if (std::string_view{attribute.name} == "NORMAL") {
                            attribute.accessorIndex = normal_accessor_index;
                            dual_listed_normal = true;
                            break;
                        }
                    }
                }
                if (!dual_listed_normal) {
                    entry.attributes.emplace_back(std::string{"NORMAL"}, normal_accessor_index);
                    dual_listed_normal = true;
                }
            }
        }
        json += "]";
        if (!flat.facet_tag_names.empty()) {
            json += ",\"facet_tags\":[";
            for (std::size_t i = 0; i < flat.facet_tag_names.size(); ++i) {
                json += fmt::format("{}\"{}\"", (i == 0) ? "" : ",", json_escape(flat.facet_tag_names[i]));
            }
            json += "]";
        }
        json += "}";
        entry.erhe_geometry_extension = std::move(json);
        add_geometry_influences(entry, flat, attribute_views);

        m_erhe_geometry_entries.insert({geometry, entry});
        return entry;
    }

    std::unordered_map<const erhe::primitive::Material*, std::size_t> m_exported_materials;
    [[nodiscard]] auto process_material(const erhe::primitive::Material* material) -> std::size_t
    {
        ERHE_VERIFY(material != nullptr);

        const auto fi = m_exported_materials.find(material);
        if (fi != m_exported_materials.end()) {
            return fi->second;
        }
        const Captured_material& captured = get_captured(*material);

        // ERHE_asset_reference proxy (asset-manager plan phase R6): the
        // material's definition lives in another container - emit a
        // name-only stub carrying {file, uid} instead of full data. The
        // stub degrades to a legal default material in loaders without the
        // extension; no textures, no ERHE_material, no uid stamping (see
        // Gltf_export_asset_reference).
        const auto reference_it = m_arguments.material_asset_references.find(material);
        if (reference_it != m_arguments.material_asset_references.end()) {
            const Gltf_export_asset_reference& reference = reference_it->second;
            fastgltf::Material stub_material{};
            stub_material.name = std::string{captured.name};
            const std::size_t stub_material_index = m_gltf_asset.materials.size();
            m_gltf_asset.materials.push_back(std::move(stub_material));
            const std::size_t file_index = get_file_index(reference.path, reference.mime_type);
            std::string extension_members = fmt::format("\"ERHE_asset_reference\":{{\"file\":{}", file_index);
            if (!reference.uid.empty()) {
                extension_members += fmt::format(",\"uid\":\"{}\"", reference.uid);
            }
            extension_members += "}";
            m_asset_reference_material_extensions.emplace(stub_material_index, std::move(extension_members));
            m_exported_materials.insert({material, stub_material_index});
            return stub_material_index;
        }

        const std::optional<Gltf_material_override> material_override = m_arguments.material_override
            ? m_arguments.material_override(*material)
            : std::optional<Gltf_material_override>{};
        erhe::primitive::Material_values data = captured.values;
        if (material_override.has_value()) {
            data.normalmap_encoding = material_override->normalmap_encoding;
            data.metallic_channel   = material_override->metallic_channel;
            data.roughness_channel  = material_override->roughness_channel;
            data.occlusion_channel  = material_override->occlusion_channel;
        }
        const auto slot_item = [&material_override](const std::optional<Gltf_slot_texture_item> Gltf_material_override::* const member) -> const std::optional<Gltf_slot_texture_item>* {
            return material_override.has_value() ? &(material_override.value().*member) : nullptr;
        };
        const size_t gltf_material_index = m_gltf_asset.materials.size();
        {
            fastgltf::Material gltf_material{
                .pbrData = {
                    .baseColorFactor = {
                        data.base_color.r,
                        data.base_color.g,
                        data.base_color.b,
                        data.opacity
                    },
                    .metallicFactor           = data.metallic,
                    .roughnessFactor          = data.roughness.x,
                    .baseColorTexture         = {},
                    .metallicRoughnessTexture = {}
                },
                .normalTexture    = {},
                .occlusionTexture = {},
                .emissiveTexture  = {},
                .emissiveFactor = {
                    data.emissive.r,
                    data.emissive.g,
                    data.emissive.b
                },
                .anisotropy                               = {},
                .clearcoat                                = {},
                .diffuseTransmission                      = {},
                .iridescence                              = {},
                .sheen                                    = {},
                .specular                                 = {},
                .specularGlossiness                       = {},
                .transmission                             = {},
                .volume                                   = {},
                .packedNormalMetallicRoughnessTexture     = {},
                .packedOcclusionRoughnessMetallicTextures = {},
                .name                                     = std::string{captured.name}
            };
            // Preserve the unlit BxDF via the standard KHR_materials_unlit
            // extension; the import path keys off material.unlit in the
            // same way. The other bxdf_model values + the use_* flags are
            // erhe-specific and round-trip via the ERHE_material extension
            // (see record_material_extensions below).
            gltf_material.unlit = (data.bxdf_model == erhe::primitive::Bxdf_model::unlit);

            // KHR_materials_ior / KHR_materials_transmission: the exporter
            // emits the extension objects (and extensionsUsed entries) when
            // ior differs from the 1.5 spec default / when the transmission
            // pointer is set. Editor scene save/load rides this export, so
            // this IS the persistence path for both fields.
            if (data.ior != 1.5f) {
                gltf_material.ior = data.ior;
            }
            if (data.transmission > 0.0f) {
                gltf_material.transmission.emplace();
                gltf_material.transmission->transmissionFactor = data.transmission;
            }
            // The leaf BxDF's transmission; its back face rides ERHE_material.
            if ((data.bxdf_model == erhe::primitive::Bxdf_model::leaf) && (data.diffuse_transmission > 0.0f)) {
                gltf_material.diffuseTransmission.emplace();
                gltf_material.diffuseTransmission->diffuseTransmissionFactor      = data.diffuse_transmission;
                gltf_material.diffuseTransmission->diffuseTransmissionColorFactor = fastgltf::math::nvec3{
                    data.diffuse_transmission_color.x,
                    data.diffuse_transmission_color.y,
                    data.diffuse_transmission_color.z
                };
                if (data.thickness > 0.0f) {
                    gltf_material.volume.emplace();
                    gltf_material.volume->thicknessFactor = data.thickness;
                }
            }

            // Material_blending_mode -> alphaMode (+ alphaCutoff for
            // MASK). erhe-specific modes (multiply / add / subtract /
            // screen_door) fall back to BLEND so a consumer that does
            // not understand the extras still sees a sensible result;
            // the exact value is restored on re-import via extras.
            switch (data.blending_mode) {
                case erhe::primitive::Material_blending_mode::opaque:
                    gltf_material.alphaMode = fastgltf::AlphaMode::Opaque;
                    break;
                case erhe::primitive::Material_blending_mode::alpha_blend:
                    gltf_material.alphaMode = fastgltf::AlphaMode::Blend;
                    break;
                case erhe::primitive::Material_blending_mode::alpha_test:
                    gltf_material.alphaMode   = fastgltf::AlphaMode::Mask;
                    gltf_material.alphaCutoff = data.alpha_cutoff;
                    break;
                case erhe::primitive::Material_blending_mode::multiply:
                case erhe::primitive::Material_blending_mode::add:
                case erhe::primitive::Material_blending_mode::subtract:
                case erhe::primitive::Material_blending_mode::screen_door:
                    gltf_material.alphaMode = fastgltf::AlphaMode::Blend;
                    break;
            }

            gltf_material.doubleSided = data.double_sided;

            // Texture references (phase 0): each slot embeds its retained
            // source image stream; slots whose texture has no exportable
            // source (e.g. graph-texture bakes) stay empty.
            {
                const erhe::primitive::Material_texture_samplers& slots = captured.texture_samplers;
                fastgltf::TextureInfo base_color_texture{};
                if (fill_texture_info(slots.base_color, slot_item(&Gltf_material_override::base_color), base_color_texture)) {
                    gltf_material.pbrData.baseColorTexture = std::move(base_color_texture);
                }
                fastgltf::TextureInfo metallic_roughness_texture{};
                if (fill_texture_info(slots.metallic_roughness, slot_item(&Gltf_material_override::metallic_roughness), metallic_roughness_texture)) {
                    gltf_material.pbrData.metallicRoughnessTexture = std::move(metallic_roughness_texture);
                }
                fastgltf::NormalTextureInfo normal_texture{};
                if (fill_texture_info(slots.normal, slot_item(&Gltf_material_override::normal), normal_texture)) {
                    normal_texture.scale = data.normal_texture_scale;
                    gltf_material.normalTexture = std::move(normal_texture);
                }
                fastgltf::OcclusionTextureInfo occlusion_texture{};
                if (fill_texture_info(slots.occlusion, slot_item(&Gltf_material_override::occlusion), occlusion_texture)) {
                    occlusion_texture.strength = data.occlusion_texture_strength;
                    gltf_material.occlusionTexture = std::move(occlusion_texture);
                }
                fastgltf::TextureInfo emissive_texture{};
                if (fill_texture_info(slots.emissive, slot_item(&Gltf_material_override::emissive), emissive_texture)) {
                    gltf_material.emissiveTexture = std::move(emissive_texture);
                }
            }
            m_gltf_asset.materials.push_back(std::move(gltf_material));
        }
        record_material_extensions(captured, data, gltf_material_index);
        m_exported_materials.insert({material, gltf_material_index});
        return gltf_material_index;
    }

    // ERHE_material extension per emitted glTF material
    // (doc/editor/gltf_scene_roundtrip.md phase 3): the erhe-specific
    // Material property fields that have no standard glTF representation.
    // Migrates the legacy material extras writer (same conditional field
    // set); the extras remain parsed for older files.
    std::unordered_map<std::size_t, std::string> m_internal_material_extensions;
    void record_material_extensions(const Captured_material& material, const erhe::primitive::Material_values& data, const std::size_t gltf_material_index)
    {

        // Skip fields at their round-trip defaults; unlit rides on
        // KHR_materials_unlit and OPAQUE/BLEND/MASK on alphaMode.
        const bool emit_bxdf_model =
            (data.bxdf_model != erhe::primitive::Bxdf_model::isotropic_brdf) &&
            (data.bxdf_model != erhe::primitive::Bxdf_model::unlit);
        const bool emit_roughness_y = (data.roughness.x != data.roughness.y);
        const bool emit_blending_mode =
            (data.blending_mode != erhe::primitive::Material_blending_mode::opaque) &&
            (data.blending_mode != erhe::primitive::Material_blending_mode::alpha_blend) &&
            (data.blending_mode != erhe::primitive::Material_blending_mode::alpha_test);
        // Non-UV texgen modes have no core-glTF representation (the core
        // texCoord index carries uv0..uv2), so a bound slot using one needs
        // the extension.
        const auto sampler_emits_texgen = [](const erhe::primitive::Material_texture_sampler& sampler) {
            return
                static_cast<bool>(sampler.texture_reference) &&
                (sampler.texgen_mode != erhe::primitive::Texgen_mode::uv0) &&
                (sampler.texgen_mode != erhe::primitive::Texgen_mode::uv1) &&
                (sampler.texgen_mode != erhe::primitive::Texgen_mode::uv2);
        };
        const bool emit_sampler_texgen =
            sampler_emits_texgen(material.texture_samplers.base_color) ||
            sampler_emits_texgen(material.texture_samplers.metallic_roughness) ||
            sampler_emits_texgen(material.texture_samplers.normal) ||
            sampler_emits_texgen(material.texture_samplers.occlusion) ||
            sampler_emits_texgen(material.texture_samplers.emissive);
        const bool emit_normalmap_encoding =
            data.normalmap_encoding != erhe::primitive::Normalmap_encoding::right_handed_three_channel;
        // glTF's packing is the default: occlusion R, roughness G, metallic B.
        const erhe::primitive::Material_values channel_defaults{};
        const bool emit_channels =
            (data.metallic_channel  != channel_defaults.metallic_channel ) ||
            (data.roughness_channel != channel_defaults.roughness_channel) ||
            (data.occlusion_channel != channel_defaults.occlusion_channel);

        const bool emit_style = material.style_path.has_value();

        // Detail blend: every value that differs from its default, and the
        // slot texture when it has an exportable source.
        const erhe::primitive::Material_values detail_defaults{};
        const erhe::primitive::Material_texture_sampler& detail_slot = material.texture_samplers.detail_blend;
        std::optional<std::size_t> detail_texture_index{};
        if (detail_slot.texture_reference) {
            const erhe::graphics::Texture* detail_texture = detail_slot.texture_reference->get_referenced_texture();
            if (detail_texture != nullptr) {
                detail_texture_index = process_texture(detail_texture, detail_slot.sampler);
            }
        }
        const bool emit_detail_blend =
            (data.detail_blend                  != detail_defaults.detail_blend                 ) ||
            (data.detail_blend_weight_channel   != detail_defaults.detail_blend_weight_channel  ) ||
            (data.detail_blend_height_channel   != detail_defaults.detail_blend_height_channel  ) ||
            (data.detail_blend_height_influence != detail_defaults.detail_blend_height_influence) ||
            (data.detail_blend_transition_width != detail_defaults.detail_blend_transition_width) ||
            (data.detail_blend_noise_amount     != detail_defaults.detail_blend_noise_amount    ) ||
            (data.detail_blend_noise_scale      != detail_defaults.detail_blend_noise_scale     ) ||
            (data.detail_blend_noise_space      != detail_defaults.detail_blend_noise_space     ) ||
            detail_texture_index.has_value();

        const bool emit_leaf_back   = (data.bxdf_model == erhe::primitive::Bxdf_model::leaf);
        const bool emit_reflectance = (data.reflectance != erhe::primitive::Material_values{}.reflectance);

        if (!emit_roughness_y &&
            !emit_bxdf_model &&
            !emit_blending_mode &&
            !emit_sampler_texgen &&
            !emit_normalmap_encoding &&
            !emit_channels &&
            !data.use_circular_brushed_metal &&
            !data.use_aniso_control &&
            !emit_style &&
            !emit_detail_blend &&
            !emit_leaf_back &&
            !emit_reflectance)
        {
            return;
        }

        std::string fields;
        const char* separator = "";

        auto process_sampler = [&fields, &separator, &sampler_emits_texgen](const char* sampler_label, const erhe::primitive::Material_texture_sampler& sampler)
        {
            if (!sampler_emits_texgen(sampler)) {
                return;
            }
            fields += fmt::format(
                "{}\"{}_texgen_mode\":\"{}\"",
                separator,
                sampler_label,
                texgen_mode_to_c_str(sampler.texgen_mode)
            );
            separator = ",";
        };

        process_sampler("base_color",         material.texture_samplers.base_color);
        process_sampler("metallic_roughness", material.texture_samplers.metallic_roughness);
        process_sampler("normal",             material.texture_samplers.normal);
        process_sampler("occlusion",          material.texture_samplers.occlusion);
        process_sampler("emissive",           material.texture_samplers.emissive);

        if (emit_roughness_y) {
            fields += fmt::format("{}\"roughness_y\":{}", separator, data.roughness.y);
            separator = ",";
        }
        if (emit_bxdf_model) {
            fields += fmt::format("{}\"bxdf_model\":\"{}\"", separator, bxdf_model_to_c_str(data.bxdf_model));
            separator = ",";
        }
        if (emit_normalmap_encoding) {
            fields += fmt::format("{}\"normalmap_encoding\":\"{}\"", separator, normalmap_encoding_to_c_str(data.normalmap_encoding));
            separator = ",";
        }
        if (emit_channels) {
            fields += fmt::format(
                "{}\"metallic_channel\":\"{}\",\"roughness_channel\":\"{}\",\"occlusion_channel\":\"{}\"",
                separator,
                texture_channel_to_c_str(data.metallic_channel),
                texture_channel_to_c_str(data.roughness_channel),
                texture_channel_to_c_str(data.occlusion_channel)
            );
            separator = ",";
        }
        if (emit_reflectance) {
            fields += fmt::format("{}\"reflectance\":{}", separator, data.reflectance);
            separator = ",";
        }
        if (emit_leaf_back) {
            fields += fmt::format(
                "{}\"back_base_color\":[{},{},{}],\"back_roughness\":{},\"back_reflectance\":{}",
                separator,
                data.back_base_color.x, data.back_base_color.y, data.back_base_color.z,
                data.back_roughness,
                data.back_reflectance
            );
            separator = ",";
        }
        if (emit_blending_mode) {
            fields += fmt::format("{}\"blending_mode\":\"{}\"", separator, blending_mode_to_c_str(data.blending_mode));
            separator = ",";
        }
        if (data.use_circular_brushed_metal) {
            fields += fmt::format("{}\"use_circular_brushed_metal\":true", separator);
            fields += fmt::format(",\"circular_brushed_metal_texgen_mode\":\"{}\"", texgen_mode_to_c_str(data.circular_brushed_metal_texgen_mode));
            separator = ",";
        }
        if (data.use_aniso_control) {
            fields += fmt::format("{}\"use_aniso_control\":true", separator);
            separator = ",";
        }
        if (emit_detail_blend) {
            fields += fmt::format(
                "{}\"detail_blend\":{},\"detail_blend_weight_channel\":\"{}\",\"detail_blend_height_channel\":\"{}\","
                "\"detail_blend_height_influence\":{},\"detail_blend_transition_width\":{},"
                "\"detail_blend_noise_amount\":{},\"detail_blend_noise_scale\":{},\"detail_blend_noise_space\":\"{}\"",
                separator,
                data.detail_blend ? "true" : "false",
                texture_channel_to_c_str(data.detail_blend_weight_channel),
                texture_channel_to_c_str(data.detail_blend_height_channel),
                data.detail_blend_height_influence,
                data.detail_blend_transition_width,
                data.detail_blend_noise_amount,
                data.detail_blend_noise_scale,
                detail_blend_noise_space_to_c_str(data.detail_blend_noise_space)
            );
            separator = ",";
            if (detail_texture_index.has_value()) {
                fields += fmt::format(
                    ",\"detail_blend_texture\":{{\"index\":{},\"texgen_mode\":\"{}\",\"rotation\":{},\"offset\":[{},{}],\"scale\":[{},{}]}}",
                    detail_texture_index.value(),
                    texgen_mode_to_c_str(detail_slot.texgen_mode),
                    detail_slot.rotation,
                    detail_slot.offset.x, detail_slot.offset.y,
                    detail_slot.scale.x,  detail_slot.scale.y
                );
            }
        }
        if (emit_style) {
            // The style item's name (doc/editor/style_library.md D4); quotes and
            // backslashes escaped, the only characters a JSON string needs.
            std::string escaped;
            for (const char c : material.style_path.value()) {
                if ((c == '"') || (c == '\\')) {
                    escaped += '\\';
                }
                escaped += c;
            }
            fields += fmt::format("{}\"style\":\"{}\"", separator, escaped);
            separator = ",";
        }
        m_internal_material_extensions.emplace(gltf_material_index, fmt::format("\"ERHE_material\":{{{}}}", fields));
    }

    std::unordered_map<const erhe::scene::Mesh*, std::size_t> m_erhe_mesh_to_gltf_mesh_index;
    // erhe primitive index -> exported glTF primitive index (nullopt when
    // the primitive was skipped); used to place per-primitive extension
    // payloads.
    std::unordered_map<const erhe::scene::Mesh*, std::vector<std::optional<std::size_t>>> m_erhe_mesh_primitive_index_map;
    // Content identity of an exported mesh: name + per-primitive (source,
    // material) pointer pairs, where source is the triangle soup or geometry
    // the primitive exports from. erhe meshes cloned from one template (brush
    // instances, glTF import clones) share these pointers, so their nodes
    // collapse to ONE glTF mesh and primitive sharing survives the round trip
    // (the importer clones the template mesh per referencing node, sharing
    // the Primitive shared_ptrs).
    using Mesh_content_key = std::pair<std::string, std::vector<std::pair<const void*, const void*>>>;
    std::map<Mesh_content_key, std::size_t> m_mesh_content_to_gltf_mesh_index;
    // Resolves what a Mesh_primitive would export from: the triangle soup
    // when present (source of truth for imported primitives), else the
    // geometry; nullptr = the primitive is skipped. Must match the
    // emission loop in process_mesh(). A Geometry with no facets (a legal
    // mesh operation result that renders nothing, see doc/erhe/primitive.md)
    // is skipped: glTF has no empty primitive, every accessor needs a count
    // of at least one.
    [[nodiscard]] auto primitive_export_source(const erhe::scene::Mesh_primitive& erhe_mesh_primitive) -> const void*
    {
        const erhe::primitive::Primitive_render_shape* render_shape = erhe_mesh_primitive.primitive ? erhe_mesh_primitive.primitive->render_shape.get() : nullptr;
        if (render_shape == nullptr) {
            return nullptr;
        }
        const std::shared_ptr<erhe::primitive::Triangle_soup>& soup = get_export_soup(*render_shape);
        if (soup) {
            return soup.get();
        }
        const erhe::geometry::Geometry* geometry = render_shape->get_geometry_const().get();
        if ((geometry == nullptr) || (geometry->get_mesh().facets.nb() == 0)) {
            return nullptr;
        }
        return geometry;
    }

    // Returns nullopt when no primitive of the mesh exports (see
    // primitive_export_source()): a glTF mesh needs at least one primitive,
    // so such a mesh is not exported and its node is written without one.
    // world_baked: the mesh's soup primitives are written from their
    // world-space copies (m_baked_primitives), in a glTF mesh of its own.
    [[nodiscard]] auto process_mesh(const erhe::scene::Mesh* erhe_mesh, const bool world_baked = false) -> std::optional<std::size_t>
    {
        ERHE_VERIFY(erhe_mesh != nullptr);

        // Check if mesh has already been exported
        const auto fi = m_erhe_mesh_to_gltf_mesh_index.find(erhe_mesh);
        if (fi != m_erhe_mesh_to_gltf_mesh_index.end()) {
            return fi->second;
        }

        const Captured_mesh&                            captured        = get_captured(*erhe_mesh);
        const std::vector<erhe::scene::Mesh_primitive>& erhe_primitives = captured.primitives;
        if (!read_mesh_soups(captured)) {
            return std::nullopt;
        }
        const bool has_exportable_primitive = std::any_of(
            erhe_primitives.begin(), erhe_primitives.end(),
            [this](const erhe::scene::Mesh_primitive& erhe_mesh_primitive) {
                return primitive_export_source(erhe_mesh_primitive) != nullptr;
            }
        );
        if (!has_exportable_primitive) {
            log_gltf->info("glTF export: mesh '{}' has no exportable primitive - node written without a mesh", captured.name);
            return std::nullopt;
        }

        // Meshes carrying caller extension payloads keep a private glTF mesh:
        // collapsing them could merge distinct payloads onto one object.
        const bool has_extension_payloads =
            world_baked ||
            m_arguments.extension_payloads.meshes.contains(erhe_mesh) ||
            [&]() {
                const auto it = m_arguments.extension_payloads.mesh_primitives.lower_bound({erhe_mesh, 0});
                return (it != m_arguments.extension_payloads.mesh_primitives.end()) && (it->first.first == erhe_mesh);
            }();

        Mesh_content_key content_key{std::string{captured.name}, {}};
        if (!has_extension_payloads) {
            for (const erhe::scene::Mesh_primitive& erhe_mesh_primitive : erhe_primitives) {
                const void* source = primitive_export_source(erhe_mesh_primitive);
                if (source == nullptr) {
                    continue;
                }
                content_key.second.emplace_back(source, static_cast<const void*>(erhe_mesh_primitive.material.get()));
            }
            const auto content_fi = m_mesh_content_to_gltf_mesh_index.find(content_key);
            if (content_fi != m_mesh_content_to_gltf_mesh_index.end()) {
                const std::size_t shared_gltf_mesh_index = content_fi->second;
                std::vector<std::optional<std::size_t>>& primitive_index_map = m_erhe_mesh_primitive_index_map[erhe_mesh];
                primitive_index_map.resize(erhe_primitives.size());
                std::size_t gltf_primitive_index = 0;
                for (std::size_t primitive_index = 0; primitive_index < erhe_primitives.size(); ++primitive_index) {
                    if (primitive_export_source(erhe_primitives[primitive_index]) != nullptr) {
                        primitive_index_map[primitive_index] = gltf_primitive_index++;
                    }
                }
                m_erhe_mesh_to_gltf_mesh_index.insert({erhe_mesh, shared_gltf_mesh_index});
                return shared_gltf_mesh_index;
            }
        }

        fastgltf::Mesh gltf_mesh{};
        gltf_mesh.name = std::string{captured.name};
        std::vector<std::optional<std::size_t>>& primitive_index_map = m_erhe_mesh_primitive_index_map[erhe_mesh];
        primitive_index_map.resize(erhe_primitives.size());
        std::vector<std::pair<std::size_t, std::string>> pending_geometry_extensions; // (gltf primitive index, extension members)
        std::vector<std::pair<std::size_t, std::string>> pending_prepared_extensions; // (gltf primitive index, extension members)
        class Retained_primitive
        {
        public:
            std::size_t                                 gltf_primitive_index{0};
            std::shared_ptr<erhe::primitive::Primitive> primitive;
            Gltf_written_soup                           soup{Gltf_written_soup::retained_core};
        };
        std::vector<Retained_primitive> retained_primitives; // the primitives whose soup the file holds as it is
        for (std::size_t primitive_index = 0; primitive_index < erhe_primitives.size(); ++primitive_index) {
            const erhe::scene::Mesh_primitive& erhe_mesh_primitive = erhe_primitives[primitive_index];
            const erhe::primitive::Primitive& erhe_primitive = *erhe_mesh_primitive.primitive.get();
            fastgltf::Primitive gltf_primitive;
            const erhe::primitive::Primitive_render_shape* primitive_render_shape = erhe_primitive.render_shape.get();
            if (primitive_render_shape == nullptr) {
                continue;
            }
            const std::shared_ptr<erhe::primitive::Triangle_soup>& triangle_soup = get_export_soup(*primitive_render_shape);
            const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitive_render_shape->get_geometry_const();
            if (!geometry && !triangle_soup) {
                log_gltf->warn("Mesh primitive has neither triangle soup nor geometry");
                continue;
            }
            if (primitive_export_source(erhe_mesh_primitive) == nullptr) {
                log_gltf->info("glTF export: mesh '{}' primitive {} has no facets - skipped", captured.name, primitive_index);
                continue;
            }
            // The triangle soup, when present, is the primitive's source of
            // truth: soups exist only on imported render primitives (a
            // primitive restored from ERHE_geometry parses to geometry
            // alone), and a geometry alongside a soup is a derived artifact
            // (make_geometry), re-derivable after reload. Exporting the soup
            // keeps the full imported vertex attributes (TEXCOORD_n,
            // JOINTS_n / WEIGHTS_n, COLOR_n) that the welded geometry only
            // holds per-corner. Authored geometry (no soup) exports
            // geometry-normative with the ERHE_geometry extension.
            const std::optional<Gltf_mesh_item_reference>* const world_mesh_item = world_baked
                ? &find_world_mesh_item_reference(*erhe_mesh, primitive_index)
                : nullptr;
            Export_entry export_entry = ((world_mesh_item != nullptr) && world_mesh_item->has_value())
                ? process_world_mesh_item(world_mesh_item->value())
                : (world_baked && triangle_soup)
                ? process_world_baked_soup(*erhe_mesh, primitive_index)
                : triangle_soup
                    ? process_triangle_soup(*erhe_primitive.render_shape, triangle_soup.get(), erhe_primitive.lod_settings)
                    : process_geometry_shape(*erhe_primitive.render_shape, geometry.get());
            for (const fastgltf::Attribute& attribute : export_entry.attributes) {
                gltf_primitive.attributes.emplace_back(attribute.name, attribute.accessorIndex);
            }
            gltf_primitive.indicesAccessor = export_entry.index_buffer_accessor;
            if (erhe_mesh_primitive.material) {
                gltf_primitive.materialIndex = process_material(erhe_mesh_primitive.material.get());
            }
            if (!export_entry.erhe_geometry_extension.empty()) {
                pending_geometry_extensions.emplace_back(gltf_mesh.primitives.size(), export_entry.erhe_geometry_extension);
            }
            if (!export_entry.prepared_extensions.empty()) {
                pending_prepared_extensions.emplace_back(gltf_mesh.primitives.size(), export_entry.prepared_extensions);
            }
            if (export_entry.retained_core) {
                retained_primitives.push_back(Retained_primitive{gltf_mesh.primitives.size(), erhe_mesh_primitive.primitive, Gltf_written_soup::retained_core});
            } else if (export_entry.raw_soup) {
                const Gltf_written_soup written = m_authoring_export_shapes.contains(primitive_render_shape) ? Gltf_written_soup::authoring : Gltf_written_soup::soup;
                retained_primitives.push_back(Retained_primitive{gltf_mesh.primitives.size(), erhe_mesh_primitive.primitive, written});
            }
            primitive_index_map[primitive_index] = gltf_mesh.primitives.size();
            gltf_mesh.primitives.emplace_back(std::move(gltf_primitive));
        }
        std::size_t gltf_mesh_index = m_gltf_asset.meshes.size();
        m_gltf_asset.meshes.emplace_back(std::move(gltf_mesh));
        m_erhe_mesh_to_gltf_mesh_index.insert({erhe_mesh, gltf_mesh_index});
        if (!has_extension_payloads) {
            m_mesh_content_to_gltf_mesh_index.emplace(std::move(content_key), gltf_mesh_index);
        }
        for (auto& [gltf_primitive_index, extension_members] : pending_geometry_extensions) {
            m_geometry_primitive_extensions[{gltf_mesh_index, gltf_primitive_index}] = std::move(extension_members);
        }
        for (auto& [gltf_primitive_index, extension_members] : pending_prepared_extensions) {
            m_prepared_primitive_extensions[{gltf_mesh_index, gltf_primitive_index}] = std::move(extension_members);
        }
        if (m_arguments.written_layout != nullptr) {
            for (const Retained_primitive& retained : retained_primitives) {
                m_arguments.written_layout->retained_primitives.push_back(
                    Gltf_export_written_primitive{.primitive = retained.primitive, .mesh_index = gltf_mesh_index, .primitive_index = retained.gltf_primitive_index, .soup = retained.soup}
                );
            }
        }
        return gltf_mesh_index;
    }

    // Gltf_export_arguments::mesh_item_document: one node, mesh and primitive per item.
    void process_mesh_item_document(decltype(fastgltf::Scene::nodeIndices)& out_node_indices)
    {
        for (std::size_t i = 0, end = m_arguments.mesh_item_document.size(); i < end; ++i) {
            Export_entry export_entry{};
            if (!write_mesh_item_reference(export_entry, m_arguments.mesh_item_document[i])) {
                m_export_failed = true;
                return;
            }
            ++m_prepared_statistics.mesh_item_count;
            fastgltf::Primitive gltf_primitive;
            for (const fastgltf::Attribute& attribute : export_entry.attributes) {
                gltf_primitive.attributes.emplace_back(attribute.name, attribute.accessorIndex);
            }
            gltf_primitive.indicesAccessor = export_entry.index_buffer_accessor;
            const std::string name = fmt::format("mesh_item_{}", i);
            fastgltf::Mesh gltf_mesh{};
            gltf_mesh.name = std::string{name};
            gltf_mesh.primitives.emplace_back(std::move(gltf_primitive));
            const std::size_t gltf_mesh_index = m_gltf_asset.meshes.size();
            m_gltf_asset.meshes.emplace_back(std::move(gltf_mesh));
            if (!export_entry.prepared_extensions.empty()) {
                m_prepared_primitive_extensions[{gltf_mesh_index, 0}] = std::move(export_entry.prepared_extensions);
            }
            fastgltf::Node gltf_node{};
            gltf_node.name      = std::string{name};
            gltf_node.meshIndex = gltf_mesh_index;
            out_node_indices.push_back(m_gltf_asset.nodes.size());
            m_gltf_asset.nodes.emplace_back(std::move(gltf_node));
        }
    }

    // ERHE_geometry extension members per exported (mesh, primitive), merged
    // into the extensions write callback context in export_gltf().
    std::map<std::pair<std::size_t, std::size_t>, std::string> m_geometry_primitive_extensions;

    // Extra unreferenced meshes (doc/editor/gltf_scene_roundtrip.md phase 3):
    // one glTF mesh with one geometry-normative primitive each, exported
    // through the ERHE_geometry path. Used for brush geometry; the caller's
    // asset_extensions_builder resolves the resulting mesh indices via
    // Gltf_export_index_lookup::extra_mesh_indices.
    std::vector<std::optional<std::size_t>> m_extra_mesh_indices;
    void process_extra_meshes()
    {
        m_extra_mesh_indices.resize(m_arguments.extra_meshes.size());
        for (std::size_t i = 0, end = m_arguments.extra_meshes.size(); i < end; ++i) {
            const Gltf_export_extra_mesh& extra_mesh = m_arguments.extra_meshes[i];
            if (!extra_mesh.geometry) {
                log_gltf->warn("glTF export: extra mesh '{}' has no geometry - skipped", extra_mesh.name);
                continue;
            }
            Export_entry export_entry = process_geometry(extra_mesh.geometry.get());
            fastgltf::Mesh gltf_mesh{};
            gltf_mesh.name = extra_mesh.name;
            fastgltf::Primitive gltf_primitive;
            for (const fastgltf::Attribute& attribute : export_entry.attributes) {
                gltf_primitive.attributes.emplace_back(attribute.name, attribute.accessorIndex);
            }
            gltf_primitive.indicesAccessor = export_entry.index_buffer_accessor;
            if (extra_mesh.material) {
                gltf_primitive.materialIndex = process_material(extra_mesh.material.get());
            }
            gltf_mesh.primitives.emplace_back(std::move(gltf_primitive));
            const std::size_t gltf_mesh_index = m_gltf_asset.meshes.size();
            m_gltf_asset.meshes.emplace_back(std::move(gltf_mesh));
            if (!export_entry.erhe_geometry_extension.empty()) {
                m_geometry_primitive_extensions[{gltf_mesh_index, 0}] = export_entry.erhe_geometry_extension;
            }
            m_extra_mesh_indices[i] = gltf_mesh_index;
        }
    }

    // KHR_materials_variants (doc/erhe/usd_compatibility_design.md X4): the asset's
    // variant names and, per variant, the material each mapped primitive
    // binds. The primitive's own "material" is left alone - it is what a
    // loader binds while no variant is selected. Runs after the mesh passes
    // (the mesh and primitive indices must exist) and before
    // combine_buffers() (process_material can embed texture sources).
    void process_material_variants()
    {
        const std::size_t variant_count = m_arguments.material_variants.size();
        if (variant_count == 0) {
            return;
        }
        for (const Gltf_export_material_variant& variant : m_arguments.material_variants) {
            m_gltf_asset.materialVariants.emplace_back(variant.name);
        }
        for (std::size_t variant_index = 0; variant_index < variant_count; ++variant_index) {
            const Gltf_export_material_variant& variant = m_arguments.material_variants[variant_index];
            for (const Gltf_export_material_variant_binding& binding : variant.bindings) {
                if ((binding.mesh == nullptr) || !binding.material) {
                    continue;
                }
                const auto mesh_it = m_erhe_mesh_to_gltf_mesh_index.find(binding.mesh);
                const auto map_it  = m_erhe_mesh_primitive_index_map.find(binding.mesh);
                if ((mesh_it == m_erhe_mesh_to_gltf_mesh_index.end()) ||
                    (map_it == m_erhe_mesh_primitive_index_map.end()) ||
                    (binding.primitive_index >= map_it->second.size()) ||
                    !map_it->second[binding.primitive_index].has_value())
                {
                    log_gltf->warn(
                        "KHR_materials_variants: variant '{}' binds mesh '{}' primitive {}, which is outside the exported asset - skipped",
                        variant.name, get_captured_name(binding.mesh), binding.primitive_index
                    );
                    continue;
                }
                const std::size_t gltf_primitive_index = map_it->second[binding.primitive_index].value();
                fastgltf::Mesh& gltf_mesh = m_gltf_asset.meshes[mesh_it->second];
                fastgltf::Primitive& gltf_primitive = gltf_mesh.primitives[gltf_primitive_index];
                const std::size_t material_index = process_material(binding.material.get());
                const std::vector<fastgltf::MaterialMapping>::const_iterator mapped = std::ranges::find(
                    gltf_primitive.mappings, variant_index, &fastgltf::MaterialMapping::variantIndex
                );
                if (mapped != gltf_primitive.mappings.cend()) {
                    if (mapped->materialIndex == material_index) {
                        continue;
                    }
                    // Two erhe meshes of identical content share one glTF
                    // mesh, and KHR_materials_variants is per glTF primitive:
                    // the first binding written wins.
                    log_gltf->warn(
                        "KHR_materials_variants: variant '{}' binds two materials to mesh '{}' primitive {} - keeping material {}",
                        variant.name, get_captured_name(binding.mesh), binding.primitive_index, mapped->materialIndex
                    );
                    continue;
                }
                gltf_primitive.mappings.push_back(fastgltf::MaterialMapping{.variantIndex = variant_index, .materialIndex = material_index});
            }
        }
        m_gltf_asset.extensionsUsed.emplace_back("KHR_materials_variants");
    }

    std::unordered_map<const erhe::scene::Camera*, std::size_t> m_erhe_camera_to_gltf_camera_index;
    [[nodiscard]] auto process_camera(const erhe::scene::Camera* erhe_camera, const Captured_camera& captured) -> std::size_t
    {
        const auto fi = m_erhe_camera_to_gltf_camera_index.find(erhe_camera);
        if (fi != m_erhe_camera_to_gltf_camera_index.end()) {
            return fi->second;
        }
        const std::size_t gltf_camera_index = m_gltf_asset.cameras.size();
        m_gltf_asset.cameras.push_back(captured.camera);
        m_erhe_camera_to_gltf_camera_index.insert({erhe_camera, gltf_camera_index});
        m_internal_camera_extensions.emplace(gltf_camera_index, captured.extension);
        return gltf_camera_index;
    }

    [[nodiscard]] static auto capture_camera(const erhe::scene::Camera& erhe_camera) -> Captured_camera
    {
        const erhe::scene::Projection erhe_projection = erhe_camera.get_authored_projection();

        // Core glTF cameras are only an interchange approximation of erhe's
        // Projection (yfov/aspect + xmag/ymag cannot express asymmetric
        // frusta or the per-type fov fields); the ERHE_camera extension
        // (doc/editor/gltf_scene_roundtrip.md phase 3) carries full fidelity.
        // glTF requires perspective znear > 0.
        fastgltf::Camera gltf_camera{};
        const float z_near_raw = std::min(erhe_projection.get_z_far(), erhe_projection.get_z_near());
        const float z_far_raw  = std::max(erhe_projection.get_z_far(), erhe_projection.get_z_near());
        const float z_near     = std::max(z_near_raw, 0.0001f);
        const auto make_perspective = [&](const float yfov, const std::optional<float> aspect_ratio) {
            fastgltf::Camera::Perspective perspective{
                .aspectRatio = {},
                .yfov  = std::max(yfov, 0.0001f),
                .zfar  = {},
                .znear = z_near
            };
            if (aspect_ratio.has_value() && (aspect_ratio.value() > 0.0f)) {
                perspective.aspectRatio = aspect_ratio.value();
            }
            // An absent zfar is glTF's infinite far plane; writing the finite
            // depth hint erhe keeps alongside it would silently turn an
            // infinite camera into a clipped one on the next import.
            if (!erhe_projection.infinite_z_far && (z_far_raw > z_near)) {
                perspective.zfar = z_far_raw;
            }
            gltf_camera.camera = perspective;
        };
        // aspect = tan(fov_x / 2) / tan(fov_y / 2), the inverse of the import
        // in parse_camera(). The ratio of the angles themselves is not the
        // aspect ratio.
        const auto fov_aspect_ratio = [](const float fov_x, const float fov_y) -> std::optional<float> {
            if ((fov_x <= 0.0f) || (fov_y <= 0.0f)) {
                return std::nullopt;
            }
            const float tan_y_half = std::tan(0.5f * fov_y);
            if (!(tan_y_half > 0.0f)) {
                return std::nullopt;
            }
            return std::tan(0.5f * fov_x) / tan_y_half;
        };
        switch (erhe_projection.projection_type) {
            case erhe::scene::Projection::Type::perspective_horizontal: {
                // Core glTF has no xfov; best effort without an aspect ratio.
                make_perspective(erhe_projection.fov_x, std::nullopt);
                break;
            }
            case erhe::scene::Projection::Type::perspective_vertical: {
                make_perspective(erhe_projection.fov_y, std::nullopt);
                break;
            }
            case erhe::scene::Projection::Type::perspective: {
                make_perspective(
                    erhe_projection.fov_y,
                    fov_aspect_ratio(erhe_projection.fov_x, erhe_projection.fov_y)
                );
                break;
            }
            case erhe::scene::Projection::Type::perspective_xr: {
                const float yfov = erhe_projection.fov_up - erhe_projection.fov_down;
                make_perspective(
                    yfov,
                    fov_aspect_ratio(erhe_projection.fov_right - erhe_projection.fov_left, yfov)
                );
                break;
            }
            case erhe::scene::Projection::Type::orthographic_horizontal:
            case erhe::scene::Projection::Type::orthographic_vertical:
            case erhe::scene::Projection::Type::orthographic:
            case erhe::scene::Projection::Type::orthographic_rectangle: {
                // glTF xmag / ymag are half extents; erhe's ortho_width /
                // ortho_height are full extents (see parse_camera()).
                // glTF requires orthographic znear >= 0 and zfar > znear,
                // while erhe's orthographic near plane may lie behind the
                // camera: the core camera gets the part of the clip range in
                // front of the camera, ERHE_camera carries the exact range.
                const float ortho_z_near = std::max(z_near_raw, 0.0f);
                const float ortho_z_far  = std::max(z_far_raw, ortho_z_near + 0.0001f);
                gltf_camera.camera = fastgltf::Camera::Orthographic{
                    .xmag  = 0.5f * erhe_projection.ortho_width,
                    .ymag  = 0.5f * erhe_projection.ortho_height,
                    .zfar  = ortho_z_far,
                    .znear = ortho_z_near
                };
                break;
            }
            case erhe::scene::Projection::Type::other:
            case erhe::scene::Projection::Type::generic_frustum:
            default: {
                // No core-glTF equivalent. Write a best-effort perspective
                // approximation instead of aborting the export.
                log_gltf->warn(
                    "glTF export: camera '{}' projection type '{}' has no core glTF equivalent - writing a perspective approximation",
                    erhe_camera.get_name(),
                    erhe::scene::Projection::c_type_strings[static_cast<unsigned int>(erhe_projection.projection_type)]
                );
                make_perspective((erhe_projection.fov_y > 0.0f) ? erhe_projection.fov_y : (glm::pi<float>() / 4.0f), std::nullopt);
                break;
            }
        }
        gltf_camera.name = erhe_camera.get_name();
        return Captured_camera{.camera = std::move(gltf_camera), .extension = make_camera_extension(erhe_camera, erhe_projection)};
    }

    // ERHE_camera extension per emitted glTF camera
    // (doc/editor/gltf_scene_roundtrip.md phase 3): the FULL
    // erhe::scene::Projection (core glTF cameras carry only yfov/aspect +
    // xmag/ymag and cannot express erhe's projection types or asymmetric
    // frusta), plus exposure, shadow_range and the camera Item flags.
    // Floats format with fmt "{}" (shortest round-trip, value-exact).
    std::unordered_map<std::size_t, std::string> m_internal_camera_extensions;
    [[nodiscard]] static auto make_camera_extension(const erhe::scene::Camera& erhe_camera, const erhe::scene::Projection& projection) -> std::string
    {
        return fmt::format(
            "\"ERHE_camera\":{{\"projection_type\":\"{}\""
            ",\"perspective_z_near\":{},\"perspective_z_far\":{},\"orthographic_z_near\":{},\"orthographic_z_far\":{}"
            ",\"fov_x\":{},\"fov_y\":{},\"fov_left\":{},\"fov_right\":{},\"fov_up\":{},\"fov_down\":{}"
            ",\"ortho_left\":{},\"ortho_width\":{},\"ortho_bottom\":{},\"ortho_height\":{}"
            ",\"frustum_left\":{},\"frustum_right\":{},\"frustum_bottom\":{},\"frustum_top\":{}"
            ",\"infinite_z_far\":{}"
            ",\"exposure\":{},\"shadow_range\":{},\"flags\":{},\"properties\":{}}}",
            projection_type_name(projection.projection_type),
            projection.perspective_z_near, projection.perspective_z_far, projection.orthographic_z_near, projection.orthographic_z_far,
            projection.fov_x, projection.fov_y,
            projection.fov_left, projection.fov_right, projection.fov_up, projection.fov_down,
            projection.ortho_left, projection.ortho_width, projection.ortho_bottom, projection.ortho_height,
            projection.frustum_left, projection.frustum_right, projection.frustum_bottom, projection.frustum_top,
            projection.infinite_z_far ? "true" : "false",
            erhe_camera.get_animation_base_value(erhe::scene::Camera::exposure_property),
            erhe_camera.get_animation_base_value(erhe::scene::Camera::shadow_range_property),
            persistent_item_flags_to_json(erhe_camera.get_flag_bits()),
            item_local_properties_to_json(erhe_camera)
        );
    }

    // Appends one tightly packed float accessor (own buffer + buffer view;
    // combine_buffers() later folds it into buffer 0). with_bounds computes
    // per-component min/max, required by the spec for animation input
    // accessors.
    [[nodiscard]] auto add_float_accessor(
        const std::span<const float> values,
        const fastgltf::AccessorType accessor_type,
        const std::size_t            element_count,
        const bool                   with_bounds,
        const std::string_view       name
    ) -> std::size_t
    {
        const std::size_t byte_length  = values.size_bytes();
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        {
            const std::byte* bytes = reinterpret_cast<const std::byte*>(values.data());
            fastgltf::Buffer buffer{
                .byteLength = byte_length,
                .data = fastgltf::sources::Vector{
                    .bytes    = std::vector<std::byte>{bytes, bytes + byte_length},
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(buffer));
        }
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = buffer_index;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = byte_length;
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }

        fastgltf::Accessor accessor{
            .byteOffset      = 0,
            .count           = element_count,
            .normalized      = false,
            .type            = accessor_type,
            .componentType   = fastgltf::ComponentType::Float,
            .max             = {},
            .min             = {},
            .bufferViewIndex = buffer_view_index,
            .sparse          = {},
            .name            = std::string{name}
        };
        if (with_bounds && (element_count > 0)) {
            const std::size_t component_count = values.size() / element_count;
            fastgltf::AccessorBoundsArray min_value{component_count, fastgltf::AccessorBoundsArray::BoundsType::float64};
            fastgltf::AccessorBoundsArray max_value{component_count, fastgltf::AccessorBoundsArray::BoundsType::float64};
            for (std::size_t c = 0; c < component_count; ++c) {
                min_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::max()));
                max_value.set<double>(c, static_cast<double>(std::numeric_limits<float>::lowest()));
            }
            for (std::size_t i = 0; i < element_count; ++i) {
                for (std::size_t c = 0; c < component_count; ++c) {
                    const double v = static_cast<double>(values[(i * component_count) + c]);
                    min_value.set<double>(c, std::min(min_value.get<double>(c), v));
                    max_value.set<double>(c, std::max(max_value.get<double>(c), v));
                }
            }
            accessor.min = std::move(min_value);
            accessor.max = std::move(max_value);
        }
        const std::size_t accessor_index = m_gltf_asset.accessors.size();
        m_gltf_asset.accessors.emplace_back(std::move(accessor));
        return accessor_index;
    }

    // --- Images / samplers / textures (doc/editor/gltf_scene_roundtrip.md phase 0) ---

    // Deduplicated image export: the retained encoded source stream
    // (Gltf_image_source) is embedded verbatim as a buffer view, so the
    // round-trip is byte-exact. nullopt = the texture has no exportable
    // source (empty provider, GPU-only graph-texture bake, unrecognized
    // stream) - slots referencing it are skipped.
    std::unordered_map<const erhe::graphics::Texture*, std::optional<std::size_t>> m_exported_images;
    [[nodiscard]] auto process_image(const erhe::graphics::Texture* texture) -> std::optional<std::size_t>
    {
        ERHE_VERIFY(texture != nullptr);
        const auto fi = m_exported_images.find(texture);
        if (fi != m_exported_images.end()) {
            return fi->second;
        }

        // A Texture item: the image is a view over the item's buffer, no bytes written.
        if (m_arguments.texture_item_provider) {
            const std::optional<Gltf_item_reference> item = m_arguments.texture_item_provider(*texture);
            if (item.has_value()) {
                return write_texture_item_image(*texture, item.value());
            }
        }

        const Captured_texture&                         captured     = get_captured(*texture);
        const std::shared_ptr<const Gltf_image_source>& image_source = captured.image_source;
        if (!image_source || (image_source->get_byte_count() == 0)) {
            log_gltf->warn("glTF export: texture '{}' has no retained source image bytes - texture slot skipped", captured.name);
            m_exported_images.insert({texture, std::nullopt});
            return std::nullopt;
        }
        // The stream, re-read from its file when file-backed. A source that
        // cannot be read (the file changed since the load) fails the whole
        // export rather than dropping the image from the file.
        std::vector<std::byte> source_bytes;
        if (!image_source->read(source_bytes) || source_bytes.empty()) {
            fail_export(fmt::format("the source image of texture '{}' cannot be read", captured.name));
            m_exported_images.insert({texture, std::nullopt});
            return std::nullopt;
        }
        const fastgltf::MimeType mime_type = mime_type_from_string(image_source->mime_type);
        if (mime_type == fastgltf::MimeType::None) {
            // mimeType is required when an image uses a buffer view; without
            // it the file would be invalid.
            log_gltf->warn("glTF export: texture '{}' source stream has unrecognized media type - texture slot skipped", captured.name);
            m_exported_images.insert({texture, std::nullopt});
            return std::nullopt;
        }

        // A quest Scene item (a raw block Gltf_texture_export): a Basis
        // Universal KTX2 image is transcoded to raw ASTC 4x4 blocks; its
        // buffer is filled by finish_ktx2_transcodes(), on the executor.
        const std::span<const std::uint8_t> encoded_bytes{
            reinterpret_cast<const std::uint8_t*>(source_bytes.data()),
            source_bytes.size()
        };
        const bool transcode_to_raw =
            is_raw_block_texture_export(m_arguments.texture_export) &&
            erhe::graphics::is_ktx2_basis(encoded_bytes);
        const bool raw_ktx2 = transcode_to_raw || erhe::graphics::is_ktx2_raw_blocks(encoded_bytes);
        // R1.1: no authoring document has a raw block source (a file parse and the editor's imports refuse them).
        ERHE_VERIFY(!raw_ktx2 || (m_arguments.prepared_mesh_data == Prepared_mesh_data::write));

        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        {
            fastgltf::Buffer image_buffer{
                .byteLength = transcode_to_raw ? std::size_t{0} : source_bytes.size(),
                .data = fastgltf::sources::Vector{
                    .bytes    = transcode_to_raw ? std::vector<std::byte>{} : source_bytes,
                    .mimeType = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            };
            m_gltf_asset.buffers.emplace_back(std::move(image_buffer));
        }
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = buffer_index;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = transcode_to_raw ? std::size_t{0} : source_bytes.size();
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }

        fastgltf::Image gltf_image{};
        gltf_image.data = fastgltf::sources::BufferView{
            .bufferViewIndex = buffer_view_index,
            .mimeType        = mime_type
        };
        gltf_image.name = captured.name;
        const std::size_t image_index = m_gltf_asset.images.size();
        m_gltf_asset.images.emplace_back(std::move(gltf_image));
        m_exported_images.insert({texture, image_index});
        m_image_texture_properties.emplace_back(image_index, captured.properties);
        if (raw_ktx2) {
            m_raw_ktx2_images.insert(image_index);
        }
        if (!transcode_to_raw && (m_arguments.written_layout != nullptr)) {
            m_arguments.written_layout->source_images.push_back(Gltf_export_written_image{.texture = texture, .image_index = image_index});
        }
        if (transcode_to_raw) {
            m_pending_ktx2_transcodes.push_back(
                Pending_ktx2_transcode{
                    .image_index       = image_index,
                    .buffer_index      = buffer_index,
                    .buffer_view_index = buffer_view_index,
                    .source_bytes      = transcode_to_raw ? std::move(source_bytes) : std::vector<std::byte>{},
                    .color_space       = get_ktx2_color_space(captured.properties),
                    .normal_layout     = get_ktx2_normal_layout(captured.properties),
                    .name              = captured.name,
                    .result            = {}
                }
            );
        }
        return image_index;
    }

    // The image of a Texture item (doc/erhe/gltf.md "Texture items"), over a
    // buffer with the item's uri: a raw block KTX2 file named through
    // ERHE_texture_ktx2, or a PNG / JPEG image the texture names as its source;
    // nullopt (the export fails) for a meta that does not parse.
    [[nodiscard]] auto write_texture_item_image(const erhe::graphics::Texture& texture, const Gltf_item_reference& item) -> std::optional<std::size_t>
    {
        const Captured_texture&          captured    = get_captured(texture);
        const std::optional<std::size_t> image_index = write_item_image(captured.name, captured.properties, item);
        m_exported_images.insert({&texture, image_index});
        return image_index;
    }

    [[nodiscard]] auto write_item_image(const std::string_view name, const erhe::graphics::Texture_properties& properties, const Gltf_item_reference& item) -> std::optional<std::size_t>
    {
        const std::optional<Gltf_texture_item_meta> meta = parse_texture_item_meta(item.meta);
        const fastgltf::MimeType mime_type = meta.has_value() ? mime_type_from_string(meta->mime_type) : fastgltf::MimeType::None;
        const bool ktx2 = (mime_type == fastgltf::MimeType::KTX2);
        if (!meta.has_value() || (meta->byte_length == 0) || (!ktx2 && (mime_type != fastgltf::MimeType::PNG) && (mime_type != fastgltf::MimeType::JPEG))) {
            log_gltf->error("glTF export: Texture item '{}' of texture '{}' has a malformed meta - export failed", item.uri, name);
            m_export_failed = true;
            return std::nullopt;
        }
        const std::size_t byte_length  = static_cast<std::size_t>(meta->byte_length);
        const std::size_t buffer_index = m_gltf_asset.buffers.size();
        m_gltf_asset.buffers.push_back(
            fastgltf::Buffer{
                .byteLength = byte_length,
                .data       = fastgltf::sources::URI{
                    .fileByteOffset = 0,
                    .uri            = fastgltf::box<fastgltf::URI>{fastgltf::URI{item.uri}},
                    .mimeType       = fastgltf::MimeType::GltfBuffer
                },
                .name = {}
            }
        );
        const std::size_t buffer_view_index = m_gltf_asset.bufferViews.size();
        {
            fastgltf::BufferView buffer_view{};
            buffer_view.bufferIndex = buffer_index;
            buffer_view.byteOffset  = 0;
            buffer_view.byteLength  = byte_length;
            m_gltf_asset.bufferViews.emplace_back(std::move(buffer_view));
        }
        fastgltf::Image gltf_image{};
        gltf_image.data = fastgltf::sources::BufferView{
            .bufferViewIndex = buffer_view_index,
            .mimeType        = mime_type
        };
        gltf_image.name = std::string{name};
        const std::size_t image_index = m_gltf_asset.images.size();
        m_gltf_asset.images.emplace_back(std::move(gltf_image));
        m_image_texture_properties.emplace_back(image_index, properties);
        if (ktx2) {
            m_raw_ktx2_images.insert(image_index);
        }
        ++m_texture_statistics.texture_item_count;
        return image_index;
    }

    // Per written image, the texture properties ERHE_texture_properties carries.
    std::vector<std::pair<std::size_t, erhe::graphics::Texture_properties>> m_image_texture_properties;

    // Raw block KTX2 images (written through ERHE_texture_ktx2, not
    // KHR_texture_basisu, which is only for Basis Universal payloads), and
    // the (texture, image) pairs the asset-root ERHE_texture_ktx2 extension
    // lists.
    std::unordered_set<std::size_t>                  m_raw_ktx2_images;
    std::vector<std::pair<std::size_t, std::size_t>> m_texture_ktx2_entries;

    class Pending_ktx2_transcode
    {
    public:
        std::size_t                              image_index      {0};
        std::size_t                              buffer_index     {0};
        std::size_t                              buffer_view_index{0};
        std::vector<std::byte>                   source_bytes; // the Basis Universal stream
        erhe::graphics::Ktx2_color_space         color_space{erhe::graphics::Ktx2_color_space::srgb};
        erhe::graphics::Ktx2_normal_layout       normal_layout{erhe::graphics::Ktx2_normal_layout::detect};
        std::string                              name;
        std::vector<std::uint8_t>                result;
    };
    std::vector<Pending_ktx2_transcode> m_pending_ktx2_transcodes;
    Gltf_export_texture_statistics      m_texture_statistics;
    // Set when a texture source that must be written cannot be read
    // (Gltf_image_source::read()); export_gltf() then returns nothing.
    bool                                m_export_failed{false};
    std::vector<std::string>            m_errors; // what the user is told
    std::vector<std::string>            m_lost_content; // Gltf_export_document::lost_content
    bool                                m_is_written{false}; // export_gltf() was called: its working state is used up

    // Runs the Basis -> raw block (ASTC 4x4 / BC) transcodes process_image() queued, in
    // parallel on the executor, and fills their buffers. A failed transcode
    // writes the Basis source through KHR_texture_basisu instead. After every
    // material pass, before combine_buffers().
    void finish_ktx2_transcodes()
    {
        if (m_pending_ktx2_transcodes.empty()) {
            return;
        }
        ERHE_PROFILE_FUNCTION();
        const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
        if (m_arguments.progress != nullptr) {
            m_arguments.progress->begin_stage(Gltf_export_stage::textures, m_pending_ktx2_transcodes.size());
        }
        const auto transcode = [this](const std::size_t i) {
            Pending_ktx2_transcode& pending = m_pending_ktx2_transcodes[i];
            const std::span<const std::uint8_t> source_bytes{
                reinterpret_cast<const std::uint8_t*>(pending.source_bytes.data()),
                pending.source_bytes.size()
            };
            const erhe::graphics::Ktx2_supercompression supercompression = is_uncompressed_texture_export(m_arguments.texture_export)
                ? erhe::graphics::Ktx2_supercompression::none
                : erhe::graphics::Ktx2_supercompression::zstd;
            pending.result = erhe::graphics::transcode_ktx2_basis_to_raw_blocks(source_bytes, erhe::graphics::Ktx2_block_target::astc_4x4, pending.color_space, supercompression, pending.normal_layout);
            if (m_arguments.progress != nullptr) {
                m_arguments.progress->advance();
            }
        };
        if ((m_arguments.executor != nullptr) && (m_pending_ktx2_transcodes.size() > 1)) {
            ::tf::Taskflow taskflow;
            for (std::size_t i = 0, end = m_pending_ktx2_transcodes.size(); i < end; ++i) {
                taskflow.emplace([&transcode, i]() { transcode(i); });
            }
            erhe::task::run_and_wait(*m_arguments.executor, taskflow);
        } else {
            for (std::size_t i = 0, end = m_pending_ktx2_transcodes.size(); i < end; ++i) {
                transcode(i);
            }
        }

        for (Pending_ktx2_transcode& pending : m_pending_ktx2_transcodes) {
            const bool ok = !pending.result.empty();
            std::vector<std::byte> bytes;
            if (ok) {
                const std::byte* const begin = reinterpret_cast<const std::byte*>(pending.result.data());
                bytes.assign(begin, begin + pending.result.size());
                ++m_texture_statistics.transcoded_count;
                m_texture_statistics.source_byte_count     += pending.source_bytes.size();
                m_texture_statistics.transcoded_byte_count += pending.result.size();
            } else {
                log_gltf->warn("glTF export: raw block transcode of image '{}' failed - the Basis Universal source is written", pending.name);
                bytes = std::move(pending.source_bytes);
                ++m_texture_statistics.transcode_failed_count;
                m_raw_ktx2_images.erase(pending.image_index);
                for (auto it = m_texture_ktx2_entries.begin(); it != m_texture_ktx2_entries.end();) {
                    if (it->second == pending.image_index) {
                        m_gltf_asset.textures[it->first].basisuImageIndex = pending.image_index;
                        declare_extension_used    ("KHR_texture_basisu");
                        declare_extension_required("KHR_texture_basisu");
                        it = m_texture_ktx2_entries.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            const std::size_t byte_count = bytes.size();
            fastgltf::Buffer& buffer = m_gltf_asset.buffers[pending.buffer_index];
            buffer.byteLength = byte_count;
            buffer.data = fastgltf::sources::Vector{
                .bytes    = std::move(bytes),
                .mimeType = fastgltf::MimeType::GltfBuffer
            };
            m_gltf_asset.bufferViews[pending.buffer_view_index].byteLength = byte_count;
            pending.result = std::vector<std::uint8_t>{};
        }
        m_texture_statistics.transcode_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count();
        m_pending_ktx2_transcodes.clear();
    }

    std::vector<std::pair<erhe::primitive::Material_sampler_state, std::size_t>> m_exported_samplers;
    [[nodiscard]] auto process_sampler(const erhe::primitive::Material_sampler_state& state) -> std::size_t
    {
        for (const auto& exported : m_exported_samplers) {
            if (exported.first == state) {
                return exported.second;
            }
        }
        const erhe::graphics::Sampler_create_info create_info = erhe::primitive::to_sampler_create_info(state);

        fastgltf::Sampler gltf_sampler{};
        const bool min_linear = (create_info.min_filter == erhe::graphics::Filter::linear);
        switch (create_info.mipmap_mode) {
            case erhe::graphics::Sampler_mipmap_mode::not_mipmapped: gltf_sampler.minFilter = min_linear ? fastgltf::Filter::Linear             : fastgltf::Filter::Nearest;             break;
            case erhe::graphics::Sampler_mipmap_mode::nearest:       gltf_sampler.minFilter = min_linear ? fastgltf::Filter::LinearMipMapNearest : fastgltf::Filter::NearestMipMapNearest; break;
            case erhe::graphics::Sampler_mipmap_mode::linear:        gltf_sampler.minFilter = min_linear ? fastgltf::Filter::LinearMipMapLinear  : fastgltf::Filter::NearestMipMapLinear;  break;
            default:                                                 gltf_sampler.minFilter = fastgltf::Filter::Linear; break;
        }
        gltf_sampler.magFilter = (create_info.mag_filter == erhe::graphics::Filter::linear)
            ? fastgltf::Filter::Linear
            : fastgltf::Filter::Nearest;
        const auto to_gltf_wrap = [](const erhe::graphics::Sampler_address_mode mode) -> fastgltf::Wrap {
            switch (mode) {
                case erhe::graphics::Sampler_address_mode::repeat:          return fastgltf::Wrap::Repeat;
                case erhe::graphics::Sampler_address_mode::clamp_to_edge:   return fastgltf::Wrap::ClampToEdge;
                case erhe::graphics::Sampler_address_mode::mirrored_repeat: return fastgltf::Wrap::MirroredRepeat;
                default:                                                    return fastgltf::Wrap::Repeat;
            }
        };
        gltf_sampler.wrapS = to_gltf_wrap(create_info.address_mode[0]);
        gltf_sampler.wrapT = to_gltf_wrap(create_info.address_mode[1]);

        const std::size_t sampler_index = m_gltf_asset.samplers.size();
        m_gltf_asset.samplers.emplace_back(std::move(gltf_sampler));
        m_exported_samplers.emplace_back(state, sampler_index);
        return sampler_index;
    }

    // fastgltf refuses a texture without an image and does not know ERHE_texture_ktx2, so for the check the core source names those images.
    [[nodiscard]] auto validate_document() -> fastgltf::Error
    {
        for (const auto& [texture_index, image_index] : m_texture_ktx2_entries) {
            m_gltf_asset.textures[texture_index].imageIndex = image_index;
        }
        const fastgltf::Error error = fastgltf::validate(m_gltf_asset);
        for (const auto& [texture_index, image_index] : m_texture_ktx2_entries) {
            m_gltf_asset.textures[texture_index].imageIndex.reset();
        }
        return error;
    }

    [[nodiscard]] auto is_ktx2_image(const std::size_t image_index) const -> bool
    {
        const fastgltf::sources::BufferView* buffer_view = std::get_if<fastgltf::sources::BufferView>(&m_gltf_asset.images.at(image_index).data);
        return (buffer_view != nullptr) && (buffer_view->mimeType == fastgltf::MimeType::KTX2);
    }

    std::map<std::pair<std::size_t, std::optional<std::size_t>>, std::size_t> m_exported_textures;
    [[nodiscard]] auto process_texture(const erhe::graphics::Texture* texture, const erhe::primitive::Material_sampler_state& sampler) -> std::optional<std::size_t>
    {
        const std::optional<std::size_t> image_index = process_image(texture);
        if (!image_index.has_value()) {
            return std::nullopt;
        }
        return process_image_texture(image_index.value(), sampler);
    }

    // The image of a material override's slot item, one per item uri.
    std::unordered_map<std::string, std::optional<std::size_t>> m_exported_slot_item_images;
    [[nodiscard]] auto process_slot_item_image(const Gltf_slot_texture_item& slot_item) -> std::optional<std::size_t>
    {
        const auto fi = m_exported_slot_item_images.find(slot_item.item.uri);
        if (fi != m_exported_slot_item_images.end()) {
            return fi->second;
        }
        const std::optional<std::size_t> image_index = write_item_image(slot_item.image_name, slot_item.properties, slot_item.item);
        m_exported_slot_item_images.emplace(slot_item.item.uri, image_index);
        return image_index;
    }

    [[nodiscard]] auto process_image_texture(const std::size_t image_index, const erhe::primitive::Material_sampler_state& sampler) -> std::optional<std::size_t>
    {
        const std::optional<std::size_t> sampler_index = process_sampler(sampler);
        const std::pair<std::size_t, std::optional<std::size_t>> key{image_index, sampler_index};
        const auto fi = m_exported_textures.find(key);
        if (fi != m_exported_textures.end()) {
            return fi->second;
        }
        fastgltf::Texture gltf_texture{};
        if (m_raw_ktx2_images.contains(image_index)) {
            // Raw block KTX2 (ERHE_texture_ktx2): no core source and no
            // KHR_texture_basisu; the asset-root extension names the image.
            m_texture_ktx2_entries.emplace_back(m_gltf_asset.textures.size(), image_index);
        } else if (is_ktx2_image(image_index)) {
            // KTX2 (Basis Universal) images are written through
            // KHR_texture_basisu; core `source` only names PNG / JPEG. There
            // is no fallback image, so the extension is also required.
            gltf_texture.basisuImageIndex = image_index;
            declare_extension_used    ("KHR_texture_basisu");
            declare_extension_required("KHR_texture_basisu");
        } else {
            gltf_texture.imageIndex = image_index;
        }
        if (sampler_index.has_value()) {
            gltf_texture.samplerIndex = sampler_index.value();
        }
        const std::size_t texture_index = m_gltf_asset.textures.size();
        m_gltf_asset.textures.emplace_back(std::move(gltf_texture));
        m_exported_textures.insert({key, texture_index});
        return texture_index;
    }

    // Fills a fastgltf TextureInfo / NormalTextureInfo / OcclusionTextureInfo
    // from an erhe material texture slot; false = slot empty or texture has
    // no exportable source. Writes KHR_texture_transform when the slot's UV
    // transform is non-default.
    bool m_uses_texture_transform{false};
    // slot_item: a material override's value for the slot, or null.
    template <typename Texture_info>
    [[nodiscard]] auto fill_texture_info(const erhe::primitive::Material_texture_sampler& slot, const std::optional<Gltf_slot_texture_item>* const slot_item, Texture_info& out) -> bool
    {
        std::optional<std::size_t> texture_index{};
        if ((slot_item != nullptr) && slot_item->has_value()) {
            if (slot_item->value().item.uri.empty()) {
                return false;
            }
            const std::optional<std::size_t> image_index = process_slot_item_image(slot_item->value());
            if (!image_index.has_value()) {
                return false;
            }
            erhe::primitive::Material_sampler_state sampler = slot.sampler;
            if (slot_item->value().mipmap_mode.has_value()) {
                sampler.mipmap_mode = slot_item->value().mipmap_mode.value();
            }
            texture_index = process_image_texture(image_index.value(), sampler);
        } else {
            if (!slot.texture_reference) {
                return false;
            }
            const erhe::graphics::Texture* texture = slot.texture_reference->get_referenced_texture();
            if (texture == nullptr) {
                return false;
            }
            texture_index = process_texture(texture, slot.sampler);
        }
        if (!texture_index.has_value()) {
            return false;
        }
        out.textureIndex  = texture_index.value();
        switch (slot.texgen_mode) {
            case erhe::primitive::Texgen_mode::uv0: out.texCoordIndex = 0; break;
            case erhe::primitive::Texgen_mode::uv1: out.texCoordIndex = 1; break;
            case erhe::primitive::Texgen_mode::uv2: out.texCoordIndex = 2; break;
            default: {
                // Non-UV texgen modes ride the ERHE_material extension
                // (record_material_extensions); the core index stays 0.
                out.texCoordIndex = 0;
                break;
            }
        }
        const bool has_transform =
            (slot.rotation != 0.0f) ||
            (slot.offset != glm::vec2{0.0f, 0.0f}) ||
            (slot.scale != glm::vec2{1.0f, 1.0f});
        if (has_transform) {
            out.transform.emplace();
            out.transform->rotation = slot.rotation;
            out.transform->uvOffset = fastgltf::math::nvec2{slot.offset.x, slot.offset.y};
            out.transform->uvScale  = fastgltf::math::nvec2{slot.scale.x, slot.scale.y};
            m_uses_texture_transform = true;
        }
        return true;
    }

    // --- Animations (doc/editor/gltf_scene_roundtrip.md phase 0) ---
    // Animation_sampler storage is already glTF-native (timestamps + flat
    // output floats, CUBICSPLINE interleaved [in_tangent, value, out_tangent],
    // quaternions in glTF [x,y,z,w] order), so export is a near-passthrough.
    // A channel core glTF has no carrier for goes to ERHE_animation
    // (doc/gltf_extensions/ERHE_animation.md).

    [[nodiscard]] static auto from_erhe(const erhe::scene::Animation_path path) -> fastgltf::AnimationPath
    {
        switch (path) {
            case erhe::scene::Animation_path::TRANSLATION: return fastgltf::AnimationPath::Translation;
            case erhe::scene::Animation_path::ROTATION:    return fastgltf::AnimationPath::Rotation;
            case erhe::scene::Animation_path::SCALE:       return fastgltf::AnimationPath::Scale;
            default:                                       return fastgltf::AnimationPath::Translation;
        }
    }

    [[nodiscard]] static auto from_erhe(const erhe::scene::Animation_interpolation_mode mode) -> fastgltf::AnimationInterpolation
    {
        switch (mode) {
            case erhe::scene::Animation_interpolation_mode::STEP:        return fastgltf::AnimationInterpolation::Step;
            case erhe::scene::Animation_interpolation_mode::LINEAR:      return fastgltf::AnimationInterpolation::Linear;
            case erhe::scene::Animation_interpolation_mode::CUBICSPLINE: return fastgltf::AnimationInterpolation::CubicSpline;
            default:                                                     return fastgltf::AnimationInterpolation::Linear;
        }
    }

    void process_animations()
    {
        for (const Captured_animation& animation : m_animations) {
            process_animation(animation);
        }
    }

    // Where the target of an ERHE_animation channel is in the file; the uid is read after stamp_uids().
    enum class Animation_target_location : unsigned int {
        outside = 0, // content the export does not write
        node,
        material,
        scene,
        path         // an item the exporter writes no uid for; the reader finds it in the scene
    };
    class Exported_animation_channel
    {
    public:
        std::size_t               sampler_index{0};
        Animation_target_location target_location{Animation_target_location::outside};
        std::size_t               target_index{0}; // glTF node or material index
        std::string               target_path;     // Animation_target_location::path only
        std::string               property_name;
    };
    class Exported_animation
    {
    public:
        std::optional<std::size_t>               placeholder_sampler;
        std::optional<float>                     start_time;
        std::optional<float>                     end_time;
        std::vector<Exported_animation_channel>  channels;
    };
    std::map<std::size_t, Exported_animation> m_animation_extensions; // by glTF animation index

    void locate_animation_target(const Captured_animation_channel& captured, Exported_animation_channel& channel) const
    {
        const erhe::Item_base& target = *captured.channel.target;
        if (dynamic_cast<const erhe::scene::Scene*>(&target) != nullptr) {
            if (captured.targets_exported_scene) {
                channel.target_location = Animation_target_location::scene;
            }
            return;
        }
        if (const erhe::primitive::Material* const material = dynamic_cast<const erhe::primitive::Material*>(&target); material != nullptr) {
            const auto it = m_exported_materials.find(material);
            if (it == m_exported_materials.end()) {
                return;
            }
            // A proxy has no uid in this file: its identity is in its own container.
            if (!m_arguments.material_asset_references.contains(material)) {
                channel.target_location = Animation_target_location::material;
                channel.target_index    = it->second;
                return;
            }
        } else if (const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&target); node != nullptr) {
            const auto it = m_erhe_node_to_gltf_node_index.find(node);
            if (it != m_erhe_node_to_gltf_node_index.end()) {
                channel.target_location = Animation_target_location::node;
                channel.target_index    = it->second;
            }
            return;
        } else if (const erhe::Typed* const prim = dynamic_cast<const erhe::Typed*>(&target); prim != nullptr) {
            const auto it = m_erhe_prim_to_gltf_node_index.find(prim);
            if (it != m_erhe_prim_to_gltf_node_index.end()) {
                channel.target_location = Animation_target_location::node;
                channel.target_index    = it->second;
                return;
            }
            if (dynamic_cast<const erhe::Scope*>(prim) != nullptr) {
                return;
            }
        }
        channel.target_location = Animation_target_location::path;
        channel.target_path     = captured.target_path;
    }

    [[nodiscard]] auto add_animation_sampler(
        fastgltf::Animation&                            gltf_animation,
        const std::span<const float>                    timestamps,
        const std::span<const float>                    values,
        const std::size_t                               component_count,
        const erhe::scene::Animation_interpolation_mode interpolation_mode
    ) -> std::size_t
    {
        fastgltf::AccessorType output_type{fastgltf::AccessorType::Scalar};
        switch (component_count) {
            case 1:  output_type = fastgltf::AccessorType::Scalar; break;
            case 2:  output_type = fastgltf::AccessorType::Vec2;   break;
            case 3:  output_type = fastgltf::AccessorType::Vec3;   break;
            case 4:  output_type = fastgltf::AccessorType::Vec4;   break;
            default: ERHE_FATAL("unexpected component count");
        }
        fastgltf::AnimationSampler gltf_sampler{};
        // Animation input accessors require min / max.
        gltf_sampler.inputAccessor  = add_float_accessor(timestamps, fastgltf::AccessorType::Scalar, timestamps.size(), true, "animation_input");
        gltf_sampler.outputAccessor = add_float_accessor(values, output_type, values.size() / component_count, false, "animation_output");
        gltf_sampler.interpolation  = from_erhe(interpolation_mode);
        const std::size_t gltf_sampler_index = gltf_animation.samplers.size();
        gltf_animation.samplers.emplace_back(std::move(gltf_sampler));
        return gltf_sampler_index;
    }

    void process_animation(const Captured_animation& animation)
    {
        fastgltf::Animation gltf_animation{};
        gltf_animation.name = std::string{animation.name};
        Exported_animation extension{
            .placeholder_sampler = {},
            .start_time          = animation.local_start_time,
            .end_time            = animation.local_end_time,
            .channels            = {}
        };
        const bool has_bounds = extension.start_time.has_value() || extension.end_time.has_value();
        if (!has_bounds) {
            const float start = animation.start_time;
            const float end   = animation.end_time;
            if ((animation.first_time < start) || (animation.last_time > end)) {
                // Keep a default range that deliberately excludes keys distinct from a legacy file.
                extension.start_time = start;
                extension.end_time   = end;
            }
        }

        // (erhe sampler index, component count) -> glTF sampler index, filled lazily: the output accessor type comes
        // from the channel's property, and a sampler only skipped channels reference is not written.
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> sampler_map;

        std::string skipped;
        const auto skip_channel = [&skipped](const Captured_animation_channel& captured, const std::string_view reason) {
            skipped += fmt::format(
                "{}'{}' of '{}' ({})",
                skipped.empty() ? "" : ", ",
                (captured.channel.property != nullptr) ? captured.channel.property->get_name() : std::string_view{"<no property>"},
                captured.channel.target ? captured.target_name : std::string{"<no target>"},
                reason
            );
        };

        for (const Captured_animation_channel& captured : animation.channels) {
            const erhe::scene::Animation_channel& channel = captured.channel;
            if (!channel.target || (channel.property == nullptr)) {
                skip_channel(captured, "drives nothing");
                continue;
            }
            const std::size_t component_count = erhe::scene::get_component_count(channel);
            if (component_count == 0) {
                skip_channel(captured, "its type has no keyframe form");
                continue;
            }
            if (channel.sampler_index >= animation.samplers.size()) {
                skip_channel(captured, "no sampler");
                continue;
            }
            const erhe::scene::Animation_sampler& sampler     = animation.samplers[channel.sampler_index];
            const bool                            cubic       = (sampler.interpolation_mode == erhe::scene::Animation_interpolation_mode::CUBICSPLINE);
            const std::size_t                     value_count = sampler.timestamps.size() * component_count * (cubic ? 3 : 1);
            if (sampler.timestamps.empty() || (sampler.data.size() < value_count)) {
                skip_channel(captured, "inconsistent keyframe data");
                continue;
            }
            Exported_animation_channel extension_channel{};
            locate_animation_target(captured, extension_channel);
            if (extension_channel.target_location == Animation_target_location::outside) {
                skip_channel(captured, "outside the exported content");
                continue;
            }

            const std::pair<std::size_t, std::size_t> sampler_key{channel.sampler_index, component_count};
            auto sampler_it = sampler_map.find(sampler_key);
            if (sampler_it == sampler_map.end()) {
                const std::size_t gltf_sampler_index = add_animation_sampler(
                    gltf_animation, sampler.timestamps, std::span<const float>{sampler.data}.first(value_count), component_count, sampler.interpolation_mode
                );
                sampler_it = sampler_map.emplace(sampler_key, gltf_sampler_index).first;
            }

            // Core glTF: one channel per (node, path), and at least two keys in a CUBICSPLINE sampler.
            const erhe::scene::Animation_path path = erhe::scene::get_animation_path(channel);
            const bool is_core_channel =
                (path != erhe::scene::Animation_path::INVALID) &&
                (!cubic || (sampler.timestamps.size() >= 2)) &&
                std::none_of(
                    gltf_animation.channels.begin(), gltf_animation.channels.end(),
                    [&extension_channel, path](const fastgltf::AnimationChannel& other) {
                        return (other.nodeIndex.value() == extension_channel.target_index) && (other.path == from_erhe(path));
                    }
                );
            if (is_core_channel) {
                fastgltf::AnimationChannel gltf_channel{};
                gltf_channel.samplerIndex = sampler_it->second;
                gltf_channel.nodeIndex    = extension_channel.target_index;
                gltf_channel.path         = from_erhe(path);
                gltf_animation.channels.emplace_back(std::move(gltf_channel));
                continue;
            }
            extension_channel.sampler_index = sampler_it->second;
            extension_channel.property_name = captured.property_name;
            extension.channels.push_back(std::move(extension_channel));
        }

        if (!skipped.empty()) {
            log_gltf->warn("glTF export: animation '{}' is written without the channels the file cannot hold: {}", animation.name, skipped);
        }
        if (gltf_animation.channels.empty()) {
            if (extension.channels.empty() && !animation.channels.empty() && !has_bounds && !is_placed_by_exported_sequence(animation)) {
                log_gltf->warn("glTF export: animation '{}' has no exportable channels - skipped", animation.name);
                return;
            }
            // Core glTF requires a channel and a sampler: one that targets no node, which every reader ignores.
            constexpr std::array<float, 1> placeholder_timestamps{0.0f};
            constexpr std::array<float, 3> placeholder_values{0.0f, 0.0f, 0.0f};
            extension.placeholder_sampler = add_animation_sampler(
                gltf_animation, placeholder_timestamps, placeholder_values, 3, erhe::scene::Animation_interpolation_mode::STEP
            );
            fastgltf::AnimationChannel gltf_channel{};
            gltf_channel.samplerIndex = extension.placeholder_sampler.value();
            gltf_channel.path         = fastgltf::AnimationPath::Translation;
            gltf_animation.channels.emplace_back(std::move(gltf_channel));
        }
        const std::size_t gltf_animation_index = m_gltf_asset.animations.size();
        if (extension.placeholder_sampler.has_value() || !extension.channels.empty() || extension.start_time.has_value() || extension.end_time.has_value()) {
            m_animation_extensions.emplace(gltf_animation_index, std::move(extension));
        }
        m_exported_animations.insert({animation.animation.get(), gltf_animation_index});
        m_gltf_asset.animations.emplace_back(std::move(gltf_animation));
    }

    [[nodiscard]] auto is_placed_by_exported_sequence(const Captured_animation& animation) const -> bool
    {
        for (const Captured_sequence& sequence : m_sequences) {
            for (const Captured_clip& clip : sequence.clips) {
                if (clip.animation == animation.animation) {
                    return true;
                }
            }
        }
        return false;
    }

    // The ERHE_sequences JSON value; after process_animations().
    [[nodiscard]] auto write_sequences_extension() const -> std::string
    {
        std::string out{"{\"version\":1,\"sequences\":["};
        const char* sequence_separator = "";
        for (const Captured_sequence& sequence : m_sequences) {
            out += sequence_separator;
            out += sequence.members;
            out += ",\"clips\":[";
            const char* separator = "";
            for (const Captured_clip& clip : sequence.clips) {
                out += fmt::format("{}{{\"track\":{}", separator, clip.track);
                if (clip.animation) {
                    const auto it = m_exported_animations.find(clip.animation.get());
                    if (it != m_exported_animations.end()) {
                        out += fmt::format(",\"animation\":{}", it->second);
                    } else {
                        log_gltf->warn(
                            "glTF export: sequence '{}' places the animation '{}', which the file does not hold - the clip is written without it",
                            sequence.name, clip.animation_name
                        );
                    }
                }
                out += fmt::format(",\"properties\":{}}}", clip.properties);
                separator = ",";
            }
            out += "]}";
            sequence_separator = ",";
        }
        out += "]}";
        return out;
    }

    // The ERHE_item_flags JSON value, empty without an entry; reports the flags without a place. After every pass that gives an index.
    [[nodiscard]] auto write_item_flags_extension() -> std::string
    {
        const auto find_index = [](const auto& indices, const auto* const item) -> std::optional<std::size_t> {
            const auto i = indices.find(item);
            return (i != indices.end()) ? std::optional<std::size_t>{i->second} : std::optional<std::size_t>{};
        };
        class Table
        {
        public:
            const char* array_name;
            const char* index_name;
            std::string entries;
        };
        Table materials {"materials",  "material",  {}};
        Table images    {"images",     "image",     {}};
        Table animations{"animations", "animation", {}};
        Table skins     {"skins",      "skin",      {}};
        for (const Captured_user_flags& item : m_user_flags) {
            if (find_index(m_erhe_node_to_gltf_node_index, item.node).has_value() || find_index(m_erhe_prim_to_gltf_node_index, item.prim).has_value()) {
                continue; // ERHE_node has them
            }
            if (m_arguments.material_asset_references.contains(item.material)) {
                continue; // the file that defines the material has them
            }
            Table*                     table = nullptr;
            std::optional<std::size_t> index;
            if (item.material != nullptr) {
                table = &materials;
                index = find_index(m_exported_materials, item.material);
            } else if (item.texture != nullptr) {
                table = &images;
                index = find_index(m_exported_images, item.texture);
            } else if (item.animation != nullptr) {
                table = &animations;
                index = find_index(m_exported_animations, item.animation);
            } else if (item.skin != nullptr) {
                table = &skins;
                index = find_index(m_exported_skins, item.skin);
            }
            if (!index.has_value()) {
                add_loss(fmt::format("'{}' has settings a glTF file cannot hold - they are not written: {}", item.name, fmt::join(item.flags, ", ")));
                continue;
            }
            table->entries += fmt::format(
                "{}{{\"{}\":{},\"user_flags\":[\"{}\"]}}",
                table->entries.empty() ? "" : ",", table->index_name, index.value(), fmt::join(item.flags, "\",\"")
            );
        }
        std::string out;
        for (const Table* const table : {&materials, &images, &animations, &skins}) {
            if (!table->entries.empty()) {
                out += fmt::format(",\"{}\":[{}]", table->array_name, table->entries);
            }
        }
        return out.empty() ? out : fmt::format("{{\"version\":1{}}}", out);
    }

    // The ERHE_animation JSON value; after stamp_uids().
    [[nodiscard]] auto write_animation_extension() const -> std::string
    {
        std::string out{"{\"version\":1,\"animations\":["};
        const char* animation_separator = "";
        for (const auto& [animation_index, extension] : m_animation_extensions) {
            out += fmt::format("{}{{\"animation\":{}", animation_separator, animation_index);
            if (extension.placeholder_sampler.has_value()) {
                out += fmt::format(",\"placeholder_sampler\":{}", extension.placeholder_sampler.value());
            }
            if (extension.start_time.has_value()) {
                out += fmt::format(",\"start_time\":{}", extension.start_time.value());
            }
            if (extension.end_time.has_value()) {
                out += fmt::format(",\"end_time\":{}", extension.end_time.value());
            }
            out += ",\"channels\":[";
            const char* channel_separator = "";
            for (const Exported_animation_channel& channel : extension.channels) {
                out += fmt::format("{}{{\"sampler\":{},\"target\":{{", channel_separator, channel.sampler_index);
                switch (channel.target_location) {
                    case Animation_target_location::node: {
                        out += "\"uid\":";
                        append_json_string(out, m_gltf_asset.nodes[channel.target_index].uid);
                        break;
                    }
                    case Animation_target_location::material: {
                        out += "\"uid\":";
                        append_json_string(out, m_gltf_asset.materials[channel.target_index].uid);
                        break;
                    }
                    case Animation_target_location::path: {
                        out += "\"path\":";
                        append_json_string(out, channel.target_path);
                        break;
                    }
                    default: {
                        out += "\"scene\":0";
                        break;
                    }
                }
                out += "},\"property\":";
                append_json_string(out, channel.property_name);
                out += "}";
                channel_separator = ",";
            }
            out += "]}";
            animation_separator = ",";
        }
        out += "]}";
        return out;
    }

    std::unordered_map<const erhe::scene::Animation*, std::size_t> m_exported_animations;

    // --- Skins (doc/editor/gltf_scene_roundtrip.md phase 0) ---
    // Recorded during the node pass (a skin's joint nodes may come later in
    // traversal order), emitted after it when every node index is known.
    // Skin_data::skeleton round-trips when it is set and its node is inside the
    // exported subtree; otherwise the optional glTF skeleton field is omitted.

    std::vector<std::pair<std::size_t, const erhe::scene::Skin*>>       m_pending_node_skins; // gltf node index -> skin
    std::unordered_map<const erhe::scene::Skin*, std::optional<std::size_t>> m_exported_skins;

    enum class Influence_value : unsigned int { joint, weight };

    // glTF requires JOINTS_0 and WEIGHTS_0 on every primitive of a skinned node.
    // One without them follows the first joint, as erhe draws it (doc/erhe/primitive.md).
    void complete_influences(fastgltf::Mesh& mesh)
    {
        for (fastgltf::Primitive& primitive : mesh.primitives) {
            if (
                (primitive.findAttribute("JOINTS_0")  != primitive.attributes.end()) &&
                (primitive.findAttribute("WEIGHTS_0") != primitive.attributes.end())
            ) {
                continue;
            }
            std::erase_if(primitive.attributes, [](const fastgltf::Attribute& attribute) {
                return std::string_view{attribute.name}.starts_with("JOINTS_") || std::string_view{attribute.name}.starts_with("WEIGHTS_");
            });
            const std::size_t         vertex_count = m_gltf_asset.accessors[primitive.findAttribute("POSITION")->accessorIndex].count;
            constexpr std::size_t     stride       = 4;
            std::vector<uint8_t>      joints (vertex_count * stride, uint8_t{0});
            std::vector<uint8_t>      weights(vertex_count * stride, uint8_t{0});
            for (std::size_t i = 0; i < vertex_count; ++i) {
                weights[i * stride] = 255;
            }
            const auto add_attribute = [this, &primitive, vertex_count](const char* const name, std::vector<uint8_t>&& bytes, const Influence_value value) {
                const std::size_t view = add_stream_view(std::move(bytes), stride);
                primitive.attributes.emplace_back(std::string{name}, m_gltf_asset.accessors.size());
                m_gltf_asset.accessors.emplace_back(
                    fastgltf::Accessor{
                        .byteOffset      = 0,
                        .count           = vertex_count,
                        .normalized      = (value == Influence_value::weight),
                        .type            = fastgltf::AccessorType::Vec4,
                        .componentType   = fastgltf::ComponentType::UnsignedByte,
                        .max             = {},
                        .min             = {},
                        .bufferViewIndex = view,
                        .sparse          = {},
                        .name            = std::string{name}
                    }
                );
            };
            add_attribute("JOINTS_0",  std::move(joints),  Influence_value::joint);
            add_attribute("WEIGHTS_0", std::move(weights), Influence_value::weight);
        }
    }

    void process_skins()
    {
        for (const auto& [node_index, skin] : m_pending_node_skins) {
            const auto mesh_index = m_gltf_asset.nodes[node_index].meshIndex;
            if (!mesh_index.has_value()) {
                continue; // nothing to skin: the mesh has no facets (process_mesh())
            }
            const std::optional<std::size_t> skin_index = process_skin(skin);
            if (skin_index.has_value()) {
                complete_influences(m_gltf_asset.meshes[mesh_index.value()]);
                m_gltf_asset.nodes[node_index].skinIndex = skin_index.value();
            }
        }
    }

    [[nodiscard]] auto process_skin(const erhe::scene::Skin* skin) -> std::optional<std::size_t>
    {
        ERHE_VERIFY(skin != nullptr);
        const auto fi = m_exported_skins.find(skin);
        if (fi != m_exported_skins.end()) {
            return fi->second;
        }
        const Captured_skin&          captured  = m_skins.at(skin);
        const erhe::scene::Skin_data& skin_data = captured.data;

        fastgltf::Skin gltf_skin{};
        gltf_skin.name = std::string{captured.name};
        for (const std::shared_ptr<erhe::scene::Node>& joint : skin_data.joints) {
            const std::optional<std::size_t> joint_index = find_gltf_node_index(joint);
            if (!joint_index.has_value()) {
                add_loss(fmt::format(
                    "skin '{}' has the joint '{}', which is not written - its meshes are written without the skin",
                    captured.name, get_captured_name(joint.get())
                ));
                m_exported_skins.insert({skin, std::nullopt});
                return std::nullopt;
            }
            gltf_skin.joints.emplace_back(joint_index.value());
        }
        if (gltf_skin.joints.empty()) {
            add_loss(fmt::format("skin '{}' has no joints - its meshes are written without the skin", captured.name));
            m_exported_skins.insert({skin, std::nullopt});
            return std::nullopt;
        }
        // Optional pivot hint; a skeleton node outside the exported subtree is
        // simply dropped - it is not needed to compute skinning.
        if (skin_data.skeleton) {
            const std::optional<std::size_t> skeleton_index = find_gltf_node_index(skin_data.skeleton);
            if (skeleton_index.has_value()) {
                gltf_skin.skeleton = skeleton_index.value();
            } else {
                log_gltf->warn(
                    "glTF export: skin '{}' skeleton '{}' is outside the exported subtree - omitting skeleton",
                    captured.name, get_captured_name(skin_data.skeleton.get())
                );
            }
        }
        if (!skin_data.inverse_bind_matrices.empty()) {
            if (skin_data.inverse_bind_matrices.size() != skin_data.joints.size()) {
                add_loss(fmt::format(
                    "skin '{}' has {} inverse bind matrices for {} joints - written without them",
                    captured.name, skin_data.inverse_bind_matrices.size(), skin_data.joints.size()
                ));
            } else {
                const float* matrix_floats = reinterpret_cast<const float*>(skin_data.inverse_bind_matrices.data());
                gltf_skin.inverseBindMatrices = add_float_accessor(
                    std::span<const float>{matrix_floats, skin_data.inverse_bind_matrices.size() * 16},
                    fastgltf::AccessorType::Mat4,
                    skin_data.inverse_bind_matrices.size(),
                    false,
                    "inverse_bind_matrices"
                );
            }
        }
        const std::size_t skin_index = m_gltf_asset.skins.size();
        m_gltf_asset.skins.emplace_back(std::move(gltf_skin));
        m_exported_skins.insert({skin, skin_index});
        return skin_index;
    }

    // Emits a deduplicated glTF 2.1 "files" entry and returns its index.
    // Shared by externalAsset instancing and ERHE_asset_reference proxies:
    // one uri = one files entry, whichever mechanism (or both) uses it.
    auto get_file_index(const std::filesystem::path& path, const std::string& mime_type) -> std::size_t
    {
        const std::string uri = make_gltf_file_uri(path);
        const auto existing = m_uri_to_file_index.find(uri);
        if (existing != m_uri_to_file_index.end()) {
            return existing->second;
        }
        fastgltf::File file{};
        file.data = fastgltf::sources::URI{
            .fileByteOffset = 0,
            .uri            = make_fastgltf_uri(uri),
            .mimeType       = fastgltf::MimeType::None
        };
        file.mimeType = mime_type;
        const std::size_t file_index = m_gltf_asset.files.size();
        m_gltf_asset.files.emplace_back(std::move(file));
        m_uri_to_file_index.emplace(uri, file_index);
        return file_index;
    }

    // Emits the deduplicated glTF 2.1 "files" + "externalAssets" entries for
    // an external-asset reference and returns the externalAssets index.
    auto get_external_asset_index(const Gltf_export_external_asset& external_asset) -> std::size_t
    {
        const std::string uri      = make_gltf_file_uri(external_asset.path);
        const auto        existing = m_uri_to_external_asset_index.find(uri);
        if (existing != m_uri_to_external_asset_index.end()) {
            return existing->second;
        }

        const std::size_t file_index = get_file_index(external_asset.path, external_asset.mime_type);

        fastgltf::ExternalAsset gltf_external_asset{};
        gltf_external_asset.fileIndex = file_index;
        gltf_external_asset.name      = external_asset.name;
        const std::size_t external_asset_index = m_gltf_asset.externalAssets.size();
        m_gltf_asset.externalAssets.emplace_back(std::move(gltf_external_asset));

        m_uri_to_external_asset_index.emplace(uri, external_asset_index);
        return external_asset_index;
    }

    // The ERHE_node "arcs" member with its leading comma; empty when the node's externalAsset says it all.
    [[nodiscard]] auto instance_arcs_member(const std::vector<Gltf_export_external_asset>& arcs) -> std::string
    {
        const Gltf_export_external_asset& first = arcs.front();
        if (
            (arcs.size() == 1) && first.prim_path.empty() && first.variant_selections.empty() &&
            (first.kind == erhe::Composition_arc_kind::reference)
        ) {
            return {};
        }
        std::string out{",\"arcs\":["};
        const char* arc_separator = "";
        for (const Gltf_export_external_asset& arc : arcs) {
            out += fmt::format("{}{{\"external_asset\":{}", arc_separator, get_external_asset_index(arc));
            if (!arc.prim_path.empty()) {
                out += ",\"prim_path\":";
                append_json_string(out, arc.prim_path);
            }
            if (arc.kind == erhe::Composition_arc_kind::payload) {
                out += ",\"kind\":\"payload\"";
            }
            if (!arc.variant_selections.empty()) {
                out += ",\"variants\":[";
                const char* variant_separator = "";
                for (const erhe::Composition_variant_selection& selection : arc.variant_selections) {
                    out += fmt::format("{}{{\"path\":", variant_separator);
                    append_json_string(out, selection.relative_path);
                    out += ",\"set_name\":";
                    append_json_string(out, selection.set_name);
                    out += ",\"variant_name\":";
                    append_json_string(out, selection.variant_name);
                    out += "}";
                    variant_separator = ",";
                }
                out += "]";
            }
            out += "}";
            arc_separator = ",";
        }
        out += "]";
        return out;
    }

    // ERHE_node (+ ERHE_light for light-carrying nodes) extension members
    // per emitted glTF node (doc/editor/gltf_scene_roundtrip.md phase 3):
    // persistent Item flags by name, the mesh prim's Item flags (core
    // meshes have no erhe payload of their own, and erhe Mesh prims
    // are per node), and the light prim's erhe-only state (per-light
    // hooks inside KHR_lights_punctual would need extra fork surface; erhe
    // lights are 1:1 with their node). Replaces the legacy erhe_flags node
    // extras writer; the extras are still parsed for older files.
    //
    // The members are assembled here but closed in the finalization pass:
    // an object-reference local value of the node names another item of the
    // same file, and the glTF node index of that item is only known once
    // every node is emitted. The index is written beside the reference path
    // as "property_node_refs" (doc/gltf_extensions/ERHE_node.md) and is what
    // the reader resolves: the path names the item in the scene the file was
    // saved from, which is not where the item sits once the file is imported
    // below an import root.
    class Node_extension_payload
    {
    public:
        std::string                                    erhe_node_members; // inside ERHE_node's braces
        std::string                                    trailing_members;  // ",\"ERHE_light\":{...}"
        std::vector<Item_object_reference_value>       node_references;
    };
    std::unordered_map<std::size_t, Node_extension_payload> m_internal_node_extensions;
    bool                                                    m_uses_curve{false}; // ERHE_curve
    void record_node_extensions(
        const Captured_prim&   prim,
        const std::size_t      gltf_node_index,
        const std::string_view extra_erhe_node_members = {},
        const uint64_t         extra_flag_bits         = 0 // written as set on the node and the mesh
    )
    {
        const std::string flags = persistent_item_flags_to_json(prim.flag_bits | extra_flag_bits);
        std::string members = fmt::format("\"flags\":{},\"properties\":{}{}", flags, prim.properties, prim.class_members);
        if (prim.mesh != nullptr) {
            members += fmt::format(",\"mesh_flags\":{},\"mesh_properties\":{}", flags, prim.properties);
        }
        members += extra_erhe_node_members;
        std::string trailing;
        // A Curve prim is its glTF node; its path rides ERHE_curve (doc/gltf_extensions/ERHE_curve.md).
        if (!prim.curve_path.empty()) {
            trailing += ",\"ERHE_curve\":" + prim.curve_path;
            m_uses_curve = true;
        }
        if (prim.light_data) {
            trailing += "," + prim.light_data->extension;
        }
        m_internal_node_extensions.emplace(
            gltf_node_index,
            Node_extension_payload{
                .erhe_node_members = std::move(members),
                .trailing_members  = std::move(trailing),
                .node_references   = prim.node_references
            }
        );
    }

    auto process_light(const erhe::scene::Light* erhe_light, const Captured_light& captured) -> std::size_t
    {
        const auto it = m_exported_lights.find(erhe_light);
        if (it != m_exported_lights.end()) {
            return it->second;
        }
        const std::size_t gltf_light_index = m_gltf_asset.lights.size();
        m_gltf_asset.lights.push_back(captured.light);
        m_exported_lights.emplace(erhe_light, gltf_light_index);
        return gltf_light_index;
    }

    [[nodiscard]] static auto capture_light(const erhe::scene::Light& erhe_light) -> Captured_light
    {
        using erhe::scene::Light;
        const erhe::scene::Light_type light_type = erhe_light.get_light_type();
        const float                   range      = erhe_light.get_animation_base_value(Light::range_property);

        fastgltf::Light gltf_light{};
        // Qualified: Gltf_exporter's from_erhe(Trs_transform) member hides
        // the namespace-scope overload set.
        gltf_light.type      = erhe::gltf::from_erhe(light_type);
        // KHR_lights_punctual has no color temperature, so bake the blackbody
        // contribution into the exported color to preserve appearance.
        const glm::vec3 effective_color = Light::get_effective_color(
            erhe_light.get_animation_base_value(Light::color_property),
            erhe_light.get_animation_base_value(Light::temperature_property)
        );
        gltf_light.color     = fastgltf::math::nvec3{effective_color.x, effective_color.y, effective_color.z};
        gltf_light.intensity = erhe_light.get_animation_base_value(Light::intensity_property);
        // KHR_lights_punctual: range is not allowed on directional lights;
        // erhe uses range 0 to mean infinite.
        if ((light_type != erhe::scene::Light_type::directional) && (range > 0.0f)) {
            gltf_light.range = range;
        }
        if (light_type == erhe::scene::Light_type::spot) {
            // From the axis, at most pi / 2, which the float nearest to it is over.
            const float max_angle = std::nextafter(glm::half_pi<float>(), 0.0f);
            gltf_light.innerConeAngle = std::min(0.5f * erhe_light.get_animation_base_value(Light::inner_spot_angle_property), max_angle);
            gltf_light.outerConeAngle = std::min(0.5f * erhe_light.get_animation_base_value(Light::outer_spot_angle_property), max_angle);
        }
        gltf_light.name = erhe_light.get_name();

        return Captured_light{
            .light     = std::move(gltf_light),
            .extension = fmt::format(
                "\"ERHE_light\":{{\"cast_shadow\":{},\"infinite_range\":{},\"flags\":{},\"properties\":{}}}",
                erhe_light.get_cast_shadow() ? "true" : "false",
                (range <= 0.0f) ? "true" : "false",
                persistent_item_flags_to_json(erhe_light.get_flag_bits()),
                item_local_properties_to_json(erhe_light)
            )
        };
    }

    // Append the gltf node indices for the captured prims to
    // out_node_indices. Every node is written with its own local transform
    // (R6.1).
    template <typename Index_vector>
    void process_prims(const std::vector<Captured_prim>& prims, Index_vector& out_node_indices)
    {
        for (const Captured_prim& prim : prims) {
            if (prim.node == nullptr) {
                out_node_indices.push_back(process_prim_node(prim));
                continue;
            }
            // World-space bake: the mesh goes under the world space node; a
            // transform-only node keeps its place when anything is written under it.
            if ((find_world_bake(prim.mesh) != nullptr) && (m_arguments.prepared_mesh_data == Prepared_mesh_data::write)) {
                if (is_world_bake_ready(*prim.mesh)) {
                    m_world_space_node_indices.push_back(process_node(prim, Node_bake_role::world_space_mesh));
                    ++m_prepared_statistics.world_bake_mesh_count;
                    const std::optional<std::size_t> placeholder_index = process_placeholder_node(prim);
                    if (placeholder_index.has_value()) {
                        out_node_indices.push_back(placeholder_index.value());
                        ++m_prepared_statistics.world_bake_placeholder_count;
                    }
                    continue;
                }
                ++m_prepared_statistics.world_bake_failed_count;
            }
            out_node_indices.push_back(process_node(prim));
        }
    }

    // One prim of a class that carries no transform as one glTF node: the
    // ERHE_node `prim_class` names the class, the glTF node carries the
    // identity transform, and the transform that reached the prim passes
    // through to its children (doc/erhe/usd_compatibility_design.md C5).
    auto process_prim_node(const Captured_prim& prim) -> std::size_t
    {
        fastgltf::Node gltf_node{};
        gltf_node.name = prim.name;
        process_prims(prim.children, gltf_node.children);

        const std::size_t gltf_node_index = m_gltf_asset.nodes.size();
        m_gltf_asset.nodes.emplace_back(std::move(gltf_node));
        m_erhe_prim_to_gltf_node_index.insert({prim.prim.get(), gltf_node_index});
        record_node_extensions(prim, gltf_node_index);
        return gltf_node_index;
    }

    // How process_node() writes a node of a baked mesh (Gltf_export_world_bake).
    enum class Node_bake_role : unsigned int {
        none = 0,
        world_space_mesh // the mesh node itself: identity transform, world-space primitives, no children
    };

    // The transform-only node left in a baked mesh's place: its transform and
    // children, no mesh, no identity. Not written when no child is written
    // under it (every child baked too, or not content).
    auto process_placeholder_node(const Captured_prim& prim) -> std::optional<std::size_t>
    {
        fastgltf::Node gltf_node{};
        gltf_node.name      = prim.name;
        gltf_node.transform = prim.transform;
        process_prims(prim.children, gltf_node.children);
        if (gltf_node.children.empty()) {
            return {};
        }
        const std::size_t placeholder_index = m_gltf_asset.nodes.size();
        m_gltf_asset.nodes.emplace_back(std::move(gltf_node));
        return placeholder_index;
    }

    auto process_node(const Captured_prim& prim, const Node_bake_role bake_role = Node_bake_role::none) -> std::size_t
    {
        const bool     world_space = (bake_role == Node_bake_role::world_space_mesh);
        fastgltf::Node gltf_node{};
        gltf_node.name      = prim.name;
        gltf_node.transform = world_space ? from_erhe(erhe::scene::Trs_transform{}) : prim.transform;

        // glTF 2.1: a prefab-instance node is written as an externalAsset
        // reference beside what the prim is itself. The content of its arcs
        // is not exported - it comes from the referenced files.
        std::string instance_members  = prim.instance_members;
        const auto  external_asset_it = m_arguments.external_assets.find(prim.node);
        if (external_asset_it != m_arguments.external_assets.end()) {
            const std::vector<Gltf_export_external_asset>& arcs = external_asset_it->second.arcs;
            ERHE_VERIFY(!arcs.empty());
            gltf_node.externalAssetIndex = get_external_asset_index(arcs.front());
            instance_members += instance_arcs_member(arcs);
            const std::string overrides = instance_overrides_to_json(
                prim.overrides,
                [this](const erhe::primitive::Material& material) -> std::optional<std::size_t> { return process_material(&material); }
            );
            if (!overrides.empty()) {
                instance_members += fmt::format(",\"overrides\":{}", overrides);
            }
        }

        // A Mesh prim is written as one glTF node with `mesh` set (C5); a
        // Mesh CHILD of this node is a prim of its own and is written by
        // process_prims below.
        if (prim.mesh != nullptr) {
            const std::optional<std::size_t> gltf_mesh_index = process_mesh(prim.mesh, world_space);
            if (gltf_mesh_index.has_value()) {
                gltf_node.meshIndex = gltf_mesh_index.value();
            }
        }

        // A Camera / Light prim is written as one glTF node with `camera` /
        // `light` set (C5); a Camera or Light CHILD of this node is a prim of
        // its own and is written by process_prims below.
        if (prim.camera_data) {
            gltf_node.cameraIndex = process_camera(static_cast<const erhe::scene::Camera*>(prim.node), *prim.camera_data);
        }
        if (prim.light_data) {
            gltf_node.lightIndex = process_light(static_cast<const erhe::scene::Light*>(prim.node), *prim.light_data);
        }

        if (!world_space) {
            process_prims(prim.children, gltf_node.children);
        }

        const std::size_t gltf_node_index = m_gltf_asset.nodes.size();
        m_gltf_asset.nodes.emplace_back(std::move(gltf_node));
        m_erhe_node_to_gltf_node_index.insert({prim.node, gltf_node_index});
        // A baked mesh is written as the bake operation leaves it (doc/editor/world_space_bake.md).
        record_node_extensions(prim, gltf_node_index, instance_members, world_space ? erhe::Item_flags::lock_channel_mask : uint64_t{0});
        if (prim.mesh != nullptr) {
            const erhe::scene::Skin* const skin = get_captured(*prim.mesh).skin;
            if (skin != nullptr) {
                // node.skinIndex is resolved by process_skins() after the node
                // pass - joint nodes may come later in traversal order.
                m_pending_node_skins.emplace_back(gltf_node_index, skin);
            }
        }
        return gltf_node_index;
    }

    static auto get_gltf_component_size(fastgltf::ComponentType componentType) -> std::size_t
    {
        switch (componentType) {
            case fastgltf::ComponentType::Byte         : return 1;
            case fastgltf::ComponentType::UnsignedByte : return 1;
            case fastgltf::ComponentType::Short        : return 2;
            case fastgltf::ComponentType::UnsignedShort: return 2;
            case fastgltf::ComponentType::Int          : return 4;
            case fastgltf::ComponentType::UnsignedInt  : return 4;
            case fastgltf::ComponentType::Float        : return 4;
            case fastgltf::ComponentType::Double       : return 8;
            default:                                     ERHE_FATAL("Bad component type"); return 0;
        }
    }

    static auto get_gltf_component_count(fastgltf::AccessorType accessorType) -> std::size_t
    {
        switch (accessorType) {
            case fastgltf::AccessorType::Scalar: return 1;
            case fastgltf::AccessorType::Vec2  : return 2;
            case fastgltf::AccessorType::Vec3  : return 3;
            case fastgltf::AccessorType::Vec4  : return 4;
            case fastgltf::AccessorType::Mat2  : return 4;
            case fastgltf::AccessorType::Mat3  : return 9;
            case fastgltf::AccessorType::Mat4  : return 16;
            default:                             ERHE_FATAL("Bad accessor type"); return 0;
        }
    }

    void validate_buffers()
    {
        for (fastgltf::BufferView& buffer_view : m_gltf_asset.bufferViews) {
            fastgltf::Buffer& buffer = m_gltf_asset.buffers.at(buffer_view.bufferIndex);
            std::size_t start = buffer_view.byteOffset;
            std::size_t end = start + buffer_view.byteLength;
            ERHE_VERIFY(start < buffer.byteLength);
            ERHE_VERIFY(end <= buffer.byteLength);
        }
        for (fastgltf::Accessor& accessor : m_gltf_asset.accessors) {
            ERHE_VERIFY(accessor.bufferViewIndex.has_value());
            const fastgltf::BufferView& buffer_view = m_gltf_asset.bufferViews.at(accessor.bufferViewIndex.value());
            const fastgltf::Buffer& buffer = m_gltf_asset.buffers.at(buffer_view.bufferIndex);
            // Tightly packed when the view declares no stride (index,
            // animation and inverse-bind-matrix accessors).
            const std::size_t element_size = get_gltf_component_count(accessor.type) * get_gltf_component_size(accessor.componentType);
            const std::size_t stride = buffer_view.byteStride.has_value()
                ? buffer_view.byteStride.value()
                : element_size;
            std::size_t start = buffer_view.byteOffset + accessor.byteOffset;
            std::size_t end = start + ((accessor.count > 0) ? ((accessor.count - 1) * stride + element_size) : 0);
            ERHE_VERIFY(start < buffer.byteLength);
            ERHE_VERIFY(end <= buffer.byteLength);
        }
    }

    [[nodiscard]] auto find_gltf_node_index(const std::shared_ptr<erhe::scene::Node>& node) const -> std::optional<std::size_t>
    {
        if (!node) {
            return std::nullopt;
        }
        const auto it = m_erhe_node_to_gltf_node_index.find(node.get());
        if (it == m_erhe_node_to_gltf_node_index.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    [[nodiscard]] static auto from_physics_combine_mode(const erhe::scene::Physics_combine_mode mode) -> fastgltf::CombineMode
    {
        switch (mode) {
            case erhe::scene::Physics_combine_mode::e_average:  return fastgltf::CombineMode::Average;
            case erhe::scene::Physics_combine_mode::e_minimum:  return fastgltf::CombineMode::Minimum;
            case erhe::scene::Physics_combine_mode::e_maximum:  return fastgltf::CombineMode::Maximum;
            case erhe::scene::Physics_combine_mode::e_multiply: return fastgltf::CombineMode::Multiply;
            default:                               return fastgltf::CombineMode::Average;
        }
    }

    // Maps a carrier geometry to fastgltf: implicit shape index, mesh index
    // (current spec; the mesh is exported on demand) or node index (older
    // spec revision). Returns nullopt (with a warning) when nothing usable
    // can be referenced.
    [[nodiscard]] auto to_gltf_geometry(const erhe::scene::Physics_node_geometry& geometry, const std::string& owner_name) -> std::optional<fastgltf::Geometry>
    {
        fastgltf::Geometry out{};
        if (geometry.shape_index.has_value()) {
            out.shape = geometry.shape_index.value();
        } else if (geometry.mesh) {
            const std::optional<std::size_t> gltf_mesh_index = process_mesh(geometry.mesh.get());
            if (!gltf_mesh_index.has_value()) {
                log_gltf->warn("glTF physics export: '{}' collider geometry mesh has no exportable primitive - skipping", owner_name);
                return std::nullopt;
            }
            out.mesh = gltf_mesh_index.value();
        } else {
            log_gltf->warn("glTF physics export: '{}' collider geometry has neither shape nor mesh - skipping", owner_name);
            return std::nullopt;
        }
        out.convexHull = geometry.convex_hull;
        return out;
    }

    void process_physics()
    {
        const erhe::scene::Physics_description& physics = *m_arguments.physics_data;

        for (const erhe::scene::Physics_shape& shape : physics.shapes) {
            switch (shape.type) {
                case erhe::scene::Physics_shape_type::e_sphere: {
                    fastgltf::SphereShape sphere{};
                    sphere.radius = shape.radius;
                    m_gltf_asset.shapes.push_back(fastgltf::Shape{.data = sphere, .name = {}});
                    break;
                }
                case erhe::scene::Physics_shape_type::e_box: {
                    fastgltf::BoxShape box{};
                    box.size = fastgltf::math::fvec3{shape.size.x, shape.size.y, shape.size.z};
                    m_gltf_asset.shapes.push_back(fastgltf::Shape{.data = box, .name = {}});
                    break;
                }
                case erhe::scene::Physics_shape_type::e_capsule: {
                    fastgltf::CapsuleShape capsule{};
                    capsule.height       = shape.height;
                    capsule.radiusBottom = shape.radius_bottom;
                    capsule.radiusTop    = shape.radius_top;
                    m_gltf_asset.shapes.push_back(fastgltf::Shape{.data = capsule, .name = {}});
                    break;
                }
                case erhe::scene::Physics_shape_type::e_cylinder:
                default: {
                    fastgltf::CylinderShape cylinder{};
                    cylinder.height       = shape.height;
                    cylinder.radiusBottom = shape.radius_bottom;
                    cylinder.radiusTop    = shape.radius_top;
                    m_gltf_asset.shapes.push_back(fastgltf::Shape{.data = cylinder, .name = {}});
                    break;
                }
            }
        }

        for (const erhe::scene::Physics_material_description& material : physics.materials) {
            fastgltf::PhysicsMaterial out{};
            out.staticFriction     = material.static_friction;
            out.dynamicFriction    = material.dynamic_friction;
            out.restitution        = material.restitution;
            out.frictionCombine    = from_physics_combine_mode(material.friction_combine);
            out.restitutionCombine = from_physics_combine_mode(material.restitution_combine);
            m_gltf_asset.physicsMaterials.push_back(out);
        }

        for (const erhe::scene::Physics_collision_filter_description& filter : physics.collision_filters) {
            fastgltf::CollisionFilter out{};
            for (const std::string& system : filter.collision_systems) {
                out.collisionSystems.emplace_back(system.data(), system.size());
            }
            for (const std::string& system : filter.collide_with_systems) {
                out.collideWithSystems.emplace_back(system.data(), system.size());
            }
            for (const std::string& system : filter.not_collide_with_systems) {
                out.notCollideWithSystems.emplace_back(system.data(), system.size());
            }
            m_gltf_asset.collisionFilters.emplace_back(std::move(out));
        }

        for (const erhe::scene::Physics_joint_description& joint : physics.joints) {
            fastgltf::PhysicsJoint out{};
            for (const erhe::scene::Physics_joint_limit& limit : joint.limits) {
                fastgltf::JointLimit out_limit{};
                for (const int axis : limit.linear_axes) {
                    out_limit.linearAxes.emplace_back(static_cast<uint8_t>(axis));
                }
                for (const int axis : limit.angular_axes) {
                    out_limit.angularAxes.emplace_back(static_cast<uint8_t>(axis));
                }
                if (limit.min.has_value()) {
                    out_limit.min = limit.min.value();
                }
                if (limit.max.has_value()) {
                    out_limit.max = limit.max.value();
                }
                if (limit.stiffness.has_value()) {
                    out_limit.stiffness = limit.stiffness.value();
                }
                out_limit.damping = limit.damping;
                out.limits.emplace_back(std::move(out_limit));
            }
            for (const erhe::scene::Physics_joint_drive& drive : joint.drives) {
                fastgltf::JointDrive out_drive{};
                out_drive.type = (drive.type == erhe::scene::Physics_drive_type::e_angular)
                    ? fastgltf::DriveType::Angular
                    : fastgltf::DriveType::Linear;
                out_drive.mode = (drive.mode == erhe::scene::Physics_drive_mode::e_acceleration)
                    ? fastgltf::DriveMode::Acceleration
                    : fastgltf::DriveMode::Force;
                out_drive.axis           = static_cast<uint8_t>(drive.axis);
                out_drive.maxForce       = drive.max_force;
                out_drive.positionTarget = drive.position_target;
                out_drive.velocityTarget = drive.velocity_target;
                out_drive.stiffness      = drive.stiffness;
                out_drive.damping        = drive.damping;
                out.drives.emplace_back(out_drive);
            }
            m_gltf_asset.physicsJoints.emplace_back(std::move(out));
        }

        // Synthesized collider child nodes first, so that compound (node
        // list) triggers can reference them below.
        std::unordered_map<const erhe::scene::Node*, std::vector<std::size_t>> trigger_children_by_parent;
        for (const erhe::scene::Physics_synthesized_collider& collider : physics.synthesized_colliders) {
            const std::optional<std::size_t> parent_index = find_gltf_node_index(collider.parent);
            if (!parent_index.has_value()) {
                log_gltf->warn("glTF physics export: synthesized collider '{}' parent is outside the exported subtree - skipping", collider.name);
                continue;
            }
            const std::optional<fastgltf::Geometry> geometry = to_gltf_geometry(collider.geometry, collider.name);
            if (!geometry.has_value()) {
                continue;
            }
            fastgltf::Node gltf_node{};
            gltf_node.name = collider.name;
            gltf_node.transform = fastgltf::TRS{
                .translation = fastgltf::math::fvec3{collider.translation.x, collider.translation.y, collider.translation.z},
                .rotation    = fastgltf::math::fquat{collider.rotation.x, collider.rotation.y, collider.rotation.z, collider.rotation.w},
                .scale       = fastgltf::math::fvec3{collider.scale.x, collider.scale.y, collider.scale.z}
            };
            gltf_node.physicsRigidBody = fastgltf::PhysicsRigidBody{};
            if (collider.is_trigger) {
                fastgltf::GeometryTrigger trigger{};
                trigger.geometry = geometry.value();
                if (collider.filter_index.has_value()) {
                    trigger.collisionFilter = collider.filter_index.value();
                }
                gltf_node.physicsRigidBody->trigger.emplace().emplace<fastgltf::GeometryTrigger>(std::move(trigger));
            } else {
                fastgltf::Collider& out_collider = gltf_node.physicsRigidBody->collider.emplace();
                out_collider.geometry = geometry.value();
                if (collider.material_index.has_value()) {
                    out_collider.physicsMaterial = collider.material_index.value();
                }
                if (collider.filter_index.has_value()) {
                    out_collider.collisionFilter = collider.filter_index.value();
                }
            }
            const std::size_t node_index = m_gltf_asset.nodes.size();
            m_gltf_asset.nodes.emplace_back(std::move(gltf_node));
            m_gltf_asset.nodes[parent_index.value()].children.push_back(node_index);
            if (collider.is_trigger) {
                trigger_children_by_parent[collider.parent.get()].push_back(node_index);
            }
        }

        for (const erhe::scene::Physics_node_description& description : physics.node_physics) {
            const std::optional<std::size_t> node_index = find_gltf_node_index(description.node);
            if (!node_index.has_value()) {
                log_gltf->warn(
                    "glTF physics export: physics node '{}' is outside the exported subtree - skipping",
                    get_captured_name(description.node.get())
                );
                continue;
            }
            const std::string node_name = get_captured_name(description.node.get());
            fastgltf::Node& gltf_node = m_gltf_asset.nodes[node_index.value()];
            gltf_node.physicsRigidBody = fastgltf::PhysicsRigidBody{};
            fastgltf::PhysicsRigidBody& rigid_body = *gltf_node.physicsRigidBody;

            if (description.motion.has_value()) {
                const erhe::scene::Physics_node_motion& in_motion = description.motion.value();
                fastgltf::Motion& motion = rigid_body.motion.emplace();
                motion.isKinematic = in_motion.is_kinematic;
                if (in_motion.mass.has_value()) {
                    motion.mass = in_motion.mass.value();
                }
                motion.centerOfMass = fastgltf::math::fvec3{in_motion.center_of_mass.x, in_motion.center_of_mass.y, in_motion.center_of_mass.z};
                if (in_motion.inertia_diagonal.has_value()) {
                    const glm::vec3 d = in_motion.inertia_diagonal.value();
                    motion.inertialDiagonal = fastgltf::math::fvec3{d.x, d.y, d.z};
                }
                if (in_motion.inertia_orientation.has_value()) {
                    const glm::quat q = in_motion.inertia_orientation.value();
                    motion.inertialOrientation = fastgltf::math::fvec4{q.x, q.y, q.z, q.w};
                }
                motion.linearVelocity  = fastgltf::math::fvec3{in_motion.linear_velocity.x, in_motion.linear_velocity.y, in_motion.linear_velocity.z};
                motion.angularVelocity = fastgltf::math::fvec3{in_motion.angular_velocity.x, in_motion.angular_velocity.y, in_motion.angular_velocity.z};
                motion.gravityFactor   = in_motion.gravity_factor;
            }

            if (description.collider.has_value()) {
                const erhe::scene::Physics_node_collider& in_collider = description.collider.value();
                const std::optional<fastgltf::Geometry> geometry = to_gltf_geometry(in_collider.geometry, node_name);
                if (geometry.has_value()) {
                    fastgltf::Collider& collider = rigid_body.collider.emplace();
                    collider.geometry = geometry.value();
                    if (in_collider.material_index.has_value()) {
                        collider.physicsMaterial = in_collider.material_index.value();
                    }
                    if (in_collider.filter_index.has_value()) {
                        collider.collisionFilter = in_collider.filter_index.value();
                    }
                }
            }

            if (description.trigger.has_value()) {
                const erhe::scene::Physics_node_trigger& in_trigger = description.trigger.value();
                if (in_trigger.geometry.has_value()) {
                    const std::optional<fastgltf::Geometry> geometry = to_gltf_geometry(in_trigger.geometry.value(), node_name);
                    if (geometry.has_value()) {
                        fastgltf::GeometryTrigger trigger{};
                        trigger.geometry = geometry.value();
                        if (in_trigger.filter_index.has_value()) {
                            trigger.collisionFilter = in_trigger.filter_index.value();
                        }
                        rigid_body.trigger.emplace().emplace<fastgltf::GeometryTrigger>(std::move(trigger));
                    }
                } else {
                    // Compound trigger: a node list over this node's
                    // synthesized trigger children.
                    const auto it = trigger_children_by_parent.find(description.node.get());
                    if ((it != trigger_children_by_parent.end()) && !it->second.empty()) {
                        fastgltf::NodeTrigger node_trigger{};
                        for (const std::size_t trigger_node_index : it->second) {
                            node_trigger.nodes.emplace_back(trigger_node_index);
                        }
                        rigid_body.trigger.emplace().emplace<fastgltf::NodeTrigger>(std::move(node_trigger));
                    } else {
                        log_gltf->warn("glTF physics export: trigger '{}' has no geometry and no synthesized members - skipping trigger", node_name);
                    }
                }
            }

            if (description.joint.has_value()) {
                const erhe::scene::Physics_node_joint& in_joint = description.joint.value();
                const std::optional<std::size_t> connected_index = find_gltf_node_index(in_joint.connected_node);
                if (!connected_index.has_value()) {
                    log_gltf->warn("glTF physics export: joint on '{}' connects to a node outside the exported subtree - skipping joint", node_name);
                } else {
                    fastgltf::Joint& joint = rigid_body.joint.emplace();
                    joint.connectedNode   = connected_index.value();
                    joint.joint           = in_joint.joint_index;
                    joint.enableCollision = in_joint.enable_collision;
                }
            }
        }

        if (!m_gltf_asset.shapes.empty()) {
            m_gltf_asset.extensionsUsed.emplace_back("KHR_implicit_shapes");
        }
        const bool any_physics =
            !physics.node_physics.empty()          ||
            !physics.synthesized_colliders.empty() ||
            !m_gltf_asset.physicsMaterials.empty() ||
            !m_gltf_asset.collisionFilters.empty() ||
            !m_gltf_asset.physicsJoints.empty();
        if (any_physics) {
            m_gltf_asset.extensionsUsed.emplace_back("KHR_physics_rigid_bodies");
        }
    }

    // glTF 2.1 unique IDs (doc/erhe/gltf.md): every item-backed top-level
    // object is written with its item's uid; the export assigns none.
    void stamp_uids()
    {
        // Every object name in every top-level array: a uid must not share
        // a value with any of them. A uid may equal its OWN object's name,
        // hence per-name counts rather than a set.
        std::unordered_map<std::string, std::size_t> name_counts;
        const auto count_names = [&name_counts](const auto& gltf_objects) {
            for (const auto& gltf_object : gltf_objects) {
                if (!gltf_object.name.empty()) {
                    ++name_counts[std::string{gltf_object.name}];
                }
            }
        };
        count_names(m_gltf_asset.accessors);
        count_names(m_gltf_asset.animations);
        count_names(m_gltf_asset.buffers);
        count_names(m_gltf_asset.bufferViews);
        count_names(m_gltf_asset.cameras);
        count_names(m_gltf_asset.externalAssets);
        count_names(m_gltf_asset.files);
        count_names(m_gltf_asset.images);
        count_names(m_gltf_asset.materials);
        count_names(m_gltf_asset.meshes);
        count_names(m_gltf_asset.nodes);
        count_names(m_gltf_asset.samplers);
        count_names(m_gltf_asset.scenes);
        count_names(m_gltf_asset.skins);
        count_names(m_gltf_asset.textures);

        // Item-backed objects in deterministic (category, index) order. The
        // uid/name pointers stay valid: no top-level array grows between
        // here and serialization.
        class Uid_target
        {
        public:
            std::size_t                  index;
            std::string* gltf_uid;
            std::string* gltf_name;
            const erhe::Item_base*       item;
        };
        std::vector<Uid_target> targets;
        const auto add_targets = [&targets](auto& gltf_objects, const auto& item_to_index) {
            std::vector<Uid_target> category_targets;
            for (const auto& [item, index_entry] : item_to_index) {
                const std::optional<std::size_t> index{index_entry}; // map values are size_t or optional<size_t>
                if (!index.has_value()) {
                    continue;
                }
                auto& gltf_object = gltf_objects[index.value()];
                category_targets.push_back(Uid_target{index.value(), &gltf_object.uid, &gltf_object.name, item});
            }
            std::sort(
                category_targets.begin(),
                category_targets.end(),
                [](const Uid_target& lhs, const Uid_target& rhs) {
                    return lhs.index < rhs.index;
                }
            );
            targets.insert(targets.end(), category_targets.begin(), category_targets.end());
        };
        add_targets(m_gltf_asset.nodes,      m_erhe_node_to_gltf_node_index);
        add_targets(m_gltf_asset.nodes,      m_erhe_prim_to_gltf_node_index);
        // The glTF mesh entries are not stamped: a Mesh is a prim, so its
        // identity is the node entry stamped above, and the mesh entry is a
        // synthesized object of the serialization like an accessor or a
        // sampler.
        // The glTF camera entries are not stamped either, for the same
        // reason: a Camera is a prim whose identity is its node entry.
        // ERHE_asset_reference proxies are excluded: a proxy's identity
        // lives in its defining container, and stamping would write a
        // generated uid back onto the SHARED item - corrupting the identity
        // every file key referencing it depends on.
        {
            std::unordered_map<const erhe::primitive::Material*, std::size_t> definition_materials;
            for (const auto& [material, index] : m_exported_materials) {
                if (!m_arguments.material_asset_references.contains(material)) {
                    definition_materials.emplace(material, index);
                }
            }
            add_targets(m_gltf_asset.materials, definition_materials);
        }
        add_targets(m_gltf_asset.images,     m_exported_images);
        add_targets(m_gltf_asset.skins,      m_exported_skins);
        add_targets(m_gltf_asset.animations, m_exported_animations);

        // A uid colliding with another object's uid or name (one identifier
        // namespace; the writer's ValidateAsset rejects such a file) is written
        // as one derived from it, in target order; the item keeps its own.
        std::unordered_set<std::string> used_uids;
        const auto collides_with_name = [&name_counts](const std::string& uid, const std::string& own_name) -> bool {
            const auto it = name_counts.find(uid);
            if (it == name_counts.end()) {
                return false;
            }
            const std::size_t own_match = (std::string_view{own_name} == std::string_view{uid}) ? 1 : 0;
            return it->second > own_match;
        };
        for (const Uid_target& target : targets) {
            const std::string& carried = target.item->get_gltf_uid();
            std::string uid = carried;
            for (std::size_t attempt = 1; uid.empty() || used_uids.contains(uid) || collides_with_name(uid, *target.gltf_name); ++attempt) {
                uid = make_derived_gltf_uid(fmt::format("{}#{}", carried, attempt));
            }
            if (uid != carried) {
                log_gltf->warn("glTF export: uid '{}' of '{}' collides with another identifier - written as '{}'", carried, *target.gltf_name, uid);
            }
            *target.gltf_uid = std::string{uid};
            used_uids.insert(uid);
        }
    }

    void combine_buffers()
    {
        // A material-only asset container can legitimately have no buffers
        // at all; combining would emit an invalid zero-length buffer entry.
        if (m_gltf_asset.buffers.empty()) {
            return;
        }

        validate_buffers();
        combine_memory_buffers(m_gltf_asset);
        validate_buffers();
    }

    // Text export: the in-memory buffer (buffer 0; combine_buffers() folds every
    // other into it) becomes "<stem>.bin" next to the .gltf. False: a second one.
    [[nodiscard]] auto move_buffer_to_external_file(std::vector<Gltf_export_file>& out_files) -> bool
    {
        for (std::size_t i = 0, end = m_gltf_asset.buffers.size(); i < end; ++i) {
            fastgltf::Buffer& buffer = m_gltf_asset.buffers[i];
            std::vector<std::byte> bytes;
            if (fastgltf::sources::Vector* vector = std::get_if<fastgltf::sources::Vector>(&buffer.data)) {
                bytes = std::move(vector->bytes);
            } else if (const fastgltf::sources::Array* array = std::get_if<fastgltf::sources::Array>(&buffer.data)) {
                bytes.assign(array->bytes.begin(), array->bytes.end());
            } else {
                continue;
            }
            if (i != 0) {
                fail_export(fmt::format("buffer {} holds data in memory - only buffer 0 can be written as the .bin", i));
                return false;
            }
            const std::string file_name = m_buffer_file_stem + ".bin";
            const std::string uri       = percent_encode_uri_segment(file_name);
            buffer.data = fastgltf::sources::URI{.fileByteOffset = 0, .uri = make_fastgltf_uri(uri), .mimeType = fastgltf::MimeType::None};
            out_files.push_back(Gltf_export_file{.uri = uri, .file_name = file_name, .bytes = std::move(bytes)});
        }
        return true;
    }

private:
    const Gltf_export_arguments& m_arguments;
    std::string                  m_buffer_file_stem;
    std::map<std::string, std::size_t> m_uri_to_external_asset_index;
    std::map<std::string, std::size_t> m_uri_to_file_index;
    // ERHE_asset_reference extension members per emitted proxy material
    // (see process_material); kept separate from
    // m_internal_material_extensions so each map declares its own
    // extension name in extensionsUsed.
    std::unordered_map<std::size_t, std::string> m_asset_reference_material_extensions;

    std::unordered_map<const erhe::scene::Node*, std::size_t>  m_erhe_node_to_gltf_node_index;
    std::unordered_map<const erhe::Typed*, std::size_t>        m_erhe_prim_to_gltf_node_index; // prims that carry no transform
    std::unordered_map<const erhe::scene::Light*, std::size_t> m_exported_lights;

    // Adds an extension name to extensionsUsed once.
    void declare_extension_used(const std::string_view extension_name)
    {
        for (const auto& existing : m_gltf_asset.extensionsUsed) {
            if (std::string_view{existing} == extension_name) {
                return;
            }
        }
        m_gltf_asset.extensionsUsed.emplace_back(std::string{extension_name}.c_str());
    }

    // Adds an extension name to extensionsRequired once (the caller also
    // declares it used: extensionsRequired is a subset of extensionsUsed).
    void declare_extension_required(const std::string_view extension_name)
    {
        for (const auto& existing : m_gltf_asset.extensionsRequired) {
            if (std::string_view{existing} == extension_name) {
                return;
            }
        }
        m_gltf_asset.extensionsRequired.emplace_back(std::string{extension_name}.c_str());
    }

    // Declares the KHR material extensions the fastgltf exporter writes for
    // the exported materials; the conditions mirror fastgltf's
    // Exporter::writeMaterials(), which writes the extension objects but
    // leaves extensionsUsed to the application.
    void declare_material_extensions()
    {
        for (const fastgltf::Material& material : m_gltf_asset.materials) {
            if (material.anisotropy)                    declare_extension_used("KHR_materials_anisotropy");
            if (material.clearcoat)                     declare_extension_used("KHR_materials_clearcoat");
            if (material.diffuseTransmission)           declare_extension_used("KHR_materials_diffuse_transmission");
            if (material.dispersion.has_value())        declare_extension_used("KHR_materials_dispersion");
            if (material.emissiveStrength.has_value())  declare_extension_used("KHR_materials_emissive_strength");
            if (material.ior.has_value())               declare_extension_used("KHR_materials_ior");
            if (material.iridescence)                   declare_extension_used("KHR_materials_iridescence");
            if (material.sheen)                         declare_extension_used("KHR_materials_sheen");
            if (material.specular)                      declare_extension_used("KHR_materials_specular");
            if (material.specularGlossiness)            declare_extension_used("KHR_materials_pbrSpecularGlossiness");
            if (material.transmission)                  declare_extension_used("KHR_materials_transmission");
            if (material.unlit)                         declare_extension_used("KHR_materials_unlit");
            if (material.volume)                        declare_extension_used("KHR_materials_volume");
        }
    }
};

void Gltf_exporter::capture()
{
    ERHE_PROFILE_FUNCTION();

    for (const std::string& loss : m_arguments.lost_content) {
        add_loss(loss);
    }
    if (m_arguments.mesh_item_document.empty()) {
        capture_children(m_arguments.root_node, m_prims);
        if (m_arguments.prepared_mesh_data == Prepared_mesh_data::write) {
            capture_unwritten_lod_requests(m_arguments.root_node);
        }
        if (m_arguments.user_flags == User_flag_export::all_items) {
            capture_user_flags(m_arguments.root_node);
        }
    }
    if (m_arguments.world_bake != nullptr) {
        for (const auto& [mesh, transform] : m_arguments.world_bake->baked_meshes) {
            capture_mesh(mesh);
        }
    }
    if (m_arguments.physics_data != nullptr) {
        capture_physics(*m_arguments.physics_data);
    }
    for (const Gltf_export_extra_mesh& extra_mesh : m_arguments.extra_meshes) {
        capture_material(extra_mesh.material);
    }
    for (const Gltf_export_material_variant& variant : m_arguments.material_variants) {
        for (const Gltf_export_material_variant_binding& binding : variant.bindings) {
            capture_name(binding.mesh);
            capture_material(binding.material);
        }
    }
    for (const std::shared_ptr<erhe::primitive::Material>& extra_material : m_arguments.extra_materials) {
        capture_material(extra_material);
    }
    for (const std::shared_ptr<erhe::graphics::Texture>& extra_texture : m_arguments.extra_textures) {
        capture_texture(extra_texture.get());
    }
    for (const std::shared_ptr<erhe::scene::Animation>& animation : m_arguments.animations) {
        if (animation) {
            capture_animation(animation);
        }
    }
    for (const std::shared_ptr<erhe::scene::Animation_sequence>& sequence : m_arguments.sequences) {
        capture_sequence(*sequence);
    }
    capture_payload_names();
}

auto Gltf_exporter::export_gltf() -> Gltf_export_document
{
    if (m_is_written) {
        Gltf_export_document refused{};
        refused.error = "a glTF export writes its document once";
        log_gltf->error("glTF export refused: {}", refused.error);
        return refused;
    }
    m_is_written = true;
    m_gltf_asset.assetInfo = fastgltf::AssetInfo{
        .copyright  = "",
        .generator  = "erhe",
        .version    = fastgltf::Version{.major = 2, .minor = 0},
        .minVersion = {}
    };
    m_gltf_asset.defaultScene = std::size_t{0};

    // A raw block texture export is a Scene item's.
    ERHE_VERIFY(!is_raw_block_texture_export(m_arguments.texture_export) || (m_arguments.prepared_mesh_data == Prepared_mesh_data::write));

    // Before the node pass, which writes the prepared cores.
    prepare_soup_primitives();
    if (m_arguments.progress != nullptr) {
        m_arguments.progress->begin_stage(Gltf_export_stage::scene, 0);
    }

    {
        fastgltf::Scene scene{};
        if (m_arguments.mesh_item_document.empty()) {
            process_prims(m_prims, scene.nodeIndices);
        } else {
            process_mesh_item_document(scene.nodeIndices);
        }
        if (!m_world_space_node_indices.empty()) {
            fastgltf::Node world_space_node{};
            world_space_node.name     = m_arguments.world_bake->world_space_node_name;
            world_space_node.children = std::move(m_world_space_node_indices);
            const std::size_t world_space_node_index = m_gltf_asset.nodes.size();
            scene.nodeIndices.push_back(world_space_node_index);
            m_gltf_asset.nodes.emplace_back(std::move(world_space_node));
            // The flags of the node the bake operation creates, plus its locks.
            erhe::scene::Xform world_space{m_arguments.world_bake->world_space_node_name};
            world_space.enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | erhe::Item_flags::lock_channel_mask);
            Captured_prim world_space_prim{};
            capture_prim_values(world_space, world_space_prim);
            record_node_extensions(world_space_prim, world_space_node_index);
        }
        m_gltf_asset.scenes.push_back(std::move(scene));
    }

    // Before combine_buffers(): mesh-keyed collider geometry may export
    // additional meshes (process_mesh), which adds buffers.
    if (m_arguments.physics_data != nullptr) {
        process_physics();
    }

    // After the node and physics passes so the extra meshes land last in
    // the meshes array (deterministic indices for ERHE_brushes).
    process_extra_meshes();

    // After every mesh pass (the variant bindings name exported meshes and
    // primitives), before combine_buffers() (materials add buffers).
    process_material_variants();

    // After the node pass (indices resolved), before combine_buffers()
    // (both add buffers).
    process_skins();

    // Unreferenced materials (R7 asset container files): before
    // combine_buffers() and stamp_uids() - embedding texture sources adds
    // buffers, and the materials must join the uid pass.
    for (const std::shared_ptr<erhe::primitive::Material>& extra_material : m_arguments.extra_materials) {
        if (extra_material) {
            static_cast<void>(process_material(extra_material.get()));
        }
    }
    // Textures no written material references, each as an image and a texture of the default sampler.
    for (const std::shared_ptr<erhe::graphics::Texture>& extra_texture : m_arguments.extra_textures) {
        if (extra_texture && !m_exported_images.contains(extra_texture.get())) {
            static_cast<void>(process_texture(extra_texture.get(), erhe::primitive::Material_sampler_state{}));
        }
    }
    // After every node and material pass (the channels target either).
    process_animations();

    // glTF 2.1 features in use: loaders must understand the files array
    // (externalAsset instancing and/or ERHE_asset_reference proxies), so
    // declare both the version and the minimum version. Plain exports keep
    // writing glTF 2.0.
    if (!m_gltf_asset.files.empty()) {
        m_gltf_asset.assetInfo.version    = fastgltf::Version{.major = 2, .minor = 1};
        m_gltf_asset.assetInfo.minVersion = fastgltf::Version{.major = 2, .minor = 1};
    }

    // KHR_lights_punctual: exported when process_light() emitted any light;
    // the fastgltf exporter writes the lights array but leaves declaring the
    // extension to the application.
    if (!m_gltf_asset.lights.empty()) {
        m_gltf_asset.extensionsUsed.emplace_back("KHR_lights_punctual");
    }
    if (m_uses_texture_transform) {
        m_gltf_asset.extensionsUsed.emplace_back("KHR_texture_transform");
    }
    // After every material pass (node meshes, extra meshes, variants,
    // unreferenced materials).
    declare_material_extensions();

    // After every material pass (they queue the transcodes), before
    // combine_buffers() (the transcodes fill image buffers).
    finish_ktx2_transcodes();
    m_texture_statistics.image_count    = m_gltf_asset.images.size();
    m_texture_statistics.raw_ktx2_count = m_raw_ktx2_images.size();
    if (m_arguments.texture_statistics != nullptr) {
        *m_arguments.texture_statistics = m_texture_statistics;
    }
    if (m_export_failed) {
        // A source the file must carry could not be read (logged where it
        // failed): no partial file.
        return make_failed_document();
    }

    // After every node pass (the columns name node indices), before
    // combine_buffers() (the extension adds raw bufferViews).
    m_pvs_extension = m_arguments.pvs_item.has_value() ? write_pvs_item_extension(m_arguments.pvs_item.value()) : std::string{};

    combine_buffers();

    // After every pass that adds top-level objects or names (nodes, physics,
    // extra meshes, skins, animations, buffer combining): the uid pass needs
    // the complete identifier namespace of the final file.
    stamp_uids();

    // Extensions write context: the ERHE_* extension members (raw JSON,
    // keyed by glTF index) served to the generic extensions write callback.
    class Export_extras_context
    {
    public:
        std::string                                                asset_extensions;
        std::string                                                scene_extensions;
        std::unordered_map<std::size_t, std::string>               node_extensions;
        std::unordered_map<std::size_t, std::string>               camera_extensions;
        std::unordered_map<std::size_t, std::string>               material_extensions;
        std::unordered_map<std::size_t, std::string>               mesh_extensions;
        std::map<std::pair<std::size_t, std::size_t>, std::string> mesh_primitive_extensions;
    };
    Export_extras_context export_extras_context;

    // Resolve extension payloads from erhe objects to glTF indices; payloads
    // whose object did not end up in the export are skipped with a warning.
    {
        const Gltf_export_extension_payloads& payloads = m_arguments.extension_payloads;
        export_extras_context.asset_extensions = payloads.asset;
        export_extras_context.scene_extensions = payloads.scene;
        for (const auto& [node, payload] : payloads.nodes) {
            const auto it = m_erhe_node_to_gltf_node_index.find(node);
            if (it != m_erhe_node_to_gltf_node_index.end()) {
                export_extras_context.node_extensions[it->second] = payload;
            } else {
                log_gltf->warn("glTF export: extension payload for node '{}' outside the exported asset - skipped", get_captured_name(node));
            }
        }
        for (const auto& [camera, payload] : payloads.cameras) {
            const auto it = m_erhe_camera_to_gltf_camera_index.find(camera);
            if (it != m_erhe_camera_to_gltf_camera_index.end()) {
                export_extras_context.camera_extensions[it->second] = payload;
            } else {
                log_gltf->warn("glTF export: extension payload for camera '{}' outside the exported asset - skipped", get_captured_name(camera));
            }
        }
        for (const auto& [material, payload] : payloads.materials) {
            const auto it = m_exported_materials.find(material);
            if (it != m_exported_materials.end()) {
                export_extras_context.material_extensions[it->second] = payload;
            } else {
                log_gltf->warn("glTF export: extension payload for material '{}' outside the exported asset - skipped", get_captured_name(material));
            }
        }
        for (const auto& [mesh, payload] : payloads.meshes) {
            const auto it = m_erhe_mesh_to_gltf_mesh_index.find(mesh);
            if (it != m_erhe_mesh_to_gltf_mesh_index.end()) {
                export_extras_context.mesh_extensions[it->second] = payload;
            } else {
                log_gltf->warn("glTF export: extension payload for mesh '{}' outside the exported asset - skipped", get_captured_name(mesh));
            }
        }
        for (const auto& [key, payload] : payloads.mesh_primitives) {
            const auto& [mesh, erhe_primitive_index] = key;
            const auto mesh_it = m_erhe_mesh_to_gltf_mesh_index.find(mesh);
            const auto map_it  = m_erhe_mesh_primitive_index_map.find(mesh);
            if ((mesh_it == m_erhe_mesh_to_gltf_mesh_index.end()) ||
                (map_it == m_erhe_mesh_primitive_index_map.end()) ||
                (erhe_primitive_index >= map_it->second.size()) ||
                !map_it->second[erhe_primitive_index].has_value())
            {
                log_gltf->warn(
                    "glTF export: extension payload for mesh '{}' primitive {} outside the exported asset - skipped",
                    get_captured_name(mesh), erhe_primitive_index
                );
                continue;
            }
            export_extras_context.mesh_primitive_extensions[{mesh_it->second, map_it->second[erhe_primitive_index].value()}] = payload;
        }
        // Exporter-generated ERHE_* members (ERHE_geometry on primitives,
        // ERHE_node / ERHE_light on nodes, ERHE_camera on cameras,
        // ERHE_material on materials) merge with any caller payload on the
        // same object.
        const auto merge_extension_members = [](std::string& slot, const std::string& extension_members) {
            if (slot.empty()) {
                slot = extension_members;
            } else {
                slot += ",";
                slot += extension_members;
            }
        };
        for (const auto& [key, extension_members] : m_geometry_primitive_extensions) {
            merge_extension_members(export_extras_context.mesh_primitive_extensions[key], extension_members);
        }
        for (const auto& [key, extension_members] : m_prepared_primitive_extensions) {
            merge_extension_members(export_extras_context.mesh_primitive_extensions[key], extension_members);
        }
        for (const auto& [index, payload] : m_internal_node_extensions) {
            // The node indices of the items the node's object-reference
            // values name, now that every node is emitted. A target outside
            // this export has no index: the reference path alone travels,
            // and the reader falls back to resolving it by name.
            std::string node_reference_members;
            const char* node_reference_separator = "";
            for (const Item_object_reference_value& reference : payload.node_references) {
                const erhe::scene::Node* const target_node = dynamic_cast<const erhe::scene::Node*>(reference.target.get());
                if (target_node == nullptr) {
                    continue; // a content-library item: resolved by name
                }
                const auto target_it = m_erhe_node_to_gltf_node_index.find(target_node);
                if (target_it == m_erhe_node_to_gltf_node_index.end()) {
                    log_gltf->warn(
                        "glTF export: property '{}' names node '{}', which is outside the exported asset - written by path only",
                        reference.name, get_captured_name(target_node)
                    );
                    continue;
                }
                node_reference_members += node_reference_separator;
                node_reference_members += fmt::format("\"{}\":{}", reference.name, target_it->second);
                node_reference_separator = ",";
            }
            std::string extension_members = fmt::format("\"ERHE_node\":{{{}", payload.erhe_node_members);
            if (!node_reference_members.empty()) {
                extension_members += fmt::format(",\"property_node_refs\":{{{}}}", node_reference_members);
            }
            extension_members += "}";
            extension_members += payload.trailing_members;
            merge_extension_members(export_extras_context.node_extensions[index], extension_members);
        }
        for (const auto& [index, extension_members] : m_internal_camera_extensions) {
            merge_extension_members(export_extras_context.camera_extensions[index], extension_members);
        }
        for (const auto& [index, extension_members] : m_internal_material_extensions) {
            merge_extension_members(export_extras_context.material_extensions[index], extension_members);
        }
        for (const auto& [index, extension_members] : m_asset_reference_material_extensions) {
            merge_extension_members(export_extras_context.material_extensions[index], extension_members);
        }
        // Asset-root and per-node extension payloads built against the
        // now-known glTF indices (doc/editor/gltf_scene_roundtrip.md phase 3:
        // ERHE_brushes, ERHE_node_graphs, ERHE_collections).
        if (m_arguments.asset_extensions_builder || m_arguments.node_extensions_builder) {
            Gltf_export_index_lookup index_lookup{};
            index_lookup.node_indices       = m_erhe_node_to_gltf_node_index;
            index_lookup.material_indices   = m_exported_materials;
            index_lookup.mesh_indices       = m_erhe_mesh_to_gltf_mesh_index;
            index_lookup.extra_mesh_indices = m_extra_mesh_indices;
            if (m_arguments.asset_extensions_builder) {
                const std::vector<std::pair<std::string, std::string>> asset_entries = m_arguments.asset_extensions_builder(index_lookup);
                for (const auto& [extension_name, extension_json] : asset_entries) {
                    merge_extension_members(
                        export_extras_context.asset_extensions,
                        fmt::format("\"{}\":{}", extension_name, extension_json)
                    );
                    declare_extension_used(extension_name);
                }
            }
            if (m_arguments.node_extensions_builder) {
                const std::vector<std::pair<const erhe::scene::Node*, std::string>> node_entries = m_arguments.node_extensions_builder(index_lookup);
                for (const auto& [node, extension_members] : node_entries) {
                    const auto it = m_erhe_node_to_gltf_node_index.find(node);
                    if (it == m_erhe_node_to_gltf_node_index.end()) {
                        log_gltf->warn("glTF export: extension payload for node '{}' outside the exported asset - skipped", get_captured_name(node));
                        continue;
                    }
                    merge_extension_members(export_extras_context.node_extensions[it->second], extension_members);
                }
            }
        }
        if (!m_geometry_primitive_extensions.empty()) {
            declare_extension_used("ERHE_geometry");
        }
        if (m_uses_mesh_optimized) {
            declare_extension_used("ERHE_mesh_optimized");
            declare_extension_used("ERHE_mesh_topology");
        }
        if (m_uses_raytrace_bvh) {
            declare_extension_used("ERHE_raytrace_bvh");
        }
        if (m_uses_gpu_vertex_streams) {
            declare_extension_used("ERHE_gpu_vertex_streams");
        }
        if (m_uses_mesh_lod) {
            declare_extension_used("ERHE_mesh_lod");
        }
        if (!m_internal_node_extensions.empty()) {
            declare_extension_used("ERHE_node");
        }
        if (m_uses_curve) {
            declare_extension_used("ERHE_curve");
        }
        if (!m_gltf_asset.lights.empty()) {
            declare_extension_used("ERHE_light");
        }
        if (!m_internal_camera_extensions.empty()) {
            declare_extension_used("ERHE_camera");
        }
        if (!m_internal_material_extensions.empty()) {
            declare_extension_used("ERHE_material");
        }
        if (!m_asset_reference_material_extensions.empty()) {
            declare_extension_used("ERHE_asset_reference");
        }
        // ERHE_texture_ktx2: the raw block KTX2 image of each texture that
        // has no core source (doc/erhe/gltf.md "Texture items").
        if (!m_texture_ktx2_entries.empty()) {
            std::string entries;
            for (const auto& [texture_index, image_index] : m_texture_ktx2_entries) {
                entries += fmt::format("{}{{\"texture\":{},\"source\":{}}}", entries.empty() ? "" : ",", texture_index, image_index);
            }
            merge_extension_members(
                export_extras_context.asset_extensions,
                fmt::format("\"ERHE_texture_ktx2\":{{\"version\":1,\"textures\":[{}]}}", entries)
            );
            declare_extension_used("ERHE_texture_ktx2");
        }
        // ERHE_texture_properties: the texture properties of every written image.
        if (!m_image_texture_properties.empty()) {
            std::string entries;
            for (const auto& [image_index, properties] : m_image_texture_properties) {
                entries += fmt::format(
                    "{}{{\"image\":{},\"transfer_function\":\"{}\",\"normal_encoding\":\"{}\",\"generate_mipmaps\":{},\"wrap_u\":\"{}\",\"wrap_v\":\"{}\"}}",
                    entries.empty() ? "" : ",",
                    image_index,
                    erhe::graphics::c_str(properties.transfer_function),
                    erhe::graphics::c_str(properties.normal_encoding),
                    properties.generate_mipmaps ? "true" : "false",
                    erhe::graphics::c_str_wrap(properties.wrap_u),
                    erhe::graphics::c_str_wrap(properties.wrap_v)
                );
            }
            merge_extension_members(
                export_extras_context.asset_extensions,
                fmt::format("\"ERHE_texture_properties\":{{\"version\":1,\"images\":[{}]}}", entries)
            );
            declare_extension_used("ERHE_texture_properties");
        }
        if (!m_animation_extensions.empty()) {
            merge_extension_members(export_extras_context.asset_extensions, fmt::format("\"ERHE_animation\":{}", write_animation_extension()));
            declare_extension_used("ERHE_animation");
        }
        if (!m_sequences.empty()) {
            merge_extension_members(export_extras_context.asset_extensions, fmt::format("\"ERHE_sequences\":{}", write_sequences_extension()));
            declare_extension_used("ERHE_sequences");
        }
        if (const std::string item_flags = write_item_flags_extension(); !item_flags.empty()) {
            merge_extension_members(export_extras_context.asset_extensions, fmt::format("\"ERHE_item_flags\":{}", item_flags));
            declare_extension_used("ERHE_item_flags");
        }
        if (!m_pvs_extension.empty()) {
            merge_extension_members(export_extras_context.asset_extensions, fmt::format("\"ERHE_pvs\":{}", m_pvs_extension));
            declare_extension_used("ERHE_pvs");
        }
    }

    // Caller-declared extension names (for the payloads above).
    for (const std::string& extension_name : m_arguments.extensions_used) {
        declare_extension_used(extension_name);
    }

    if (m_arguments.progress != nullptr) {
        m_arguments.progress->begin_stage(Gltf_export_stage::encode, 0);
    }
    fastgltf::Exporter exporter{};
    exporter.setUserPointer(&export_extras_context);
    exporter.setExtensionsWriteCallback(
        [](std::size_t object_index, std::size_t sub_object_index, fastgltf::Category object_type, void* user_pointer) -> std::optional<std::string> {
            const Export_extras_context* context = static_cast<const Export_extras_context*>(user_pointer);
            switch (object_type) {
                case fastgltf::Category::Asset: {
                    if (!context->asset_extensions.empty()) {
                        return context->asset_extensions;
                    }
                    return std::nullopt;
                }
                case fastgltf::Category::Scenes: {
                    if ((object_index == 0) && !context->scene_extensions.empty()) {
                        return context->scene_extensions;
                    }
                    return std::nullopt;
                }
                case fastgltf::Category::Nodes: {
                    const auto it = context->node_extensions.find(object_index);
                    if (it != context->node_extensions.end()) {
                        return it->second;
                    }
                    return std::nullopt;
                }
                case fastgltf::Category::Cameras: {
                    const auto it = context->camera_extensions.find(object_index);
                    if (it != context->camera_extensions.end()) {
                        return it->second;
                    }
                    return std::nullopt;
                }
                case fastgltf::Category::Materials: {
                    const auto it = context->material_extensions.find(object_index);
                    if (it != context->material_extensions.end()) {
                        return it->second;
                    }
                    return std::nullopt;
                }
                case fastgltf::Category::Meshes: {
                    if (sub_object_index == fastgltf::invalidSubObjectIndex) {
                        const auto it = context->mesh_extensions.find(object_index);
                        if (it != context->mesh_extensions.end()) {
                            return it->second;
                        }
                        return std::nullopt;
                    }
                    const auto it = context->mesh_primitive_extensions.find({object_index, sub_object_index});
                    if (it != context->mesh_primitive_extensions.end()) {
                        return it->second;
                    }
                    return std::nullopt;
                }
                default: {
                    return std::nullopt;
                }
            }
        }
    );
    // No extras write callback: the legacy erhe_flags node extras and the
    // material extras migrated to the ERHE_node / ERHE_material extensions
    // (doc/editor/gltf_scene_roundtrip.md phase 3); the extras remain parsed
    // for files written before the migration.

    if (m_arguments.prepared_statistics != nullptr) {
        *m_arguments.prepared_statistics = m_prepared_statistics;
    }

    const auto fail_invalid = [this](const fastgltf::Error error) -> Gltf_export_document {
        fail_export(fmt::format("the glTF document is not valid: {}", fastgltf::getErrorMessage(error)));
        return make_failed_document();
    };
    if (m_arguments.binary) {
        // writeGltfBinary() does not look at ExportOptions::ValidateAsset.
        if (const fastgltf::Error error = validate_document(); error != fastgltf::Error::None) {
            return fail_invalid(error);
        }
        auto expected_result = exporter.writeGltfBinary(m_gltf_asset, fastgltf::ExportOptions::None);
        auto* result = expected_result.get_if();
        if (result == nullptr) {
            return fail_invalid(expected_result.error());
        }
        return Gltf_export_document{
            .bytes        = std::string(reinterpret_cast<const char*>(result->output.data()), result->output.size()),
            .lost_content = std::move(m_lost_content)
        };
    }
    Gltf_export_document document{};
    if (!move_buffer_to_external_file(document.external_files)) {
        return make_failed_document();
    }
    auto expected_result = exporter.writeGltfJson(
        m_gltf_asset,
        fastgltf::ExportOptions::ValidateAsset | fastgltf::ExportOptions::PrettyPrintJson
    );
    auto* result = expected_result.get_if();
    if (result == nullptr) {
        return fail_invalid(expected_result.error());
    }
    // Any file fastgltf names itself would be written by no one.
    const auto names_file = [](const std::vector<std::optional<std::filesystem::path>>& paths) -> bool {
        return std::any_of(paths.begin(), paths.end(), [](const std::optional<std::filesystem::path>& path) -> bool { return path.has_value(); });
    };
    if (names_file(result->bufferPaths) || names_file(result->imagePaths) || names_file(result->filePaths)) {
        fail_export("the text document references a file with no bytes to write");
        return make_failed_document();
    }
    document.bytes        = std::move(result->output);
    document.lost_content = std::move(m_lost_content);
    return document;
}

auto Gltf_export_document::get_byte_count() const -> std::size_t
{
    std::size_t byte_count = bytes.size();
    for (const Gltf_export_file& file : external_files) {
        byte_count += file.bytes.size();
    }
    return byte_count;
}

class Gltf_export::Impl
{
public:
    Impl(const Gltf_export_arguments& arguments, const std::filesystem::path& path)
        : exporter{arguments, erhe::file::to_string(path.stem())}
    {
    }

    Gltf_exporter exporter;
};

Gltf_export::Gltf_export(const Gltf_export_arguments& arguments, const std::filesystem::path& path)
    : m_impl{std::make_unique<Impl>(arguments, path)}
{
    m_impl->exporter.capture();
}

Gltf_export::~Gltf_export() noexcept = default;

auto Gltf_export::write_document() -> Gltf_export_document
{
    return m_impl->exporter.export_gltf();
}

auto export_gltf_document(const Gltf_export_arguments& arguments, const std::filesystem::path& path) -> Gltf_export_document
{
    Gltf_export gltf_export{arguments, path};
    return gltf_export.write_document();
}

auto write_gltf_document(const std::filesystem::path& path, const Gltf_export_document& document) -> bool
{
    if (document.empty()) {
        return false;
    }
    std::vector<erhe::file::File_write> files;
    files.reserve(document.external_files.size() + 1);
    for (const Gltf_export_file& file : document.external_files) {
        files.push_back(erhe::file::File_write{.path = path.parent_path() / erhe::file::from_string(file.file_name), .bytes = std::span<const std::byte>{file.bytes}});
    }
    // Last: the document replaces its old version after the files it references.
    files.push_back(erhe::file::File_write{.path = path, .bytes = std::as_bytes(std::span<const char>{document.bytes.data(), document.bytes.size()})});
    return erhe::file::write_files_via_temp(files);
}

auto get_gltf_buffer_file_path(const std::filesystem::path& path) -> std::filesystem::path
{
    if (path.extension() != std::filesystem::path{".gltf"}) {
        return {};
    }
    std::filesystem::path buffer_path = path;
    buffer_path.replace_extension(".bin");
    return buffer_path;
}

[[nodiscard]] auto export_gltf(const Gltf_export_arguments& arguments) -> std::string
{
    Gltf_exporter exporter{arguments, "buffer"};
    exporter.capture();
    Gltf_export_document document = exporter.export_gltf();
    if (!document.external_files.empty()) {
        log_gltf->error("export_gltf(): the text document references buffer files - use export_gltf_document() + write_gltf_document()");
        return {};
    }
    return std::move(document.bytes);
}

[[nodiscard]] auto export_gltf(const erhe::scene::Node& root_node, bool binary, const erhe::scene::Physics_description* physics_data) -> std::string
{
    return export_gltf(
        Gltf_export_arguments{
            .root_node    = root_node,
            .binary       = binary,
            .physics_data = physics_data
        }
    );
}

auto load_mesh_item_primitive(const Gltf_mesh_item_load_arguments& arguments, std::string& out_error) -> std::shared_ptr<erhe::primitive::Primitive>
{
    ERHE_PROFILE_FUNCTION();
    const erhe::scene::Xform document_root{"mesh item"};
    Gltf_export_arguments export_arguments{.root_node = document_root, .binary = true};
    export_arguments.mesh_item_document.push_back(arguments.reference);
    const std::string document = export_gltf(export_arguments);
    if (document.empty()) {
        out_error = "the mesh item document was not written";
        return {};
    }
    const std::shared_ptr<erhe::scene::Node> container = std::make_shared<erhe::scene::Xform>("mesh item");
    const Gltf_parse_arguments parse_arguments{
        .executor               = arguments.executor,
        .root_node              = container,
        .path                   = arguments.path,
        .parallel               = false,
        .glb_data               = std::as_bytes(std::span<const char>{document.data(), document.size()}),
        .document               = Gltf_document::item,
        .content_hashes         = Gltf_content_hash_load::none,
        .triangle_soup_reload   = arguments.triangle_soup_reload,
        .mesh_payload           = arguments.mesh_payload,
        .buffer_resolver        = arguments.buffer_resolver,
        .stored_bvh_use         = Stored_bvh_use::use
    };
    Gltf_data data = parse_gltf(parse_arguments);
    if (!data.errors.empty()) {
        out_error = data.errors.front();
        return {};
    }
    for (const std::shared_ptr<erhe::scene::Node>& node : data.nodes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = node ? erhe::scene::get_mesh(node.get()) : std::shared_ptr<erhe::scene::Mesh>{};
        if (mesh && !mesh->get_primitives().empty() && mesh->get_primitives().front().primitive) {
            return mesh->get_primitives().front().primitive;
        }
    }
    out_error = "the mesh item document holds no primitive";
    return {};
}

} // namespace erhe::gltf

