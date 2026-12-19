#include "map_window.hpp"

#include "hextiles_log.hpp"
#include "map.hpp"
#include "pixel_lookup.hpp"
#include "tile_renderer.hpp"
#include "texture_util.hpp"
#include "tile_shape.hpp"
#include "unit_tile_layer.hpp"

#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <utility>

namespace hextiles {

#pragma region commands
Map_free_zoom_command::Map_free_zoom_command(erhe::commands::Commands& commands, Map_window& map_window)
    : Command     {commands, "Map.hover"}
    , m_map_window{map_window}
{
}

auto Map_free_zoom_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    const auto  wheel = input.variant.vector2.relative_value;
    const float v = wheel.x + wheel.y;
    const float k = 0.1f;

    m_map_window.zoom_pointer(1.0f + v * k);
    return true;
}

Map_mouse_scroll_command::Map_mouse_scroll_command(erhe::commands::Commands& commands, Map_window& map_window)
    : Command     {commands, "Map.mouse_scroll"}
    , m_map_window{map_window}
{
}

auto Map_mouse_scroll_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        set_active();
    }

    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }

    //const auto window_position = context.view().to_window_top_left(context.get_vec2_absolute_value());
    //m_map_window.hover(
    //    window_position
    //);
    m_map_window.scroll(-input.variant.vector2.relative_value); // the map goes with the pointer
    return true;
}

void Map_mouse_scroll_command::try_ready()
{
    if (get_command_state() != erhe::commands::State::Inactive) {
        return;
    }

    set_ready();
}

Map_scroll_command::Map_scroll_command(
    erhe::commands::Commands& commands,
    Map_window&               map_window,
    const std::string_view    name,
    const float               dx,
    const float               dy
)
    : Command     {commands, name}
    , m_map_window{map_window}
    , m_offset    {dx, dy}
{
}

auto Map_scroll_command::try_call() -> bool
{
    m_map_window.scroll_tiles(m_offset);
    return true;
}

Map_zoom_command::Map_zoom_command(
    erhe::commands::Commands& commands,
    Map_window&               map_window,
    const std::string_view    name,
    const float               scale
)
    : Command     {commands, name}
    , m_map_window{map_window}
    , m_scale     {scale}
{
}

auto Map_zoom_command::try_call() -> bool
{
    m_map_window.scale_zoom(m_scale);
    return true;
}

Map_grid_cycle_command::Map_grid_cycle_command(
    erhe::commands::Commands& commands,
    Map_window&               map_window
)
    : Command     {commands, "Map.grid_cycle"}
    , m_map_window{map_window}
{
}

auto Map_grid_cycle_command::try_call() -> bool
{
    m_map_window.grid_cycle();
    return true;
}

#pragma endregion commands

Map_window::Map_window(
    erhe::commands::Commands&      commands,
    erhe::graphics::Device&        graphics_device,
    erhe::imgui::Imgui_renderer&   imgui_renderer,
    erhe::imgui::Imgui_windows&    imgui_windows,
    erhe::renderer::Text_renderer& text_renderer,
    Tile_renderer&                 tile_renderer
)
    : Framebuffer_window    {graphics_device, imgui_renderer, imgui_windows, "Map", erhe::utility::Debug_label{"map"}, "map"}
    , m_text_renderer       {text_renderer}
    , m_tile_renderer       {tile_renderer}
    , m_free_zoom_command   {commands, *this}
    , m_mouse_scroll_command{commands, *this}
    , m_scroll_left_command {commands, *this, "Map.scroll_left",  -4.0f,  0.0f }
    , m_scroll_right_command{commands, *this, "Map.scroll_right",  4.0f,  0.0f }
    , m_scroll_up_command   {commands, *this, "Map.scroll_up",     0.0f, -4.0f }
    , m_scroll_down_command {commands, *this, "Map.scroll_down",   0.0f,  4.0f }
    , m_zoom_in_command     {commands, *this, "Map.zoom_in",  0.5f}
    , m_zoom_out_command    {commands, *this, "Map.zoom_out", 2.0f}
    , m_grid_cycle_command  {commands, *this}
    , m_pixel_lookup        {load_tile_mask()}
    , m_zoom_renderer       {graphics_device, *tile_renderer.tileset_texture()}
    , m_unit_icons          {graphics_device, std::filesystem::path{"res"} / "hextiles" / "unit_icons"}
{
    commands.register_command(&m_free_zoom_command);
    commands.register_command(&m_mouse_scroll_command);
    commands.register_command(&m_scroll_left_command);
    commands.register_command(&m_scroll_right_command);
    commands.register_command(&m_scroll_up_command);
    commands.register_command(&m_scroll_down_command);
    commands.register_command(&m_zoom_in_command);
    commands.register_command(&m_zoom_out_command);
    commands.register_command(&m_grid_cycle_command);
    commands.bind_command_to_mouse_wheel(&m_free_zoom_command);
    commands.bind_command_to_mouse_drag (&m_mouse_scroll_command, erhe::window::Mouse_button_right, true);
    commands.bind_command_to_key(&m_scroll_up_command,    erhe::window::Key_w,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_scroll_left_command,  erhe::window::Key_a,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_scroll_down_command,  erhe::window::Key_s,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_scroll_right_command, erhe::window::Key_d,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_zoom_in_command,      erhe::window::Key_period, erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_zoom_out_command,     erhe::window::Key_comma,  erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_grid_cycle_command,   erhe::window::Key_g,      erhe::commands::Button_trigger::Button_released);

    hide_window();
}

