// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_window/clipboard.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/clip_scissor.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_imgui/imgui_host.hpp"

// For user clip enable/disable
#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_gl/wrapper_enums.hpp"
# include "erhe_gl/wrapper_functions.hpp"
#endif

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <span>

#include <string>

namespace erhe::imgui {

using erhe::graphics::Texture;
using std::shared_ptr;
using std::unique_ptr;
using std::make_shared;
using std::make_unique;

namespace {

#define ERHE_IMGUI_VERTEX_ATTRIBUTE_POSITION 0
#define ERHE_IMGUI_VERTEX_ATTRIBUTE_TEXCOORD 1
#define ERHE_IMGUI_VERTEX_ATTRIBUTE_COLOR    2

constexpr std::string_view c_vertex_shader_source = R"NUL(
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_texcoord;

#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
layout(location = 2) flat out uvec2 v_texture;
#else
layout(location = 2) flat out uint v_texture_id;
layout(location = 3) flat out uint v_array_layer;
#endif
layout(location = 4) flat out uint v_texel_decode;

out gl_PerVertex {
    vec4  gl_Position;
#if defined(ERHE_HAS_CLIP_DISTANCE)
    float gl_ClipDistance[4];
#endif
};

float srgb_to_linear(float x)
{
    if (x <= 0.04045) {
        return x / 12.92;
    } else {
        return pow((x + 0.055) / 1.055, 2.4);
    }
}

vec3 srgb_to_linear(vec3 v)
{
    return vec3(
        srgb_to_linear(v.r),
        srgb_to_linear(v.g),
        srgb_to_linear(v.b)
    );
}

void main()
{
    vec2 scale         = draw.scale.xy;
    vec2 translate     = draw.translate.xy;
    // Presentation pre-rotation (Android). Column-major mat2 packed in a vec4;
    // identity for every non-rotated host. Applied to the NDC position only --
    // the clip distances below stay in unrotated layout space and so still clip
    // correctly regardless of the final rotation.
    mat2 clip_rotation = mat2(draw.clip_rotation.x, draw.clip_rotation.y, draw.clip_rotation.z, draw.clip_rotation.w);
    vec4 clip_rect     = draw.draw_parameters[ERHE_PRIMITIVE_INDEX].clip_rect;
    gl_Position        = vec4(clip_rotation * (a_position * scale + translate), 0, 1);
#if defined(ERHE_HAS_CLIP_DISTANCE)
    gl_ClipDistance[0] = a_position.x - clip_rect[0];
    gl_ClipDistance[1] = a_position.y - clip_rect[1];
    gl_ClipDistance[2] = clip_rect[2] - a_position.x;
    gl_ClipDistance[3] = clip_rect[3] - a_position.y;
#endif
    v_texcoord         = a_texcoord_0;
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    v_texture          = draw.draw_parameters[ERHE_PRIMITIVE_INDEX].texture;
#else
    v_texture_id       = draw.draw_parameters[ERHE_PRIMITIVE_INDEX].texture.x;
    v_array_layer      = draw.draw_parameters[ERHE_PRIMITIVE_INDEX].array_layer;
#endif
    v_texel_decode     = draw.draw_parameters[ERHE_PRIMITIVE_INDEX].texel_decode;
    v_color            = vec4(srgb_to_linear(a_color_0.rgb), a_color_0.a);
}
)NUL";

const std::string_view c_fragment_shader_source = R"NUL(
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_texcoord;

#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
layout(location = 2) flat in uvec2 v_texture;
#else
layout(location = 2) flat in uint v_texture_id;
layout(location = 3) flat in uint v_array_layer;
#endif
layout(location = 4) flat in uint v_texel_decode;

vec3 srgb_to_linear(vec3 c)
{
    return mix(
        c / 12.92,
        pow((c + 0.055) / 1.055, vec3(2.4)),
        greaterThan(c, vec3(0.04045))
    );
}

vec3 linear_to_srgb(vec3 c)
{
    return mix(
        c * 12.92,
        (1.055 * pow(c, vec3(1.0 / 2.4))) - 0.055,
        greaterThan(c, vec3(0.0031308))
    );
}

// Linear Rec.709 in units of 10000 nits to PQ (SMPTE ST 2084) Rec.2020.
vec3 linear_rec709_to_pq_rec2020(vec3 c)
{
    const mat3 rec709_to_rec2020 = mat3(
        vec3(0.6274, 0.0691, 0.0164),
        vec3(0.3293, 0.9195, 0.0880),
        vec3(0.0433, 0.0114, 0.8956)
    );
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 y  = clamp(rec709_to_rec2020 * c, vec3(0.0), vec3(1.0));
    vec3 ym = pow(y, vec3(m1));
    return pow((c1 + (c2 * ym)) / (1.0 + (c3 * ym)), vec3(m2));
}

void main()
{
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(v_texture);
    vec4 texture_sample = texture(s_texture, v_texcoord.st);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN)
    vec4 texture_sample = texture(erhe_texture_heap[v_texture_id], v_texcoord.st);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 texture_sample;
    if (v_array_layer != 0xFFFFFFFFu) {
        texture_sample = texture(s_texture_array, vec3(v_texcoord.st, float(v_array_layer)));
    } else {
        texture_sample = texture(s_texture[v_texture_id], v_texcoord.st);
    }
#else
    vec4 texture_sample;
    if (v_array_layer != 0xFFFFFFFFu) {
        texture_sample = texture(s_texture_array, vec3(v_texcoord.st, float(v_array_layer)));
    } else {
        texture_sample = texture(s_textures[v_texture_id], v_texcoord.st);
    }
#endif
    if ((v_texel_decode & 2u) != 0u) {
        texture_sample = vec4(texture_sample.rrr, 1.0);
    }
    if ((v_texel_decode & 1u) != 0u) {
        texture_sample.rgb = srgb_to_linear(max(texture_sample.rgb, vec3(0.0)));
    }
    out_color = v_color * texture_sample;
    out_color.rgb *= draw.output_transfer.x;
    if (draw.output_transfer.y == 1.0) {
        out_color.rgb = linear_to_srgb(max(out_color.rgb, vec3(0.0)));
    } else if (draw.output_transfer.y == 2.0) {
        out_color.rgb = linear_rec709_to_pq_rec2020(out_color.rgb);
    }
}
)NUL";

} // anonymous namespace

auto make_imgui_output_transfer(const erhe::graphics::Output_transfer transfer, const float sdr_white_level) -> Imgui_output_transfer
{
    switch (transfer) {
        case erhe::graphics::Output_transfer::extended_linear: return Imgui_output_transfer{.scale = sdr_white_level, .transfer = transfer};
        case erhe::graphics::Output_transfer::pq:              return Imgui_output_transfer{.scale = sdr_white_level * (80.0f / 10000.0f), .transfer = transfer};
        default:                                               return Imgui_output_transfer{.scale = 1.0f, .transfer = transfer};
    }
}

