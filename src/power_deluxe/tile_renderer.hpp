#pragma once

#include "coordinate.hpp"
#include "terrain_set_watcher.hpp"
#include "texture_util.hpp"
#include "types.hpp"
#include "tile_shape.hpp"
#include "svg_icons.hpp"
#include "unit_type.hpp"
#include "window_icons.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_math/viewport.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <array>
#include <optional>
#include <span>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace erhe::graphics{
    class Buffer;
    class Command_buffer;
    class Render_pass;
    class Sampler;
    class Shader_resource;
    class Shader_stages;
    class Texture;
    class Texture_heap;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}

namespace power_deluxe {

class Tiles;

// What an image of one unit shows
class Tile_unit
{
public:
    int player{0};
    int place {0}; // in the unit tiles: the type, or the stealth_version of it
};

// The texture that a quad of the map samples
enum class Tile_texture : unsigned int {
    tileset = 0, // units, extras, explosions, fog, markers
    terrain      // the terrain of the set in use
};

// A directory of res/power_deluxe/tilesets with a readable tileset.json
class Terrain_set_entry
{
public:
    std::string directory; // the name of the set in View_settings::tile_set
    std::string name;      // shown in the menu
};

class Tile_renderer
{
public:
    Tile_renderer(
        erhe::graphics::Device&         graphics_device,
        erhe::graphics::Command_buffer& init_command_buffer,
        erhe::imgui::Imgui_renderer&    imgui_renderer
    ); // with the set "classic"
    ~Tile_renderer() noexcept;

    // Public API
    [[nodiscard]] auto tileset_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&;
    [[nodiscard]] auto terrain_texture(int scale) const -> const std::shared_ptr<erhe::graphics::Texture>&; // of the set in use; nullptr for a scale it has not
    [[nodiscard]] auto terrain_set_name() const -> const std::string&;
    [[nodiscard]] auto get_terrain_scales() const -> std::span<const int>; // of the set in use, ascending from 1

    [[nodiscard]] auto get_terrain_sets() const -> const std::vector<Terrain_set_entry>&; // found at the start, by directory name

    [[nodiscard]] auto get_terrain_reload_count() const -> int; // how often saved images were loaded again

    // The set changes in apply_requested_terrain_set() at the start of the next frame (doc/power_deluxe.md "Drawing the map")
    void request_terrain_set(const std::string& name);
    [[nodiscard]] auto has_requested_terrain_set() const -> bool;
    auto apply_requested_terrain_set(erhe::graphics::Command_buffer& command_buffer) -> bool; // true when a set was loaded, also again after its images were saved

    [[nodiscard]] auto get_multi_unit_tile  (std::array<int, Battle_type::bit_count> battle_type_players) const -> unit_tile_t;
    [[nodiscard]] auto get_single_unit_tile (int player, unit_t unit) const -> unit_tile_t; // in its normal mode
    [[nodiscard]] auto get_single_unit_tile (const Tiles& tiles, int player, unit_t unit, Unit_mode mode) const -> unit_tile_t;
    [[nodiscard]] auto get_tile_unit        (unit_tile_t unit_tile) const -> std::optional<Tile_unit>; // the reverse; empty for other tiles
    [[nodiscard]] auto get_player_color     (int player) const -> glm::vec4; // the main color of the units of the player, from the tileset
    [[nodiscard]] auto get_special_unit_tile(int special_unit_tile_index) const -> unit_tile_t;

    [[nodiscard]] auto get_terrain_shape (terrain_tile_t terrain) const -> Pixel_coordinate;
    [[nodiscard]] auto get_unit_shape    (unit_tile_t unit) const -> Pixel_coordinate;
    [[nodiscard]] auto get_terrain_shapes() const -> const std::vector<Pixel_coordinate>&;
    [[nodiscard]] auto get_unit_shapes   () const -> const std::vector<Pixel_coordinate>&;
    [[nodiscard]] auto get_extra_shape   (int extra) const -> Pixel_coordinate;

    [[nodiscard]] auto get_explosion_shape(int frame) const -> Pixel_coordinate; // two tiles wide and high