void Map_window::update_render_pass()
{
    Framebuffer_window::update_render_pass();
    if (!m_texture) {
        return;
    }
    const glm::ivec2 window_size{m_texture->get_width(), m_texture->get_height()};
    if (m_texel_texture && (window_size == m_projection.get_window_size())) {
        return;
    }
    m_projection.set_window_size(window_size);

    using erhe::graphics::Image_usage_flag_bit_mask;
    const glm::ivec2 size = window_size + Map_projection::max_extra_texels;
    m_texel_render_pass.reset();
    m_texel_texture = std::make_shared<erhe::graphics::Texture>(
        m_graphics_device,
        erhe::graphics::Texture_create_info{
            .device      = m_graphics_device,
            .usage_mask  = Image_usage_flag_bit_mask::color_attachment | Image_usage_flag_bit_mask::sampled,
            .type        = erhe::graphics::Texture_type::texture_2d,
            .pixelformat = m_texture->get_pixelformat(), // sRGB: what is sampled is linear
            .width       = size.x,
            .height      = size.y,
            .debug_label = erhe::utility::Debug_label{"map texels"}
        }
    );
    erhe::graphics::Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = m_texel_texture.get();
    descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
    descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
    descriptor.color_attachments[0].usage_before  = Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.color_attachments[0].usage_after   = Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.render_target_width                = size.x;
    descriptor.render_target_height               = size.y;
    descriptor.debug_label                        = erhe::utility::Debug_label{"map texels"};
    m_texel_render_pass = std::make_unique<erhe::graphics::Render_pass>(m_graphics_device, descriptor);
}

void Map_window::imgui()
{
    update_render_pass();
    Framebuffer_window::imgui();
    const ImGuiIO& io = ImGui::GetIO();
    set_shift((io.KeyShift && !io.WantTextInput) ? Shift_key::pressed : Shift_key::released);
    if (m_texture) {
        handle_mouse();
        draw_labels();
        draw_edge_triangles();
    }
}

void Map_window::set_shift(const Shift_key shift_key)
{
    if (shift_key == m_shift_key) {
        return;
    }
    m_shift_key = shift_key;
    if (m_shift_handler) {
        m_shift_handler(shift_key);
    }
}

void Map_window::handle_mouse()
{
    const ImGuiIO& io = ImGui::GetIO();
    if ((m_map == nullptr) || !ImGui::IsItemHovered()) {
        m_hover_window_position.reset();
        set_hover_tile(std::nullopt);
        return;
    }
    hover(io.MousePos);
    if (m_tooltip_handler && m_hover_tile_position.has_value() && !ImGui::IsAnyMouseDown()) {
        m_tooltip_handler(m_hover_tile_position.value(), m_hover_tile_center + get_content_position(), Tile_shape::center_y * m_projection.get_zoom());
    }
    if (!m_click_handler || !m_hover_tile_position.has_value()) {
        return;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_click_handler(m_hover_tile_position.value(), erhe::window::Mouse_button_left);
    }
    // A drag of the right button scrolls the map
    const float drag_distance_squared = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right];
    const bool  is_drag               = drag_distance_squared > (io.MouseDragThreshold * io.MouseDragThreshold);
    if (m_owns_mouse && !is_drag && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        m_click_handler(m_hover_tile_position.value(), erhe::window::Mouse_button_right);
    }
}

auto Map_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNavInputs;
}

void Map_window::on_begin()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
}