#pragma region Imgui_program_interface
Imgui_program_interface::Imgui_program_interface(erhe::graphics::Device& graphics_device)
    : draw_parameter_block{
        graphics_device,
        {
            .name          = "draw",
            .binding_point = 0,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , draw_parameter_struct{graphics_device, "Draw_parameters"}
    , draw_parameter_struct_offsets{
        .clip_rect   = draw_parameter_struct.add_vec4 ("clip_rect")   ->get_offset_in_parent(),
        .texture     = draw_parameter_struct.add_uvec2("texture")     ->get_offset_in_parent(),
        .array_layer = draw_parameter_struct.add_uint  ("array_layer")->get_offset_in_parent(),
        .texel_decode = draw_parameter_struct.add_uint ("texel_decode")->get_offset_in_parent()
    }
    , block_offsets{
        .scale                       = draw_parameter_block.add_vec4  ("scale"        )->get_offset_in_parent(),
        .translate                   = draw_parameter_block.add_vec4  ("translate"    )->get_offset_in_parent(),
        .clip_rotation               = draw_parameter_block.add_vec4  ("clip_rotation")->get_offset_in_parent(),
        .output_transfer             = draw_parameter_block.add_vec4  ("output_transfer")->get_offset_in_parent(),
        .draw_parameter_struct_array = draw_parameter_block.add_struct(
            "draw_parameters",
            &draw_parameter_struct,
            erhe::graphics::Shader_resource::unsized_array
        )->get_offset_in_parent()
    }
    , fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , vertex_format{
        {
            0,
            {
                { erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::position },
                { erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::tex_coord },
                { erhe::dataformat::Format::format_8_vec4_unorm,  erhe::dataformat::Vertex_attribute_usage::color }
            }
        }
    }
{
    static_cast<void>(graphics_device);
}

#pragma endregion Imgui_program_interface

namespace {

[[nodiscard]] auto make_imgui_bind_group_layout_create_info(
    const erhe::graphics::Device&          graphics_device,
    const erhe::graphics::Shader_resource& draw_parameter_block
) -> erhe::graphics::Bind_group_layout_create_info
{
    erhe::graphics::Bind_group_layout_create_info create_info{
        .bindings = {
            {
                .binding_point = draw_parameter_block.get_binding_point(),
                .type = erhe::graphics::Binding_type::storage_buffer,
                // draw.scale/translate in the vertex stage; draw_parameters[].texture in fragment.
                .stage_flags = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment
            },
            // Slot 0: array texture (sampler2DArray) for glyph-atlas style
            // draws. Dedicated: bound via set_sampled_image(), not in the
            // texture heap.
            {
                .binding_point   = 0,
                .type            = erhe::graphics::Binding_type::combined_image_sampler,
                .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                .name            = "s_texture_array",
                .glsl_type       = erhe::graphics::Glsl_type::sampler_2d_array,
                .is_texture_heap = false,
                .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
            }
        },
        .debug_label = "ImGui"
    };
    // Slot 1+: the texture-heap sampler2D array ("s_textures"). Only
    // materialized on the GL sampler-array path where the imgui shader
    // accesses it by name; on GL bindless, Vulkan, and Metal the shader
    // uses sampler2D(v_texture) with a bindless/argument-buffer handle
    // and doesn't reference s_textures.
    if (graphics_device.get_info().texture_heap_path == erhe::graphics::Texture_heap_path::opengl_sampler_array) {
        const uint32_t max_units = graphics_device.get_info().max_per_stage_descriptor_samplers;
        const uint32_t array_size = (max_units > 1u) ? (max_units - 1u) : 0u;
        create_info.bindings.push_back({
            .binding_point   = 1,
            .type            = erhe::graphics::Binding_type::combined_image_sampler,
            .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
            .name            = "s_textures",
            .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
            .is_texture_heap = true,
            .array_size      = array_size,
            .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
        });
    }
    return create_info;
}

} // anonymous namespace

Imgui_renderer::Imgui_renderer(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    Imgui_settings&                 settings
)
    : m_graphics_device{graphics_device}
    , m_imgui_program_interface{graphics_device}
    , m_bind_group_layout{
        graphics_device,
        make_imgui_bind_group_layout_create_info(graphics_device, m_imgui_program_interface.draw_parameter_block)
    }
    , m_shader_stages{
        graphics_device,
        erhe::graphics::build_shader_stages(
            graphics_device,
            erhe::graphics::Shader_stages_create_info{
                .name                  = "ImGui Renderer",
                .defines               = {},
                .struct_types          = { &m_imgui_program_interface.draw_parameter_struct },
                .interface_blocks      = { &m_imgui_program_interface.draw_parameter_block },
                .fragment_outputs      = &m_imgui_program_interface.fragment_outputs,
                .vertex_format         = &m_imgui_program_interface.vertex_format,
                .shaders = {
                    { erhe::graphics::Shader_type::vertex_shader,   c_vertex_shader_source   },
                    { erhe::graphics::Shader_type::fragment_shader, c_fragment_shader_source }
                },
                .bind_group_layout     = &m_bind_group_layout
            }
        )
    }
    , m_vertex_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::vertex,
        "ImGui Vertex Buffer"
    }
    , m_index_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::index,
        "ImGui Index Buffer"
    }
    , m_draw_parameter_buffer{
        graphics_device,
        m_imgui_program_interface.draw_parameter_block.get_binding_target(),
        "ImGui Draw Parameter Buffer",
        m_imgui_program_interface.draw_parameter_block.get_binding_point(),
    }
    , m_draw_indirect_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::draw_indirect,
        "ImGui Draw Indirect Buffer"
    }
    , m_vertex_input{graphics_device, erhe::graphics::Vertex_input_state_data::make(m_imgui_program_interface.vertex_format)}
    , m_pipeline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"ImGui Renderer"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
            .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled,
        }
    }
    , m_dummy_texture{graphics_device.create_dummy_texture(init_command_buffer, erhe::dataformat::Format::format_8_vec4_srgb)}
    , m_dummy_array_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d_array,
                .pixelformat       = erhe::dataformat::Format::format_8_vec4_srgb,
                .use_mipmaps       = false,
                .sample_count      = 0,
                .width             = 2,
                .height            = 2,
                .depth             = 1,
                .array_layer_count = 1,
                .debug_label       = erhe::utility::Debug_label{"imgui dummy array texture"}
            }
        )
    }
    , m_nearest_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::nearest, // nearest_mipmap_nearest,
            .mag_filter  = erhe::graphics::Filter::nearest,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .debug_label = "Imgui_renderer nearest"
        }
    }
    , m_linear_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::linear,
            .mag_filter  = erhe::graphics::Filter::linear,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .debug_label = "Imgui_renderer linear"
        }
    }

    , m_nearest_mipmap_nearest_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::nearest,
            .mag_filter  = erhe::graphics::Filter::nearest,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::nearest,
            .debug_label = "Imgui_renderer nearest mipmap nearest"
        }
    }
    , m_linear_mipmap_nearest_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::linear,
            .mag_filter  = erhe::graphics::Filter::linear,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear,
            .debug_label = "Imgui_renderer linear mipmap nearest"
        }
    }

    , m_nearest_mipmap_linear_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::nearest,
            .mag_filter  = erhe::graphics::Filter::nearest,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear,
            .debug_label = "Imgui_renderer nearest mipmap linear"
        }
    }
    , m_linear_mipmap_linear_sampler{
        graphics_device,
        {
            .min_filter  = erhe::graphics::Filter::linear,
            .mag_filter  = erhe::graphics::Filter::linear,
            .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear,
            .debug_label = "Imgui_renderer linear mipmap linear"
        }
    }
{
    ERHE_PROFILE_FUNCTION();

    m_font_atlas.RefCount = 1; // This should never be deleted due to refcount going to zero

    // Read fonts via erhe::file so APK assets work on Android (where
    // ImGui's AddFontFromFileTTF would call fopen and miss AAssetManager).
    // The atlas takes ownership of an IM_ALLOCed buffer.
    auto add_font = [this](const std::string& path, float size_pixels,
                           const ImFontConfig* font_cfg = nullptr,
                           const ImWchar* glyph_ranges = nullptr) -> ImFont*
    {
        if (path.empty() || size_pixels <= 0.0f) {
            return nullptr;
        }
        std::optional<std::string> data = erhe::file::read("Imgui_renderer font", erhe::file::get_resource_path(path));
        if (!data.has_value()) {
            return nullptr;
        }
        const size_t size = data->size();
        void* buf = IM_ALLOC(size);
        std::memcpy(buf, data->data(), size);
        return m_font_atlas.AddFontFromMemoryTTF(
            buf, static_cast<int>(size), size_pixels, font_cfg, glyph_ranges
        );
    };

    m_primary_font    = add_font(settings.primary_font, settings.scale_factor * settings.font_size);
    m_mono_font       = add_font(settings.mono_font,    settings.scale_factor * settings.font_size);
    m_strong_font     = add_font(settings.strong_font,  settings.scale_factor * settings.font_size);
    m_vr_primary_font = add_font(settings.primary_font, settings.scale_factor * settings.vr_font_size);
    m_vr_mono_font    = add_font(settings.mono_font,    settings.scale_factor * settings.vr_font_size);

    if (settings.material_design_font_size > 0.0f) {
    // TODO Something nicer
#define ICON_MIN_MDI 0xF68C
#define ICON_MAX_16_MDI 0xF68C
#define ICON_MAX_MDI 0xF1D17
        ImFontGlyphRangesBuilder builder;
        static const ImWchar ranges[] = { ICON_MIN_MDI, ICON_MAX_MDI, 0 };
        builder.AddRanges(ranges);
        ImVector<ImWchar> range;
        builder.BuildRanges(&range);
        m_material_design_font = add_font(
            settings.material_design_font,
            settings.scale_factor * settings.material_design_font_size,
            nullptr, range.Data
        );
    }
    if (settings.icon_font_size > 0.0f) {
        m_icon_font = add_font(
            settings.icon_font,
            settings.scale_factor * settings.icon_font_size
        );
    }

    // (1) If you manage font atlases yourself, e.g. create a ImFontAtlas yourself you need to call ImFontAtlasUpdateNewFrame() on it.
    // Otherwise, calling ImGui::CreateContext() without parameter will create an atlas owned by the context.
    // (2) If you have multiple font atlases, make sure the 'atlas->RendererHasTextures' as specified in the ImFontAtlasUpdateNewFrame() call matches for that.
    // (3) If you have multiple imgui contexts, they also need to have a matching value for ImGuiBackendFlags_RendererHasTextures.
    m_font_atlas.RendererHasTextures = true;

    m_texture_heap = std::make_unique<erhe::graphics::Texture_heap>(
        m_graphics_device,
        *m_dummy_texture.get(),
        m_nearest_sampler,
        &m_bind_group_layout
    );

    m_frame_slots.resize(m_graphics_device.get_number_of_frames_in_flight());
}

Imgui_renderer::~Imgui_renderer() noexcept = default;

Imgui_texture::~Imgui_texture() noexcept = default;

auto Imgui_texture::get_referenced_texture() const -> const erhe::graphics::Texture*
{
    return texture.get();
}

void Imgui_renderer::lock_mutex()
{
    m_mutex.lock();
}

void Imgui_renderer::unlock_mutex()
{
    m_mutex.unlock();
}

void Imgui_renderer::make_current(const Imgui_host* imgui_host)
{
    m_current_host = imgui_host;
    if (imgui_host != nullptr) {
        ImGui::SetCurrentContext(imgui_host->imgui_context());
    } else {
        ImGui::SetCurrentContext(nullptr);
    }
}

auto Imgui_renderer::get_current_host() const -> const Imgui_host*
{
    return m_current_host;
}

