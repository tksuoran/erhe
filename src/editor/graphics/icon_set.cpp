#include "graphics/icon_set.hpp"
#include "editor_item_bits.hpp"
#include "app_context.hpp"
#include "content_library/content_library.hpp"

#include "brushes/brush_placement.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "scene/draw_mode_properties.hpp"
#include "scene/node_physics.hpp"

#include "erhe_scene/layout.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/skin.hpp"

#include <bit>

// From windows/IconsMaterialDesignIcons.h.
#define ICON_MDI_VECTOR_BEZIER "\xf3\xb0\xab\xa8" // U+F0AE8

namespace editor {

Icon_set::Icon_set(
    App_context&                 context,
    erhe::imgui::Imgui_renderer& imgui_renderer
)
    : m_context{context}
{
    material_design = imgui_renderer.material_design_font();
    custom_icons    = imgui_renderer.icon_font();

    icons.anim              = "\xee\xa8\x81";
    icons.skin              = "\xee\xa8\x82";
    icons.bone              = "\xee\xa8\x83";
    icons.brush_big         = "\xee\xa8\x84";
    icons.brush_small       = "\xee\xa8\x85";
    icons.brush_tool        = "\xee\xa8\x86";
    icons.camera            = "\xee\xa8\x87";
    icons.raytrace          = "\xee\xa8\x88";
    icons.directional_light = "\xee\xa8\x89";
    icons.drag              = "\xee\xa8\x8a";
    icons.file              = "\xee\xa8\x8b";
    icons.folder            = "\xee\xa8\x8c";
    icons.grid              = "\xee\xa8\x8d";
    icons.hud               = "\xee\xa8\x8f";
    icons.material          = "\xee\xa8\x90";
    icons.mesh              = "\xee\xa8\x91";
    icons.mouse_lmb         = "\xee\xa8\x98";
    icons.mouse_lmb_drag    = "\xee\xa8\x99";
    icons.mouse_mmb         = "\xee\xa8\x9a";
    icons.mouse_mmb_drag    = "\xee\xa8\x9b";
    icons.mouse_move        = "\xee\xa8\x9c";
    icons.mouse_rmb         = "\xee\xa8\x9d";
    icons.mouse_rmb_drag    = "\xee\xa8\x9e";
    icons.move              = "\xee\xa8\x9f";
    icons.node              = "\xee\xa8\xa0";
    icons.physics           = "\xee\xa8\xa1";
    icons.point_light       = "\xee\xa8\xa2";
    icons.pull              = "\xee\xa8\xa3";
    icons.push              = "\xee\xa8\xa4";
    icons.rotate            = "\xee\xa8\xa5";
    icons.scale             = "\xee\xa8\xa6";
    icons.scene             = "\xee\xa8\xa7";
    icons.select            = "\xee\xa8\xa8";
    icons.space_mouse       = "\xee\xa8\xa9";
    icons.space_mouse_lmb   = "\xee\xa8\xaa";
    icons.space_mouse_rmb   = "\xee\xa8\xab";
    icons.spot_light        = "\xee\xa8\xac";
    icons.texture           = "\xee\xa8\xad";
    icons.three_dots        = "\xee\xa8\xae";
    icons.vive              = "\xee\xa8\xaf";
    icons.vive_menu         = "\xee\xa8\xb0";
    icons.vive_trackpad     = "\xee\xa8\xb1";
    icons.vive_trigger      = "\xee\xa8\xb2";

    type_icons.resize(erhe::Item_type::index_count);
    type_icons[erhe::Item_type::index_scene               ] = { .code = icons.scene,       .color = glm::vec4{0.0f, 1.0f, 1.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_content_library_node] = { .code = icons.folder,      .color = glm::vec4{0.7f, 0.7f, 0.7f, 1.0f}};
    type_icons[editor::Editor_item_types::index_brush               ] = {
        .code = icons.brush_small,
        .color = glm::vec4{0.7f, 0.8f, 0.9f, 1.0f}
    };
    type_icons[erhe::Item_type::index_material            ] = { .code = icons.material};   // .color = glm::vec4{1.0f, 0.1f, 0.1f, 1.0f}};
    type_icons[erhe::Item_type::index_xformable           ] = { .code = icons.node};       // .color = glm::vec4{0.7f, 0.8f, 0.9f, 1.0f}};
    type_icons[erhe::Item_type::index_mesh                ] = { .code = icons.mesh,        .color = glm::vec4{0.6f, 1.0f, 0.6f, 1.0f}};
    type_icons[erhe::Item_type::index_skin                ] = { .code = icons.skin,        .color = glm::vec4{1.0f, 0.5f, 0.5f, 1.0f}};
    type_icons[erhe::Item_type::index_animation           ] = { .code = icons.anim,        .color = glm::vec4{1.0f, 0.5f, 1.0f, 1.0f}};
    type_icons[erhe::Item_type::index_animation_sequence  ] = { .code = icons.anim,        .color = glm::vec4{0.6f, 0.8f, 1.0f, 1.0f}};
    type_icons[erhe::Item_type::index_camera              ] = { .code = icons.camera};     // .color = glm::vec4{0.4f, 0.0f, 1.0f, 1.0f}};
    type_icons[erhe::Item_type::index_light               ] = { .code = icons.point_light};// .color = glm::vec4{1.0f, 0.8f, 0.5f, 1.0f}};
    type_icons[editor::Editor_item_types::index_joint               ] = { .code = icons.physics,     .color = glm::vec4{0.2f, 0.5f, 1.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_raytrace            ] = { .code = icons.raytrace,    .color = glm::vec4{0.5f, 0.5f, 0.5f, 1.0f}};
    type_icons[editor::Editor_item_types::index_grid                ] = { .code = icons.grid,        .color = glm::vec4{0.0f, 0.6f, 0.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_terrain             ] = { .code = icons.grid,        .color = glm::vec4{0.7f, 0.55f, 0.3f, 1.0f}};
    type_icons[erhe::Item_type::index_texture             ] = { .code = icons.texture,     .color = glm::vec4{0.5f, 0.8f, 1.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_graph_texture       ] = { .code = icons.texture,     .color = glm::vec4{0.5f, 0.8f, 1.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_folder        ] = { .code = icons.folder,      .color = glm::vec4{1.0f, 0.5f, 0.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_gltf     ] = { .code = icons.scene,       .color = glm::vec4{0.0f, 1.0f, 0.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_geogram  ] = { .code = icons.scene,       .color = glm::vec4{0.0f, 0.8f, 1.0f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_texture  ] = { .code = icons.texture,     .color = glm::vec4{0.8f, 0.8f, 0.8f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_usd      ] = { .code = icons.scene,       .color = glm::vec4{0.9f, 0.6f, 0.2f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_material_maker] = { .code = icons.material, .color = glm::vec4{1.0f, 0.8f, 0.3f, 1.0f}};
    type_icons[editor::Editor_item_types::index_asset_file_other    ] = { .code = icons.file,        .color = glm::vec4{0.5f, 0.5f, 0.5f, 1.0f}};
    type_icons[erhe::Item_type::index_physics_material      ] = { .code = icons.material, .color = glm::vec4{0.2f, 0.5f, 1.0f, 1.0f}};
    type_icons[erhe::Item_type::index_collision_filter      ] = { .code = icons.physics,  .color = glm::vec4{0.5f, 0.8f, 0.5f, 1.0f}};
    type_icons[erhe::Item_type::index_physics_joint_settings] = { .code = icons.physics,  .color = glm::vec4{1.0f, 0.8f, 0.2f, 1.0f}};
    type_icons[editor::Editor_item_types::index_style                 ] = { .code = icons.material, .color = glm::vec4{0.9f, 0.5f, 0.9f, 1.0f}};
    // Prim class levels (doc/erhe/usd_compatibility_design.md C5). get_item_icon()
    // takes the lowest set type bit that carries an icon, so a level's icon
    // is reached only when no more specific class of the prim has one: Scope
    // (bit 49) wins over Typed (bit 50), and every transformable prim shows
    // the node icon of the lower Xformable bit.
    type_icons[erhe::Item_type::index_scope                 ] = { .code = icons.folder,   .color = glm::vec4{0.6f, 0.7f, 0.8f, 1.0f}};
    type_icons[erhe::Item_type::index_typed                 ] = { .code = icons.file,     .color = glm::vec4{0.7f, 0.7f, 0.7f, 1.0f}};

    // The Hierarchy feature icons, in row order: one per attached value group
    // of a node (doc/erhe/property_system.md section 4.23), each drawn
    // while the node carries that group.
    m_feature_icons = {
        Feature_icon{
            .carries = &carries_node_physics,
            .icon    = Item_icon{.font = custom_icons, .code = icons.physics, .color = glm::vec4{0.2f, 0.5f, 1.0f, 1.0f}}
        },
        Feature_icon{
            .carries = &carries_brush_placement,
            .icon    = Item_icon{.font = custom_icons, .code = icons.brush_small, .color = glm::vec4{0.6f, 0.4f, 1.0f, 1.0f}}
        },
        Feature_icon{
            .carries = &erhe::scene::carries_layout,
            .icon    = Item_icon{.font = custom_icons, .code = icons.grid, .color = glm::vec4{0.5f, 0.8f, 0.5f, 1.0f}}
        },
        Feature_icon{
            .carries = &carries_draw_mode,
            .icon    = Item_icon{.font = custom_icons, .code = icons.texture, .color = glm::vec4{0.9f, 0.7f, 0.3f, 1.0f}}
        },
        Feature_icon{
            .carries = &carries_geometry_graph_mesh,
            .icon    = Item_icon{.font = custom_icons, .code = icons.mesh, .color = glm::vec4{0.7f, 0.5f, 1.0f, 1.0f}}
        }
    };
}

auto Icon_set::get_feature_icons() const -> const std::vector<Feature_icon>&
{
    return m_feature_icons;
}

void Icon_set::add_icons(const uint64_t item_type, const float size)
{
    using namespace erhe::utility;
    for (uint64_t bit_position = 0; bit_position < erhe::Item_type::index_count; ++ bit_position) {
        const uint64_t bit_mask = (uint64_t{1} << bit_position);
        if (test_bit_set(item_type, bit_mask)) {
            const auto& icon_opt = type_icons.at(bit_position);
            if (icon_opt.has_value()) {
                const auto& icon = icon_opt.value();
                glm::vec4 color = icon.color.has_value() ? icon.color.value() : glm::vec4{0.9f, 0.9f, 0.9f, 1.0f};
                if (icon.code != nullptr) {
                    draw_icon(icon.code, color, icon.font, size);
                }
            }
        }
    }
}

auto Icon_set::get_icon(const erhe::scene::Light_type type) const -> const char*
{
    switch (type) {
        //using enum erhe::scene::Light_type;
        case erhe::scene::Light_type::spot:        return icons.spot_light;
        case erhe::scene::Light_type::directional: return icons.directional_light;
        case erhe::scene::Light_type::point:       return icons.point_light;
        default: return {};
    }
}

auto Icon_set::get_icon_font_size() const -> float
{
    return
        m_context.imgui_renderer->get_imgui_settings().scale_factor *
        m_context.imgui_renderer->get_imgui_settings().icon_font_size;
}

auto Icon_set::get_icon_width(const Item_icon& icon) const -> float
{
    if (icon.code == nullptr) {
        return 0.0f;
    }
    ImFont* icon_font = (icon.font != nullptr) ? icon.font : m_context.imgui_renderer->icon_font();
    return icon_font->CalcTextSizeA(get_icon_font_size(), FLT_MAX, 0.0f, icon.code).x;
}

void Icon_set::draw_icon(const char* code, glm::vec4 color, ImFont* font, float size)
{
    if (code == nullptr) {
        return;
    }

    ImFont*     icon_font = (font != nullptr) ? font : m_context.imgui_renderer->icon_font();
    const float font_size = get_icon_font_size();

    ImGui::PushFont(icon_font, size == 0.0f ? font_size : size);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(code);
    ImGui::SameLine();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

auto Icon_set::icon_button(
    const uint32_t                 id,
    const char*                    code,
    ImFont* const                  font,
    const float                    size,
    const glm::vec4                color,
    const std::optional<glm::vec4> background_color
) const -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (code == nullptr) {
        return false;
    }

    ImFont*     icon_font = (font != nullptr) ? font : m_context.imgui_renderer->icon_font();
    const float font_size = get_icon_font_size();

    ImGui::PushID        (id);
    ImGui::PushFont      (icon_font, size == 0.0f ? font_size : size);
    if (background_color.has_value()) {
        ImGui::PushStyleColor(ImGuiCol_Button, background_color.value());
    }
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    const bool result = ImGui::Button(code);
    ImGui::SameLine     ();
    ImGui::PopStyleColor(background_color.has_value() ? 2 : 1);
    ImGui::PopFont      ();
    ImGui::SameLine     ();
    ImGui::PopID        ();
    return result;
}

auto Icon_set::get_item_icon(const std::shared_ptr<erhe::Item_base>& item) const -> Item_icon
{
    using namespace erhe::utility;

    Item_icon icon{};
    icon.font  = m_context.imgui_renderer->icon_font();
    icon.color = glm::vec4{0.8f, 0.8f, 0.8f, 1.0f}; // TODO  item->get_wireframe_color(); ?

    const uint64_t type_mask = item->get_type();

    // Visit only the set type bits, lowest first (same order as scanning all positions)
    for (uint64_t bits = type_mask; bits != 0u; bits = bits & (bits - 1u)) {
        const unsigned int bit_position = static_cast<unsigned int>(std::countr_zero(bits));
        if (bit_position >= type_icons.size()) {
            break;
        }
        const auto& icon_opt = type_icons[bit_position];
        if (icon_opt.has_value()) {
            const auto& type_icon = icon_opt.value();
            if (type_icon.font != nullptr) {
                icon.font = type_icon.font;
            }
            icon.code = type_icon.code;
            if (type_icon.color.has_value()) {
                icon.color = type_icon.color.value();
            }
            break;
        }
    }

    if (erhe::scene::is_bone(item)) {
        icon.code = icons.bone;
    }
    // The curve bit sits above the Xformable bit, so the lowest-bit rule would show the node icon.
    if (test_bit_set(type_mask, erhe::Item_type::curve)) {
        icon.font  = material_design;
        icon.code  = ICON_MDI_VECTOR_BEZIER;
        icon.color = glm::vec4{0.4f, 0.9f, 1.0f, 1.0f};
    }
    if (test_bit_set(type_mask, erhe::Item_type::material)) {
        const auto material = std::static_pointer_cast<erhe::primitive::Material>(item);
        icon.color      = glm::vec4{material->get_base_color(), 1.0f};
        icon.live_color_material = material.get();
        icon.code       = icons.material;
    }
    if (test_bit_set(type_mask, erhe::Item_type::light)) {
        const auto light = std::static_pointer_cast<erhe::scene::Light>(item);
        icon.color            = glm::vec4{light->get_color(), 1.0f};
        icon.live_color_light = light.get();
        switch (light->get_light_type()) {
            //using enum erhe::scene::Light_type;
            case erhe::scene::Light_type::spot:        icon.code = icons.spot_light; break;
            case erhe::scene::Light_type::directional: icon.code = icons.directional_light; break;
            case erhe::scene::Light_type::point:       icon.code = icons.point_light; break;
            default: break;
        }
    }

    return icon;
}

void Icon_set::item_icon(const std::shared_ptr<erhe::Item_base>& item, const float scale)
{
    static_cast<void>(scale);
    const Item_icon icon = get_item_icon(item);
    const glm::vec4 color =
        (icon.live_color_material != nullptr) ? glm::vec4{icon.live_color_material->get_base_color(), 1.0f} :
        (icon.live_color_light    != nullptr) ? glm::vec4{icon.live_color_light->get_color(), 1.0f} :
        icon.color;
    draw_icon(icon.code, color, icon.font);
}

}
