#pragma once

#include "power_deluxe.hpp"
#include "coordinate.hpp"
#include "edge_triangles.hpp"
#include "map_icons.hpp"
#include "map_projection.hpp"
#include "pixel_lookup.hpp"
#include "svg_icons.hpp"
#include "tile_shape.hpp"
#include "types.hpp"
#include "view_settings_store.hpp"
#include "zoom_renderer.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_imgui/windows/framebuffer_window.hpp"
#include "erhe_window/gesture_recognizer.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::commands {
    class Commands;
}
namespace erhe::graphics {
    class Command_buffer;
    class Device;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}
namespace erhe::renderer {
    class Text_renderer;
}
namespace erhe::window {
    class Context_window;
}

namespace power_deluxe {

class Map;
class Map_window;
class Tile_renderer;
class Touch_ui;
enum class Tile_texture : unsigned int;
class Tile_unit;
class Unit_tile_layer;

class Map_scroll_command final : public erhe::commands::Command
{
public:
    Map_scroll_command(
        erhe::commands::Commands& commands,
        Map_window&               map_window,
        std::string_view          name,
        float                     dx,
        float                     dy
    );
    auto try_call() -> bool override;

private:
    Map_window& m_map_window;
    glm::vec2   m_offset;
};

class Map_free_zoom_command final : public erhe::commands::Command
{
public:
    Map_free_zoom_command(erhe::commands::Commands& commands, Map_window& map_window);
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Map_window& m_map_window;
};

class Map_mouse_scroll_command final : public erhe::commands::Command
{
public:
    Map_mouse_scroll_command(erhe::commands::Commands& commands, Map_window& map_window);

    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Map_window& m_map_window;
};

class Map_zoom_command : public erhe::commands::Command
{
public:
    Map_zoom_command(erhe::commands::Commands& commands, Map_window& map_window, std::string_view name, float scale);
    auto try_call() -> bool override;

private:
    Map_window& m_map_window;
    float       m_scale{1.0f};
};

class Map_grid_cycle_command : public erhe::commands::Command
{
public:
    Map_grid_cycle_command(erhe::commands::Commands& commands, Map_window& map_window);

    auto try_call() -> bool override;

private:
    Map_window& m_map_window;
};

enum class Map_marker_shape : unsigned int {
    corners = 0,
    dot,
    edge // one side of the hex
};

// Drawn over the units
class Map_marker
{
public:
    Tile_coordinate  position;
    Map_marker_shape shape{Map_marker_shape::corners};
    uint32_t         color{0xffffffffu}; // 0xAABBGGRR
    direction_t      side {direction_north}; // of an edge
};

// A hex whose terrain is drawn with a tint
class Tinted_hex
{
public:
    Tile_coordinate position;
    uint32_t        tint{0}; // linear 0xAABBGGRR, premultiplied
};

// An image of the tileset over the map, or a rectangle of one color, at a fractional place and with an opacity
class Map_sprite
{
public:
    Tile_coordinate  position;
    glm::vec2        texel_offset{0.0f, 0.0f}; // from the place of a tile at the position
    Pixel_coordinate shape;                    // in the tileset
    glm::ivec2       size        {Tile_shape::full_width, Tile_shape::height};
    float            opacity     {1.0f};
    uint32_t         fill        {0};          // 0xAABBGGRR of a rectangle, with an alpha of 0xff; 0 is the image
    float            scale       {1.0f};       // of the image, from its top left corner; 1 or 0.5 for a unit
    unit_tile_t      unit_tile   {0};          // of an image of a unit, which can be an icon then
    std::optional<Marker_icon> marker;         // drawn from markers.svg in the color of fill; only with marker icons
};

// A text over the sprites, in the resolution of the window
class Map_label
{
public:
    Tile_coordinate position;
    glm::vec2       texel_top{0.0f, 0.0f}; // the middle of its upper edge, from the place of a tile at the position
    std::string     text;
};

// Where something is on the map, also between two hexes
class Map_place
{
public:
    Tile_coordinate position;
    glm::vec2       texel_offset{0.0f, 0.0f};
};

enum class Shift_key : unsigned int {
    released = 0,
    pressed
};

// What the map is pointed at with
enum class Map_pointer : unsigned int {
    mouse = 0,
    fingers // the map takes the fingers on it, as gestures (doc/power_deluxe.md "The map under fingers")
};

enum class Tap_use : unsigned int {
    none = 0,
    taken
};

// The card of a long press: the hex, and the place of the card in the window of the application
class Map_card
{
public:
    Tile_coordinate position;
    glm::vec2       corner{0.0f, 0.0f};
    glm::vec2       size  {0.0f, 0.0f};
};

class Map_window : public erhe::imgui::Framebuffer_window
{
public:
    // For a click of the left or the right button on a hex; a drag is no click
    using Click_handler   = std::function<void(Tile_coordinate position, erhe::window::Mouse_button button)>;
    using Hover_handler   = std::function<void(std::optional<Tile_coordinate> position)>;  // when the hex under the pointer changes
    using Shift_handler   = std::function<void(Shift_key shift_key)>; // when the key changes while no text is entered; released when the window is hidden
    using Tap_handler     = std::function<auto(Tile_coordinate position, int tap_count) -> Tap_use>; // of a finger; 2 is the second tap of a double tap
    using Card_handler    = std::function<void(Tile_coordinate position)>; // draws the ImGui content of the card of a hex

