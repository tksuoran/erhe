#include "erhe_graphics/fragment_outputs.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_gl/command_info.hpp"
# include "erhe_gl/enum_string_functions.hpp"
# include "erhe_gl/wrapper_enums.hpp"
#endif

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/glsl_file_loader.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <sstream>
#include <string>

namespace erhe::graphics {

auto glsl_token(const Glsl_type attribute_type) -> const char*
{
    switch (attribute_type) {
        case Glsl_type::float_:            return "float    ";
        case Glsl_type::float_vec2:        return "vec2     ";
        case Glsl_type::float_vec3:        return "vec3     ";
        case Glsl_type::float_vec4:        return "vec4     ";
        case Glsl_type::float16_:          return "float16_t";
        case Glsl_type::float16_vec2:      return "f16vec2  ";
        case Glsl_type::float16_vec4:      return "f16vec4  ";
        case Glsl_type::bool_:             return "bool     ";
        case Glsl_type::int_:              return "int      ";
        case Glsl_type::int_vec2:          return "ivec2    ";
        case Glsl_type::int_vec3:          return "ivec3    ";
        case Glsl_type::int_vec4:          return "ivec4    ";
        case Glsl_type::unsigned_int:      return "uint     ";
        case Glsl_type::unsigned_int_vec2: return "uvec2    ";
        case Glsl_type::unsigned_int_vec3: return "uvec3    ";
        case Glsl_type::unsigned_int_vec4: return "uvec4    ";
        case Glsl_type::unsigned_int64:    return "uint64_t ";
        case Glsl_type::float_mat_2x2:     return "mat2     ";
        case Glsl_type::float_mat_3x3:     return "mat3     ";
        case Glsl_type::float_mat_4x4:     return "mat4     ";
        default: {
            ERHE_FATAL("TODO");
        }
    }
}

namespace {

#if defined(ERHE_GRAPHICS_API_VULKAN) || defined(ERHE_GRAPHICS_API_METAL)
// Optional shader arithmetic and storage types (Device_info::shader_float16,
// shader_int8 and the 16-bit storage flags; doc/plans/shader_fp16.md), shared
// by the Vulkan and the Metal preamble: both compile GLSL to SPIR-V with
// glslang, and on Metal SPIRV-Cross lowers the SPIR-V Float16 / Int8 / 16-bit
// storage types to MSL half and char. Each flag that is set emits the GLSL
// extension directive with ": require", so shader source can use the types
// directly without its own #extension line, and an ERHE_HAS_* define, so
// #ifdef guards pick code paths by which features are live. With ": require",
// a mismatch between the device flag and glslang language support fails
// loudly at the #extension directive instead of silently at first use.
void write_shader_type_extensions(std::stringstream& sb, const Device_info& info)
{
    if (info.shader_float16) {
        sb << "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require\n";
        sb << "#define ERHE_HAS_SHADER_FLOAT16 1\n";
    }
    if (info.shader_int8) {
        sb << "#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require\n";
        sb << "#define ERHE_HAS_SHADER_INT8 1\n";
    }
    // GL_EXT_shader_16bit_storage covers all four 16-bit storage classes;
    // emit the directive once if any of the four flags is set. The SPIR-V
    // backend only emits the specific Storage*16* capability for storage
    // classes the shader actually references, so the unused ones cost nothing.
    if (
        info.storage_buffer_16bit_access ||
        info.uniform_and_storage_buffer_16bit_access ||
        info.storage_push_constant_16 ||
        info.storage_input_output_16
    ) {
        sb << "#extension GL_EXT_shader_16bit_storage : require\n";
    }
    if (info.storage_buffer_16bit_access) {
        sb << "#define ERHE_HAS_STORAGE_BUFFER_16BIT_ACCESS 1\n";
    }
    if (info.uniform_and_storage_buffer_16bit_access) {
        sb << "#define ERHE_HAS_UNIFORM_AND_STORAGE_BUFFER_16BIT_ACCESS 1\n";
    }
    if (info.storage_push_constant_16) {
        sb << "#define ERHE_HAS_STORAGE_PUSH_CONSTANT_16 1\n";
    }
    if (info.storage_input_output_16) {
        sb << "#define ERHE_HAS_STORAGE_INPUT_OUTPUT_16 1\n";
    }
}
#endif

} // anonymous namespace

auto Shader_stages_create_info::attributes_source() const -> std::string
{
    std::stringstream sb;

    // Apply attrib location bindings
    if (vertex_format != nullptr) {
        Vertex_input_state_data vertex_input = Vertex_input_state_data::make(*vertex_format);
        sb << "// Attributes\n";
        for (const auto& attribute : vertex_input.attributes) {
            sb << "layout(location = " << attribute.layout_location << ") in ";
            sb << glsl_token(to_glsl_attribute_type(attribute.format)) << " ";
            sb << attribute.name,
            sb << ";\n";
        }
        for (const auto& [define_name, define_value] : get_vertex_format_defines()) {
            sb << "#define " << define_name << " " << define_value << "\n";
        }
        sb << "\n";
    }

    return sb.str();
}

auto Shader_stages_create_info::get_vertex_format_defines() const -> std::vector<std::pair<std::string, std::string>>
{
    std::vector<std::pair<std::string, std::string>> result;
    if (vertex_format == nullptr) {
        return result;
    }
    const Vertex_input_state_data vertex_input = Vertex_input_state_data::make(*vertex_format);
    for (const auto& attribute : vertex_input.attributes) {
        result.emplace_back("ERHE_ATTRIBUTE_" + attribute.name, "1");
    }
    // The vertex encodings are pure functions of the format, emitted only here (Shader_key
    // keeps them out of get_defines()); res/shaders/erhe_vertex_*.glsl refuse a format-less
    // compile of a decoding shader, as a missing define would silently mean passthrough.
    result.emplace_back("ERHE_VERTEX_POSITION_ENCODING",      std::to_string(static_cast<uint32_t>(erhe::dataformat::get_vertex_position_encoding(vertex_format))));
    result.emplace_back("ERHE_VERTEX_TEXCOORD_ENCODING",      std::to_string(static_cast<uint32_t>(erhe::dataformat::get_vertex_texcoord_encoding(vertex_format))));
    result.emplace_back("ERHE_VERTEX_TBN_ENCODING",           std::to_string(static_cast<uint32_t>(erhe::dataformat::get_vertex_tbn_encoding(vertex_format))));
    result.emplace_back("ERHE_VERTEX_JOINT_WEIGHTS_ENCODING", std::to_string(static_cast<uint32_t>(erhe::dataformat::get_vertex_joint_weights_encoding(vertex_format))));
    return result;
}

auto Shader_stages_create_info::get_variant_defines() const -> std::vector<std::pair<std::string, std::string>>
{
    std::vector<std::pair<std::string, std::string>> result = defines;
    for (auto& entry : get_vertex_format_defines()) {
        result.push_back(std::move(entry));
    }
    return result;
}

auto Shader_stages_create_info::attribute_defines_source() const -> std::string
{
    // Just the ERHE_ATTRIBUTE_<name> defines -- no input declarations.
    // Fragment shaders (and any other non-vertex stage) need these defines so
    // #ifdef ERHE_ATTRIBUTE_* branches read the interpolated varyings that
    // were actually declared on the vertex side.
    std::stringstream sb;

    if (vertex_format != nullptr) {
        sb << "// Attribute defines\n";
        for (const auto& [define_name, define_value] : get_vertex_format_defines()) {
            sb << "#define " << define_name << " " << define_value << "\n";
        }
        sb << "\n";
    }

    return sb.str();
}

auto Shader_stages_create_info::fragment_outputs_source() const -> std::string
{
    std::stringstream sb;

    sb << "// Fragment outputs\n";
    if (fragment_outputs != nullptr) {
        sb << fragment_outputs->source();
    }
    sb << "\n";

    return sb.str();
}

auto Shader_stages_create_info::struct_types_source() const -> std::string
{
    std::stringstream sb;

    if (struct_types.size() > 0) {
        sb << "// Struct types\n";
        for (const auto& struct_type : struct_types) {
            ERHE_VERIFY(struct_type != nullptr);
            sb << struct_type->get_source();
            sb << "\n";
        }
        sb << "\n";
    }

    return sb.str();
}

auto Shader_stages_create_info::interface_blocks_source(const Interface_block_selection selection) const -> std::string
{
    std::stringstream sb;

    if (interface_blocks.size() > 0) {
        sb << "// Blocks\n";
        for (const auto* block : interface_blocks) {
            if ((selection == Interface_block_selection::without_writable_storage_blocks) && block->is_writable_storage_block()) {
                continue;
            }
            sb << block->get_source();
            sb << "\n";
        }
        sb << "\n";
    }

    return sb.str();
}

auto Shader_stages_create_info::struct_and_block_source(const Interface_block_selection selection) const -> std::string
{
    ERHE_PROFILE_FUNCTION();

    std::string source = struct_types_source();
    source += interface_blocks_source(selection);
    return source;
}

auto Shader_stages_create_info::interface_source() const -> std::string
{
    std::stringstream sb;
    sb << attributes_source      ();
    sb << fragment_outputs_source();
    sb << struct_types_source    ();
    sb << interface_blocks_source();
    return sb.str();
}

namespace {

[[nodiscard]] auto get_interface_block_selection(
    const Shader_type                          shader_type,
    const std::vector<const Shader_resource*>& interface_blocks
) -> Interface_block_selection
{
    if ((shader_type == Shader_type::fragment_shader) || (shader_type == Shader_type::compute_shader)) {
        return Interface_block_selection::all;
    }
    const bool has_writable_block = std::any_of(
        interface_blocks.begin(),
        interface_blocks.end(),
        [](const Shader_resource* block) { return block->is_writable_storage_block(); }
    );
    return has_writable_block ? Interface_block_selection::without_writable_storage_blocks : Interface_block_selection::all;
}

} // anonymous namespace

auto Shader_stages_create_info::final_source(
    Device&                             graphics_device,
    const Shader_stage&                 shader,
    std::vector<Shader_dependency>* dependencies,
    std::optional<unsigned int>         gl_name,
    const std::string*                  struct_and_block_source_in
) const -> std::string
{
    ERHE_PROFILE_FUNCTION();

    std::stringstream sb;
    sb << "#version " << graphics_device.get_info().glsl_version << " core\n\n";
    if (graphics_device.get_info().workaround_unrolled_runtime_array_index_out_of_bounds) {
        sb << "#pragma optionNV(unroll none)\n";
    }
    sb << "// " << c_str(shader.type);
    if (gl_name.has_value()) {
        sb << " " << gl_name.value();
    }
    bool first_path = true;
    for (const std::filesystem::path& path : shader.paths) {
        if (path.empty()) {
            continue;
        }
        if (!first_path) {
            sb << ",";
        }
        sb << " " << path;
        first_path = false;
    }
    sb << "\n";

    if (!pragmas.empty()) {
        sb << "// Pragmas\n";
        for (const auto& i : pragmas) {
            sb << "#pragma " << i << "\n";
        }
        sb << "\n";
    }

    if (!extensions.empty()) {
        sb << "// Extensions\n";
        for (const auto& i : extensions) {
            if (i.shader_stage == shader.type) {
                sb << "#extension " << i.extension << " : require\n";
            }
        }
        sb << "\n";
    }

    // Multiview prelude.
    //
    // GL_EXT_multiview is the Vulkan / SPIR-V flavour of multiview:
    // the view count is taken from the render pass (subpass.viewMask
    // / VkRenderPassMultiviewCreateInfo), not from a shader layout
    // qualifier. The shader source only needs the extension and uses
    // `gl_ViewIndex` to read the current view. The OpenGL flavour
    // (GL_OVR_multiview2) does require `layout(num_views = N) in;`
    // in the vertex shader, but that path is out of scope; this
    // engine targets Vulkan multiview only on Quest.
    sb << "#define ERHE_VIEW_COUNT " << view_count << "\n";
    if (view_count > 1) {
        sb << "// Multiview\n";
        sb << "#extension GL_EXT_multiview : require\n";
        sb << "#define ERHE_MULTIVIEW 1\n";
        sb << "\n";
    }

    sb << "#define ERHE_GLSL_VERSION " << graphics_device.get_info().glsl_version << "\n";

    // Shared includes (erhe_bxdf.glsl) are compiled into fragment and compute
    // stages alike; this gates code that needs fragment-only features such as
    // screen-space derivatives (fwidth).
    if (shader.type == Shader_type::fragment_shader) {
        sb << "#define ERHE_FRAGMENT_SHADER 1\n";
    }

    // Driver-workaround defines. We deliberately do NOT expose the graphics API
    // (Vulkan/Metal/GL) to shaders; shaders branch on the specific capability or
    // workaround they need, not on the backend. Each WORKAROUND_* macro is
    // emitted only on devices detected to need it (see Device_info and the
    // backend device init), so it becomes part of the shader variant. Policy:
    // doc/erhe/shader_workarounds.md.
    if (graphics_device.get_info().workaround_no_compute_storage_image_read) {
        sb << "#define WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ 1\n";
    }
    if (graphics_device.get_info().workaround_no_varying_component_aliasing) {
        sb << "#define WORKAROUND_NO_VARYING_COMPONENT_ALIASING 1\n";
    }

    // Gate shader code that uses gl_ClipDistance / user clip planes. On
    // Vulkan this corresponds to the shaderClipDistance device feature
    // (e.g. Mali-G715 does not expose it). On GL this is universally
    // available at the versions erhe targets, but the gate is still
    // emitted so shader sources have a single conditional.
    if (graphics_device.get_info().use_clip_distance) {
        sb << "#define ERHE_HAS_CLIP_DISTANCE 1\n";
    }

#if defined(ERHE_GRAPHICS_API_OPENGL)
    if (graphics_device.get_info().texture_heap_path == Texture_heap_path::opengl_bindless_textures) {
        sb << "#extension GL_ARB_bindless_texture : enable\n";
        sb << "#define ERHE_TEXTURE_HEAP_OPENGL_BINDLESS 1\n";
    }
    if (graphics_device.get_info().texture_heap_path == Texture_heap_path::opengl_sampler_array) {
        sb << "#define ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY 1\n";
    }
    if (gl::is_extension_supported(gl::Extension::Extension_GL_ARB_shading_language_packing)) {
        sb << "#extension GL_ARB_shading_language_packing : enable\n";
        sb << "#define ERHE_HAS_ARB_SHADING_LANGUAGE_PACKING 1\n";
    } else {
        // Provide polyfill implementations for pack/unpack functions,
        // kept for drivers that do not advertise
        // GL_ARB_shading_language_packing (extension-gated, not version-gated)
        sb << "vec2 unpackSnorm2x16(uint p) {\n"
              "    uvec2 u = uvec2(p & 0xFFFFu, (p >> 16) & 0xFFFFu);\n"
              "    ivec2 s = ivec2(u);\n"
              "    if (s.x >= 0x8000) s.x -= 0x10000;\n"
              "    if (s.y >= 0x8000) s.y -= 0x10000;\n"
              "    return clamp(vec2(s) / 32767.0, -1.0, 1.0);\n"
              "}\n"
              "vec2 unpackUnorm2x16(uint p) {\n"
              "    return vec2(\n"
              "        float(p & 0xFFFFu) / 65535.0,\n"
              "        float((p >> 16) & 0xFFFFu) / 65535.0\n"
              "    );\n"
              "}\n"
              "vec4 unpackUnorm4x8(uint p) {\n"
              "    return vec4(\n"
              "        float(p & 0xFFu) / 255.0,\n"
              "        float((p >> 8) & 0xFFu) / 255.0,\n"
              "        float((p >> 16) & 0xFFu) / 255.0,\n"
              "        float((p >> 24) & 0xFFu) / 255.0\n"
              "    );\n"
              "}\n";
    }
    if (graphics_device.get_info().use_multi_draw_indirect_core) {
        sb << "#define ERHE_DRAW_ID gl_DrawID\n";
    } else if (graphics_device.get_info().use_multi_draw_indirect_arb) {
        sb << "#extension GL_ARB_shader_draw_parameters : enable\n";
        sb << "#define ERHE_HAS_ARB_SHADER_DRAW_PARAMETERS 1\n";
        sb << "#define ERHE_DRAW_ID gl_DrawIDARB\n";
    } else if (graphics_device.get_info().emulate_multi_draw_indirect) {
        sb << "uniform int ERHE_DRAW_ID;\n";
    } else {
        log_glsl->warn("gl_DrawID is not supported");
    }
    // ERHE_PRIMITIVE_INDEX: the record a draw reads (Device_info::record_indexing,
    // doc/erhe/graphics.md "Draw records"). gl_InstanceID does not include the
    // base instance on GL, so the command's first_instance comes from
    // gl_BaseInstance (GLSL 4.60) or gl_BaseInstanceARB.
    if (graphics_device.get_info().record_indexing == Record_indexing::first_instance) {
        if (graphics_device.get_info().glsl_version >= 460) {
            sb << "#define ERHE_PRIMITIVE_INDEX (gl_BaseInstance + gl_InstanceID)\n";
        } else {
            if (!graphics_device.get_info().use_multi_draw_indirect_arb) {
                sb << "#extension GL_ARB_shader_draw_parameters : enable\n";
            }
            sb << "#define ERHE_PRIMITIVE_INDEX (gl_BaseInstanceARB + gl_InstanceID)\n";
        }
    } else {
        sb << "#define ERHE_PRIMITIVE_INDEX ERHE_DRAW_ID\n";
    }
    sb << "\n";
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
    if (graphics_device.get_info().use_multi_draw_indirect_core) {
        sb << "#define ERHE_DRAW_ID gl_DrawID\n";
    } else {
        // Emulate multi-draw indirect with per-draw push constants.
        // Only emit for vertex/compute -- fragment shaders receive draw ID via interpolated varying.
        if (shader.type == Shader_type::vertex_shader || shader.type == Shader_type::compute_shader) {
            sb << "layout(push_constant) uniform Erhe_draw_id_block { int ERHE_DRAW_ID; };\n";
        }
    }
    // ERHE_PRIMITIVE_INDEX: the record a draw reads (Device_info::record_indexing,
    // doc/erhe/graphics.md "Draw records"). gl_InstanceIndex includes the
    // command's firstInstance on the native and the emulated multi-draw path.
    if (graphics_device.get_info().record_indexing == Record_indexing::first_instance) {
        sb << "#define ERHE_PRIMITIVE_INDEX gl_InstanceIndex\n";
    } else {
        sb << "#define ERHE_PRIMITIVE_INDEX ERHE_DRAW_ID\n";
    }
    // Only declare the bindless texture heap when the bind group layout
    // opts in. Shaders that don't sample from the heap (e.g. most compute
    // shaders) must NOT declare set 1, or validation warns that the
    // declared descriptor set is never bound.
    if ((bind_group_layout == nullptr) || bind_group_layout->uses_texture_heap()) {
        sb << "#define ERHE_TEXTURE_HEAP_VULKAN 1\n";
        if (graphics_device.get_info().texture_heap_path == Texture_heap_path::vulkan_descriptor_indexing) {
            sb << "#extension GL_EXT_nonuniform_qualifier : enable\n";
            sb << "layout(set = 1, binding = 0) uniform sampler2D erhe_texture_heap[];\n";
        } else {
            // Every index into it has to be dynamically uniform.
            sb << "layout(set = 1, binding = 0) uniform sampler2D erhe_texture_heap[" << graphics_device.get_info().texture_heap_size << "];\n";
        }
    }
    // Vulkan SPIR-V uses gl_VertexIndex / gl_InstanceIndex instead of gl_VertexID / gl_InstanceID
    sb << "#define gl_VertexID gl_VertexIndex\n";
    sb << "#define gl_InstanceID gl_InstanceIndex\n";

    write_shader_type_extensions(sb, graphics_device.get_info());
#endif
#if defined(ERHE_GRAPHICS_API_METAL)
    // ERHE_PRIMITIVE_INDEX (doc/erhe/graphics.md "Draw records"): both Metal
    // devices name records by first_instance; SPIRV-Cross lowers
    // gl_InstanceIndex to [[instance_id]], which includes the base instance.
    // Metal has no gl_DrawID and the backend binds no push constants, so
    // ERHE_DRAW_ID is not defined.
    ERHE_VERIFY(graphics_device.get_info().record_indexing == Record_indexing::first_instance);
    sb << "#define ERHE_PRIMITIVE_INDEX gl_InstanceIndex\n";
    // ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER is the Metal-specific shader code
    // path for the texture heap. It is intentionally kept distinct from the
    // OpenGL/Vulkan defines so that the Metal branch in cross-backend GLSL
    // helpers (e.g. erhe_texture.glsl) can diverge in the future. Today its
    // body samples from the same `s_texture[]` sampler array that the
    // default uniform block declares -- which is what the Metal
    // Texture_heap_impl actually fills via its argument encoder. We do NOT
    // declare a separate `erhe_texture_heap[]` here: there is no host code
    // backing it on Metal, and a duplicate (set=1, binding=0) sampler image
    // collides with the default-uniform-block samplers under SPIRV-Cross.
    sb << "#define ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER 1\n";
    // Vulkan SPIR-V uses gl_VertexIndex / gl_InstanceIndex instead of gl_VertexID / gl_InstanceID
    sb << "#define gl_VertexID gl_VertexIndex\n";
    sb << "#define gl_InstanceID gl_InstanceIndex\n";
    write_shader_type_extensions(sb, graphics_device.get_info());
#endif

    if (shader.type == Shader_type::vertex_shader) {
        sb << attributes_source();
    } else {
        // Non-vertex stages still need ERHE_ATTRIBUTE_<name> defines so
        // their #ifdef guards agree with the vertex declarations and read
        // the interpolated varyings the vertex shader actually wrote.
        sb << attribute_defines_source();
        if (shader.type == Shader_type::fragment_shader) {
            sb << fragment_outputs_source();
        }
    }

    if (defines.size() > 0) {
        sb << "// Defines\n";
        std::vector<std::string_view> emitted_constants; // axes may share a constant family
        for (const auto& i : defines) {
            const Shader_define_constants* const constants = find_define_constants(i.first);
            const std::string expression = (constants != nullptr) ? get_define_value_expression(*constants, i.second) : std::string{};
            if (!expression.empty()) {
                for (const auto& [constant_name, constant_value] : constants->constants) {
                    if (std::find(emitted_constants.begin(), emitted_constants.end(), constant_name) == emitted_constants.end()) {
                        sb << "#define " << constant_name << " " << constant_value << '\n';
                        emitted_constants.push_back(constant_name);
                    }
                }
                sb << "#define " << i.first << " " << expression << " // " << i.second << '\n';
                continue;
            }
            // Comment-only entry: empty name means "do not emit #define,
            // just emit the value as a // comment line in the preamble".
            // Used by the standard shader variant cache to surface the
            // disabled boolean axes alongside the enabled ones so RenderDoc
            // captures show the full key in the preamble.
            if (i.first.empty()) {
                sb << "// " << i.second << '\n';
            } else {
                sb << "#define " << i.first << " " << i.second << '\n';
            }
        }
        sb << "\n";
    }

    const Interface_block_selection selection = get_interface_block_selection(shader.type, interface_blocks);
    if ((struct_and_block_source_in != nullptr) && (selection == Interface_block_selection::all)) {
        sb << *struct_and_block_source_in;
    } else {
        sb << struct_and_block_source(selection);
    }

    // Default uniform block: the sampler declarations are owned by the
    // bind_group_layout and synthesized from its create_info bindings.
    // The shader source emitter pulls them out here and injects them
    // into the GLSL preamble as uniform sampler2D / sampler2DArrayShadow /
    // ... declarations.
    if (bind_group_layout != nullptr) {
        const Shader_resource& default_uniform_block = bind_group_layout->get_default_uniform_block();
        if (!default_uniform_block.get_members().empty()) {
            const uint32_t sampler_offset = bind_group_layout->get_sampler_binding_offset();
            if (sampler_offset > 0) {
                sb << "#define ERHE_SAMPLER_BINDING_OFFSET " << sampler_offset << "\n";
            }
            sb << "// Default uniform block\n";
            sb << default_uniform_block.get_source(0, sampler_offset);
            sb << "\n";
        }
    }

    if (!shader.source.empty()) {
        // Includes as for a file (the glslang includer resolves them again on Vulkan and Metal).
        Glsl_file_loader loader{graphics_device};
        const std::string source = loader.process_string_includes(shader.source, extra_include_paths);
        if (loader.get_dependencies().empty()) {
            sb << shader.source;
        } else {
            sb << "#line 1 0\n" << source;
            if (dependencies != nullptr) {
                for (const Shader_dependency& dependency : loader.get_dependencies()) {
                    add_shader_dependency(*dependencies, dependency);
                }
            }
        }
        if (shader.source.back() != '\n') {
            sb << '\n';
        }
    }
    if (!shader.paths.empty()) {
        Glsl_file_loader loader{graphics_device};
        ERHE_VERIFY(shader.paths.size() == 1);
        std::string source = loader.read_shader_source_file(shader.paths.front(), extra_include_paths);
        if (dependencies != nullptr) {
            for (const Shader_dependency& dependency : loader.get_dependencies()) {
                add_shader_dependency(*dependencies, dependency);
            }
        }
        // If the loader could not read the source file it returns "".
        // Don't append the engine preamble alone -- propagate empty so
        // Shader_stages_prototype_impl::compile sees source.empty() and
        // short-circuits to state_fail before glCompileShader runs and
        // produces a misleading "No definition of main" linker error.
        if (source.empty()) {
            return std::string{};
        }
        sb << source;
    }

    return sb.str();
}

auto make_portable_program_source(const Shader_stages_create_info& create_info) -> Portable_program_source
{
    ERHE_VERIFY(create_info.pragmas.empty() && create_info.defines.empty() && create_info.extensions.empty());
    ERHE_VERIFY((create_info.vertex_format == nullptr) && (create_info.view_count <= 1));
    Portable_program_source program{.name = create_info.name, .stages = {}};
    for (const Shader_stage& shader : create_info.shaders) {
        ERHE_VERIFY(shader.paths.empty());
        std::stringstream sb;
        sb << "#version 460 core\n";
        // As final_source() for Vulkan and Metal.
        sb << "#define gl_VertexID gl_VertexIndex\n";
        sb << "#define gl_InstanceID gl_InstanceIndex\n";
        if (shader.type == Shader_type::fragment_shader) {
            sb << create_info.fragment_outputs_source();
        }
        sb << create_info.struct_and_block_source(get_interface_block_selection(shader.type, create_info.interface_blocks));
        if (create_info.bind_group_layout != nullptr) {
            const Shader_resource& default_uniform_block = create_info.bind_group_layout->get_default_uniform_block();
            if (!default_uniform_block.get_members().empty()) {
                const uint32_t sampler_offset = create_info.bind_group_layout->get_sampler_binding_offset();
                sb << "#define ERHE_SAMPLER_BINDING_OFFSET " << sampler_offset << "\n";
                sb << default_uniform_block.get_source(0, sampler_offset) << "\n";
            }
        }
        sb << shader.source << "\n";
        program.stages.push_back(Portable_program_source::Stage{.type = shader.type, .source = sb.str()});
    }
    return program;
}

void Shader_stages_create_info::add_interface_block(const Shader_resource* interface_block)
{
    ERHE_VERIFY(interface_block != nullptr);
    interface_blocks.push_back(interface_block);
}

auto Shader_stages_create_info::get_description() const -> std::string
{
    std::stringstream ss;
    ss << name;
    for (const Shader_stage& shader_stage : shaders) {
        ss << " stage: " << shader_stage.get_description();
    }
    return ss.str();
}

auto get_define_value_expression(const Shader_define_constants& constants, const std::string_view value) -> std::string
{
    uint32_t number = 0;
    const std::from_chars_result result = std::from_chars(value.data(), value.data() + value.size(), number);
    if (value.empty() || (result.ec != std::errc{}) || (result.ptr != value.data() + value.size())) {
        return {};
    }
    if (constants.kind == Define_constants_kind::value) {
        for (const auto& [constant_name, constant_value] : constants.constants) {
            if (constant_value == number) {
                return constant_name;
            }
        }
        return {};
    }
    if (number == 0) {
        return "0";
    }
    std::string expression;
    uint32_t covered = 0;
    for (const auto& [constant_name, constant_value] : constants.constants) {
        if ((constant_value != 0) && ((number & constant_value) == constant_value)) {
            expression += expression.empty() ? "(" : " | ";
            expression += constant_name;
            covered |= constant_value;
        }
    }
    return (covered == number) ? (expression + ")") : std::string{};
}

auto Shader_stages_create_info::find_define_constants(const std::string_view define) const -> const Shader_define_constants*
{
    for (const Shader_define_constants& entry : define_constants) {
        if (entry.define == define) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace erhe::graphics