void Imgui_renderer::register_imgui_host(Imgui_host* imgui_host)
{
    const std::lock_guard<std::recursive_mutex> lock{m_mutex};
#if !defined(NDEBUG)
    const auto i = std::find_if(
        m_imgui_hosts.begin(),
        m_imgui_hosts.end(),
        [imgui_host](Imgui_host* entry) {
            return entry == imgui_host;
        }
    );
    if (i != m_imgui_hosts.end()) {
        log_imgui->error("Imgui_host '{}' is already registered to Imgui_windows", imgui_host->get_name());
        return;
    }
#endif

    m_imgui_hosts.push_back(imgui_host);
}

void Imgui_renderer::unregister_imgui_host(Imgui_host* imgui_host)
{
    const std::lock_guard<std::recursive_mutex> lock{m_mutex};
    const auto i = std::find_if(
        m_imgui_hosts.begin(),
        m_imgui_hosts.end(),
        [imgui_host](Imgui_host* entry) {
            return entry == imgui_host;
        }
    );
    if (i == m_imgui_hosts.end()) {
        log_imgui->error("Imgui_windows::unregister_imgui_host(): imgui_host '{}' is not registered", imgui_host->get_name());
        return;
    }
    m_imgui_hosts.erase(i);
}

auto Imgui_renderer::get_imgui_hosts() const -> const std::vector<Imgui_host*>&
{
    return m_imgui_hosts;
}

auto Imgui_renderer::is_value_edit_open() const -> bool
{
    for (const Imgui_host* const imgui_host : m_imgui_hosts) {
        const ImGuiContext* const context = imgui_host->imgui_context();
        if ((context != nullptr) && (context->ActiveId != 0) && context->ActiveIdHasBeenEditedBefore) {
            return true;
        }
    }
    return false;
}

auto Imgui_renderer::get_imgui_settings() const -> const Imgui_settings&
{
    return m_imgui_settings;
}

void Imgui_renderer::on_font_config_changed(const Imgui_settings& settings, const Layout_scaling layout_scaling)
{
    const float old_font_size = get_ui_font_size();
    m_imgui_settings = settings;
    const float new_font_size = get_ui_font_size();
    if (new_font_size == old_font_size) {
        return;
    }
    for (Imgui_host* const imgui_host : m_imgui_hosts) {
        imgui_host->on_ui_font_size_changed(old_font_size, new_font_size, layout_scaling);
    }
}

void Imgui_renderer::begin_layout_scaling()
{
    for (Imgui_host* const imgui_host : m_imgui_hosts) {
        imgui_host->begin_layout_scaling();
    }
}

void Imgui_renderer::end_layout_scaling()
{
    for (Imgui_host* const imgui_host : m_imgui_hosts) {
        imgui_host->end_layout_scaling();
    }
}

auto Imgui_renderer::get_ui_font_size() const -> float
{
    return m_imgui_settings.scale_factor * m_imgui_settings.font_size;
}

auto Imgui_renderer::primary_font() const -> ImFont*
{
    return m_primary_font;
}

auto Imgui_renderer::mono_font() const -> ImFont*
{
    return m_mono_font;
}

auto Imgui_renderer::strong_font() const -> ImFont*
{
    return m_strong_font;
}

auto Imgui_renderer::vr_primary_font() const -> ImFont*
{
    return m_vr_primary_font;
}

auto Imgui_renderer::material_design_font() const -> ImFont*
{
    return m_material_design_font;
}

auto Imgui_renderer::icon_font() const -> ImFont*
{
    return m_icon_font;
}

void Imgui_renderer::begin_frame(const uint64_t frame_index)
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m3_imgui);
    m_imgui_frame_index = frame_index;
    ImFontAtlasUpdateNewFrame(&m_font_atlas, static_cast<int>(frame_index), true);
}

auto Imgui_renderer::get_imgui_frame_index() const -> uint64_t
{
    return m_imgui_frame_index;
}

auto Imgui_renderer::get_render_frame_index() const -> uint64_t
{
    return m_graphics_device.get_frame_index();
}

auto Imgui_renderer::get_number_of_frames_in_flight() const -> std::size_t
{
    return m_frame_slots.size();
}

void Imgui_renderer::push_draw_texture_reference(const std::shared_ptr<erhe::graphics::Texture_reference>& texture_reference)
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m3_imgui);
    Frame_slot& slot = m_frame_slots[m_imgui_frame_index % m_frame_slots.size()];
    slot.draw_texture_references.push_back(texture_reference);
}

void Imgui_renderer::set_draw_data_wait(std::function<void()> wait)
{
    m_draw_data_wait = std::move(wait);
}

void Imgui_renderer::wait_for_draw_data()
{
    if (m_draw_data_wait) {
        m_draw_data_wait();
    }
}

void Imgui_renderer::next_frame()
{
    ERHE_PROFILE_FUNCTION();

    // Release texture references displaced during render_draw_data(). Done
    // here, outside Rendergraph::execute(), because the last reference can
    // destroy a Rendergraph_node whose destructor unregisters itself from the
    // rendergraph (locking the rendergraph mutex).
    m_expired_texture_references.clear();
}

void Imgui_renderer::release_texture_references()
{
    std::lock_guard<std::recursive_mutex> lock{m_mutex};
    for (Frame_slot& slot : m_frame_slots) {
        slot.draw_texture_references.clear();
    }
    m_retained_texture_references.clear();
    m_expired_texture_references.clear();
}

static constexpr std::string_view c_imgui_render{"ImGui_ImplErhe_RenderDrawData()"};


static void ImGui_Impl_erhe_PlatformSetImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data)
{
    static_cast<void>(context);
    void* backend_user_data = ImGui::GetCurrentContext() ? ImGui::GetIO().BackendPlatformUserData : nullptr;
    auto* imgui_host = static_cast<Imgui_host*>(backend_user_data);
    if (imgui_host == nullptr) {
        return;
    }
    Imgui_renderer& imgui_renderer = imgui_host->get_imgui_renderer();
    imgui_renderer.set_ime_data(viewport, data);
}

void Imgui_renderer::set_ime_data(ImGuiViewport* viewport, ImGuiPlatformImeData* data)
{
    auto* imgui_host = static_cast<Imgui_host*>(viewport->PlatformHandle);
    if ((!data->WantVisible || (m_ime_host != imgui_host)) && (m_ime_host != nullptr)) {
        imgui_host->stop_text_input();
        m_ime_host = nullptr;
    }
    if (imgui_host == nullptr) {
        return;
    }
    if (data->WantVisible) {
        int x = (int)(data->InputPos.x - viewport->Pos.x);
        int y = (int)(data->InputPos.y - viewport->Pos.y + data->InputLineHeight);
        int w = 1;
        int h = (int)data->InputLineHeight;
        imgui_host->set_text_input_area(x, y, w, h);
        imgui_host->start_text_input();
        m_ime_host = imgui_host;
    }
}

