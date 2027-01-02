#include "tile_renderer.hpp"

#include "map_projection.hpp"
#include "tiles.hpp"
#include "core_log.hpp"
#include "file_util.hpp"
#include "power_deluxe_log.hpp"
#include "ui_scale.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cstdarg>
#include <system_error>

namespace power_deluxe {

using erhe::graphics::Shader_stages;

static const std::string c_default_terrain_set{"classic"};

[[nodiscard]] static auto get_terrain_sets_directory() -> std::filesystem::path
{
    return erhe::file::get_resource_path("res/power_deluxe/tilesets");
}

constexpr size_t uint32_primitive_restart{0xffffffffu};
constexpr size_t per_quad_vertex_count   {4}; // corner count
constexpr size_t per_quad_index_count    {per_quad_vertex_count + 1}; // Plus one for primitive restart
constexpr size_t min_index_quad_count    {4096}; // the first size of the index buffer
constexpr size_t index_stride            {4};

auto Tile_renderer::make_prototype(erhe::graphics::Device& graphics_device) const -> erhe::graphics::Shader_stages_prototype
{
    erhe::graphics::Shader_stages_create_info create_info{
        .name                  = "tile",
        .interface_blocks      = { &m_projection_block },
        .fragment_outputs      = &m_fragment_outputs,
        .vertex_format         = &m_vertex_format,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader,   std::filesystem::path{"tile.vert"} },
            { erhe::graphics::Shader_type::fragment_shader, std::filesystem::path{"tile.frag"} }
        },
        .extra_include_paths = {
            erhe::file::get_resource_path("res/shaders"),
            erhe::file::get_resource_path("res/power_deluxe/shaders")
        },
        .bind_group_layout = &m_bind_group_layout,
        .dump_interface    = true,
        .dump_final_source = true
    };

    if (m_graphics_device.get_info().uses_bindless_texture()) {
        create_info.defines.emplace_back("ERHE_BINDLESS_TEXTURE", "1");
        create_info.extensions.push_back({erhe::graphics::Shader_type::fragment_shader, "GL_ARB_bindless_texture"});
    }
    // Vulkan uses erhe_texture_heap[] from the preamble -- no defines needed

    return erhe::graphics::build_shader_stages(graphics_device, std::move(create_info));
}

auto Tile_renderer::make_program(erhe::graphics::Shader_stages_prototype&& prototype) const -> erhe::graphics::Shader_stages
{
    if (!prototype.is_valid()) {
        log_startup->error("current directory is {}", std::filesystem::current_path().string());
        log_startup->error("Compiling shader program {} failed", prototype.name());
        return erhe::graphics::Shader_stages{m_graphics_device, prototype.name()};
    }

    return erhe::graphics::Shader_stages{m_graphics_device, std::move(prototype)};
}

Tile_renderer::Tile_renderer(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    erhe::imgui::Imgui_renderer&    imgui_renderer
)
    : m_graphics_device      {graphics_device}
    , m_imgui_renderer       {imgui_renderer}
    , m_fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , m_vertex_format{
        {
            0,
            {
                { erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::position    },
                { erhe::dataformat::Format::format_8_vec4_unorm,  erhe::dataformat::Vertex_attribute_usage::color       },
                { erhe::dataformat::Format::format_32_vec2_float, erhe::dataformat::Vertex_attribute_usage::tex_coord, 0}
            }
        }
    }
    , m_nearest_sampler{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::nearest,
            .mag_filter   = erhe::graphics::Filter::nearest,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::nearest,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "Tile_renderer"
        }
    }
    , m_projection_block{
        graphics_device,
        "projection",
        0,
        erhe::graphics::Shader_resource::Type::uniform_block
    }
    , m_clip_from_window         {m_projection_block.add_mat4 ("clip_from_window")}
    , m_texture_handle           {m_projection_block.add_uvec2("texture")}
    , m_bind_group_layout{
        graphics_device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings    = {
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 0,
                    .type          = erhe::graphics::Binding_type::uniform_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::vertex
                }
            },
            .debug_label = "Tile renderer"
        }
    }
    , m_u_clip_from_window_size  {m_clip_from_window->get_size_bytes()}
    , m_u_clip_from_window_offset{m_clip_from_window->get_offset_in_parent()}
    , m_u_texture_size           {m_texture_handle  ->get_size_bytes()}
    , m_u_texture_offset         {m_texture_handle  ->get_offset_in_parent()}
    , m_shader_stages            {make_program(make_prototype(graphics_device))}
    , m_vertex_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::vertex,
        "Tile_renderer::m_vertex_buffer",
    }
    , m_projection_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Tile_renderer::m_projection_buffer",
        m_projection_block.get_binding_point()
    }
    , m_vertex_input{m_graphics_device, erhe::graphics::Vertex_input_state_data::make(m_vertex_format)}
    , m_pipeline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Map renderer"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle_strip,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
            .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled,
        }
    }
    , m_window_icons{graphics_device, m_svg_icons}
{
    compose_tileset_texture(init_command_buffer);
    m_texture_heap = std::make_unique<erhe::graphics::Texture_heap>(m_graphics_device, *m_tileset_texture, m_nearest_sampler, &m_bind_group_layout, 2);
    load_terrain_set(init_command_buffer, c_default_terrain_set);
    scan_terrain_sets();
}

Tile_renderer::~Tile_renderer() noexcept = default;

static constexpr std::string_view c_text_renderer_initialize_component{"Tile_renderer::initialize_component()"};

// Grows to a power of two, so that panning and zooming make few buffers; the old one is freed when its frames are done
void Tile_renderer::reserve_index_buffer(erhe::graphics::Command_buffer& command_buffer, const std::size_t quad_count)
{
    if (quad_count <= m_index_quad_capacity) {
        return;
    }
    m_index_quad_capacity = std::bit_ceil(std::max(quad_count, min_index_quad_count));

    std::vector<uint32_t> index_buffer_data(m_index_quad_capacity * per_quad_index_count);
    std::size_t offset      {0};
    uint32_t    vertex_index{0};
    for (std::size_t i = 0; i < m_index_quad_capacity; ++i) {
        // This used to be triangle fan but is now triangle strip
        index_buffer_data[offset + 0] = vertex_index;
        index_buffer_data[offset + 1] = vertex_index + 1;
        index_buffer_data[offset + 2] = vertex_index + 3;
        index_buffer_data[offset + 3] = vertex_index + 2;
        index_buffer_data[offset + 4] = uint32_primitive_restart;
        vertex_index += 4;
        offset += per_quad_index_count;
    }

    const std::size_t byte_count = index_buffer_data.size() * index_stride;
    m_index_buffer = std::make_unique<erhe::graphics::Buffer>(
        m_graphics_device,
        erhe::graphics::Buffer_create_info{
            .capacity_byte_count                    = byte_count,
            .memory_allocation_create_flag_bit_mask = 0,
            .usage                                  = erhe::graphics::Buffer_usage::index,
            .required_memory_property_bit_mask      = erhe::graphics::Memory_property_flag_bit_mask::none,  // CPU to GPU
            .preferred_memory_property_bit_mask     = erhe::graphics::Memory_property_flag_bit_mask::device_local,
            .debug_label                            = "Tile_renderer index buffer"
        }
    );
    command_buffer.upload_to_buffer(*m_index_buffer, 0, index_buffer_data.data(), byte_count);
    log_tile_renderer->info("Index buffer for {} quads", m_index_quad_capacity);
}