void Map_window::on_end()
{
    ImGui::PopStyleVar();
    m_is_hovered = ImGui::IsWindowHovered();
    if (m_is_hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        m_owns_mouse = true;
    }
    if (!ImGui::IsAnyMouseDown()) {
        m_owns_mouse = false;
    }
    m_is_popup_open = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    if (m_is_popup_open) {
        ImGui::SetNextFrameWantCaptureKeyboard(true); // ImGui itself asks for the keys for modal popups only
    }
}

void Map_window::hidden()
{
    m_is_hovered = false;
    m_owns_mouse = false;
    m_hover_window_position.reset();
    set_hover_tile(std::nullopt);
    set_shift(Shift_key::released);
}

auto Map_window::want_keyboard_events() const -> bool
{
    return !m_is_popup_open;
}

auto Map_window::want_mouse_events() const -> bool
{
    return m_is_hovered || m_owns_mouse;
}

auto Map_window::mouse_scroll_try_ready() const -> bool
{
    return m_is_hovered;
}

void Map_window::scroll(const glm::vec2 delta)
{
    m_projection.scroll(delta);
}

void Map_window::scroll_tiles(glm::vec2 delta)
{
    scroll(m_projection.get_zoom() * delta * glm::vec2{Tile_shape::interleave_width, Tile_shape::height});
}

void Map_window::grid_cycle()
{
    m_grid = m_grid + 1;
    if (m_grid > 2) {
        m_grid = 0;
    }
}

void Map_window::scroll_to(const Tile_coordinate center_tile)
{
    m_projection.scroll_to(center_tile);
}

void Map_window::show_tile(const Tile_coordinate tile)
{
    if ((m_map == nullptr) || !m_texture) {
        scroll_to(tile);
        return;
    }
    constexpr float margin_in_tiles = 2.0f;
    const glm::vec2 margin = margin_in_tiles * m_projection.get_zoom() * glm::vec2{Tile_shape::full_width, Tile_shape::height};
    const glm::vec2 center = find_tile_center(tile);
    const bool      is_in_view =
        (center.x >= margin.x) && (center.x < (static_cast<float>(m_texture->get_width ()) - margin.x)) &&
        (center.y >= margin.y) && (center.y < (static_cast<float>(m_texture->get_height()) - margin.y));
    if (!is_in_view) {
        scroll_to(tile);
    }
}

auto Map_window::find_tile_center(const Tile_coordinate tile) const -> glm::vec2
{
    return tile_position(tile) + (m_projection.get_zoom() * glm::vec2{Tile_shape::center_x, Tile_shape::center_y});
}

auto Map_window::get_tile_center(const Tile_coordinate tile) const -> std::optional<glm::vec2>
{
    if ((m_map == nullptr) || !m_texture) {
        return std::nullopt;
    }
    const glm::vec2 center = find_tile_center(tile);
    if (
        (center.x < 0.0f) || (center.x >= static_cast<float>(m_texture->get_width ())) ||
        (center.y < 0.0f) || (center.y >= static_cast<float>(m_texture->get_height()))
    ) {
        return std::nullopt;
    }
    return center + glm::vec2{m_content_rect_x, m_content_rect_y};
}

void Map_window::set_markers(const std::span<const Map_marker> markers)
{
    m_markers.assign(markers.begin(), markers.end());
}

void Map_window::set_sprites(const std::span<const Map_sprite> sprites)
{
    m_sprites.assign(sprites.begin(), sprites.end());
}

void Map_window::set_marks(const std::span<const Map_sprite> marks)
{
    m_marks.assign(marks.begin(), marks.end());
}

void Map_window::set_unit_images(const Unit_images unit_images)
{
    m_unit_images = unit_images;
}

auto Map_window::get_icon_zoom() const -> float
{
    return (m_unit_images == Unit_images::icons) ? m_unit_icons.get_render_zoom() : 0.0f;
}

auto Map_window::find_icon(const unit_tile_t unit_tile) const -> std::optional<Tile_unit>
{
    if (m_unit_images == Unit_images::tileset) {
        return std::nullopt;
    }
    const std::optional<Tile_unit> unit = m_tile_renderer.get_tile_unit(unit_tile);
    return (unit.has_value() && m_unit_icons.has_icon(unit.value().place)) ? unit : std::nullopt;
}

void Map_window::set_labels(const std::span<const Map_label> labels)
{
    m_labels.assign(labels.begin(), labels.end());
}

void Map_window::set_pointed_place(const std::optional<Map_place>& place)
{
    m_pointed_place = place;
}

auto Map_window::get_center_tile() const -> Tile_coordinate
{
    const glm::vec2 center = m_projection.get_window_center();
    return pixel_to_tile(Pixel_coordinate{static_cast<pixel_t>(center.x), static_cast<pixel_t>(center.y)});
}