    Map_window(
        erhe::commands::Commands&       commands,
        erhe::graphics::Device&         graphics_device,
        erhe::imgui::Imgui_renderer&    imgui_renderer,
        erhe::imgui::Imgui_windows&     imgui_windows,
        erhe::renderer::Text_renderer&  text_renderer,
        Tile_renderer&                  tile_renderer,
        erhe::window::Context_window&   context_window,
        Map_pointer                     pointer,
        erhe::graphics::Command_buffer& init_command_buffer
    );

    // Implements Framebuffer_window
    [[nodiscard]] auto get_size(glm::vec2 available_size) const -> glm::vec2 override;

    void update_render_pass() override;

    // Implements Imgui_window
    void imgui               ()                     override; // overrides Framebuffer_window
    auto flags               () -> ImGuiWindowFlags override;
    void on_begin            ()                     override;
    void on_end              ()                     override;
    void hidden              ()                     override;
    [[nodiscard]] auto want_keyboard_events() const -> bool       override;
    [[nodiscard]] auto want_mouse_events   () const -> bool       override;
    [[nodiscard]] auto want_finger_events  () const -> bool       override;
    [[nodiscard]] auto is_available        () const -> bool       override; // not while a page covers it

    // Public API
    void set_touch_ui     (const Touch_ui& touch_ui); // the map has its place there from now on
    void close_card       (); // of a long press, when it is open
    void set_map          (const Map* map, const Unit_tile_layer* unit_tiles = nullptr); // without a map the window is empty
    void set_markers      (std::span<const Map_marker> markers);
    void set_marks        (std::span<const Map_sprite> marks);   // under the sprites
    void set_tinted_hexes (std::span<const Tinted_hex> hexes); // the terrain under the units
    void set_labels       (std::span<const Map_label> labels);
    void set_sprites      (std::span<const Map_sprite> sprites);
    void set_unit_images  (Unit_images unit_images);
    void set_pointed_place(const std::optional<Map_place>& place); // the triangles at the edges of the window point to it
    void set_click_handler  (Click_handler handler);
    void set_hover_handler  (Hover_handler handler);
    void set_shift_handler  (Shift_handler handler);
    void set_tap_handler    (Tap_handler handler); // a double tap zooms unless its second tap is taken
    void set_card_handler   (Card_handler handler); // without one a long press does nothing

    // Of the fingers that ImGui left to the application
    void on_gesture(const erhe::window::Gesture& gesture);

    // Commands
    void scroll                (glm::vec2 delta);
    void scroll_tiles          (glm::vec2 delta);
    void grid_cycle            ();
    void set_grid              (Grid_display grid); // as stored in the view settings
    [[nodiscard]] auto get_grid() const -> Grid_display;

    void scroll_to    (Tile_coordinate center_tile);
    void show_tile    (Tile_coordinate tile); // scrolls only when the hex is not in view