auto Tile_renderer::get_player_color(const int player) const -> glm::vec4
{
    if ((player < 0) || (static_cast<std::size_t>(player) >= m_players_colors.size())) {
        return glm::vec4{0.5f, 0.5f, 0.5f, 1.0f};
    }
    return m_players_colors[static_cast<std::size_t>(player)].shades[3];
}

void Tile_renderer::compose_tileset_texture(erhe::graphics::Command_buffer& command_buffer)
{
    m_tileset_image = load_png(erhe::file::get_resource_path("res/power_deluxe/power_deluxe.png"));
    if (m_tileset_image.data.empty()) {
        ERHE_FATAL("The tileset cannot be read");
    }

    // Tile layout:
    // -     7 : base terrain tiles 8 x 7
    // - 8 * 7 : terrain group tiles 8 x 8, 7 groups
    // -     1 : extra tiles 8 x 2 (grid x 2, brush size x 4, extra x 2)
    // - 2 * 2 : explosion tiles 4 x 2, double width and height
    // -     1 : special unit tiles 8 x 1
    // -       : unit tiles 8 x 7

    int ty_offset{0}; // in tiles

    // Basetiles
    //int ty0_base_terrain = ty_offset;
    for (int ty = 0; ty < Base_tiles::height; ++ty) {
        for (int tx = 0; tx < Base_tiles::width; ++tx) {
            m_terrain_shapes.emplace_back(
                tx * Tile_shape::full_width,
                (ty + ty_offset) * Tile_shape::height
            );
        }
    }
    ty_offset += Base_tiles::height;

    // Terrain groups
    //int ty0_terrain_groups = ty_offset;
    for (int ty = 0; ty < Tile_group::count * Tile_group::height; ++ty) {
        for (int tx = 0; tx < Tile_group::width; ++tx) {
            m_terrain_shapes.emplace_back(
                tx * Tile_shape::full_width,
                (ty + ty_offset) * Tile_shape::height
            );
        }
    }
    ty_offset += Tile_group::sheet_count * Tile_group::height;

    // Extra tiles
    //const int ty0_extra_tiles = ty_offset;
    for (int ty = 0; ty < Extra_tiles::height; ++ty) {
        for (int tx = 0; tx < Extra_tiles::width; ++tx) {
            m_extra_shapes.emplace_back(
                tx * Tile_shape::full_width,
                (ty + ty_offset) * Tile_shape::height
            );
        }
    }
    ty_offset += Extra_tiles::height;

    // Explosions
    //const int ty0_explosion = ty_offset;
    for (int ty = 0; ty < Explosion_tiles::height; ++ty) {
        for (int tx = 0; tx < Explosion_tiles::width; ++tx) {
            m_explosion_shapes.emplace_back(
                (tx * 2) * Tile_shape::full_width,
                (ty * 2 + ty_offset) * Tile_shape::height
            );
        }
    }
    ty_offset += Explosion_tiles::height * 2;

    // Y offsets in tiles
    const int ty0_special_unit_tiles = ty_offset;
    for (int ty = 0; ty < 1; ++ty) {
        for (int tx = 0; tx < Base_tiles::width; ++tx) {
            m_unit_shapes.emplace_back(
                tx * Tile_shape::full_width,
                (ty + ty_offset) * Tile_shape::height
            );
        }
    }
    ty_offset += 1;

    const int ty0_single_unit_tiles = ty_offset;
    for (int player = 0; player < max_player_count; ++player) {
        for (int ty = 0; ty < Unit_group::height; ++ty) {
            for (int tx = 0; tx < Unit_group::width; ++tx) {
                m_unit_shapes.emplace_back(
                    tx * Tile_shape::full_width,
                    (ty + ty_offset) * Tile_shape::height
                );
            }
        }
        ty_offset += Unit_group::height;
    }

    const int ty0_multiple_unit_tiles = ty_offset;
    {
        int players[4] = {0, 1, 2, 3};
        int tx = 0;
        int ty = ty_offset;

        for (players[0] = 0; players[0] < max_player_count + 1; ++players[0]) {
            for (players[1] = 0; players[1] < max_player_count + 1; ++players[1]) {
                for (players[2] = 0; players[2] < max_player_count + 1; ++players[2]) {
                    for (players[3] = 0; players[3] < max_player_count + 1; ++players[3]) {
                        m_unit_shapes.emplace_back(
                            tx * Tile_shape::full_width,
                            ty * Tile_shape::height
                        );

                        ++tx;
                        if (tx == 8) {
                            tx = 0;
                            ++ty;
                        }
                    }
                }
            }
        }
        ty_offset = ty + ((tx != 0) ? 1 : 0);
    }

    // Texture will be created with additional per-player colored unit tiles
    erhe::graphics::Texture_create_info texture_create_info{
        .device      = m_graphics_device,
        .usage_mask  =
            erhe::graphics::Image_usage_flag_bit_mask::sampled |
            erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
        .type        = erhe::graphics::Texture_type::texture_2d,
        .pixelformat = m_tileset_image.info.format,
        .use_mipmaps = false,
        .width       = m_tileset_image.info.width,
        .height      = ty_offset * Tile_shape::height,
        .depth       = 1,
        .level_count = 1,
        .debug_label = "Tile_renderer::m_tileset_texture power_deluxe.png"
    };

    m_tileset_texture = std::make_shared<erhe::graphics::Texture>(m_graphics_device, texture_create_info);

    // Upload everything before single unit tiles
    erhe::graphics::Blit_command_encoder encoder = m_graphics_device.make_blit_command_encoder(command_buffer);
    erhe::graphics::Ring_buffer_client texture_upload_buffer{
        m_graphics_device,
        erhe::graphics::Buffer_target::transfer_src,
        "Tile_renderer::m_tileset_texture upload"
    };
    {
        std::span<std::uint8_t>           src_span{m_tileset_image.data.data(), m_tileset_image.data.size()};
        std::size_t                       byte_count   = src_span.size_bytes();
        erhe::graphics::Ring_buffer_range buffer_range = texture_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
        std::span<std::byte>              dst_span     = buffer_range.get_span();
        memcpy(dst_span.data(), src_span.data(), byte_count);
        buffer_range.bytes_written(byte_count);
        buffer_range.close();

        const std::size_t src_bytes_per_row   = m_tileset_image.info.width  * erhe::dataformat::get_format_size_bytes(m_tileset_image.info.format);
        const std::size_t src_bytes_per_image = m_tileset_image.info.height * src_bytes_per_row;
        encoder.copy_from_buffer(
            erhe::graphics::Buffer_texel_location{.buffer = buffer_range.get_buffer()->get_buffer(), .offset = buffer_range.get_byte_start_offset_in_buffer(), .bytes_per_row = src_bytes_per_row, .bytes_per_image = src_bytes_per_image},
            glm::ivec3{m_tileset_image.info.width, ty0_single_unit_tiles * Tile_shape::height, 1},
            erhe::graphics::Texture_location{.texture = m_tileset_texture.get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
        );
        buffer_range.release();
    }

    // Scan player colors
    std::vector<Player_unit_colors> players_colors;
    {
        int x0 = 0;
        int y0 = ty0_special_unit_tiles * Tile_shape::height;
        for (int i = 0; i < max_player_count; ++i) {
            Player_unit_colors player_colors;
            for (size_t j = 0; j < player_color_shade_count; ++j) {
                const glm::vec4 color = m_tileset_image.get_pixel(x0 + j, y0 + i);
                player_colors.shades[j] = color;
                log_tiles->info(
                    "Player {} Shade {} Color: {}, {}, {}, {}",
                    i, j,
                    color.r, color.g, color.b, color.a
                );
            }
            players_colors.push_back(player_colors);
        }
    }

    m_players_colors = players_colors;

    // Create per player colored variants of unit tiles
    {
        Image scratch{
            .info = {
                .width       = Unit_group::width * Tile_shape::full_width,
                .height      = Unit_group::height * Tile_shape::height,
                .depth       = 1,
                .level_count = 1,
                .row_stride  = 4 * Unit_group::width * Tile_shape::full_width,
                .format      = m_tileset_image.info.format
            },
            .data = {}
        };
        scratch.data.resize(scratch.info.height * scratch.info.row_stride);
        const int src_bytes_per_row   = scratch.info.row_stride;
        const int src_bytes_per_image = scratch.info.height * src_bytes_per_row;
        std::span<std::uint8_t> src_span{scratch.data.data(), scratch.data.size()};

        int y0 = ty0_single_unit_tiles * Tile_shape::height;
        for (int i = 0; i < max_player_count; ++i) {
            const Player_unit_colors& player_colors = players_colors[i];
            for (int y = 0; y < scratch.info.height; ++y) {
                for (int x = 0; x < scratch.info.width; ++x) {
                    const auto      original_color = m_tileset_image.get_pixel(x, y0 + y);
                    const glm::vec4 player_color   =
                        original_color.b * player_colors.shades[1] +
                        original_color.r * player_colors.shades[2] +
                        original_color.g * player_colors.shades[3];
                    scratch.put_pixel(x, y, player_color);
                }
            }

            erhe::graphics::Ring_buffer_range buffer_range = texture_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, src_bytes_per_image);
            std::span<std::byte>              dst_span     = buffer_range.get_span();
            memcpy(dst_span.data(), src_span.data(), src_bytes_per_image);
            buffer_range.bytes_written(src_bytes_per_image);
            buffer_range.close();
            encoder.copy_from_buffer(
                erhe::graphics::Buffer_texel_location{.buffer = buffer_range.get_buffer()->get_buffer(), .offset = buffer_range.get_byte_start_offset_in_buffer(), .bytes_per_row = static_cast<std::uintptr_t>(src_bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(src_bytes_per_image)},
                glm::ivec3{ scratch.info.width, scratch.info.height, 1 },
                erhe::graphics::Texture_location{.texture = m_tileset_texture.get(), .slice = 0, .level = 0, .origin = glm::ivec3{ 0, (ty0_single_unit_tiles + i * Unit_group::height) * Tile_shape::height, 0 }}
            );
            buffer_range.release();
        }
    }

    // Create colored variants of multiple unit tiles
    {
        std::array<int, Battle_type::bit_count> players;
        players.fill(0);
        Image scratch {
            .info = {
                .width       = Tile_shape::full_width,
                .height      = Tile_shape::height,
                .depth       = 1,
                .level_count = 1,
                .row_stride  = 4 * Tile_shape::full_width,
                .format      = m_tileset_image.info.format
            },
            .data = {}
        };
        scratch.data.resize(scratch.info.height * scratch.info.row_stride);
        const int src_bytes_per_row   = scratch.info.row_stride;
        const int src_bytes_per_image = scratch.info.height * src_bytes_per_row;
        std::span<std::uint8_t> src_span{scratch.data.data(), scratch.data.size()};

        int tx = 0;
        int ty = ty0_multiple_unit_tiles;
        for (players[0] = 0; players[0] < max_player_count + 1; ++players[0]) {
            for (players[1] = 0; players[1] < max_player_count + 1; ++players[1]) {
                for (players[2] = 0; players[2] < max_player_count + 1; ++players[2]) {
                    for (players[3] = 0; players[3] < max_player_count + 1; ++players[3]) {
                        compose_multiple_unit_tile(
                            scratch,
                            players_colors,
                            players,
                            (ty0_single_unit_tiles + 6) * Tile_shape::height
                        );

                        erhe::graphics::Ring_buffer_range buffer_range = texture_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, src_bytes_per_image);
                        std::span<std::byte>              dst_span     = buffer_range.get_span();
                        memcpy(dst_span.data(), src_span.data(), src_bytes_per_image);
                        buffer_range.bytes_written(src_bytes_per_image);
                        buffer_range.close();
                        encoder.copy_from_buffer(
                            erhe::graphics::Buffer_texel_location{.buffer = buffer_range.get_buffer()->get_buffer(), .offset = buffer_range.get_byte_start_offset_in_buffer(), .bytes_per_row = static_cast<std::uintptr_t>(src_bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(src_bytes_per_image)},
                            glm::ivec3{ scratch.info.width, scratch.info.height, 1 },
                            erhe::graphics::Texture_location{.texture = m_tileset_texture.get(), .slice = 0, .level = 0, .origin = glm::ivec3{ tx * Tile_shape::full_width, ty * Tile_shape::height, 0 }}
                        );
                        buffer_range.release();

                        ++tx;
                        if (tx == 8) {
                            tx = 0;
                            ++ty;
                        }
                    }
                }
            }
        }
    }
}

auto Tile_renderer::get_multi_unit_tile(std::array<int, Battle_type::bit_count> battle_type_players) const -> unit_tile_t
{
    int tile = s_multiple_unit_tile_offset;
    for (unsigned int battle_type = 0; battle_type < battle_type_players.size(); ++battle_type) {
        if (battle_type == Battle_type::bit_city) {
            continue;
        }
        int player_id = battle_type_players[battle_type];
        if (player_id == 0) {
            continue;
        }
        tile += s_multiple_unit_battle_type_multiplier[battle_type] * player_id;
    }
    return static_cast<unit_tile_t>(tile);
}

auto Tile_renderer::get_single_unit_tile(const int player, const unit_t unit) const -> unit_tile_t
{
    return static_cast<unit_tile_t>(
        s_single_unit_tile_offset +
        player * Unit_group::width * Unit_group::height +
        unit
    );
}

auto Tile_renderer::get_single_unit_tile(const Tiles& tiles, const int player, const unit_t unit, const Unit_mode mode) const -> unit_tile_t
{
    return get_single_unit_tile(player, (mode == Unit_mode::low) ? tiles.get_unit_type(unit).stealth_version : unit);
}

auto Tile_renderer::get_tile_unit(const unit_tile_t unit_tile) const -> std::optional<Tile_unit>
{
    constexpr int units_per_player = Unit_group::width * Unit_group::height;
    const int     index            = static_cast<int>(unit_tile) - s_single_unit_tile_offset;
    if ((index < 0) || (static_cast<int>(unit_tile) >= s_multiple_unit_tile_offset)) {
        return std::nullopt;
    }
    return Tile_unit{.player = index / units_per_player, .place = index % units_per_player};
}

auto Tile_renderer::get_explosion_shape(const int frame) const -> Pixel_coordinate
{
    return m_explosion_shapes.at(static_cast<std::size_t>(frame));
}

auto Tile_renderer::get_special_unit_tile(int special_unit_tile_index) const -> unit_tile_t
{
    return static_cast<unit_tile_t>(s_special_unit_tile_offset + special_unit_tile_index);
}

void Tile_renderer::compose_multiple_unit_tile(
    Image&                                  scratch,
    const std::vector<Player_unit_colors>&  players_colors,
    std::array<int, Battle_type::bit_count> players,
    int                                     y0
)
{
    for (int y = 0; y < scratch.info.height; ++y) {
        for (int x = 0; x < scratch.info.width; ++x) {
            // Initialize tile pixel to transparant (black)
            scratch.put_pixel(x, y, glm::vec4{0.0f, 0.0f, 0.0f, 0.0f});

            // Add contributions from each player
            int contribution_count = 0;
            for (int i = 0; i < players.size(); ++i) {
                if (i == Battle_type::bit_city) {
                    continue;
                }

                const int player = players[i];
                if (player == 0) {
                    continue;
                }
                const auto original_color = m_tileset_image.get_pixel(
                    i * Tile_shape::full_width + x,
                    y0 + y
                );
                if (original_color.a == 0) {
                    continue;
                }
                const glm::vec4 player_color =
                    original_color.b * players_colors[player - 1].shades[1] +
                    original_color.r * players_colors[player - 1].shades[2] +
                    original_color.g * players_colors[player - 1].shades[3];
                scratch.put_pixel(x, y, player_color);
                ++contribution_count;
                ERHE_VERIFY(contribution_count < 2);
            }
        }
    }
}

auto Tile_renderer::get_terrain_shape(const terrain_tile_t terrain_tile) const -> Pixel_coordinate
{
    ERHE_VERIFY(terrain_tile < m_terrain_shapes.size());
    return m_terrain_shapes[terrain_tile];
}

auto Tile_renderer::get_unit_shape(const unit_tile_t unit_tile) const -> Pixel_coordinate
{
    ERHE_VERIFY(unit_tile < m_unit_shapes.size());
    return m_unit_shapes[unit_tile];
}

auto Tile_renderer::get_terrain_shapes() const -> const std::vector<Pixel_coordinate>&
{
    return m_terrain_shapes;
}

auto Tile_renderer::get_unit_shapes() const -> const std::vector<Pixel_coordinate>&
{
    return m_unit_shapes;
}

auto Tile_renderer::get_extra_shape(int extra) const -> Pixel_coordinate
{
    ERHE_VERIFY(extra < m_extra_shapes.size());
    return m_extra_shapes.at(extra);
}

void Tile_renderer::begin(erhe::graphics::Command_buffer& command_buffer, const std::size_t tile_count, const int terrain_scale)
{
    ERHE_VERIFY(m_can_blit == false);
    ERHE_VERIFY(!m_vertex_buffer_range.has_value());
    ERHE_VERIFY(terrain_texture(terrain_scale));
    m_drawn_terrain_scale = terrain_scale;

    reserve_index_buffer(command_buffer, tile_count);
    const std::size_t byte_count = tile_count * 5 * 4 * sizeof(uint32_t); // 20 words per tile
    m_vertex_buffer_range = m_vertex_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
    m_index_count = 0;
    m_runs.clear();

    // TODO byte_count?
    const std::span<std::byte> vertex_gpu_data = m_vertex_buffer_range.value().get_span();
    std::byte* const           start           = vertex_gpu_data.data();
    ERHE_VERIFY(byte_count <= vertex_gpu_data.size_bytes());
    const size_t               word_count      = byte_count / sizeof(float);
    m_gpu_float_data = std::span<float>   {reinterpret_cast<float*   >(start), word_count};
    m_gpu_uint_data  = std::span<uint32_t>{reinterpret_cast<uint32_t*>(start), word_count};
    m_word_offset    = 0;

    m_can_blit = true;
    m_tile_blit_count = 0;
    m_reserved_tile_count = tile_count;
}

auto Tile_renderer::tileset_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_tileset_texture;
}