auto Map_window::get_edge_triangles() const -> std::optional<Edge_triangles>
{
    if (!m_pointed_place.has_value() || (m_map == nullptr) || !m_texture) {
        return std::nullopt;
    }
    const float     zoom = m_projection.get_zoom();
    const glm::vec2 map_size = zoom * glm::vec2{m_map->width() * Tile_shape::interleave_width, m_map->height() * Tile_shape::height};
    return place_edge_triangles(
        glm::vec2{m_projection.get_window_size()},
        find_tile_center(m_pointed_place.value().position) + (zoom * m_pointed_place.value().texel_offset),
        map_size
    );
}

void Map_window::draw_labels() const
{
    constexpr float font_texels       = 6.0f;
    constexpr float largest_font      = 22.0f;
    constexpr float smallest_font     = 9.0f; // in pixels: smaller ones can not be read
    constexpr ImU32 text_color        = IM_COL32(255, 255, 255, 255);
    constexpr ImU32 outline_color     = IM_COL32(0, 0, 0, 255);
    const float     font_size         = std::min(std::round(font_texels * m_projection.get_zoom()), largest_font);
    if ((m_map == nullptr) || (font_size < smallest_font)) {
        return;
    }
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    ImFont* const     font      = ImGui::GetFont();
    const float       outline   = std::max(1.0f, std::round(0.08f * font_size));
    for (const Map_label& label : m_labels) {
        const char* const text = label.text.c_str();
        const ImVec2      size = font->CalcTextSizeA(font_size, std::numeric_limits<float>::max(), 0.0f, text);
        for_each_copy(
            label.position, 1,
            [&](const glm::ivec2 corner) -> void {
                const glm::vec2 top = get_content_position() + m_projection.texel_to_window(glm::vec2{corner} + label.texel_top);
                const ImVec2    place{std::round(top.x - (0.5f * size.x)), std::round(top.y)};
                for (const ImVec2 offset : {ImVec2{-outline, 0.0f}, ImVec2{outline, 0.0f}, ImVec2{0.0f, -outline}, ImVec2{0.0f, outline}}) {
                    draw_list->AddText(font, font_size, ImVec2{place.x + offset.x, place.y + offset.y}, outline_color, text);
                }
                draw_list->AddText(font, font_size, place, text_color, text);
            }
        );
    }
}

void Map_window::draw_edge_triangles() const
{
    constexpr ImU32                     fill_color    = IM_COL32(255, 224, 0, 255);
    constexpr ImU32                     outline_color = IM_COL32(0, 0, 0, 255);
    const std::optional<Edge_triangles> triangles     = get_edge_triangles();
    if (!triangles.has_value()) {
        return;
    }
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    for (const Edge_triangle& triangle : triangles.value()) {
        std::array<ImVec2, 3> corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const glm::vec2 corner = get_content_position() + triangle.corners[i];
            corners[i] = ImVec2{corner.x, corner.y};
        }
        draw_list->AddTriangleFilled(corners[0], corners[1], corners[2], fill_color);
        draw_list->AddTriangle      (corners[0], corners[1], corners[2], outline_color);
    }
}

void Map_window::set_click_handler(Click_handler handler)
{
    m_click_handler = std::move(handler);
}

void Map_window::set_shift_handler(Shift_handler handler)
{
    m_shift_handler = std::move(handler);
}

void Map_window::set_hover_handler(Hover_handler handler)
{
    m_hover_handler = std::move(handler);
}

void Map_window::set_tooltip_handler(Tooltip_handler handler)
{
    m_tooltip_handler = std::move(handler);
}

void Map_window::draw_markers()
{
    constexpr uint32_t hover_color = 0xffffffffu;

    const std::vector<Pixel_coordinate>& shapes  = m_tile_renderer.get_unit_shapes();
    const Pixel_coordinate               corners = shapes[m_tile_renderer.get_special_unit_tile(Special_unit_tiles::corner_marker)];
    const Pixel_coordinate               dot     = shapes[m_tile_renderer.get_special_unit_tile(Special_unit_tiles::dot_marker)];
    for (const Map_marker& marker : m_markers) {
        if (marker.shape == Map_marker_shape::edge) {
            draw_edge(marker, corners);
            continue;
        }
        blit((marker.shape == Map_marker_shape::dot) ? dot : corners, marker.position, marker.color);
    }
    if (m_hover_tile_position.has_value()) {
        blit(corners, m_hover_tile_position.value(), hover_color);
    }
}