    // Images in the windows; image_scale: ui_scale.hpp
    void set_unit_images   (Unit_images unit_images);
    void draw_unit_image   (int place, glm::vec2 center, float height); // of the first player, in the current ImGui window, at screen pixels
    void draw_unit_tile    (unit_tile_t unit_tile, glm::vec2 center, float height, float opacity = 1.0f); // the same of one unit, in the color of its player
    // These fill a hexagon of this height
    void draw_terrain(terrain_tile_t terrain_tile, std::span<const ImVec2> corners, glm::vec2 center, float height, const glm::vec4& tint);
    void draw_city   (unit_tile_t    unit_tile,    std::span<const ImVec2> corners, glm::vec2 center, float height, const glm::vec4& tint);
    void prepare_unit_icons(erhe::graphics::Command_buffer& command_buffer); // outside of a render pass, before the windows are drawn
    [[nodiscard]] auto get_svg_icons   () const -> const Svg_icons&;
    [[nodiscard]] auto get_window_icons() const -> const Window_icons&;
    [[nodiscard]] static auto get_image_size(int image_scale) -> ImVec2;
    auto terrain_image(terrain_tile_t terrain_tile, int image_scale) -> bool;
    auto unit_image   (unit_tile_t    unit_tile,    int image_scale) -> bool;
    void show_texture ();
    void make_terrain_type_combo(const Tiles& tiles, const char* label, terrain_t& value);
    void make_unit_type_combo   (const Tiles& tiles, const char* label, unit_t& value, int player = 0);

    void blit(
        int      src_x,
        int      src_y,
        int      width,
        int      height,
        float    dst_x0,
        float    dst_y0,
        float    dst_x1,
        float    dst_y1,
        uint32_t color
    );

    // Like blit(), with the position of a terrain image in texels (the terrain rows of the sheet); samples the terrain texture
    void blit_terrain(
        int      src_x,
        int      src_y,
        int      width,
        int      height,
        float    dst_x0,
        float    dst_y0,
        float    dst_x1,
        float    dst_y1,
        uint32_t color
    );

    // Outside of a render pass; blit_terrain() samples the terrain of this scale
    void begin    (erhe::graphics::Command_buffer& command_buffer, std::size_t tile_count, int terrain_scale);
    void end      ();

    void render   (erhe::graphics::Render_command_encoder& render_encoder, const erhe::graphics::Render_pass& render_pass, erhe::math::Viewport viewport);

private:
    void draw_unit_place(int place, glm::vec2 center, float height, const glm::vec4& color, Pixel_coordinate texel, float opacity); // no icon for a place of -1
    void draw_tile(
        const std::shared_ptr<erhe::graphics::Texture>& texture,
        int                                             texels_per_texel,
        const Pixel_coordinate&                         texel,
        std::span<const ImVec2>                         corners,
        glm::vec2                                       center,
        float                                           height,
        const glm::vec4&                                tint
    );
    auto tile_image(
        const std::shared_ptr<erhe::graphics::Texture>& texture,
        int                                             texels_per_texel,
        const Pixel_coordinate&                         texel,
        int                                             image_scale,
        const char*                                     debug_label
    ) -> bool;
    // Loads res/power_deluxe/tilesets/<name>/; a name with no readable set gives "classic". Outside of a render pass.
    void load_terrain_set     (erhe::graphics::Command_buffer& command_buffer, const std::string& name);
    auto reload_saved_terrain_set(erhe::graphics::Command_buffer& command_buffer) -> bool; // images that can not be read change nothing
    auto load_terrain_textures(erhe::graphics::Command_buffer& command_buffer, const std::string& name) -> bool;
    void scan_terrain_sets    ();
    void write_quad(
        Tile_texture                                    which,
        const erhe::graphics::Texture&                  texture,
        int                                             texels_per_texel,
        int src_x, int src_y, int width, int height,
        float dst_x0, float dst_y0, float dst_x1, float dst_y1,
        uint32_t                                        color
    );
    auto icon_image(const Tile_unit& unit, int image_scale) -> bool;
    void reserve_index_buffer(erhe::graphics::Command_buffer& command_buffer, std::size_t quad_count);
    void release_vertex_buffer_range(); // the frame's quads, drawn or not; the next begin() needs it released

    [[nodiscard]] auto make_prototype(erhe::graphics::Device& graphics_device) const -> erhe::graphics::Shader_stages_prototype;
    [[nodiscard]] auto make_program  (erhe::graphics::Shader_stages_prototype&& prototype) const -> erhe::graphics::Shader_stages;

    erhe::graphics::Device&      m_graphics_device;
    erhe::imgui::Imgui_renderer& m_imgui_renderer;

    std::span<float>    m_gpu_float_data;
    std::span<uint32_t> m_gpu_uint_data;
    size_t              m_word_offset{0};
    bool                m_can_blit   {false};
    size_t              m_tile_blit_count{0};
    size_t              m_reserved_tile_count{0};

    static constexpr size_t player_color_shade_count = 4;
    struct Player_unit_colors
    {
        std::array<glm::vec4, player_color_shade_count> shades;
    };
    std::vector<Player_unit_colors> m_players_colors;

    void compose_tileset_texture(erhe::graphics::Command_buffer& command_buffer);
    void compose_multiple_unit_tile
    (
        Image&                                  scratch,
        const std::vector<Player_unit_colors>&  players_colors,
        std::array<int, Battle_type::bit_count> players,
        int                                     y0
    );