auto Tile_renderer::terrain_texture(const int scale) const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    static const std::shared_ptr<erhe::graphics::Texture> none;
    const std::map<int, std::shared_ptr<erhe::graphics::Texture>>::const_iterator i = m_terrain_textures.find(scale);
    return (i != m_terrain_textures.end()) ? i->second : none;
}

auto Tile_renderer::terrain_set_name() const -> const std::string&
{
    return m_terrain_set_name;
}

auto Tile_renderer::get_terrain_scales() const -> std::span<const int>
{
    return m_terrain_scales;
}

auto Tile_renderer::get_terrain_sets() const -> const std::vector<Terrain_set_entry>&
{
    return m_terrain_sets;
}

void Tile_renderer::scan_terrain_sets()
{
    m_terrain_sets.clear();
    std::error_code error;
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(get_terrain_sets_directory(), error)) {
        if (!entry.is_directory(error)) {
            continue;
        }
        const std::filesystem::path path = entry.path() / "tileset.json";
        if (!std::filesystem::is_regular_file(path, error)) {
            continue;
        }
        const std::string    text       = read_file_string(path);
        const nlohmann::json definition = nlohmann::json::parse(text, nullptr, false);
        if (definition.is_discarded() || !definition.is_object()) {
            continue;
        }
        const std::string directory = entry.path().filename().string();
        const std::string name      = (definition.contains("name") && definition["name"].is_string()) ? definition["name"].get<std::string>() : directory;
        m_terrain_sets.push_back(Terrain_set_entry{.directory = directory, .name = name});
    }
    std::sort(
        m_terrain_sets.begin(),
        m_terrain_sets.end(),
        [](const Terrain_set_entry& lhs, const Terrain_set_entry& rhs) -> bool { return lhs.directory < rhs.directory; }
    );
    log_tile_renderer->info("{} terrain sets in {}", m_terrain_sets.size(), erhe::file::to_string(get_terrain_sets_directory()));
}