void Imgui_renderer::use_as_backend_renderer_on_context(ImGuiContext* imgui_context)
{
    ImGuiIO& io = imgui_context->IO;

    IM_ASSERT((io.BackendRendererUserData == nullptr) && "Already initialized a platform backend renderer");

    io.BackendRendererUserData = this;
    io.BackendRendererName     = "erhe";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    platform_io.Renderer_TextureMaxWidth = platform_io.Renderer_TextureMaxHeight = m_graphics_device.get_info().max_texture_size;

    // Without these ImGui keeps copied text in an internal buffer only.
    if (erhe::window::has_system_clipboard()) {
        platform_io.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
            erhe::window::set_clipboard_text((text != nullptr) ? std::string_view{text} : std::string_view{});
        };
        platform_io.Platform_GetClipboardTextFn = [](ImGuiContext*) -> const char* {
            // ImGui reads the pointer before its next clipboard call.
            static thread_local std::string clipboard_text;
            clipboard_text = erhe::window::get_clipboard_text();
            return clipboard_text.c_str();
        };
    }
    platform_io.Platform_SetImeDataFn = ImGui_Impl_erhe_PlatformSetImeData;
    // TODO platform_io.Platform_OpenInShellFn = [](ImGuiContext*, const char* url) { return SDL_OpenURL(url) == 0; };

    io.ConfigNavCaptureKeyboard = false;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    // ConfigErrorRecovery appears to be expensive, so it is disabled for now.
    // TODO Re-enable if this ever turns out to be less expensive.
    io.ConfigErrorRecovery = false;

    io.ConfigDragValueLadder = true;

    auto& style = imgui_context->Style;
    style.WindowMenuButtonPosition = ImGuiDir_None;

    style.WindowPadding    = ImVec2{2.0f, 2.0f};
    style.FramePadding     = ImVec2{2.0f, 2.0f};
    style.CellPadding      = ImVec2{2.0f, 2.0f};
    style.ItemSpacing      = ImVec2{2.0f, 2.0f};
    style.ItemInnerSpacing = ImVec2{2.0f, 2.0f};

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize  = 0.0f;
    style.PopupBorderSize  = 1.0f; // sets a popup off from the window below, which has its color
    style.FrameBorderSize  = 0.0f;
    style.TabBorderSize    = 0.0f;

    style.WindowRounding    = 3.0f;
    style.ChildRounding     = 3.0f;
    style.FrameRounding     = 3.0f;
    style.PopupRounding     = 3.0f;
    style.ScrollbarRounding = 3.0f;
    style.GrabRounding      = 3.0f;
    style.TabRounding       = 3.0f;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_InputTextCursor]        = ImVec4(1.00f, 0.55f, 0.00f, 1.00f);
    colors[ImGuiCol_Text]                   = ImVec4(1.00f, 1.00f, 1.00f, 0.61f);
    colors[ImGuiCol_TextDisabled]           = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
    colors[ImGuiCol_WindowBg]               = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_ChildBg]                = ImVec4(0.14f, 0.14f, 0.14f, 1.00f);
    colors[ImGuiCol_PopupBg]                = ImVec4(0.12f, 0.12f, 0.12f, 1.00f); // of WindowBg: with that of FrameBg no check box or field shows
    colors[ImGuiCol_Border]                 = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
    colors[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg]                = ImVec4(0.07f, 0.07f, 0.07f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]         = ImVec4(0.19f, 0.21f, 0.25f, 1.00f);
    colors[ImGuiCol_FrameBgActive]          = ImVec4(0.25f, 0.28f, 0.34f, 1.00f);
    colors[ImGuiCol_TitleBg]                = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_TitleBgActive]          = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed]       = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_MenuBarBg]              = ImVec4(0.07f, 0.07f, 0.07f, 1.00f);
    colors[ImGuiCol_ScrollbarBg]            = ImVec4(0.21f, 0.21f, 0.21f, 0.62f);
    colors[ImGuiCol_ScrollbarGrab]          = ImVec4(0.83f, 0.83f, 0.83f, 0.10f);
    colors[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.83f, 0.83f, 0.83f, 0.31f);
    colors[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.64f, 0.83f, 0.31f, 1.00f);
    colors[ImGuiCol_CheckMark]              = ImVec4(0.64f, 0.83f, 0.31f, 1.00f);
    colors[ImGuiCol_SliderGrab]             = ImVec4(0.31f, 0.34f, 0.76f, 1.00f);
    colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.41f, 0.45f, 1.00f, 1.00f);
    colors[ImGuiCol_Button]                 = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
    colors[ImGuiCol_ButtonHovered]          = ImVec4(0.45f, 0.50f, 0.59f, 0.18f);
    colors[ImGuiCol_ButtonActive]           = ImVec4(0.29f, 0.34f, 0.45f, 0.64f);
    colors[ImGuiCol_Header]                 = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
    colors[ImGuiCol_HeaderHovered]          = ImVec4(0.37f, 0.37f, 0.37f, 0.17f);
    colors[ImGuiCol_HeaderActive]           = ImVec4(0.45f, 0.45f, 0.45f, 0.25f);
    colors[ImGuiCol_HeaderSelected]         = ImVec4(0.15f, 0.15f, 0.44f, 0.68f);
    colors[ImGuiCol_Separator]              = ImVec4(0.26f, 0.26f, 0.26f, 0.21f);
    colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.20f, 0.59f, 0.97f, 0.39f);
    colors[ImGuiCol_SeparatorActive]        = ImVec4(0.20f, 0.59f, 0.97f, 0.70f);
    colors[ImGuiCol_ResizeGrip]             = ImVec4(0.20f, 0.59f, 0.97f, 0.70f);
    colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.20f, 0.59f, 0.97f, 0.39f);
    colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.20f, 0.59f, 0.97f, 0.70f);
    colors[ImGuiCol_TabHovered]             = ImVec4(0.19f, 0.19f, 0.19f, 1.00f);
    colors[ImGuiCol_Tab]                    = ImVec4(0.14f, 0.14f, 0.14f, 1.00f);
    colors[ImGuiCol_TabSelected]            = ImVec4(0.19f, 0.19f, 0.19f, 1.00f);
    colors[ImGuiCol_TabSelectedOverline]    = ImVec4(0.31f, 0.34f, 0.76f, 1.00f);
    colors[ImGuiCol_TabDimmed]              = ImVec4(0.14f, 0.14f, 0.14f, 1.00f);
    colors[ImGuiCol_TabDimmedSelected]      = ImVec4(0.14f, 0.14f, 0.14f, 1.00f);
    colors[ImGuiCol_TabDimmedSelectedOverline]  = ImVec4(0.31f, 0.34f, 0.76f, 1.00f);
    colors[ImGuiCol_DockingPreview]         = ImVec4(0.20f, 0.59f, 0.97f, 0.70f);
    colors[ImGuiCol_DockingEmptyBg]         = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_PlotLines]              = ImVec4(0.86f, 1.00f, 0.06f, 0.62f);
    colors[ImGuiCol_PlotLinesHovered]       = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
    colors[ImGuiCol_PlotHistogram]          = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
    colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
    colors[ImGuiCol_TableHeaderBg]          = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);
    colors[ImGuiCol_TableBorderStrong]      = ImVec4(0.39f, 0.39f, 0.39f, 0.21f);
    colors[ImGuiCol_TableBorderLight]       = ImVec4(0.34f, 0.34f, 0.34f, 0.02f);
    colors[ImGuiCol_TableRowBg]             = ImVec4(0.04f, 0.04f, 0.04f, 0.40f);
    colors[ImGuiCol_TableRowBgAlt]          = ImVec4(0.04f, 0.04f, 0.04f, 0.17f);
    colors[ImGuiCol_TextLink]               = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
    colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.26f, 0.59f, 0.98f, 0.35f);
    colors[ImGuiCol_DragDropTarget]         = ImVec4(1.00f, 1.00f, 0.00f, 0.90f);
    colors[ImGuiCol_NavCursor]              = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
    colors[ImGuiCol_NavWindowingHighlight]  = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg]      = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);
    colors[ImGuiCol_ModalWindowDimBg]       = ImVec4(0.80f, 0.80f, 0.80f, 0.35f);
    colors[ImGuiCol_ColorMarker0]           = ImVec4(1.00f, 0.08f, 0.08f, 1.00f);
    colors[ImGuiCol_ColorMarker1]           = ImVec4(0.08f, 1.00f, 0.08f, 1.00f);
    colors[ImGuiCol_ColorMarker2]           = ImVec4(0.08f, 0.08f, 1.00f, 1.00f);
    colors[ImGuiCol_ColorMarker3]           = ImVec4(0.55f, 0.55f, 0.55f, 1.00f);
}

auto Imgui_renderer::get_rtt_uv0() const -> glm::vec2
{
    // On OpenGL (bottom-left texture origin): V-flip needed because NDC Y-up
    //   stores content bottom-up in texture, but ImGui widget top should show content top.
    // On Metal (top-left texture origin): standard UVs because the Metal viewport
    //   transform (1-y_ndc) places NDC Y=+1 at texture row 0, so content is stored top-down.
    const bool bottom_left = (m_graphics_device.get_info().coordinate_conventions.texture_origin == erhe::math::Texture_origin::bottom_left);
    return bottom_left ? glm::vec2{0.0f, 1.0f} : glm::vec2{0.0f, 0.0f};
}

auto Imgui_renderer::get_rtt_uv1() const -> glm::vec2
{
    const bool bottom_left = (m_graphics_device.get_info().coordinate_conventions.texture_origin == erhe::math::Texture_origin::bottom_left);
    return bottom_left ? glm::vec2{1.0f, 0.0f} : glm::vec2{1.0f, 1.0f};
}

auto Imgui_renderer::get_font_atlas() -> ImFontAtlas*
{
    return &m_font_atlas;
}

auto Imgui_renderer::get_sampler(const Erhe_ImTextureID& texture_id) const -> const erhe::graphics::Sampler&
{
    const erhe::graphics::Filter              filter      = static_cast<erhe::graphics::Filter             >(texture_id.filter);
    const erhe::graphics::Sampler_mipmap_mode mipmap_mode = static_cast<erhe::graphics::Sampler_mipmap_mode>(texture_id.mipmap_mode);
    if (texture_id.lod >= 0) {
        return get_lod_clamped_sampler(filter, mipmap_mode, texture_id.lod);
    }
    return get_sampler(filter, mipmap_mode);
}

auto Imgui_renderer::get_lod_clamped_sampler(
    const erhe::graphics::Filter              filter,
    const erhe::graphics::Sampler_mipmap_mode mipmap_mode,
    const int                                 lod
) const -> const erhe::graphics::Sampler&
{
    // Force mipmap selection even if the caller did not specify one. With
    // mipmap_mode == not_mipmapped the GL min_filter degenerates to GL_LINEAR
    // (not GL_LINEAR_MIPMAP_*) which ignores min_lod/max_lod and always reads
    // mip 0 -- the opposite of what we want here. "nearest" mip selection
    // combined with min_lod == max_lod snaps cleanly to the requested mip.
    const erhe::graphics::Sampler_mipmap_mode effective_mipmap_mode =
        (mipmap_mode == erhe::graphics::Sampler_mipmap_mode::not_mipmapped)
            ? erhe::graphics::Sampler_mipmap_mode::nearest
            : mipmap_mode;

    const uint64_t key =
        (static_cast<uint64_t>(filter)                & 0xffu) |
        ((static_cast<uint64_t>(effective_mipmap_mode) & 0xffu) << 8) |
        (static_cast<uint64_t>(lod)                   << 16);
    auto i = m_lod_clamped_samplers.find(key);
    if (i != m_lod_clamped_samplers.end()) {
        return *i->second;
    }
    const float lod_f = static_cast<float>(lod);
    auto sampler = std::make_unique<erhe::graphics::Sampler>(
        m_graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter   = filter,
            .mag_filter   = filter,
            .mipmap_mode  = effective_mipmap_mode,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .lod_bias     = 0.0f,
            .max_lod      = lod_f,
            .min_lod      = lod_f,
            .debug_label  = erhe::utility::Debug_label{
                std::string{"Imgui_renderer lod-clamped "} + std::to_string(lod)
            }
        }
    );
    const erhe::graphics::Sampler& ref = *sampler;
    m_lod_clamped_samplers.emplace(key, std::move(sampler));
    return ref;
}