// The upper and the lower half of each side of the corner marker are four edges; the other two are one of its texels, stretched
void Map_window::draw_edge(const Map_marker& marker, const Pixel_coordinate corners) const
{
    constexpr int    side_width = 3; // of the slanted sides in the tile
    constexpr int    right      = Tile_shape::full_width - side_width;
    constexpr int    bottom     = Tile_shape::height - 1;
    const bool       is_flat  = (marker.side == direction_north) || (marker.side == direction_south);
    const bool       is_right = (marker.side == direction_north_east) || (marker.side == direction_south_east);
    const bool       is_lower = (marker.side == direction_south_east) || (marker.side == direction_south_west);
    const glm::ivec2 source = is_flat ? glm::ivec2{side_width - 1, 0} : glm::ivec2{is_right ? right : 0, is_lower ? Tile_shape::center_y : 0};
    const glm::ivec2 size   = is_flat ? glm::ivec2{1, 1} : glm::ivec2{side_width, Tile_shape::center_y};
    const glm::ivec2 place  = is_flat ? glm::ivec2{side_width, (marker.side == direction_north) ? 0 : bottom} : source;
    const glm::ivec2 extent = is_flat ? glm::ivec2{Tile_shape::full_width - (2 * side_width), 1} : size;
    const glm::ivec2 origin = m_projection.get_texels_in_view().position;
    for_each_copy(
        marker.position, 0,
        [&](const glm::ivec2 corner) -> void {
            const glm::vec2 first{corner - origin + place};
            const glm::vec2 last = first + glm::vec2{extent};
            m_tile_renderer.blit(corners.x + source.x, corners.y + source.y, size.x, size.y, first.x, first.y, last.x, last.y, marker.color);
        }
    );
}

auto Map_window::get_size(glm::vec2 available_size) const -> glm::vec2
{
    return available_size;
}

auto Map_window::wrap(Tile_coordinate in) const -> Tile_coordinate
{
    return m_map->wrap(in);
}

auto Map_window::wrap_center(Tile_coordinate in) const -> Tile_coordinate
{
    return m_map->wrap_center(in);
}

auto Map_window::hit_tile(Tile_coordinate tile_coordinate) const -> bool
{
    return
        (tile_coordinate.x >= coordinate_t{0}) &&
        (tile_coordinate.y >= coordinate_t{0}) &&
        (tile_coordinate.x < m_map->width()) &&
        (tile_coordinate.y < m_map->height());
}

auto Map_window::pixel_to_tile(Pixel_coordinate pixel_coordinate) const -> Tile_coordinate
{
    if (m_map == nullptr) {
        return Tile_coordinate{0, 0};
    }

    return wrap(m_projection.pixel_to_tile(m_pixel_lookup, pixel_coordinate));
}

void Map_window::scale_zoom(const float scale)
{
    m_projection.zoom_at(get_key_zoom(m_projection.get_zoom(), scale), m_projection.get_window_center());
}

void Map_window::zoom_pointer(const float scale)
{
    m_projection.zoom_at(get_wheel_zoom(m_projection.get_zoom(), scale), m_hover_window_position.value_or(m_projection.get_window_center()));
}

void Map_window::set_zoom(const float zoom)
{
    m_projection.set_zoom(zoom);
}

void Map_window::set_view(const Tile_coordinate center_tile, const float zoom, const glm::vec2 pixel_offset)
{
    set_zoom(zoom);
    scroll_to(center_tile);
    scroll(pixel_offset);
}

auto Map_window::get_hover_terrain_tile() const -> std::optional<terrain_tile_t>
{
    if ((m_map == nullptr) || !m_hover_tile_position.has_value()) {
        return std::nullopt;
    }
    return m_map->get_terrain_tile(m_hover_tile_position.value());
}

// static constexpr const char* c_grid_mode_strings[] = {
//     "Off",
//     "Grid 1",
//     "Grid 2"
// };

auto Map_window::tile_image(terrain_tile_t terrain_tile, const int scale) -> bool
{
    const auto& terrain_shapes = m_tile_renderer.get_terrain_shapes();
    if (terrain_tile >= terrain_shapes.size()) {
        return false;
    }

    const auto&     texel           = terrain_shapes.at(terrain_tile);
    const auto&     tileset_texture = m_tile_renderer.tileset_texture();
    const glm::vec2 uv0{
        static_cast<float>(texel.x) / static_cast<float>(tileset_texture->get_width()),
        static_cast<float>(texel.y) / static_cast<float>(tileset_texture->get_height()),
    };
    const glm::vec2 uv1 = uv0 + glm::vec2{
        static_cast<float>(Tile_shape::full_width) / static_cast<float>(tileset_texture->get_width()),
        static_cast<float>(Tile_shape::height    ) / static_cast<float>(tileset_texture->get_height()),
    };

    return m_imgui_renderer.image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = tileset_texture,
            .width             = Tile_shape::full_width * scale,
            .height            = Tile_shape::height     * scale,
            .uv0               = uv0,
            .uv1               = uv1,
            .filter            = erhe::graphics::Filter::nearest,
            .mipmap_mode       = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .debug_label       = "Map_window::tile_image()"
        }
    );
}