void Tile_renderer::request_terrain_set(const std::string& name)
{
    m_requested_terrain_set = name;
}

auto Tile_renderer::has_requested_terrain_set() const -> bool
{
    return m_requested_terrain_set.has_value();
}

auto Tile_renderer::apply_requested_terrain_set(erhe::graphics::Command_buffer& command_buffer) -> bool
{
    if (!m_requested_terrain_set.has_value()) {
        return reload_saved_terrain_set(command_buffer);
    }
    ERHE_VERIFY(!m_can_blit && !m_vertex_buffer_range.has_value()); // no quads refer to the textures of the old set
    const std::string name = std::move(m_requested_terrain_set.value());
    m_requested_terrain_set.reset();
    if (name == m_terrain_set_name) {
        return false;
    }
    load_terrain_set(command_buffer, name); // the old textures are freed when the GPU has completed this frame
    return true;
}

auto Tile_renderer::get_terrain_reload_count() const -> int
{
    return m_terrain_reload_count;
}

auto Tile_renderer::reload_saved_terrain_set(erhe::graphics::Command_buffer& command_buffer) -> bool
{
    if (!m_terrain_set_watcher.take_change()) {
        return false;
    }
    ERHE_VERIFY(!m_can_blit && !m_vertex_buffer_range.has_value()); // no quads refer to the old textures
    if (!load_terrain_textures(command_buffer, m_terrain_set_name)) {
        log_tile_renderer->error("The saved images of terrain set '{}' cannot be used, keeping those before", m_terrain_set_name);
        return false;
    }
    ++m_terrain_reload_count;
    return true;
}