auto Imgui_renderer::get_sampler(
    const erhe::graphics::Filter              filter,
    const erhe::graphics::Sampler_mipmap_mode mipmap_mode
) const -> const erhe::graphics::Sampler&
{
    switch (mipmap_mode) {
        case erhe::graphics::Sampler_mipmap_mode::not_mipmapped: {
            switch (filter) {
                case erhe::graphics::Filter::nearest: return m_nearest_sampler;
                case erhe::graphics::Filter::linear:  return m_linear_sampler;
            }
            break;
        }
        case erhe::graphics::Sampler_mipmap_mode::nearest: {
            switch (filter) {
                case erhe::graphics::Filter::nearest: return m_nearest_mipmap_nearest_sampler;
                case erhe::graphics::Filter::linear:  return m_linear_mipmap_nearest_sampler;
            }
            break;
        }
        case erhe::graphics::Sampler_mipmap_mode::linear: {
            switch (filter) {
                case erhe::graphics::Filter::nearest: return m_nearest_mipmap_linear_sampler;
                case erhe::graphics::Filter::linear:  return m_linear_mipmap_linear_sampler;
            }
            break;
        }
        break;
    }
    ERHE_FATAL("get_sampler() bad logic");
    return m_nearest_sampler;
}

namespace {

[[nodiscard]] auto from_glm(const glm::vec4& v) -> ImVec4
{
    return ImVec4{v.x, v.y, v.z, v.w};
}

[[nodiscard]] auto make_texture_id(const Draw_texture_parameters& parameters) -> Erhe_ImTextureID
{
    return Erhe_ImTextureID{
        .texture_reference = parameters.texture_reference.get(),
        .filter            = static_cast<unsigned int>(parameters.filter),
        .mipmap_mode       = static_cast<unsigned int>(parameters.mipmap_mode),
        .array_layer       = parameters.array_layer,
        .lod               = parameters.lod,
        .texel_transfer    = static_cast<unsigned int>(parameters.texel_transfer),
        .texel_channels    = static_cast<unsigned int>(parameters.texel_channels),
        .debug_label       = parameters.debug_label.string_view()
    };
}

}

auto Imgui_renderer::image(Draw_texture_parameters&& parameters) -> bool
{
    SPDLOG_LOGGER_TRACE(
        log_imgui,
        "Imgui_renderer::image(texture {}, width = {}, height = {}, uv0 = {}, uv1 = {}, tint_color = {}, linear = {})",
        (parameters.texture_reference) ? parameters.texture_reference.get_texture().get_impl().gl_name() : 0,
        parameters.width,
        parameters.height,
        parameters.uv0,
        parameters.uv1,
        parameters.tint_color,
        parameters.linear
    );

    if (parameters.texture_reference) {
        ImGui::ImageWithBg(
            make_texture_id(parameters),
            ImVec2{static_cast<float>(parameters.width), static_cast<float>(parameters.height)},
            parameters.uv0, parameters.uv1,
            parameters.background_color, parameters.tint_color
        );
        push_draw_texture_reference(parameters.texture_reference);
    } else {
        ImGui::Dummy(ImVec2{static_cast<float>(parameters.width), static_cast<float>(parameters.height)});
    }

    return ImGui::IsItemClicked();
}

auto Imgui_renderer::image_button(Draw_texture_parameters&& parameters) -> bool
{
    // Without a texture: a plain button of the same size.
    if (!parameters.texture_reference) {
        if ((parameters.width == 0) || (parameters.height == 0)) {
            return false;
        }
        if (parameters.id != 0) {
            ImGui::PushID(parameters.id);
        }
        ImGui::PushStyleColor(ImGuiCol_Button, parameters.background_color);
        ImGui::Button        ("", ImVec2{static_cast<float>(parameters.width), static_cast<float>(parameters.height)});
        ImGui::PopStyleColor ();
        if (parameters.id != 0) {
            ImGui::PopID();
        }
        return ImGui::IsItemClicked();
    }

    //// const uint64_t handle = m_graphics_device.get_handle(*texture.get(), sampler);
    ImGui::ImageButtonEx(
        parameters.id,
        make_texture_id(parameters),
        ImVec2{static_cast<float>(parameters.width), static_cast<float>(parameters.height)},
        parameters.uv0,
        parameters.uv1,
        from_glm(parameters.background_color),
        from_glm(parameters.tint_color)
    );
    push_draw_texture_reference(parameters.texture_reference);
    return ImGui::IsItemClicked();
}

void Imgui_renderer::image_polygon(const std::span<const ImVec2> corners, const ImVec2 image_min, Draw_texture_parameters&& parameters)
{
    if (!parameters.texture_reference) {
        return;
    }
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const ImVec2      image_max{image_min.x + static_cast<float>(parameters.width), image_min.y + static_cast<float>(parameters.height)};
    draw_list->PushTexture(ImTextureRef{make_texture_id(parameters)});
    const int first_vertex = draw_list->VtxBuffer.Size;
    draw_list->AddConvexPolyFilled(corners.data(), static_cast<int>(corners.size()), ImGui::GetColorU32(from_glm(parameters.tint_color)));
    ImGui::ShadeVertsLinearUV(draw_list, first_vertex, draw_list->VtxBuffer.Size, image_min, image_max, parameters.uv0, parameters.uv1, false);
    draw_list->PopTexture();
    push_draw_texture_reference(parameters.texture_reference);
}

void Imgui_renderer::push_texture_rect(
    const Imgui_texture_request_kind      kind,
    const std::shared_ptr<Imgui_texture>& texture,
    ImTextureData*                        tex,
    const ImTextureRect&                  rect
)
{
    const int                 pitch      = tex->GetPitch();
    const std::size_t         row_offset = static_cast<std::size_t>(rect.y) * static_cast<std::size_t>(pitch);
    const std::size_t         byte_count = static_cast<std::size_t>(rect.h) * static_cast<std::size_t>(pitch);
    const std::uint8_t* const src        = static_cast<const std::uint8_t*>(tex->GetPixels()) + row_offset;

    Imgui_texture_request& request = m_texture_requests.emplace_back();
    request.kind            = kind;
    request.frame_index     = m_imgui_frame_index;
    request.texture         = texture;
    request.format          = (tex->Format == ImTextureFormat_RGBA32) ? erhe::dataformat::Format::format_8_vec4_unorm : erhe::dataformat::Format::format_8_scalar_unorm;
    request.texture_width   = tex->Width;
    request.texture_height  = tex->Height;
    request.x               = rect.x;
    request.y               = rect.y;
    request.width           = rect.w;
    request.height          = rect.h;
    request.bytes_per_pixel = tex->BytesPerPixel;
    request.pitch           = pitch;
    request.pixels.assign(src, src + byte_count);
}