    // The center of a hex in the window of the application; empty when it is not in view
    [[nodiscard]] auto get_tile_center(Tile_coordinate tile) const -> std::optional<glm::vec2>;
    void hover        (glm::vec2 window_position);
    void render       (erhe::graphics::Command_buffer& command_buffer);
    void blit         (Tile_texture texture, Pixel_coordinate shape, Tile_coordinate tile_location, uint32_t color = 0xffffffff) const; // at every copy
    void print        (std::string_view text, Tile_coordinate tile_location, uint32_t color = 0xffffffff) const;

    // The hex in the center of the window
    [[nodiscard]] auto get_center_tile   () const -> Tile_coordinate;
    // At the edges of the content, from its top left; empty without a pointed place
    [[nodiscard]] auto get_edge_triangles() const -> std::optional<Edge_triangles>;

    [[nodiscard]] auto wrap         (Tile_coordinate in) const -> Tile_coordinate;
    [[nodiscard]] auto wrap_center  (Tile_coordinate in) const -> Tile_coordinate;
    [[nodiscard]] auto pixel_to_tile(Pixel_coordinate pixel_coordinate) const -> Tile_coordinate;
    void scale_zoom   (float scale); // of a key; keeps the center of the window in place
    void zoom_pointer (float scale); // of the wheel; keeps what is under the pointer in place
    void set_zoom     (float zoom); // at most get_max_zoom(), as every zoom of the map
    void set_first_zoom(float mouse_zoom); // of a game: the given one with a mouse, by the scale of the display with fingers
    void set_view     (Tile_coordinate center_tile, float zoom, glm::vec2 pixel_offset); // for a script

    auto tile_image   (terrain_tile_t terrain, int scale = 1) -> bool;
    [[nodiscard]] auto tile_position(Tile_coordinate coordinate) const -> glm::vec2; // the top left of its image in the content, y down

    [[nodiscard]] auto get_hover_window_position() const -> std::optional<glm::vec2>       { return m_hover_window_position; }
    [[nodiscard]] auto get_hover_tile_position  () const -> std::optional<Tile_coordinate> { return m_hover_tile_position; }
    [[nodiscard]] auto get_card     () const -> std::optional<Map_card>; // with a size of 0 while its hex is not in view
    [[nodiscard]] auto get_icons() const -> const Map_icons& { return m_icons; }
    [[nodiscard]] auto uses_marker_icons() const -> bool; // the markers and the hover marker are vector images
    [[nodiscard]] auto get_terrain_scale() const -> int { return m_terrain_scale; } // of the last frame drawn
    [[nodiscard]] auto get_hover_terrain_tile   () const -> std::optional<terrain_tile_t>;
    [[nodiscard]] auto get_zoom                 () const -> float     { return m_projection.get_zoom(); }
    [[nodiscard]] auto get_content_position     () const -> glm::vec2 { return glm::vec2{m_content_rect_x, m_content_rect_y}; }
    [[nodiscard]] auto get_content_size         () const -> glm::vec2 { return glm::vec2{m_content_rect_width, m_content_rect_height}; }

private:
    [[nodiscard]] auto get_tile_corner (Tile_coordinate tile) const -> glm::ivec2; // in texels of m_projection; the copy in the center

    // Calls f with the texels of the corner of each copy of a tile in view: a map smaller than the window shows its hexes more than once
    template <typename F> void for_each_copy(Tile_coordinate tile, int margin_in_tiles, const F& f) const;
    [[nodiscard]] auto get_max_copy_count() const -> std::size_t; // of a tile, without a margin

    [[nodiscard]] auto find_tile_center(Tile_coordinate tile) const -> glm::vec2;  // in the content, from its top left