void Tile_renderer::load_terrain_set(erhe::graphics::Command_buffer& command_buffer, const std::string& name)
{
    m_terrain_set_watcher.watch(get_terrain_sets_directory() / name);
    if (load_terrain_textures(command_buffer, name)) {
        m_terrain_set_name = name;
        return;
    }
    if (name != c_default_terrain_set) {
        log_tile_renderer->warn("Terrain set '{}' cannot be read, using '{}'", name, c_default_terrain_set);
        m_terrain_set_watcher.watch(get_terrain_sets_directory() / c_default_terrain_set);
        if (load_terrain_textures(command_buffer, c_default_terrain_set)) {
            m_terrain_set_name = c_default_terrain_set;
            return;
        }
    }
    log_tile_renderer->error("The terrain set '{}' cannot be read: check res/power_deluxe/tilesets and the working directory", c_default_terrain_set);
    ERHE_FATAL("The default terrain set cannot be read");
}

auto Tile_renderer::load_terrain_textures(erhe::graphics::Command_buffer& command_buffer, const std::string& name) -> bool
{
    if (name.empty() || (name.find_first_of("/\\.") != std::string::npos)) {
        log_tile_renderer->error("Terrain set name '{}' is not a directory name", name);
        return false;
    }
    const std::filesystem::path directory = get_terrain_sets_directory() / name;
    const std::string           text      = read_file_string(directory / "tileset.json");
    nlohmann::json              definition = nlohmann::json::parse(text, nullptr, false);
    if (definition.is_discarded() || !definition.is_object() || !definition.contains("scales") || !definition["scales"].is_array()) {
        log_tile_renderer->error("{}: tileset.json is missing or has no scales", directory.string());
        return false;
    }
    std::vector<int> scales;
    for (const nlohmann::json& scale : definition["scales"]) {
        if (!scale.is_number_integer() || (scale.get<int>() < 1)) {
            log_tile_renderer->error("{}: a scale is not a whole number", directory.string());
            return false;
        }
        scales.push_back(scale.get<int>());
    }
    if (scales.empty() || (scales.front() != 1)) {
        log_tile_renderer->error("{}: scales do not start with 1", directory.string());
        return false;
    }
    for (std::size_t i = 1; i < scales.size(); ++i) {
        if (scales[i] != (2 * scales[i - 1])) {
            log_tile_renderer->error("{}: scale {} is not twice the scale {} before it", directory.string(), scales[i], scales[i - 1]);
            return false;
        }
    }

    constexpr int terrain_row_count = Base_tiles::height + (Tile_group::count * Tile_group::height);
    std::map<int, Image>                                    images;
    for (const int scale : scales) {
        const std::filesystem::path path = directory / fmt::format("terrain_{}.png", scale);
        Image                       image = load_png(path);
        if (image.data.empty()) {
            log_tile_renderer->error("{}: cannot be read", path.string());
            return false;
        }
        if ((image.info.width != (Tile_group::width * Tile_shape::full_width * scale)) || (image.info.height != (terrain_row_count * Tile_shape::height * scale))) {
            log_tile_renderer->error("{}: size {} x {} is not {} x {}", path.string(), image.info.width, image.info.height, Tile_group::width * Tile_shape::full_width * scale, terrain_row_count * Tile_shape::height * scale);
            return false;
        }
        images.emplace(scale, std::move(image));
    }

    std::map<int, std::shared_ptr<erhe::graphics::Texture>> textures;
    erhe::graphics::Blit_command_encoder encoder = m_graphics_device.make_blit_command_encoder(command_buffer);
    erhe::graphics::Ring_buffer_client   texture_upload_buffer{
        m_graphics_device,
        erhe::graphics::Buffer_target::transfer_src,
        "Tile_renderer terrain upload"
    };
    for (const std::pair<const int, Image>& entry : images) {
        const Image& image = entry.second;
        textures.emplace(
            entry.first,
            std::make_shared<erhe::graphics::Texture>(
                m_graphics_device,
                erhe::graphics::Texture_create_info{
                    .device      = m_graphics_device,
                    .usage_mask  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                    .type        = erhe::graphics::Texture_type::texture_2d,
                    .pixelformat = image.info.format,
                    .use_mipmaps = false,
                    .width       = image.info.width,
                    .height      = image.info.height,
                    .depth       = 1,
                    .level_count = 1,
                    .debug_label = erhe::utility::Debug_label{fmt::format("Tile_renderer terrain {} {}", name, entry.first)}
                }
            )
        );
        const std::size_t                 byte_count      = image.data.size();
        const std::size_t                 bytes_per_row   = image.info.width * erhe::dataformat::get_format_size_bytes(image.info.format);
        erhe::graphics::Ring_buffer_range buffer_range    = texture_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
        std::span<std::byte>              dst_span        = buffer_range.get_span();
        memcpy(dst_span.data(), image.data.data(), byte_count);
        buffer_range.bytes_written(byte_count);
        buffer_range.close();
        encoder.copy_from_buffer(
            erhe::graphics::Buffer_texel_location{.buffer = buffer_range.get_buffer()->get_buffer(), .offset = buffer_range.get_byte_start_offset_in_buffer(), .bytes_per_row = bytes_per_row, .bytes_per_image = byte_count},
            glm::ivec3{image.info.width, image.info.height, 1},
            erhe::graphics::Texture_location{.texture = textures.at(entry.first).get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
        );
        buffer_range.release();
    }
    m_terrain_textures = std::move(textures);
    m_terrain_scales   = std::move(scales);
    log_tile_renderer->info("Terrain set '{}' with {} scales", name, m_terrain_scales.size());
    return true;
}

void Tile_renderer::blit(
    const int      src_x,
    const int      src_y,
    const int      width,
    const int      height,
    const float    dst_x0,
    const float    dst_y0,
    const float    dst_x1,
    const float    dst_y1,
    const uint32_t color
)
{
    write_quad(Tile_texture::tileset, *m_tileset_texture, 1, src_x, src_y, width, height, dst_x0, dst_y0, dst_x1, dst_y1, color);
}

void Tile_renderer::blit_terrain(
    const int      src_x,
    const int      src_y,
    const int      width,
    const int      height,
    const float    dst_x0,
    const float    dst_y0,
    const float    dst_x1,
    const float    dst_y1,
    const uint32_t color
)
{
    const std::shared_ptr<erhe::graphics::Texture>& texture = terrain_texture(m_drawn_terrain_scale);
    write_quad(Tile_texture::terrain, *texture, m_drawn_terrain_scale, src_x, src_y, width, height, dst_x0, dst_y0, dst_x1, dst_y1, color);
}

void Tile_renderer::write_quad(
    const Tile_texture             which,
    const erhe::graphics::Texture& texture,
    const int                      texels_per_texel,
    const int                      src_x,
    const int                      src_y,
    const int                      width,
    const int                      height,
    const float                    dst_x0,
    const float                    dst_y0,
    const float                    dst_x1,
    const float                    dst_y1,
    const uint32_t                 color
)
{
    ERHE_VERIFY(m_can_blit == true);

    ERHE_VERIFY(m_tile_blit_count < m_reserved_tile_count);

    // The source is in texels of 14 x 12; the texture has texels_per_texel pixels in each
    const float texture_width  = static_cast<float>(texture.get_width ()) / static_cast<float>(texels_per_texel);
    const float texture_height = static_cast<float>(texture.get_height()) / static_cast<float>(texels_per_texel);
    const float u0 = static_cast<float>(src_x         ) / texture_width;
    const float v0 = static_cast<float>(src_y         ) / texture_height;
    const float u1 = static_cast<float>(src_x + width ) / texture_width;
    const float v1 = static_cast<float>(src_y + height) / texture_height;

    const float& x0 = dst_x0;
    const float& y0 = dst_y0;
    const float& x1 = dst_x1;
    const float& y1 = dst_y1;

    m_gpu_float_data[m_word_offset++] = x0;
    m_gpu_float_data[m_word_offset++] = y0;
    m_gpu_uint_data [m_word_offset++] = color;
    m_gpu_float_data[m_word_offset++] = u0;
    m_gpu_float_data[m_word_offset++] = v0;

    m_gpu_float_data[m_word_offset++] = x1;
    m_gpu_float_data[m_word_offset++] = y0;
    m_gpu_uint_data [m_word_offset++] = color;
    m_gpu_float_data[m_word_offset++] = u1;
    m_gpu_float_data[m_word_offset++] = v0;

    m_gpu_float_data[m_word_offset++] = x1;
    m_gpu_float_data[m_word_offset++] = y1;
    m_gpu_uint_data [m_word_offset++] = color;
    m_gpu_float_data[m_word_offset++] = u1;
    m_gpu_float_data[m_word_offset++] = v1;

    m_gpu_float_data[m_word_offset++] = x0;
    m_gpu_float_data[m_word_offset++] = y1;
    m_gpu_uint_data [m_word_offset++] = color;
    m_gpu_float_data[m_word_offset++] = u0;
    m_gpu_float_data[m_word_offset++] = v1;

    if (m_runs.empty() || (m_runs.back().texture != which)) {
        m_runs.push_back(Run{.texture = which, .first_quad = m_tile_blit_count, .quad_count = 0});
    }
    ++m_runs.back().quad_count;
    m_index_count += 5;
    ++m_tile_blit_count;
}

void Tile_renderer::end()
{
    ERHE_VERIFY(m_can_blit == true);

    ERHE_VERIFY(m_vertex_buffer_range.has_value());
    size_t byte_count = m_word_offset * sizeof(float);
    m_vertex_buffer_range.value().bytes_written(byte_count);
    m_vertex_buffer_range.value().close();
    m_can_blit = false;
}

void Tile_renderer::render(erhe::graphics::Render_command_encoder& render_encoder, const erhe::graphics::Render_pass& render_pass, erhe::math::Viewport viewport)
{
    if (!m_vertex_buffer_range.has_value()) {
        return;
    }
    if (m_index_count == 0) {
        release_vertex_buffer_range();
        return;
    }

    erhe::graphics::Scoped_debug_group pass_scope{
        render_encoder.get_command_buffer(),
        "Tile_renderer::render()"
    };

    erhe::graphics::Render_pipeline* pipeline_ptr = m_pipeline.get_pipeline_for(
        render_pass.get_descriptor(),
        &erhe::graphics::Color_blend_state::color_blend_premultiplied,
        &m_shader_stages,
        &m_vertex_input,
        &m_vertex_format
    );
    if (pipeline_ptr == nullptr) {
        release_vertex_buffer_range();
        return;
    }

    const std::shared_ptr<erhe::graphics::Texture>& terrain = terrain_texture(m_drawn_terrain_scale);
    ERHE_VERIFY(terrain);

    // All textures enter the heap before it is bound
    m_texture_heap->reset_heap(render_encoder.get_command_buffer());
    static_cast<void>(m_texture_heap->allocate(m_tileset_texture.get(), &m_nearest_sampler));
    static_cast<void>(m_texture_heap->allocate(terrain.get(), &m_nearest_sampler));

    erhe::graphics::Ring_buffer_range& vertex_buffer_range = m_vertex_buffer_range.value();
    const glm::mat4 clip_from_window = erhe::math::create_orthographic(
        static_cast<float>(viewport.x), static_cast<float>(viewport.width),
        static_cast<float>(viewport.height), static_cast<float>(viewport.y), // y goes down
        0.0f,
        1.0f
    );
    using erhe::graphics::as_span;
    using erhe::graphics::write;

    erhe::graphics::Buffer* vertex_buffer = vertex_buffer_range.get_buffer()->get_buffer();

    render_encoder.set_bind_group_layout(&m_bind_group_layout);
    render_encoder.set_render_pipeline(*pipeline_ptr);
    render_encoder.set_viewport_rect(viewport.x, viewport.y, viewport.width, viewport.height);
    render_encoder.set_scissor_rect(viewport.x, viewport.y, viewport.width, viewport.height);
    render_encoder.set_index_buffer(m_index_buffer.get());
    render_encoder.set_vertex_buffer(vertex_buffer, vertex_buffer_range.get_byte_start_offset_in_buffer(), 0);

    m_texture_heap->bind(render_encoder);

    // One draw for each run of quads that sample the same texture
    for (const Run& run : m_runs) {
        const erhe::graphics::Texture* const texture = (run.texture == Tile_texture::terrain) ? terrain.get() : m_tileset_texture.get();
        const uint64_t handle = m_texture_heap->get_shader_handle(texture, &m_nearest_sampler);

        erhe::graphics::Ring_buffer_range projection_buffer_range = m_projection_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, m_projection_block.get_size_bytes());
        const std::span<std::byte>        projection_gpu_data     = projection_buffer_range.get_span();
        write(projection_gpu_data, m_u_clip_from_window_offset, as_span(clip_from_window));
        write(projection_gpu_data, m_u_texture_offset,          as_span(handle));
        projection_buffer_range.bytes_written(m_u_clip_from_window_size + m_u_texture_size);
        projection_buffer_range.close();
        m_projection_buffer.bind(render_encoder, projection_buffer_range);

        render_encoder.draw_indexed_primitives(
            m_pipeline.data.input_assembly.primitive_topology,
            run.quad_count * per_quad_index_count,
            erhe::dataformat::Format::format_32_scalar_uint,
            run.first_quad * per_quad_index_count * index_stride
        );
        projection_buffer_range.release();
    }

    m_texture_heap->unbind(render_encoder.get_command_buffer());

    release_vertex_buffer_range();
}