void Imgui_renderer::queue_texture_request(ImTextureData* tex)
{
    ERHE_VERIFY(tex != nullptr);

    if (tex->Status == ImTextureStatus_WantCreate) {
        IM_ASSERT(tex->TexID == ImTextureID_Invalid && tex->BackendUserData == nullptr);

        // The texture object exists from here on, so this frame's commands
        // carry its id; the render thread creates and fills the GPU texture.
        std::shared_ptr<Imgui_texture> texture = std::make_shared<Imgui_texture>();
        m_imgui_textures.push_back(texture);
        log_imgui->trace("queued texture create {}", fmt::ptr(texture.get()));
        {
            std::lock_guard<std::mutex> lock{m_texture_request_mutex};
            const ImTextureRect whole{0, 0, static_cast<unsigned short>(tex->Width), static_cast<unsigned short>(tex->Height)};
            push_texture_rect(Imgui_texture_request_kind::create, texture, tex, whole);
        }
        tex->SetTexID(
            Erhe_ImTextureID{
                .texture_reference = texture.get(),
                .filter            = static_cast<unsigned int>(erhe::graphics::Filter::linear),
                .mipmap_mode       = static_cast<unsigned int>(erhe::graphics::Sampler_mipmap_mode::not_mipmapped),
                .array_layer       = -1,
                .lod               = -1,
                .debug_label       = "ImGui texture"
            }
        );
        tex->SetStatus(ImTextureStatus_OK);

    } else if (tex->Status == ImTextureStatus_WantUpdates) {

        // Update selected blocks. We only ever write to textures regions which have never been used before!
        const erhe::graphics::Texture_reference* texture_reference = tex->GetTexID().texture_reference;
        const auto i = std::find_if(
            m_imgui_textures.begin(),
            m_imgui_textures.end(),
            [texture_reference](const std::shared_ptr<Imgui_texture>& entry) { return entry.get() == texture_reference; }
        );
        ERHE_VERIFY(i != m_imgui_textures.end());
        log_imgui->trace("queued texture update {}", fmt::ptr(i->get()));
        {
            std::lock_guard<std::mutex> lock{m_texture_request_mutex};
            if (tex->Updates.Size < 20) {
                for (const ImTextureRect& r : tex->Updates) {
                    push_texture_rect(Imgui_texture_request_kind::update, *i, tex, r);
                }
            } else {
                push_texture_rect(Imgui_texture_request_kind::update, *i, tex, tex->UpdateRect);
            }
        }
        tex->SetStatus(ImTextureStatus_OK);

    } else if ((tex->Status == ImTextureStatus_WantDestroy) && (tex->UnusedFrames > 0)) {

        const erhe::graphics::Texture_reference* texture_reference = tex->GetTexID().texture_reference;
        const auto i = std::find_if(
            m_imgui_textures.begin(),
            m_imgui_textures.end(),
            [texture_reference](const std::shared_ptr<Imgui_texture>& entry) { return entry.get() == texture_reference; }
        );
        ERHE_VERIFY(i != m_imgui_textures.end());
        log_imgui->trace("queued texture destroy {}", fmt::ptr(i->get()));
        {
            // The request holds the last reference: the render thread drops
            // it when it records this frame, after the frames that drew it.
            std::lock_guard<std::mutex> lock{m_texture_request_mutex};
            Imgui_texture_request& request = m_texture_requests.emplace_back();
            request.kind        = Imgui_texture_request_kind::destroy;
            request.frame_index = m_imgui_frame_index;
            request.texture     = std::move(*i);
        }
        m_imgui_textures.erase(i);

        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
}

void Imgui_renderer::copy_draw_data(Imgui_draw_data_copy& out)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m3_imgui);

    out.frame_index      = m_imgui_frame_index;
    out.is_frame_stamped = true;
    out.valid            = false;
    out.vertices  .clear();
    out.indices   .clear();
    out.commands  .clear();
    out.draw_lists.clear();

    const ImDrawData* draw_data = ImGui::GetDrawData();
    if (draw_data == nullptr) {
        return;
    }
    if (draw_data->Textures != nullptr) {
        for (ImTextureData* tex : *draw_data->Textures) {
            if (tex->Status != ImTextureStatus_OK) {
                queue_texture_request(tex);
            }
        }
    }

    out.valid             = true;
    out.display_pos       = draw_data->DisplayPos;
    out.display_size      = draw_data->DisplaySize;
    out.framebuffer_scale = draw_data->FramebufferScale;
    for (int n = 0; n < draw_data->CmdLists.Size; ++n) {
        const ImDrawList* cmd_list = draw_data->CmdLists[n];
        out.draw_lists.push_back(
            Imgui_draw_list_range{
                .vertex_offset  = out.vertices.size(),
                .vertex_count   = static_cast<std::size_t>(cmd_list->VtxBuffer.Size),
                .index_offset   = out.indices.size(),
                .index_count    = static_cast<std::size_t>(cmd_list->IdxBuffer.Size),
                .command_offset = out.commands.size(),
                .command_count  = static_cast<std::size_t>(cmd_list->CmdBuffer.Size)
            }
        );
        out.vertices.insert(out.vertices.end(), cmd_list->VtxBuffer.begin(), cmd_list->VtxBuffer.end());
        out.indices .insert(out.indices .end(), cmd_list->IdxBuffer.begin(), cmd_list->IdxBuffer.end());
        for (const ImDrawCmd& command : cmd_list->CmdBuffer) {
            // The copy is drawn after the next frame may have rewritten the
            // context, so it carries no ImTextureData pointer (the id is
            // resolved here, after the requests above set it) and no
            // callback (erhe's hosts install none; a callback would need
            // its live ImDrawList).
            ERHE_VERIFY(command.UserCallback == nullptr);
            ImDrawCmd& copy = out.commands.emplace_back(command);
            copy.TexRef = ImTextureRef{command.TexRef.GetTexID()};
        }
    }
}

void Imgui_renderer::run_texture_request(Imgui_texture_request& request, erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_VERIFY(request.texture);
    if (request.kind == Imgui_texture_request_kind::destroy) {
        log_imgui->trace("removing texture {}", fmt::ptr(request.texture->texture.get()));
        request.texture.reset();
        return;
    }

    erhe::graphics::Scoped_debug_group pass_scope{command_buffer, "Imgui_renderer::update_texture()"};

    if (request.kind == Imgui_texture_request_kind::create) {
        ERHE_VERIFY(!request.texture->texture);
        const erhe::graphics::Texture_create_info create_info{
            .device      = m_graphics_device,
            .usage_mask  =
                erhe::graphics::Image_usage_flag_bit_mask::sampled |
                erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
            .pixelformat = request.format,
            .use_mipmaps = false,
            .width       = request.texture_width,
            .height      = request.texture_height,
            .depth       = 1,
            .level_count = 1,
            .row_stride  = request.pitch,
            .debug_label = "ImGui texture"
        };
        request.texture->texture = std::make_shared<erhe::graphics::Texture>(m_graphics_device, create_info);
        log_imgui->trace("created texture {}", fmt::ptr(request.texture->texture.get()));
    }

    erhe::graphics::Texture* texture = request.texture->texture.get();
    ERHE_VERIFY(texture != nullptr);

    const std::size_t                  byte_count = request.pixels.size();
    erhe::graphics::Ring_buffer_client texture_upload_buffer{
        m_graphics_device,
        erhe::graphics::Buffer_target::transfer_src,
        (request.kind == Imgui_texture_request_kind::create) ? "font upload" : "ImGui Draw Texture Update"
    };
    erhe::graphics::Ring_buffer_range buffer_range = texture_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
    std::span<std::byte>              dst_span     = buffer_range.get_span();
    memcpy(dst_span.data(), request.pixels.data(), byte_count);
    buffer_range.bytes_written(byte_count);
    buffer_range.close();

    const std::size_t column_offset = static_cast<std::size_t>(request.x) * static_cast<std::size_t>(request.bytes_per_pixel);
    erhe::graphics::Blit_command_encoder encoder = m_graphics_device.make_blit_command_encoder(command_buffer);
    encoder.copy_from_buffer(
        erhe::graphics::Buffer_texel_location{
            .buffer          = buffer_range.get_buffer()->get_buffer(),
            .offset          = buffer_range.get_byte_start_offset_in_buffer() + column_offset,
            .bytes_per_row   = static_cast<std::uintptr_t>(request.pitch),
            .bytes_per_image = static_cast<std::uintptr_t>(byte_count)
        },
        glm::ivec3{request.width, request.height, 1},
        erhe::graphics::Texture_location{.texture = texture, .slice = 0, .level = 0, .origin = glm::ivec3{request.x, request.y, 0}}
    );
    buffer_range.release();
}

void Imgui_renderer::update_draw_data_textures(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    const uint64_t              frame_index = get_render_frame_index();
    std::lock_guard<std::mutex> lock{m_texture_request_mutex};
    std::size_t                 run_count{0};
    for (Imgui_texture_request& request : m_texture_requests) {
        if (request.frame_index > frame_index) {
            break; // queued by a later frame's ImGui phase
        }
        run_texture_request(request, command_buffer);
        ++run_count;
    }
    m_texture_requests.erase(m_texture_requests.begin(), m_texture_requests.begin() + static_cast<std::ptrdiff_t>(run_count));
}