void Map_window::set_map(const Map* map, const Unit_tile_layer* unit_tiles)
{
    m_map        = map;
    m_unit_tiles = unit_tiles;
    m_markers.clear();
    m_marks.clear();
    m_labels.clear();
    m_sprites.clear();
    m_pointed_place.reset();
    m_hover_window_position.reset();
    set_hover_tile(std::nullopt);
}

auto Map_window::get_tile_corner(const Tile_coordinate tile) const -> glm::ivec2
{
    return Map_projection::get_tile_corner(wrap_center(tile - m_projection.get_center_tile()));
}

template <typename F>
void Map_window::for_each_copy(const Tile_coordinate tile, const int margin_in_tiles, const F& f) const
{
    const Tile_range      tiles = m_projection.get_tiles_in_view();
    const Tile_coordinate first{
        static_cast<coordinate_t>(tiles.first.x - margin_in_tiles),
        static_cast<coordinate_t>(tiles.first.y - margin_in_tiles)
    };
    const Tile_coordinate from_first = wrap(tile - m_projection.get_center_tile() - first);
    for (int x = first.x + from_first.x; x <= tiles.last.x + margin_in_tiles; x += m_map->width()) {
        for (int y = first.y + from_first.y; y <= tiles.last.y + margin_in_tiles; y += m_map->height()) {
            f(Map_projection::get_tile_corner(Tile_coordinate{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)}));
        }
    }
}

auto Map_window::get_max_copy_count() const -> std::size_t
{
    const Tile_range tiles = m_projection.get_tiles_in_view();
    return
        static_cast<std::size_t>(((tiles.last.x - tiles.first.x) / m_map->width ()) + 1) *
        static_cast<std::size_t>(((tiles.last.y - tiles.first.y) / m_map->height()) + 1);
}

auto Map_window::tile_position(const Tile_coordinate absolute_tile) const -> glm::vec2
{
    return m_projection.texel_to_window(glm::vec2{get_tile_corner(absolute_tile)});
}

void Map_window::render(erhe::graphics::Command_buffer& command_buffer)
{
    if (!m_texture || !m_texel_texture) {
        return;
    }
    if (m_map != nullptr) {
        if (m_unit_images == Unit_images::icons) {
            m_unit_icons.prepare(command_buffer, m_projection.get_zoom());
        }
        render_texels(command_buffer);
    }
    render_zoomed(command_buffer);
}

void Map_window::render_texels(erhe::graphics::Command_buffer& command_buffer)
{
    const Pixel_coordinate               grid_shape     = m_tile_renderer.get_extra_shape(Extra_tiles::grid_offset + std::max(0, m_grid - 1));
    const std::vector<Pixel_coordinate>& terrain_shapes = m_tile_renderer.get_terrain_shapes();
    const std::vector<Pixel_coordinate>& unit_shapes    = m_tile_renderer.get_unit_shapes();
    const Tile_range                     tiles          = m_projection.get_tiles_in_view();
    const Texel_rectangle                texels         = m_projection.get_texels_in_view();
    const std::size_t                    tile_count     =
        static_cast<std::size_t>((tiles.last.x - tiles.first.x) + 1) *
        static_cast<std::size_t>((tiles.last.y - tiles.first.y) + 1);
    const std::size_t                    layer_count    = (m_grid > 0) ? 3 : 2; // terrain, unit, grid
    constexpr uint32_t                   white          = 0xffffffffu;
    constexpr uint32_t                   grid_color     = 0x44444444u;
    ERHE_VERIFY((texels.size.x <= m_texel_texture->get_width()) && (texels.size.y <= m_texel_texture->get_height()));

    m_tile_renderer.begin((layer_count * tile_count) + ((m_markers.size() + 1) * get_max_copy_count())); // and the hover marker
    for (int x = tiles.first.x; x <= tiles.last.x; ++x) {
        for (int y = tiles.first.y; y <= tiles.last.y; ++y) {
            const Tile_coordinate relative_tile{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)};
            const Tile_coordinate absolute_tile = wrap(m_projection.get_center_tile() + relative_tile);
            const glm::ivec2      position      = Map_projection::get_tile_corner(relative_tile) - texels.position;
            const unit_tile_t     unit_tile     = (m_unit_tiles != nullptr) ? m_unit_tiles->get_unit_tile(absolute_tile) : unit_tile_t{0};
            blit_texels(terrain_shapes[m_map->get_terrain_tile(absolute_tile)], position, white);
            if ((unit_tile != 0) && !find_icon(unit_tile).has_value()) {
                blit_texels(unit_shapes[unit_tile], position, white);
            }
            if (m_grid > 0) {
                blit_texels(grid_shape, position, grid_color);
            }
        }
    }
    draw_markers();
    m_tile_renderer.end();

    erhe::graphics::Render_command_encoder encoder = m_graphics_device.make_render_command_encoder(command_buffer);
    erhe::graphics::Scoped_render_pass     scoped_render_pass{*m_texel_render_pass.get(), command_buffer};
    m_tile_renderer.render(
        encoder,
        *m_texel_render_pass.get(),
        erhe::math::Viewport{0, 0, m_texel_texture->get_width(), m_texel_texture->get_height()}
    );
}