void Tile_renderer::release_vertex_buffer_range()
{
    m_vertex_buffer_range.value().release();
    m_vertex_buffer_range.reset();
}

void Tile_renderer::set_unit_images(const Unit_images unit_images)
{
    m_unit_images = unit_images;
}

void Tile_renderer::prepare_unit_icons(erhe::graphics::Command_buffer& command_buffer)
{
    if (m_unit_images == Unit_images::icons) {
        // The unit card is the largest image of the touch interface; its rows have the half size
        const float zoom = (get_ui_mode() == Ui_mode::touch) ? std::ceil(dp(60.0f) / static_cast<float>(Tile_shape::height)) : static_cast<float>(get_image_texel_size(usual_image_scale));
        m_window_icons.prepare(command_buffer, zoom); // does nothing for the same size
    }
}

auto Tile_renderer::get_svg_icons() const -> const Svg_icons&
{
    return m_svg_icons;
}

auto Tile_renderer::get_window_icons() const -> const Window_icons&
{
    return m_window_icons;
}

auto Tile_renderer::get_image_size(const int image_scale) -> ImVec2
{
    const int texel_size = get_image_texel_size(image_scale);
    return ImVec2{static_cast<float>(Tile_shape::full_width * texel_size), static_cast<float>(Tile_shape::height * texel_size)};
}