    erhe::graphics::Fragment_outputs          m_fragment_outputs;
    erhe::dataformat::Vertex_format           m_vertex_format;
    std::unique_ptr<erhe::graphics::Buffer>   m_index_buffer; // for m_index_quad_capacity quads
    std::size_t                               m_index_quad_capacity{0};
    erhe::graphics::Sampler                   m_nearest_sampler;
    erhe::graphics::Shader_resource           m_projection_block;
    erhe::graphics::Shader_resource*          m_clip_from_window;
    erhe::graphics::Shader_resource*          m_texture_handle;
    erhe::graphics::Bind_group_layout         m_bind_group_layout;

    size_t                                    m_u_clip_from_window_size  {0};
    size_t                                    m_u_clip_from_window_offset{0};
    size_t                                    m_u_texture_size           {0};
    size_t                                    m_u_texture_offset         {0};
    erhe::graphics::Shader_stages             m_shader_stages;
    std::shared_ptr<erhe::graphics::Texture>  m_tileset_texture;
    Image                                     m_tileset_image;
    std::unique_ptr<erhe::graphics::Texture_heap> m_texture_heap; // has the tileset and the terrain texture of the scale that is drawn

    // The terrain of the set in use, a texture for each scale (doc/power_deluxe.md "Drawing the map")
    std::string                                       m_terrain_set_name;
    std::map<int, std::shared_ptr<erhe::graphics::Texture>> m_terrain_textures;
    std::vector<int>                                  m_terrain_scales;
    std::vector<Terrain_set_entry>                    m_terrain_sets;
    std::optional<std::string>                        m_requested_terrain_set;
    Terrain_set_watcher                               m_terrain_set_watcher;
    int                                               m_terrain_reload_count{0};
    int                                               m_drawn_terrain_scale{1}; // of the quads since begin()

    // The quads of one frame in order, as runs that sample the same texture
    class Run
    {
    public:
        Tile_texture texture;
        std::size_t  first_quad;
        std::size_t  quad_count;
    };
    std::vector<Run>                                  m_runs;

    erhe::graphics::Ring_buffer_client        m_vertex_buffer;
    erhe::graphics::Ring_buffer_client        m_projection_buffer;
    erhe::graphics::Vertex_input_state        m_vertex_input;
    erhe::graphics::Base_render_pipeline      m_pipeline;

    static constexpr int usual_image_scale = 2; // the one that most windows use
    Svg_icons                                 m_svg_icons;
    Window_icons                              m_window_icons; // the map has its own, Map_icons
    Unit_images                               m_unit_images{Unit_images::tileset};

    std::optional<erhe::graphics::Ring_buffer_range> m_vertex_buffer_range;
    size_t                                           m_index_count        {0};

    // Tile layout:
    // - 8 * 7 : terrain group tiles 8 x 8, 7 groups
    // -     2 : extra tiles 8 x 2 (edge x 6, grid x 2, brush size x 4, extra x 4)
    // -     7 : base terrain tiles 8 x 7
    // - 2 * 2 : explosion tiles 4 x 2, double width and height
    // -     2 : multiplayer tiles 6 x 2
    // - unit tiles 8 x 8
    std::vector<Pixel_coordinate> m_terrain_shapes;
    std::vector<Pixel_coordinate> m_multiplayer_shapes;
    std::vector<Pixel_coordinate> m_unit_shapes;
    std::vector<Pixel_coordinate> m_extra_shapes;
    std::vector<Pixel_coordinate> m_explosion_shapes;

    static constexpr int s_special_unit_tile_count  = 8;
    static constexpr int s_single_unit_tile_count   = max_player_count * Unit_group::width * Unit_group::height;
    static constexpr int s_multiple_unit_tile_count =
        (max_player_count + 1) * // air
        (max_player_count + 1) * // ground
        (max_player_count + 1) * // sea
        (max_player_count + 1);  // underwater
    static constexpr int s_special_unit_tile_offset  = 0;
    static constexpr int s_single_unit_tile_offset   = s_special_unit_tile_count;
    static constexpr int s_multiple_unit_tile_offset = s_single_unit_tile_offset + s_single_unit_tile_count;
    static constexpr int s_unit_tile_count           = s_multiple_unit_tile_count;
    static constexpr int s_unit_tile_height = (s_unit_tile_count + 7) / 8;
    static constexpr std::array<int, Battle_type::bit_count> s_multiple_unit_battle_type_multiplier
    {
        (max_player_count + 1) * (max_player_count + 1) * (max_player_count + 1), // air
        (max_player_count + 1) * (max_player_count + 1), // ground
        (max_player_count + 1), // sea
        1, // underwater
        0  // city
    };
};

} // namespace power_deluxe