// The pixels of an icon are those of the window, so its place is rounded to them
void Map_window::add_icon(const Tile_unit& unit, const glm::vec2 texel_position, const float scale, const float opacity)
{
    const Unit_icon icon         = m_unit_icons.get_icon(unit.place, (scale < 1.0f) ? Icon_size::half : Icon_size::full);
    const glm::vec4 player_color = m_tile_renderer.get_player_color(unit.player);
    m_sprite_quads.push_back(
        Zoom_quad{
            .window_position = glm::round(m_projection.texel_to_window(texel_position)),
            .source_position = icon.position,
            .source_size     = icon.size,
            .opacity         = opacity,
            .scale           = 1.0f / m_unit_icons.get_render_zoom(),
            .tint            = glm::packUnorm4x8(glm::vec4{erhe::math::srgb_to_linear_rgb(glm::vec3{player_color}), 1.0f}),
            .texture         = Zoom_texture::icons
        }
    );
}

void Map_window::add_icons()
{
    if ((m_unit_images == Unit_images::tileset) || (m_unit_tiles == nullptr)) {
        return;
    }
    const Tile_range tiles = m_projection.get_tiles_in_view();
    for (int x = tiles.first.x; x <= tiles.last.x; ++x) {
        for (int y = tiles.first.y; y <= tiles.last.y; ++y) {
            const Tile_coordinate          relative_tile{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)};
            const std::optional<Tile_unit> unit = find_icon(m_unit_tiles->get_unit_tile(wrap(m_projection.get_center_tile() + relative_tile)));
            if (unit.has_value()) {
                add_icon(unit.value(), glm::vec2{Map_projection::get_tile_corner(relative_tile)}, 1.0f, 1.0f);
            }
        }
    }
    // The markers are in the texels of the map, under the icons: those of the hexes with icons come once more
    const std::vector<Pixel_coordinate>& shapes = m_tile_renderer.get_unit_shapes();
    for (const Map_marker& marker : m_markers) {
        if ((marker.shape == Map_marker_shape::edge) || !find_icon(m_unit_tiles->get_unit_tile(marker.position)).has_value()) {
            continue;
        }
        const bool             is_dot = marker.shape == Map_marker_shape::dot;
        const Pixel_coordinate shape  = shapes[m_tile_renderer.get_special_unit_tile(is_dot ? Special_unit_tiles::dot_marker : Special_unit_tiles::corner_marker)];
        for_each_copy(
            marker.position, 0,
            [&](const glm::ivec2 corner) -> void {
                m_sprite_quads.push_back(
                    Zoom_quad{
                        .window_position = m_projection.texel_to_window(glm::vec2{corner}),
                        .source_position = glm::ivec2{shape.x, shape.y},
                        .source_size     = glm::ivec2{Tile_shape::full_width, Tile_shape::height},
                        .tint            = marker.color
                    }
                );
            }
        );
    }
}