auto Tile_renderer::tile_image(
    const std::shared_ptr<erhe::graphics::Texture>& texture,
    const int                                       texels_per_texel,
    const Pixel_coordinate&                         texel,
    const int                                       image_scale,
    const char* const                               debug_label
) -> bool
{
    const ImVec2    size = get_image_size(image_scale);
    const glm::vec2 texture_size = glm::vec2{texture->get_width(), texture->get_height()} / static_cast<float>(texels_per_texel);
    const glm::vec2 uv0 = glm::vec2{texel.x, texel.y} / texture_size;
    const glm::vec2 uv1 = uv0 + (glm::vec2{Tile_shape::full_width, Tile_shape::height} / texture_size);
    return m_imgui_renderer.image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = texture,
            .width             = static_cast<int>(size.x),
            .height            = static_cast<int>(size.y),
            .uv0               = uv0,
            .uv1               = uv1,
            .debug_label       = debug_label
        }
    );
}

auto Tile_renderer::icon_image(const Tile_unit& unit, const int image_scale) -> bool
{
    const std::shared_ptr<erhe::graphics::Texture>& texture = m_window_icons.get_texture();
    const ImVec2      size = get_image_size(image_scale);
    const Window_icon half = m_window_icons.get_icon(unit.place, Icon_size::half);
    const Window_icon icon = (static_cast<int>(size.x) <= half.size.x) ? half : m_window_icons.get_icon(unit.place, Icon_size::full);
    const glm::vec2   texture_size{texture->get_width(), texture->get_height()};
    return m_imgui_renderer.image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = texture,
            .width             = static_cast<int>(size.x),
            .height            = static_cast<int>(size.y),
            .uv0               = glm::vec2{icon.position} / texture_size,
            .uv1               = glm::vec2{icon.position + icon.size} / texture_size,
            .tint_color        = get_player_color(unit.player),
            .filter            = erhe::graphics::Filter::linear,
            .debug_label       = "Tile_renderer::icon_image()"
        }
    );
}

void Tile_renderer::draw_unit_image(const int place, const glm::vec2 center, const float height)
{
    draw_unit_place(place, center, height, glm::vec4{1.0f, 1.0f, 1.0f, 1.0f}, get_unit_shape(static_cast<unit_tile_t>(s_single_unit_tile_offset + place)), 1.0f);
}

void Tile_renderer::draw_unit_tile(const unit_tile_t unit_tile, const glm::vec2 center, const float height, const float opacity)
{
    const std::optional<Tile_unit> unit = get_tile_unit(unit_tile);
    draw_unit_place(
        unit.has_value() ? unit.value().place : -1,
        center,
        height,
        unit.has_value() ? get_player_color(unit.value().player) : glm::vec4{1.0f, 1.0f, 1.0f, 1.0f},
        get_unit_shape(unit_tile),
        opacity
    );
}

// The icon of the place in the color, or when there is none the texels of the tileset, which have their color
void Tile_renderer::draw_unit_place(const int place, const glm::vec2 center, const float height, const glm::vec4& color, const Pixel_coordinate texel, const float opacity)
{
    const std::shared_ptr<erhe::graphics::Texture>& icons   = m_window_icons.get_texture();
    const bool                                      is_icon = (place >= 0) && (m_unit_images == Unit_images::icons) && icons && m_svg_icons.has_unit(place);
    const std::shared_ptr<erhe::graphics::Texture>& texture = is_icon ? icons : m_tileset_texture;
    const bool             is_half = is_icon && (get_ui_mode() == Ui_mode::touch) && (height <= static_cast<float>(m_window_icons.get_icon(place, Icon_size::half).size.y));
    const Window_icon      icon    = is_icon ? m_window_icons.get_icon(place, is_half ? Icon_size::half : Icon_size::full) : Window_icon{};
    const glm::vec2        position    {is_icon ? icon.position : glm::ivec2{texel.x, texel.y}};
    const glm::vec2        source_size {is_icon ? icon.size     : glm::ivec2{Tile_shape::full_width, Tile_shape::height}};
    const glm::vec2        texture_size{texture->get_width(), texture->get_height()};
    const float            fit         = height / source_size.y;
    const float            scale       = is_icon ? fit : std::max(1.0f, std::floor(fit)); // texels stay even
    const glm::vec2        size        = glm::round(scale * source_size);
    ImGui::SetCursorScreenPos(ImVec2{std::round(center.x - (0.5f * size.x)), std::round(center.y - (0.5f * size.y))});
    m_imgui_renderer.image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = texture,
            .width             = static_cast<int>(size.x),
            .height            = static_cast<int>(size.y),
            .uv0               = position / texture_size,
            .uv1               = (position + source_size) / texture_size,
            .tint_color        = is_icon ? glm::vec4{glm::vec3{color}, opacity * color.w} : glm::vec4{1.0f, 1.0f, 1.0f, opacity},
            .filter            = is_icon ? erhe::graphics::Filter::linear : erhe::graphics::Filter::nearest,
            .debug_label       = "Tile_renderer::draw_unit_image()"
        }
    );
}