void Imgui_renderer::render_draw_data(
    erhe::graphics::Render_command_encoder& render_encoder,
    const erhe::graphics::Render_pass&      render_pass,
    const Imgui_draw_data_copy&             draw_data,
    erhe::graphics::Surface_transform       transform,
    const Imgui_output_transfer&            output
)
{
    SPDLOG_LOGGER_TRACE(log_frame, "begin Imgui_renderer::render_draw_data()");

    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    // Move the frame's texture references (pushed by the ImGui phase into
    // the draw data's frame slot) to the retained set. Multiple ImGui hosts
    // share the slot but render_draw_data() is called per host: the first
    // call of the frame takes them. The retained set keeps references alive
    // until the next drawn frame's first render_draw_data() replaces them.
    // The displaced references are parked in m_expired_texture_references
    // and released in next_frame(): this code runs inside
    // Rendergraph::execute() (under the rendergraph mutex), and dropping the
    // last reference here can destroy a Rendergraph_node whose destructor
    // re-locks that mutex to unregister.
    {
        Frame_slot& slot = m_frame_slots[draw_data.frame_index % m_frame_slots.size()];
        if (!slot.draw_texture_references.empty()) {
            m_expired_texture_references.insert(
                m_expired_texture_references.end(),
                std::make_move_iterator(m_retained_texture_references.begin()),
                std::make_move_iterator(m_retained_texture_references.end())
            );
            m_retained_texture_references.clear();
            m_retained_texture_references.swap(slot.draw_texture_references);
        }
    }

    if (!draw_data.valid) {
        return;
    }

    const int fb_width  = (int)(draw_data.display_size.x * draw_data.framebuffer_scale.x);
    const int fb_height = (int)(draw_data.display_size.y * draw_data.framebuffer_scale.y);
    if (fb_width <= 0 || fb_height <= 0) {
        return;
    }

    erhe::graphics::Scoped_debug_group pass_scope{
        render_encoder.get_command_buffer(),
        "Imgui_renderer::render_draw_data()"
    };

    const erhe::graphics::Record_indexing record_indexing = m_graphics_device.get_info().record_indexing;

    auto&       program                       = m_imgui_program_interface;
    const auto& draw_parameter_struct_offsets = program.draw_parameter_struct_offsets;
    const auto  draw_parameter_entry_size     = program.draw_parameter_struct.get_size_bytes();

    // Negate Y scale and translate to map ImGui Y-down to NDC Y-up.
    // This replaces the shader-side gl_Position.y negate.
    const float scale[2] = {
         2.0f / draw_data.display_size.x,
        -2.0f / draw_data.display_size.y
    };
    const float translate[2] = {
        -1.0f - draw_data.display_pos.x * scale[0],
         1.0f - draw_data.display_pos.y * scale[1]
    };

    // Presentation pre-rotation (Android): the framebuffer of a turned surface is in the native orientation of the panel.
    const Layout_size          layout_size  {.width = fb_width, .height = fb_height};
    const Scissor_rectangle    frame        {get_frame_rectangle(layout_size, transform)};
    const std::array<float, 4> clip_rotation{get_clip_rotation(transform)};

    // Without gl_ClipDistance each change of the clip rectangle sets a scissor (doc/erhe/imgui.md "Clipping").
    const bool uses_scissor = !m_graphics_device.get_info().use_clip_distance;
    // draw_position counts from 0 in each multi-draw, so there the records of a batch have one scissor.
    const bool has_batch_one_scissor = uses_scissor && (record_indexing == erhe::graphics::Record_indexing::draw_position);

    // In pixels of the layout: left, top, right, bottom
    const auto get_clip_rectangle = [&draw_data](const ImDrawCmd& command) -> std::array<float, 4> {
        const ImVec2 clip_off   = draw_data.display_pos;
        const ImVec2 clip_scale = draw_data.framebuffer_scale;
        return {
            (command.ClipRect.x - clip_off.x) * clip_scale.x,
            (command.ClipRect.y - clip_off.y) * clip_scale.y,
            (command.ClipRect.z - clip_off.x) * clip_scale.x,
            (command.ClipRect.w - clip_off.y) * clip_scale.y
        };
    };

    using Ring_buffer_range = erhe::graphics::Ring_buffer_range;
    using erhe::graphics::write;
    constexpr erhe::graphics::Ring_buffer_usage usage{erhe::graphics::Ring_buffer_usage::CPU_write};

#if defined(ERHE_GRAPHICS_API_OPENGL)
    gl::enable(gl::Enable_cap::clip_distance0);
    gl::enable(gl::Enable_cap::clip_distance1);
    gl::enable(gl::Enable_cap::clip_distance2);
    gl::enable(gl::Enable_cap::clip_distance3);
#endif // TODO

    // This binds vertex input states (VAO) and shader stages (shader program)
    // and most other state
    render_encoder.set_bind_group_layout(&m_bind_group_layout);
    erhe::graphics::Render_pipeline* pipeline = m_pipeline.get_pipeline_for(
        render_pass.get_descriptor(),
        &erhe::graphics::Color_blend_state::color_blend_alpha_over,
        &m_shader_stages,
        &m_vertex_input,
        &m_imgui_program_interface.vertex_format
    );
    if (pipeline == nullptr) {
        return;
    }
    render_encoder.set_render_pipeline(*pipeline);
    render_encoder.set_viewport_rect(frame.x, frame.y, frame.width, frame.height);
    render_encoder.set_scissor_rect (frame.x, frame.y, frame.width, frame.height);

    m_texture_heap->reset_heap(render_encoder.get_command_buffer());

    for (const Imgui_draw_list_range& cmd_list : draw_data.draw_lists) {
        erhe::graphics::Scoped_debug_group cmd_list_scope{render_encoder.get_command_buffer(), "CmdList"};

        const std::span<const ImDrawVert> cmd_list_vertices{draw_data.vertices.data() + cmd_list.vertex_offset,  cmd_list.vertex_count};
        const std::span<const ImDrawIdx>  cmd_list_indices {draw_data.indices .data() + cmd_list.index_offset,   cmd_list.index_count};
        const std::span<const ImDrawCmd>  cmd_list_commands{draw_data.commands.data() + cmd_list.command_offset, cmd_list.command_count};
        const int                         command_count = static_cast<int>(cmd_list_commands.size());

        std::size_t vertex_byte_count         = cmd_list_vertices.size_bytes();
        std::size_t index_byte_count          = cmd_list_indices .size_bytes();
        std::size_t draw_parameter_byte_count = m_imgui_program_interface.block_offsets.draw_parameter_struct_array;
        std::size_t draw_indirect_byte_count  = 0;

        // This is outer loop going throught batches of commands.
        // When bindless textures are used, there is only one batch.
        // Else, each batch is filled with draw commands until there
        // are no available texture units and new one is needed.
        int cmd_batch_end = 0;
        for (;;) {
            // Pass 1: Count how much memory will be needed, and assign texture unit cache
            int cmd_batch_start = cmd_batch_end;
            const erhe::graphics::Texture* batch_array_texture = nullptr;
            const erhe::graphics::Sampler* batch_array_sampler = nullptr;
            Scissor_rectangle batch_scissor{}; // of the first command that draws; has_batch_one_scissor only
            bool              is_heap_full {false};
            m_batch_textures.clear();
            m_clip_runs.clear();
            {
                int cmd_i;
                for (cmd_i = cmd_batch_start; cmd_i < command_count; cmd_i++) {
                    const ImDrawCmd* pcmd = &cmd_list_commands[cmd_i];
                    if (has_batch_one_scissor) {
                        const Scissor_rectangle scissor = get_clip_scissor(get_clip_rectangle(*pcmd), layout_size, transform);
                        if (batch_scissor.is_empty()) {
                            batch_scissor = scissor;
                        } else if (!scissor.is_empty() && (scissor != batch_scissor)) {
                            break;
                        }
                    }
                    { // the copy carries no callbacks (copy_draw_data)
                        // Check texture heap
                        const ImTextureID                        texture_id        = pcmd->TexRef.GetTexID();
                        const erhe::graphics::Texture_reference* texture_reference = texture_id.texture_reference;
                        const erhe::graphics::Texture*           texture           = (texture_reference != nullptr) ? texture_reference->get_referenced_texture() : nullptr;
                        const erhe::graphics::Sampler&           sampler           = get_sampler(texture_id);
                        if (texture == nullptr) {
                            texture = m_dummy_texture.get();
                        }
                        ERHE_VERIFY(texture != nullptr);

                        if (texture_id.array_layer >= 0) {
                            // Array texture: uses reserved slot 0, one per batch
                            if (batch_array_texture != nullptr && (batch_array_texture != texture || batch_array_sampler != &sampler)) {
                                is_heap_full = true; // different array texture -- need new batch
                                break;
                            }
                            batch_array_texture = texture;
                            batch_array_sampler = &sampler;
                        } else {
                            // Regular 2D texture: allocate from heap
                            const uint64_t shader_handle = m_texture_heap->allocate(texture, &sampler);
                            if (shader_handle == erhe::graphics::invalid_texture_handle) {
                                is_heap_full = true;
                                break;
                            }
                        }
                        m_batch_textures.push_back(texture);
                        draw_parameter_byte_count += draw_parameter_entry_size;
                        draw_indirect_byte_count  += sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command);
                    }
                }
                cmd_batch_end = cmd_i;
            }

            // Always bind s_texture_array so Metal has a valid sampler at the slot.
            if (batch_array_texture != nullptr) {
                render_encoder.set_sampled_image(0, *batch_array_texture, *batch_array_sampler);
            } else {
                render_encoder.set_sampled_image(0, *m_dummy_array_texture, m_nearest_sampler);
            }
            if (
                (draw_parameter_byte_count == 0) ||
                (draw_indirect_byte_count == 0) ||
                (vertex_byte_count == 0) ||
                (index_byte_count == 0)
            ) {
                if (cmd_batch_end == command_count) {
                    break;
                }
                // The earlier lists filled the heap, so not even the first command got a slot.
                m_texture_heap->reset_heap(render_encoder.get_command_buffer());
                continue;
            }

            Ring_buffer_range    draw_parameter_buffer_range = m_draw_parameter_buffer.acquire(usage, draw_parameter_byte_count);
            Ring_buffer_range    draw_indirect_buffer_range  = m_draw_indirect_buffer .acquire(usage, draw_indirect_byte_count);
            Ring_buffer_range    vertex_buffer_range         = m_vertex_buffer        .acquire(usage, vertex_byte_count);
            Ring_buffer_range    index_buffer_range          = m_index_buffer         .acquire(usage, index_byte_count);
            size_t               draw_parameter_write_offset = 0;
            size_t               draw_indirect_write_offset  = 0;
            size_t               vertex_write_offset         = 0;
            size_t               index_write_offset          = 0;
            size_t               index_stride                = sizeof(uint16_t);
            std::span<std::byte> draw_parameter_gpu_data     = draw_parameter_buffer_range.get_span();
            std::span<std::byte> draw_indirect_gpu_data      = draw_indirect_buffer_range .get_span();
            std::span<std::byte> vertex_gpu_data             = vertex_buffer_range        .get_span();
            std::span<std::byte> index_gpu_data              = index_buffer_range         .get_span();

            // glVertexArrayElementBuffer() / set_index_buffer() does not take offset.
            // thus index buffer offset must be baked into MDI DrawIndirect records
            std::size_t list_index_offset{index_buffer_range.get_byte_start_offset_in_buffer() / index_stride};

            std::size_t draw_indirect_count{0};

            // Write scale, translate and clip-space rotation
            const std::span<const float> scale_cpu_data        {&scale        [0], 2};
            const std::span<const float> translate_cpu_data    {&translate    [0], 2};
            const std::span<const float> clip_rotation_cpu_data{clip_rotation};
            // y: 0 no encode, 1 sRGB encode, 2 PQ encode (the fragment shader above)
            const float encode =
                (output.transfer == erhe::graphics::Output_transfer::shader_srgb) ? 1.0f :
                (output.transfer == erhe::graphics::Output_transfer::pq)          ? 2.0f :
                0.0f;
            const float output_transfer[4] = {output.scale, encode, 0.0f, 0.0f};
            const std::span<const float> output_transfer_cpu_data{&output_transfer[0], 4};
            write(draw_parameter_gpu_data, draw_parameter_write_offset + m_imgui_program_interface.block_offsets.scale,         scale_cpu_data);
            write(draw_parameter_gpu_data, draw_parameter_write_offset + m_imgui_program_interface.block_offsets.translate,     translate_cpu_data);
            write(draw_parameter_gpu_data, draw_parameter_write_offset + m_imgui_program_interface.block_offsets.clip_rotation, clip_rotation_cpu_data);
            write(draw_parameter_gpu_data, draw_parameter_write_offset + m_imgui_program_interface.block_offsets.output_transfer, output_transfer_cpu_data);
            draw_parameter_write_offset += m_imgui_program_interface.block_offsets.draw_parameter_struct_array;

            // Upload vertex buffer
            const std::span<const uint8_t> vertex_cpu_data{
                reinterpret_cast<const uint8_t*>(cmd_list_vertices.data()),
                cmd_list_vertices.size_bytes()
            };
            write(vertex_gpu_data, vertex_write_offset, vertex_cpu_data);

            // Upload index buffer
            static_assert(sizeof(uint16_t) == sizeof(ImDrawIdx));
            const std::span<const uint16_t> index_cpu_data{
                cmd_list_indices.data(),
                cmd_list_indices.size()
            };
            write(index_gpu_data, index_write_offset, index_cpu_data);

            // Pass 2: fill buffers
            for (int cmd_i = cmd_batch_start; cmd_i < cmd_batch_end; cmd_i++) {
                const ImDrawCmd* pcmd = &cmd_list_commands[cmd_i];
                { // the copy carries no callbacks (copy_draw_data)
                    const std::array<float, 4> clip_rect = get_clip_rectangle(*pcmd);
                    const Scissor_rectangle    scissor   = uses_scissor ? get_clip_scissor(clip_rect, layout_size, transform) : frame;
                    const bool                 is_drawn  = uses_scissor
                        ? !scissor.is_empty()
                        : (
                            (clip_rect[0] <  static_cast<float>(fb_width))  &&
                            (clip_rect[1] <  static_cast<float>(fb_height)) &&
                            (clip_rect[2] >= 0.0f)                          &&
                            (clip_rect[3] >= 0.0f)
                        );
                    if (is_drawn) {
                        // Write clip rectangle
                        const std::span<const float> clip_rect_cpu_data{clip_rect};
                        write(
                            draw_parameter_gpu_data,
                            draw_parameter_write_offset + draw_parameter_struct_offsets.clip_rect,
                            clip_rect_cpu_data
                        );

                        // Write texture indices and array layer
                        {
                            const ImTextureID              texture_id = pcmd->TexRef.GetTexID();
                            const erhe::graphics::Texture* texture    = m_batch_textures[static_cast<std::size_t>(cmd_i - cmd_batch_start)];
                            const erhe::graphics::Sampler& sampler    = get_sampler(texture_id);

                            uint64_t shader_handle;
                            uint32_t array_layer;
                            if (texture_id.array_layer >= 0) {
                                // Array texture uses reserved slot 0; shader_handle is unused by the shader
                                shader_handle = 0;
                                array_layer   = static_cast<uint32_t>(texture_id.array_layer);
                            } else {
                                shader_handle = m_texture_heap->get_shader_handle(texture, &sampler);
                                array_layer   = 0xFFFFFFFFu; // sentinel: use s_textures[v_texture_id]
                            }
                            // Bit 0: decode sRGB (an sRGB format's sampler decodes already); bit 1: red as grey.
                            const uint32_t texel_decode =
                                (((texture_id.texel_transfer == static_cast<unsigned int>(Texel_transfer::srgb)) && !erhe::dataformat::is_srgb(texture->get_pixelformat())) ? 1u : 0u) |
                                ((texture_id.texel_channels == static_cast<unsigned int>(Texel_channels::red)) ? 2u : 0u);

                            write(
                                draw_parameter_gpu_data,
                                draw_parameter_write_offset + draw_parameter_struct_offsets.texture,
                                erhe::graphics::as_span(shader_handle)
                            );
                            write(
                                draw_parameter_gpu_data,
                                draw_parameter_write_offset + draw_parameter_struct_offsets.array_layer,
                                erhe::graphics::as_span(array_layer)
                            );
                            write(
                                draw_parameter_gpu_data,
                                draw_parameter_write_offset + draw_parameter_struct_offsets.texel_decode,
                                erhe::graphics::as_span(texel_decode)
                            );
                        }

                        draw_parameter_write_offset += draw_parameter_entry_size;
                        // The vertex shader reads draw_parameters[ERHE_PRIMITIVE_INDEX]
                        // (doc/erhe/graphics.md "Draw records"): with
                        // Record_indexing::first_instance the command names its
                        // record in first_instance; with draw_position the
                        // record is the command's position and first_instance
                        // stays 0. Both equal draw_indirect_count here.
                        const uint32_t first_instance = (record_indexing == erhe::graphics::Record_indexing::first_instance)
                            ? static_cast<uint32_t>(draw_indirect_count)
                            : 0u;
                        const erhe::graphics::Draw_indexed_primitives_indirect_command draw_command{
                            pcmd->ElemCount,
                            1,
                            pcmd->IdxOffset + static_cast<uint32_t>(list_index_offset),
                            pcmd->VtxOffset,
                            first_instance
                        };
                        write(
                            draw_indirect_gpu_data,
                            draw_indirect_write_offset,
                            erhe::graphics::as_span(draw_command)
                        );
                        draw_indirect_write_offset += sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command);
                        ++draw_indirect_count;
                        if (m_clip_runs.empty() || (scissor != m_clip_runs.back().scissor)) {
                            m_clip_runs.push_back(Clip_run{.scissor = scissor, .draw_count = 0});
                        }
                        ++m_clip_runs.back().draw_count;
                    }
                }
            }

            vertex_write_offset += vertex_cpu_data.size_bytes();
            index_write_offset += index_cpu_data.size_bytes();

            draw_parameter_buffer_range.bytes_written(draw_parameter_write_offset);
            draw_parameter_buffer_range.close();
            draw_indirect_buffer_range .bytes_written(draw_indirect_write_offset);
            draw_indirect_buffer_range .close();
            vertex_buffer_range        .bytes_written(vertex_write_offset);
            vertex_buffer_range        .close();
            index_buffer_range         .bytes_written(index_write_offset);
            index_buffer_range         .close();

            const size_t vertex_buffer_binding_offset = vertex_buffer_range.get_byte_start_offset_in_buffer();

            if (draw_indirect_count > 0) {
                erhe::graphics::Buffer* index_buffer  = index_buffer_range.get_buffer()->get_buffer();
                erhe::graphics::Buffer* vertex_buffer = vertex_buffer_range.get_buffer()->get_buffer();

                render_encoder.set_index_buffer(index_buffer);
                render_encoder.set_vertex_buffer(vertex_buffer, vertex_buffer_binding_offset, 0);

                m_texture_heap->bind(render_encoder);

                ERHE_VERIFY(draw_parameter_buffer_range.get_written_byte_count() > 0);
                m_draw_parameter_buffer.bind(render_encoder, draw_parameter_buffer_range);
                m_draw_indirect_buffer.bind(render_encoder, draw_indirect_buffer_range);

                std::size_t indirect_offset = draw_indirect_buffer_range.get_byte_start_offset_in_buffer();
                for (const Clip_run& run : m_clip_runs) { // one with clip distances
                    if (uses_scissor) {
                        render_encoder.set_scissor_rect(run.scissor.x, run.scissor.y, run.scissor.width, run.scissor.height);
                    }
                    render_encoder.multi_draw_indexed_primitives_indirect(
                        m_pipeline.data.input_assembly.primitive_topology,
                        erhe::dataformat::Format::format_16_scalar_uint,
                        indirect_offset,
                        run.draw_count,
                        sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command)
                    );
                    indirect_offset += run.draw_count * sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command);
                }
            }

            // Release, also when nothing was drawn: the ranges are closed with
            // their bytes written, so their space returns to the ring buffers
            // only through the sync entries release() makes. cancel() would
            // leave it allocated until a later range retired past it.
            draw_parameter_buffer_range.release();
            draw_indirect_buffer_range .release();
            vertex_buffer_range        .release();
            index_buffer_range         .release();

            if (cmd_batch_end == command_count) {
                break;
            }
            if (is_heap_full) {
                m_texture_heap->reset_heap(render_encoder.get_command_buffer());
            }
        } // outer loop going throught batches of commands
    } // for all cmd lists

#if defined(ERHE_GRAPHICS_API_OPENGL)
    gl::disable(gl::Enable_cap::clip_distance0);
    gl::disable(gl::Enable_cap::clip_distance1);
    gl::disable(gl::Enable_cap::clip_distance2);
    gl::disable(gl::Enable_cap::clip_distance3);
#endif // TODO

    if (uses_scissor) {
        render_encoder.set_scissor_rect(frame.x, frame.y, frame.width, frame.height); // for what draws next in the pass
    }
    m_texture_heap->unbind(render_encoder.get_command_buffer());

    SPDLOG_LOGGER_TRACE(log_frame, "end Imgui_renderer::render_draw_data()");
}

} // namespace erhe::imgui

void ImGui_ImplErhe_assert_user_error(const char* message)
{
    erhe::imgui::log_imgui->error("{}", message);
}