    void handle_mouse();
    void set_shift   (Shift_key shift_key);
    void set_hover_tile(std::optional<Tile_coordinate> position);
    [[nodiscard]] auto is_in_content(glm::vec2 content_position) const -> bool;
    void on_tap      (const erhe::window::Gesture& gesture);
    void on_move     (const erhe::window::Gesture& gesture); // a drag or a pinch
    void open_card   (glm::vec2 content_position);
    void draw_card   ();
    void draw_markers();
    void draw_edge_triangles() const;
    void draw_labels        () const;
    void draw_edge    (const Map_marker& marker, Pixel_coordinate corners) const; // at every copy
    void blit_texels  (Tile_texture texture, Pixel_coordinate shape, glm::ivec2 position, uint32_t color) const; // position in texels of m_texel_texture
    void render_texels(erhe::graphics::Command_buffer& command_buffer);
    void render_zoomed(erhe::graphics::Command_buffer& command_buffer);
    void add_sprite_marker(const Map_sprite& sprite); // of Map_sprite::marker
    void add_quads    (std::span<const Map_sprite> sprites);
    void add_icon     (const Tile_unit& unit, glm::vec2 texel_position, float scale, float opacity);
    void add_icons    (); // of the units that are tiles
    void add_marker_icons();  // over the units, in place of the markers of the tileset
    void add_marker_icon (Tile_coordinate position, Marker_icon marker, Marker_layer layer, uint32_t color); // at every copy

    [[nodiscard]] auto get_max_zoom() const -> float;
    [[nodiscard]] auto limit_zoom(float zoom) const -> float;

    [[nodiscard]] auto find_icon(unit_tile_t unit_tile) const -> std::optional<Tile_unit>; // empty when the image of the tileset is drawn

    // Commands
    erhe::renderer::Text_renderer& m_text_renderer;
    Tile_renderer&                 m_tile_renderer;
    erhe::window::Context_window&  m_context_window;
    Map_pointer                    m_pointer;
    const Touch_ui*                m_touch_ui{nullptr}; // nullptr on the desktop

    std::optional<glm::vec2>       m_hover_window_position;
    std::optional<Tile_coordinate> m_hover_tile_position;
    glm::vec2                      m_hover_tile_center{0.0f, 0.0f}; // in the content, of the copy under the pointer

    Map_free_zoom_command         m_free_zoom_command;
    Map_mouse_scroll_command      m_mouse_scroll_command;
    Map_scroll_command            m_scroll_left_command;
    Map_scroll_command            m_scroll_right_command;
    Map_scroll_command            m_scroll_up_command;
    Map_scroll_command            m_scroll_down_command;
    Map_zoom_command              m_zoom_in_command;
    Map_zoom_command              m_zoom_out_command;
    Map_grid_cycle_command        m_grid_cycle_command;

    const Map*                    m_map         {nullptr};
    const Unit_tile_layer*        m_unit_tiles  {nullptr}; // null: no units are drawn
    Pixel_lookup                  m_pixel_lookup;
    int                           m_grid        {0}; // 2
    Map_projection                m_projection;

    // The map in view with m_terrain_scale pixels for each texel; has the size for any zoom, so a zoom step does not remake it
    std::shared_ptr<erhe::graphics::Texture>     m_texel_texture;
    int                                          m_terrain_scale{1};
    std::unique_ptr<erhe::graphics::Render_pass> m_texel_render_pass;
    Zoom_renderer                 m_zoom_renderer;
    Map_icons                     m_icons;
    Unit_images                   m_unit_images{Unit_images::tileset};
    std::vector<Zoom_quad>        m_sprite_quads; // of one frame

    std::vector<Map_marker>       m_markers;
    std::vector<Tinted_hex>       m_tinted_hexes;
    std::vector<Map_sprite>       m_marks;
    std::vector<Map_label>        m_labels;
    std::vector<Map_sprite>       m_sprites;
    std::optional<Map_place>      m_pointed_place;
    Click_handler                 m_click_handler;
    Hover_handler                 m_hover_handler;
    Shift_handler                 m_shift_handler;
    Tap_handler                   m_tap_handler;
    Card_handler                  m_card_handler;
    std::optional<Map_card>       m_card;            // its hex is the hovered one while no mouse hovers
    float                         m_card_height{0.0f}; // of the last frame drawn
    Map_projection                m_view_before_move;  // that a canceled gesture brings back
    bool                          m_is_moved{false};   // by a drag or a pinch that began on the map
    Shift_key                     m_shift_key{Shift_key::released};

    bool                          m_is_hovered    {false};
    bool                          m_is_popup_open {false};
    bool                          m_owns_mouse    {false}; // a button went down over the map and is still down
};

} // namespace power_deluxe