constexpr float tile_cover = 1.07f; // the steps in the edge of a tile stay outside of the hexagon that it fills

// With the scale of the set that the map would use at this size
void Tile_renderer::draw_terrain(const terrain_tile_t terrain_tile, const std::span<const ImVec2> corners, const glm::vec2 center, const float height, const glm::vec4& tint)
{
    const int scale = get_terrain_level(m_terrain_scales, std::max(1.0f, tile_cover * height / static_cast<float>(Tile_shape::height)));
    draw_tile(terrain_texture(scale), scale, get_terrain_shape(terrain_tile), corners, center, height, tint);
}

void Tile_renderer::draw_city(const unit_tile_t unit_tile, const std::span<const ImVec2> corners, const glm::vec2 center, const float height, const glm::vec4& tint)
{
    draw_tile(m_tileset_texture, 1, get_unit_shape(unit_tile), corners, center, height, tint);
}

void Tile_renderer::draw_tile(
    const std::shared_ptr<erhe::graphics::Texture>& texture,
    const int                                       texels_per_texel,
    const Pixel_coordinate&                         texel,
    const std::span<const ImVec2>                   corners,
    const glm::vec2                                 center,
    const float                                     height,
    const glm::vec4&                                tint
)
{
    const float     zoom        {tile_cover * height / static_cast<float>(Tile_shape::height)};
    const glm::vec2 tile_size   {Tile_shape::full_width, Tile_shape::height};
    const glm::vec2 texture_size{glm::vec2{texture->get_width(), texture->get_height()} / static_cast<float>(texels_per_texel)};
    const glm::vec2 uv0         {glm::vec2{texel.x, texel.y} / texture_size};
    const glm::vec2 size        {glm::round(zoom * tile_size)};
    const glm::vec2 corner      {glm::round(center - (0.5f * size))};
    const bool      is_sharp    {zoom >= (2.0f * static_cast<float>(texels_per_texel))}; // large texels, as those of a set with one scale
    m_imgui_renderer.image_polygon(
        corners,
        ImVec2{corner.x, corner.y},
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = texture,
            .width             = static_cast<int>(size.x),
            .height            = static_cast<int>(size.y),
            .uv0               = uv0,
            .uv1               = uv0 + (tile_size / texture_size),
            .tint_color        = tint,
            .filter            = is_sharp ? erhe::graphics::Filter::nearest : erhe::graphics::Filter::linear,
            .debug_label       = "Tile_renderer::draw_tile()"
        }
    );
}

auto Tile_renderer::terrain_image(const terrain_tile_t terrain_tile, const int image_scale) -> bool
{
    // The smallest scale whose tile has the pixels of the image, else the top one
    const int texel_size = get_image_texel_size(image_scale);
    int       scale      = m_terrain_scales.back();
    for (const int candidate : m_terrain_scales) {
        if (candidate >= texel_size) {
            scale = candidate;
            break;
        }
    }
    return tile_image(terrain_texture(scale), scale, get_terrain_shape(terrain_tile), image_scale, "Tile_renderer::terrain_image()");
}

auto Tile_renderer::unit_image(const unit_tile_t unit_tile, const int image_scale) -> bool
{
    if ((m_unit_images == Unit_images::icons) && m_window_icons.get_texture()) {
        const std::optional<Tile_unit> unit = get_tile_unit(unit_tile);
        if (unit.has_value() && m_svg_icons.has_unit(unit.value().place)) {
            return icon_image(unit.value(), image_scale);
        }
    }
    return tile_image(m_tileset_texture, 1, get_unit_shape(unit_tile), image_scale, "Tile_renderer::unit_image()");
}

void Tile_renderer::show_texture()
{
    m_imgui_renderer.image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = m_tileset_texture,
            .width             = m_tileset_texture->get_width(),
            .height            = m_tileset_texture->get_height(),
            .uv0               = glm::vec2{0.0f, 0.0f},
            .uv1               = glm::vec2{1.0f, 1.0f},
            .debug_label       = "Tile_renderer::show_texture()"
        }
    );
}

void Tile_renderer::make_terrain_type_combo(const Tiles& tiles, const char* label, terrain_t& value)
{
    const Terrain_type& preview_terrain = tiles.get_terrain_type(value);
    const char* const   preview_value   = preview_terrain.name.c_str();

    ImGui::SetNextItemWidth(scaled(100.0f));
    if (ImGui::BeginCombo(label, preview_value, ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_HeightLarge)) {
        const terrain_t end = static_cast<unit_t>(tiles.get_terrain_type_count());
        for (terrain_t i = 0; i < end; i++) {
            terrain_tile_t      terrain_tile = tiles.get_terrain_tile_from_terrain(i);
            const Terrain_type& terrain_type = tiles.get_terrain_type(i);
            ImGui::PushID(i);
            bool is_selected = (value == i);
            if (terrain_image(terrain_tile, 1)) {
                value = i;
            }
            ImGui::SameLine();
            if (ImGui::Selectable(terrain_type.name.c_str(), is_selected)) {
                value = i;
            }

            // Set the initial focus when opening the combo (scrolling + keyboard navigation focus)
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
}

void Tile_renderer::make_unit_type_combo(const Tiles& tiles, const char* label, unit_t& value, const int player)
{
    const Unit_type&  preview_unit  = tiles.get_unit_type(value);
    const char* const preview_value = preview_unit.name.c_str();

    ImGui::SetNextItemWidth(scaled(100.0f));
    if (ImGui::BeginCombo(label, preview_value, ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_HeightLarge)) {
        const unit_t end = static_cast<unit_t>(tiles.get_unit_type_count());
        for (unit_t i = 0; i < end; i++) {
            unit_tile_t      unit_tile = get_single_unit_tile(player, i);
            const Unit_type& unit_type = tiles.get_unit_type(i);
            ImGui::PushID(i);
            bool is_selected = (value == i);
            if (unit_image(unit_tile, 1)) {
                value = i;
            }
            ImGui::SameLine();
            if (ImGui::Selectable(unit_type.name.c_str(), is_selected)) {
                value = i;
            }

            // Set the initial focus when opening the combo (scrolling + keyboard navigation focus)
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
}

} // namespace power_deluxe