void Map_window::add_quads(const std::span<const Map_sprite> sprites)
{
    for (const Map_sprite& sprite : sprites) {
        const std::optional<Tile_unit> icon = find_icon(sprite.unit_tile);
        const int margin_in_tiles = 2 + static_cast<int>(std::max(
            std::abs(sprite.texel_offset.x) / static_cast<float>(Tile_shape::interleave_width),
            std::abs(sprite.texel_offset.y) / static_cast<float>(Tile_shape::height)
        ));
        for_each_copy(
            sprite.position,
            margin_in_tiles,
            [this, &sprite, &icon](const glm::ivec2 corner) -> void {
                if (icon.has_value()) {
                    add_icon(icon.value(), glm::vec2{corner} + sprite.texel_offset, sprite.scale, sprite.opacity);
                    return;
                }
                m_sprite_quads.push_back(
                    Zoom_quad{
                        .window_position = m_projection.texel_to_window(glm::vec2{corner} + sprite.texel_offset),
                        .source_position = glm::ivec2{sprite.shape.x, sprite.shape.y},
                        .source_size     = sprite.size,
                        .opacity         = sprite.opacity,
                        .fill            = sprite.fill,
                        .scale           = sprite.scale
                    }
                );
            }
        );
    }
}

void Map_window::render_zoomed(erhe::graphics::Command_buffer& command_buffer)
{
    erhe::graphics::Render_command_encoder encoder = m_graphics_device.make_render_command_encoder(command_buffer);
    erhe::graphics::Scoped_render_pass     scoped_render_pass{*m_render_pass.get(), command_buffer};
    if (m_map == nullptr) {
        return; // the render pass has cleared the window
    }

    m_sprite_quads.clear();
    add_icons();
    add_quads(m_marks);
    add_quads(m_sprites);
    const Texel_rectangle      texels = m_projection.get_texels_in_view();
    const erhe::math::Viewport viewport{0, 0, m_texture->get_width(), m_texture->get_height()};
    m_zoom_renderer.render(
        encoder,
        *m_render_pass.get(),
        viewport,
        m_projection.get_zoom(),
        *m_texel_texture,
        Zoom_quad{
            .window_position = m_projection.texel_to_window(glm::vec2{texels.position}),
            .source_position = glm::ivec2{0, 0},
            .source_size     = texels.size
        },
        m_sprite_quads,
        (m_unit_images == Unit_images::icons) ? m_unit_icons.get_texture() : nullptr
    );
    m_text_renderer.render(encoder, *m_render_pass.get(), viewport, false, 0, 1.0f);
}

void Map_window::blit_texels(const Pixel_coordinate shape, const glm::ivec2 position, const uint32_t color) const
{
    m_tile_renderer.blit(
        shape.x,
        shape.y,
        Tile_shape::full_width,
        Tile_shape::height,
        static_cast<float>(position.x),
        static_cast<float>(position.y),
        static_cast<float>(position.x + Tile_shape::full_width),
        static_cast<float>(position.y + Tile_shape::height),
        color
    );
}

void Map_window::blit(const Pixel_coordinate shape, const Tile_coordinate tile_location, const uint32_t color) const
{
    const glm::ivec2 origin = m_projection.get_texels_in_view().position;
    for_each_copy(tile_location, 0, [this, shape, origin, color](const glm::ivec2 corner) -> void { blit_texels(shape, corner - origin, color); });
}

void Map_window::print(const std::string_view text, const Tile_coordinate tile_location, const uint32_t color) const
{
    constexpr float z = -0.5f;

    // The y of the text renderer goes the way of the framebuffer
    const glm::vec2 center = find_tile_center(tile_location);
    const bool      is_y_down =
        m_graphics_device.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left;
    const glm::vec2 text_center{center.x, is_y_down ? center.y : (static_cast<float>(m_projection.get_window_size().y) - center.y)};
    m_text_renderer.print(glm::vec3{text_center - m_text_renderer.measure(text).half_size(), z}, color, text);
}

void Map_window::hover(glm::vec2 position_in_root)
{
    if (!is_window_visible() || (m_map == nullptr)) {
        return;
    }
    const glm::vec2 window_position = to_content(position_in_root);

    m_hover_window_position = window_position;

    Pixel_coordinate hover_pixel_position{
        static_cast<pixel_t>(window_position.x),
        static_cast<pixel_t>(window_position.y)
    };

    const Tile_coordinate tile   = m_projection.pixel_to_tile(m_pixel_lookup, hover_pixel_position);
    const glm::ivec2      corner = Map_projection::get_tile_corner(tile - m_projection.get_center_tile());
    m_hover_tile_center = m_projection.texel_to_window(glm::vec2{corner + glm::ivec2{Tile_shape::center_x, Tile_shape::center_y}});
    set_hover_tile(wrap(tile));
}

// The pointer is polled by the window system, so the change is found here
void Map_window::set_hover_tile(const std::optional<Tile_coordinate> position)
{
    if (position == m_hover_tile_position) {
        return;
    }
    m_hover_tile_position = position;
    if (m_hover_handler) {
        m_hover_handler(position);
    }
}

} // namespace hextiles
