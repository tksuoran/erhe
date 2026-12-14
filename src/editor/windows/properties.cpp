#include "windows/properties.hpp"
#include "tools/curve_tool.hpp"

#include "animation/animation_window.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_placement.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "content_library/brdf_slice.hpp"
#include "content_library/content_library.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "navigation/navigation_seeds.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "assets/navigation_item.hpp"
#   include "scene/scene_navigation.hpp"
#endif
#if defined(ERHE_USE_RECAST)
#   include "scene/navigation_build_job.hpp"
#endif
#include <algorithm>
#include <array>
#include "operations/compound_operation.hpp"
#include "operations/material_change_operation.hpp"
#include "operations/mesh_material_assign_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/curve_set_operation.hpp"
#include "operations/property_set_operation.hpp"

#include "app_scenes.hpp"
#include "preview/material_preview.hpp"
#include "rendertarget_mesh.hpp"
#include "scene/ik_properties.hpp"
#include "scene/joint.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_system.hpp"
#include "assets/prepared_status.hpp"
#include "assets/prepared_keys.hpp"
#include "erhe_asset_store/item_kind.hpp"
#include "erhe_file/file.hpp"
#include "tools/selection_tool.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape.hpp"
#include "level/level_kits.hpp"
#include "windows/config_ui.hpp"
#include "config/generated/lod_config_serialization.hpp"
#include "scene/generated/graph_bake_block_family.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/generated/graph_bake_format.hpp"
#include "config/generated/navigation_settings_serialization.hpp"
#include "windows/item_reference.hpp"

// Per-scene overrides (issues #239 / #240): the editor-global defaults type plus
// the reflection helpers (get_struct_info / get_fields) for each overridable
// config group, needed to instantiate add_config_section in scene_properties.
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/developer_config.hpp"
#include "config/generated/camera_controls_config_serialization.hpp"
#include "config/generated/grid_config_serialization.hpp"
#include "config/generated/physics_config_serialization.hpp"
#include "config/generated/shadow_frustum_fit_config_serialization.hpp"
#include "config/generated/sky_config_serialization.hpp"
#include "config/generated/wind_config_serialization.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_imgui/imgui_helpers.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/layout.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_physics/box3d_six_dof_classifier.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <limits>

#define ICON_MDI_AXIS_ARROW                               "\xf3\xb0\xb5\x89" // U+F0D49
#define ICON_MDI_AXIS_ARROW_LOCK                          "\xf3\xb0\xb5\x8a" // U+F0D4A
#define ICON_MDI_LOCK_OPEN                                "\xf3\xb0\x8c\xbf" // U+F033F
#define ICON_MDI_LOCK                                     "\xf3\xb0\x8c\xbe" // U+F033E
#define ICON_MDI_LOCK_OPEN_VARIANT_OUTLINE                "\xf3\xb0\xbf\x87" // U+F0FC7
#define ICON_MDI_LOCK_OUTLINE                             "\xf3\xb0\x8d\x81" // U+F0341

namespace editor {

Properties::Properties(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus,
    std::string_view             title,
    std::string_view             ini_label
)
    : Imgui_window{imgui_renderer, imgui_windows, title, ini_label}
    , m_context   {app_context}
    , m_dependency_rows{app_context}
    , m_kit_piece_editor{app_context}
    , m_kit_layout_editor{app_context}
    , m_floor_connection_rows{app_context}
{
    // Below the Rest Rotation row of a bone's "IK" group
    // (doc/plans/rigging/ik_settings.md section 5): the same undoable write the
    // generic rows and the MCP set_item_property tool record, one undo step
    // for the whole selection.
    m_dependency_rows.add_row_action(
        Property_row_action{
            .property    = Ik::rest_rotation_property.get_ptr(),
            .label       = "Set Rest",
            .button_text = "Set rest from current pose",
            .tooltip     = "Re-capture the reference orientation that defines the zero angle of the limits from the bone's current local rotation",
            .execute     = [this](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const erhe::property::Dependency_property& property = Ik::rest_rotation_property.get();
                Compound_operation::Parameters parameters;
                for (const std::shared_ptr<erhe::Item_base>& item : items) {
                    const std::shared_ptr<erhe::scene::Node> bone = std::dynamic_pointer_cast<erhe::scene::Node>(item);
                    if (!bone) {
                        continue;
                    }
                    const erhe::property::Property_value after{bone->parent_from_node_transform().get_rotation()};
                    parameters.operations.push_back(
                        std::make_shared<Property_set_operation>(bone, property, bone->read_local_state(property), to_local_state(after))
                    );
                }
                if (parameters.operations.size() == 1) {
                    m_context.operation_stack->queue(parameters.operations.front());
                } else if (!parameters.operations.empty()) {
                    m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
                }
            }
        }
    );

    // A transform row drag of a node at or above a locked surface-snapped kit layout previews its children and its
    // commit records their regeneration (doc/editor/level_tools.md "Live layout preview").
    m_dependency_rows.add_edit_hook(
        Property_edit_hook{
            .begin = [this](const Property_edit_hook::Items& items, const erhe::property::Dependency_property& property) {
                if (m_context.level_kits != nullptr) {
                    m_context.level_kits->begin_layout_transform_preview(items, property);
                }
            },
            .step = [this]() {
                if (m_context.level_kits != nullptr) {
                    m_context.level_kits->step_layout_transform_preview();
                }
            },
            .before_write = [this]() {
                if (m_context.level_kits != nullptr) {
                    m_context.level_kits->prepare_layout_transform_write();
                }
            },
            .end = [this]() {
                if (m_context.level_kits != nullptr) {
                    m_context.level_kits->end_layout_transform_preview();
                }
            },
            .commit = [this](const Property_edit_hook::Items& items, const erhe::property::Dependency_property& property, std::vector<std::shared_ptr<Operation>>& operations) {
                if (m_context.level_kits != nullptr) {
                    m_context.level_kits->append_layout_transform_follow_ups(items, property, operations);
                }
            }
        }
    );

    // At the end of a node's "Rigid Body" group (doc/erhe/property_system.md
    // 4.26): the read-only state of the body the group implies, read back
    // from the scene's Node_physics_system. One item only - the readouts
    // describe one body, and the combined multi-selection form edits values.
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Rigid Body",
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (items.size() != 1) {
                    return;
                }
                const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(items.front());
                if (node) {
                    node_physics_properties(*node.get());
                }
            }
        }
    );

    // The hand-written groups of an item section, each drawn inside the
    // generic section as a shared property group (fold state, order and
    // drag reordering like every other group). They describe one item, so
    // each applies to a single-item selection of the right class only.
    const auto single = [](const std::vector<std::shared_ptr<erhe::Item_base>>& items) -> erhe::Item_base* {
        return (items.size() == 1) ? items.front().get() : nullptr;
    };
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Scene Overrides",
            .applies  = [this, single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                erhe::scene::Scene* const scene = dynamic_cast<erhe::scene::Scene*>(single(items));
                return (scene != nullptr) && (scene->get_item_host() != nullptr) && (m_context.editor_settings != nullptr);
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                scene_override_properties(*dynamic_cast<erhe::scene::Scene*>(items.front().get()));
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Variants",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                erhe::scene::Scene* const scene = dynamic_cast<erhe::scene::Scene*>(single(items));
                if ((scene == nullptr) || (scene->get_item_host() == nullptr)) {
                    return false;
                }
                return !static_cast<Scene_root*>(scene->get_item_host())->get_variant_table().get_sets().empty();
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                variant_properties(*static_cast<Scene_root*>(dynamic_cast<erhe::scene::Scene*>(items.front().get())->get_item_host()));
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Skin",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(single(items));
                return (mesh != nullptr) && static_cast<bool>(mesh->skin);
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                skin_properties(*dynamic_cast<erhe::scene::Mesh*>(items.front().get())->skin.get());
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Primitives",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(single(items));
                return (mesh != nullptr) && (mesh->get_item_host() != nullptr) && !mesh->get_primitives().empty();
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                mesh_primitive_properties(*dynamic_cast<erhe::scene::Mesh*>(items.front().get()));
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Mesh Raytrace",
            .applies  = [this, single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(single(items));
                return m_context.developer_mode && (mesh != nullptr) && (mesh->get_item_host() != nullptr);
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                mesh_raytrace_properties(*dynamic_cast<erhe::scene::Mesh*>(items.front().get()));
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Texture", // the size and format rows are the texture's computed properties
            .applies  = {},
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (items.size() == 1) {
                    texture_properties(std::dynamic_pointer_cast<erhe::graphics::Texture>(items.front()));
                }
            }
        }
    );
    // A curve prim's "Curve" group (doc/editor/curves.md "Properties"): closed, counts, length and
    // the point list, each edit one undo entry.
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Curve",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const erhe::scene::Curve* const curve = dynamic_cast<const erhe::scene::Curve*>(single(items));
                return (curve != nullptr) && (curve->get_item_host() != nullptr);
            },
            .add_rows = [this, single](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (single(items) != nullptr) {
                    curve_properties(std::dynamic_pointer_cast<erhe::scene::Curve>(items.front()));
                }
            }
        }
    );
    // A kit piece's "Kit Piece" group: one row per parameter in place of the
    // record's developer-only raw rows, each commit one undo entry.
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Kit Piece",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(single(items));
                return (mesh != nullptr) && (mesh->get_item_host() != nullptr) && carries_kit_piece(*mesh);
            },
            .add_rows = [this, single](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (single(items) != nullptr) {
                    kit_piece_properties(std::dynamic_pointer_cast<erhe::scene::Mesh>(items.front()));
                }
            }
        }
    );
    // A kit layout node's "Kit Layout" group (R5.12.9): a row per value in place of the raw developer-only rows,
    // each commit one undo entry through the Level_kits entry points.
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Kit Layout",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(single(items));
                return (node != nullptr) && (node->get_item_host() != nullptr) && carries_kit_layout(*node);
            },
            .add_rows = [this, single](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (single(items) != nullptr) {
                    kit_layout_properties(std::dynamic_pointer_cast<erhe::scene::Node>(items.front()));
                }
            }
        }
    );
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Terrain",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const Terrain* const terrain = dynamic_cast<const Terrain*>(single(items));
                return (terrain != nullptr) && (terrain->get_item_host() != nullptr);
            },
            .add_rows = [this, single](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                if (single(items) != nullptr) {
                    terrain_properties(std::dynamic_pointer_cast<Terrain>(items.front()));
                }
            }
        }
    );
#if 0
    m_dependency_rows.add_group_rows(
        Property_group_rows{
            .group    = "Polygons",
            .applies  = [single](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(single(items));
                if (node == nullptr) {
                    return false;
                }
                const std::optional<Brush_placement_data> placement = read_brush_placement(*node);
                return placement.has_value() && static_cast<bool>(placement.value().brush);
            },
            .add_rows = [this](Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                brush_placement_properties(*dynamic_cast<const erhe::scene::Node*>(items.front().get()));
            }
        }
    );
#endif

    // Below each "Sizes X/Y/Z" row of a grid layout node: the toggle between
    // uniform tracks (the empty list) and per-track sizes seeded from the
    // node's layout volume (doc/erhe/property_system.md section 4.13). It
    // records the same Property_set_operation the generic row and MCP
    // set_item_property record.
    for (int axis = 0; axis < 3; ++axis) {
        static const char* const c_axis_labels[3] = {"Custom Sizes X", "Custom Sizes Y", "Custom Sizes Z"};
        m_dependency_rows.add_row_action(
            Property_row_action{
                .property    = erhe::scene::Layout::grid_track_extent_property(axis).get_ptr(),
                .label       = c_axis_labels[axis],
                .button_text = "Custom track sizes on / off",
                .tooltip     = "Seed one size per track from the layout volume along this axis, or clear the list back to uniform tracks",
                .execute     = [this, axis](const std::vector<std::shared_ptr<erhe::Item_base>>& items) {
                    const erhe::property::Dependency_property& property = erhe::scene::Layout::grid_track_extent_property(axis).get();
                    Compound_operation::Parameters parameters;
                    for (const std::shared_ptr<erhe::Item_base>& item : items) {
                        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
                        if (!node) {
                            continue; // a style holding the list has no layout volume to seed from
                        }
                        const std::optional<erhe::scene::Layout_data> data = erhe::scene::read_layout(*node.get());
                        if (!data.has_value()) {
                            continue; // not a layout node
                        }
                        std::vector<float> after;
                        if (data.value().grid_track_extent[static_cast<std::size_t>(axis)].empty()) {
                            const int   track_count = data.value().grid_track_count[axis];
                            const int   count       = (track_count > 1) ? track_count : 1;
                            const float total       = data.value().volume.max[axis] - data.value().volume.min[axis];
                            const float per         = (total > 0.0f) ? (total / static_cast<float>(count)) : 0.0f;
                            after.assign(static_cast<std::size_t>(count), per);
                        }
                        parameters.operations.push_back(
                            std::make_shared<Property_set_operation>(node, property, node->read_local_state(property), to_local_state(erhe::property::Property_value{after}))
                        );
                    }
                    if (parameters.operations.size() == 1) {
                        m_context.operation_stack->queue(parameters.operations.front());
                    } else if (!parameters.operations.empty()) {
                        m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
                    }
                }
            }
        );
    }

    // The kit piece rows read the piece's record again on these (Kit_piece_editor).
    m_selection_subscription = app_message_bus.selection.subscribe(
        [this](Selection_message&) {
            reset_terrain_grid_state();
            m_kit_piece_editor.mark_dirty();
            m_kit_layout_editor.mark_dirty();
            m_floor_connection_rows.mark_dirty();
        }
    );
    m_active_item_subscription = app_message_bus.active_item.subscribe(
        [this](Active_item_changed_message&) {
            m_kit_piece_editor.mark_dirty();
            m_kit_layout_editor.mark_dirty();
            m_floor_connection_rows.mark_dirty();
        }
    );
    // A Kit_layout value written by an operation, its undo or redo: the Kit Layout rows read the node again.
    m_kit_layout_changed_subscription = app_message_bus.kit_layout_changed.subscribe(
        [this](Kit_layout_changed_message&) {
            m_kit_layout_editor.mark_dirty();
            m_floor_connection_rows.mark_dirty();
        }
    );
    // A path layout's run follows its own curve: a curve edit, its undo or redo reads it again.
    m_curve_changed_subscription = app_message_bus.curve_changed.subscribe(
        [this](Curve_changed_message& message) {
            if (message.curve && message.shape) {
                m_kit_layout_editor.on_curve_changed(*message.curve);
            }
        }
    );
    // A region added or removed (an operation, its undo or redo, MCP): an armed removal no longer names what the user saw.
    m_terrain_regions_changed_subscription = app_message_bus.terrain_regions_changed.subscribe(
        [this](Terrain_regions_changed_message& message) {
            if (message.terrain_id == m_terrain_armed_id) {
                m_terrain_armed_id = 0;
            }
        }
    );
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message&) {
            m_kit_piece_editor.mark_dirty();
        }
    );
    // A connector switch edit, its undo and redo: the switch rows read the piece again.
    m_kit_piece_connectors_changed_subscription = app_message_bus.kit_piece_connectors_changed.subscribe(
        [this](Kit_piece_connectors_changed_message&) {
            m_kit_piece_editor.mark_dirty();
            m_floor_connection_rows.mark_dirty();
        }
    );

    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<erhe::Item_host*>(message.scene_root.get()));
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
}

auto Properties::get_target() const -> std::shared_ptr<erhe::Item_base>
{
    return m_target.lock();
}

auto Properties::get_target_items() const -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    return m_target_items;
}

auto Properties::get_inspected_material() const -> const std::shared_ptr<erhe::primitive::Material>&
{
    return m_inspected_material;
}

void Properties::on_items_removed(const Removed_items& removed)
{
    m_dependency_rows.release_edit_items([&removed](const erhe::Item_base& item) { return removed.lookup.contains(&item); });
    // The connection rows of a kit piece or a floor name the other ends, which may have gone (the undo of the delete
    // reads them again on Kit_piece_connectors_changed_message).
    m_kit_piece_editor.mark_dirty();
    m_floor_connection_rows.mark_dirty();
    const std::shared_ptr<erhe::Item_base> target = m_target.lock();
    if (target && removed.lookup.contains(target.get())) {
        m_target.reset();
        m_target_items.clear();
    } else {
        // The target itself survives, but individual inspected items may not.
        std::erase_if(
            m_target_items,
            [&removed](const std::shared_ptr<erhe::Item_base>& item) {
                return item && removed.lookup.contains(item.get());
            }
        );
    }
    if (m_inspected_material && removed.lookup.contains(m_inspected_material.get())) {
        m_inspected_material.reset();
    }
}

void Properties::on_close_scene(erhe::Item_host* const closing_host)
{
    m_dependency_rows.release_edit_items([closing_host](const erhe::Item_base& item) { return item.get_item_host() == closing_host; });
    // The target can be scene content (host comparison) or a managed asset
    // the manager's defining-container lookup covers both through is_hosted_or_defined_by).
    Asset_manager* const asset_manager = m_context.asset_manager;
    const std::shared_ptr<erhe::Item_base> target = m_target.lock();
    if (target && (asset_manager != nullptr) && asset_manager->is_hosted_or_defined_by(*target, closing_host)) {
        m_target.reset();
        m_target_items.clear();
    }
    if (m_inspected_material && (asset_manager != nullptr) && asset_manager->is_hosted_or_defined_by(*m_inspected_material, closing_host)) {
        m_inspected_material.reset();
    }
}

void Properties::animation_properties(const std::shared_ptr<erhe::scene::Animation>& animation)
{
    ERHE_PROFILE_FUNCTION();

    // The time range and the sampler / channel counts are computed
    // properties drawn by the generic rows (doc/erhe/property_system.md section
    // 4.16). Playback and curve editing live in the Animation window
    // (issue #243).
    add_entry(Property_row_id::properties_edit, "Edit", [this, animation]() {
        if (ImGui::Button("Open in Animation Window")) {
            m_context.animation_window->set_animation(animation);
            m_context.animation_window->show_window();
        }
    });
}

// The rows of the "Scene Overrides" group (a shared property group hook).
void Properties::scene_override_properties(erhe::scene::Scene& scene)
{
    ERHE_PROFILE_FUNCTION();

    Scene_root* scene_root = static_cast<Scene_root*>(scene.get_item_host());
    if (scene_root == nullptr) {
        return;
    }

    // Per-scene setting overrides (issues #239 / #240). Each group can override
    // the matching editor-global setting; an unchecked override falls back to
    // the editor default, a checked one edits the scene's own copy (saved with
    // the scene). Moved here from the Settings window so it is keyed on the
    // selected scene.
    if (m_context.editor_settings == nullptr) {
        return;
    }
    Editor_settings_config& settings       = *m_context.editor_settings;
    Scene_settings&         scene_settings = scene_root->get_scene_settings();
    const bool              show_developer  = (m_context.developer_config != nullptr) && m_context.developer_config->enable;

    // Whole-config-group override: an "Override" checkbox that engages the
    // scene's optional (seeded from the current editor value) or clears it,
    // followed by the group's editable fields when engaged.
    auto override_struct = [this, show_developer](auto& optional_field, const auto& editor_value, const char* name, const std::function<void()>& on_edit = {}) {
        add_entry({Property_row_id::properties_scene_override, reinterpret_cast<std::uintptr_t>(&optional_field)}, std::string{name}, [&optional_field, &editor_value, on_edit]() {
            bool overridden = optional_field.has_value();
            if (ImGui::Checkbox("##", &overridden)) {
                if (overridden) {
                    optional_field = editor_value;
                } else {
                    optional_field.reset();
                }
                if (on_edit) {
                    on_edit();
                }
            }
        }, "Override this setting for this scene. Unchecked uses the editor-global default.");
        if (optional_field.has_value()) {
            const std::string section_label = std::string{name} + " (scene override)";
            add_config_section(*this, show_developer, optional_field.value(), section_label.c_str(), on_edit);
        }
    };

    override_struct(scene_settings.sky,                settings.sky,                "Sky");
    override_struct(scene_settings.wind,               settings.wind,               "Wind", [scene_root, &settings]() { scene_root->update_wind(settings); });
    override_struct(scene_settings.grid,               settings.grid,               "Grid");
    override_struct(scene_settings.physics,            settings.physics,            "Physics");
    override_struct(scene_settings.shadow_frustum_fit, settings.shadow_frustum_fit, "Shadow Frustum Fit");
    override_struct(scene_settings.camera_controls,    settings.camera_controls,    "Camera Controls");

    add_entry(Property_row_id::properties_graph_bake_format, "Texture Graph Bakes", [this, &scene_settings, scene_root]() {
        if (imgui_enum_combo("##", scene_settings.graph_bake_format) && (m_context.texture_graph_baker != nullptr)) {
            m_context.texture_graph_baker->on_bake_format_changed(*scene_root);
        }
    }, "The version of the texture graph bakes the editor keeps on the GPU. A graph shown in a Texture Graph window is uncompressed. A prepared run is always compressed.");
    if (m_context.texture_graph_baker != nullptr) {
        add_entry(Property_row_id::properties_graph_bake_block_family, "Compressed Bake Family", [this, &scene_settings, scene_root]() {
            Texture_graph_baker&          baker   = *m_context.texture_graph_baker;
            const Sampled_block_families& sampled = baker.get_sampled_block_families();
            if (sampled.bc && sampled.astc_4x4) {
                if (imgui_enum_combo("##", scene_settings.graph_bake_block_family)) {
                    baker.on_bake_family_changed(*scene_root);
                }
                return;
            }
            // The device leaves no choice: the row shows what it uses, and the stored choice stays.
            ImGui::BeginDisabled();
            if (sampled.bc || sampled.astc_4x4) {
                Graph_bake_block_family used = sampled.bc ? Graph_bake_block_family::bc : Graph_bake_block_family::astc_4x4;
                static_cast<void>(imgui_enum_combo("##", used));
            } else {
                ImGui::TextUnformatted("none");
            }
            ImGui::EndDisabled();
        }, "The block family of the compressed texture graph bakes. Automatic is BC where the device samples it, else ASTC 4x4. An Export takes the family of its target.");
        set_entry_tooltip_extra([this, &scene_settings]() -> std::string {
            const Sampled_block_families& sampled = m_context.texture_graph_baker->get_sampled_block_families();
            if (sampled.bc && sampled.astc_4x4) {
                return {};
            }
            return fmt::format(
                "\n\nThis device samples {}. The scene's choice, which a save keeps, is {}.",
                sampled.bc ? "BC alone" : (sampled.astc_4x4 ? "ASTC 4x4 alone" : "neither family"),
                to_string(scene_settings.graph_bake_block_family)
            );
        });
        add_entry(Property_row_id::properties_graph_bake_encoder, "Compressed Bake Encoder", [this, &scene_settings, scene_root]() {
            Texture_graph_baker& baker = *m_context.texture_graph_baker;
            if (baker.has_gpu_block_encoder()) {
                if (imgui_enum_combo("##", scene_settings.graph_bake_encoder)) {
                    baker.on_bake_encoder_changed(*scene_root);
                }
                return;
            }
            // The backend leaves no choice: the row shows what it uses, and the stored choice stays.
            Graph_bake_encoder used = Graph_bake_encoder::cpu;
            ImGui::BeginDisabled();
            static_cast<void>(imgui_enum_combo("##", used));
            ImGui::EndDisabled();
        }, "The encoder of the compressed texture graph bakes, also of those an Export writes. GPU falls back to the CPU encoder for a format the GPU encoder does not write, for ASTC 4x4 with alpha and after a failed GPU encode. Each choice has its own stored bakes.");
        set_entry_tooltip_extra([this, &scene_settings]() -> std::string {
            if (m_context.texture_graph_baker->has_gpu_block_encoder()) {
                return {};
            }
            return fmt::format("\n\nThis graphics backend has no GPU block encoder, so the CPU encodes. The scene's choice, which a save keeps, is {}.", to_string(scene_settings.graph_bake_encoder));
        });
    }
    add_entry(Property_row_id::properties_graph_evaluation, "Graph Evaluation", [this, &scene_settings, scene_root]() {
        if (imgui_enum_combo("##", scene_settings.graph_evaluation) && (m_context.texture_graph_baker != nullptr)) {
            m_context.texture_graph_baker->on_graph_evaluation_changed(*scene_root);
        }
    }, "How texture graph nodes that read an input many times per texel evaluate it (Multi Warp). Faster renders the input to a texture once, which changes detail finer than its texels. Exact computes the input at every read, as Material Maker does. A node's own Evaluation overrides this.");
    const auto cache_limit = [this](int& limit_mib) -> void {
        ImGui::DragInt("##", &limit_mib, 8.0f, 0, 1024 * 1024, "%d MiB", ImGuiSliderFlags_AlwaysClamp);
        // At the release: applying a limit drops items.
        if (ImGui::IsItemDeactivatedAfterEdit() && (m_context.texture_graph_baker != nullptr)) {
            m_context.texture_graph_baker->get_bake_store().on_cache_limit_changed();
        }
    };
    add_entry(Property_row_id::properties_cache_limit_pc,    "Cache Limit (PC)",    [cache_limit, &scene_settings]() { cache_limit(scene_settings.cache_limit_pc_mib); },
        "The size the cache database of computed data may reach when this scene runs from a prepared asset on a PC. 0 keeps only what the open scenes use.");
    add_entry(Property_row_id::properties_cache_limit_quest, "Cache Limit (Quest)", [cache_limit, &scene_settings]() { cache_limit(scene_settings.cache_limit_quest_mib); },
        "The size the cache database of computed data may reach when this scene runs from a prepared asset on a Quest. 0 keeps only what the open scenes use.");

    // The scene's export settings, present or absent (doc/editor/prepared_assets.md "Export settings").
    std::optional<Scene_export_settings>& optional_export_settings = scene_settings.export_settings;
    push_group(Property_row_id::properties_export, "Export", ImGuiTreeNodeFlags_Framed);
    if (!optional_export_settings.has_value()) {
        add_entry(Property_row_id::properties_export_settings, "Export Settings", [this, &optional_export_settings, &settings, scene_root]() {
            ImGui::TextUnformatted("none");
            ImGui::SameLine();
            if (ImGui::Button("Add Export Settings")) {
                optional_export_settings = settings.export_settings;
                scene_root->on_export_settings_changed();
                static_cast<void>(scene_root->get_terrain_system().on_export_settings_changed(m_context));
            }
        }, "The scene has no export settings, and Export refuses it. Adding them copies the editor's default export settings into the scene.");
        pop_group();
        return;
    }
    Scene_export_settings& export_settings = optional_export_settings.value();
    // The settings the World-space mesh keys and the bake's admission read (R8.6).
    add_config_section(*this, show_developer, export_settings.lod, "LOD", [scene_root]() { scene_root->on_export_settings_changed(); });
    add_entry(Property_row_id::properties_bake_static_to_world_space, "Bake Static To World Space", [&export_settings, scene_root]() {
        if (ImGui::Checkbox("##", &export_settings.bake_static_to_world_space)) {
            scene_root->on_export_settings_changed();
        }
    }, "Export writes the static mesh nodes under the World Space node with world-space vertices and identity transforms.");
    add_entry(Property_row_id::properties_instancing, "Instancing", [&export_settings, scene_root]() {
        if (imgui_enum_combo("##", export_settings.instancing)) {
            scene_root->on_export_settings_changed();
        }
    }, "What the world-space bake does with a primitive several baked nodes share.");
    if (export_settings.instancing == Bake_instancing::duplicate_within_budget) {
        add_entry(Property_row_id::properties_instancing_budget_mib, "Instancing Budget (MiB)", [&export_settings, scene_root]() {
            ImGui::DragInt("##", &export_settings.instancing_budget_mib, 1.0f, 0, 4096);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                scene_root->on_export_settings_changed();
            }
        }, "Vertex and index bytes the bake may add by duplicating shared primitives.");
    }
    if (m_context.developer_mode) { // mothballed (doc/editor/pvs.md)
        add_entry(Property_row_id::properties_pvs_region_min, "PVS Region Min", [&export_settings, scene_root]() {
            ImGui::DragFloat3("##", &export_settings.pvs_region_min.x, 0.1f);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                scene_root->on_export_settings_changed();
            }
        }, "Minimum corner of the PVS bake region; both corners zero: the union of the baked entries' bounds.");
        add_entry(Property_row_id::properties_pvs_region_max, "PVS Region Max", [&export_settings, scene_root]() {
            ImGui::DragFloat3("##", &export_settings.pvs_region_max.x, 0.1f);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                scene_root->on_export_settings_changed();
            }
        }, "Maximum corner of the PVS bake region.");
        add_entry(Property_row_id::properties_pvs_cell_size, "PVS Cell Size", [&export_settings, scene_root]() {
            ImGui::DragFloat("##", &export_settings.pvs_cell_size, 0.05f, 0.05f, 100.0f, "%.2f m");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                scene_root->on_export_settings_changed();
            }
        }, "Edge length of one PVS bake grid cell.");
    }
    add_entry(Property_row_id::properties_texture_supercompression, "Texture Supercompression", [&export_settings, scene_root]() {
        if (imgui_enum_combo("##", export_settings.texture_supercompression)) {
            scene_root->on_export_settings_changed();
        }
    }, "How the raw block images transcoded for a target are written: Zstandard supercompressed, or stored as they upload.");
    add_entry(Property_row_id::properties_texture_encoding, "Texture Encoding", [&export_settings, scene_root]() {
        if (imgui_enum_combo("##", export_settings.texture_encoding)) {
            scene_root->on_export_settings_changed();
        }
    }, "What the Texture item of a PNG / JPEG image holds: target encodes it to the target's block format by way of a Basis texture item; source keeps the image bytes and the prepared run decodes them at load.");
    add_entry(Property_row_id::properties_raytrace_bvh, "Raytrace BVH", [&export_settings, scene_root]() {
        if (ImGui::Checkbox("##", &export_settings.raytrace_bvh)) {
            scene_root->on_export_settings_changed();
        }
    }, "A prepared asset carries the Raytrace BVH of its meshes; off leaves it out and a prepared run builds it in memory.");
    if (m_context.developer_mode) { // mothballed (doc/editor/pvs.md)
        add_entry(Property_row_id::properties_pvs_mode, "PVS Mode", [&export_settings, scene_root]() {
            if (imgui_enum_combo("##", export_settings.pvs_mode)) {
                scene_root->on_export_settings_changed();
            }
        }, "What Export does about the PVS: off writes none; reuse copies the editor asset's PVS item as it is (unsafe: nothing checks it matches the exported geometry); rebake bakes it on the world-space form during every Export (needs the PVS region).");
    }
    // The navigation mesh build settings (doc/editor/navigation.md "Settings"); a drag commits at its release.
    Navigation_settings& navigation = export_settings.navigation;
    push_group(Property_row_id::properties_navigation, "Navigation", ImGuiTreeNodeFlags_Framed);
    const std::span<const erhe::codegen::Field_info> navigation_fields = get_fields(static_cast<const Navigation_settings*>(nullptr));
    for (const erhe::codegen::Field_info& field : navigation_fields) {
        if (field.removed_in != 0) {
            continue;
        }
        std::string tooltip = (field.long_desc != nullptr) ? std::string{field.long_desc} : std::string{};
        const Property_row_key field_key{Property_row_id::config_field, static_cast<uint64_t>(&field - navigation_fields.data())};
        add_entry(field_key, std::string{(field.short_desc != nullptr) ? field.short_desc : field.name}, [this, &navigation, &field, scene_root]() {
            using erhe::codegen::Field_type;
            void* const base    = static_cast<void*>(&navigation);
            const bool  changed = (field.field_type == Field_type::vec3)
                ? ImGui::DragFloat3("##", static_cast<float*>(static_cast<void*>(static_cast<char*>(base) + field.offset)), 0.1f)
                : imgui_field(base, field);
            const bool immediate = (field.field_type == Field_type::bool_) || (field.field_type == Field_type::enum_ref);
            if (immediate ? changed : ImGui::IsItemDeactivatedAfterEdit()) {
                scene_root->on_export_settings_changed();
                // The terrains' walkability overlay reads the slope limit and the slope radius.
                static_cast<void>(scene_root->get_terrain_system().on_export_settings_changed(m_context));
            }
        }, std::move(tooltip));
    }
    navigation_seed_properties(*scene_root);
    navigation_mesh_properties(*scene_root);
    pop_group();
    // Last of the rows that read the settings: a removal leaves no later row reading them.
    add_entry(Property_row_id::properties_export_settings_2, "Export Settings", [this, &optional_export_settings, scene_root]() {
        if (ImGui::Button("Remove Export Settings")) {
            optional_export_settings.reset();
            scene_root->on_export_settings_changed();
            static_cast<void>(scene_root->get_terrain_system().on_export_settings_changed(m_context));
        }
    }, "Removes the scene's export settings; Export then refuses the scene until they are added again.");
    prepared_status_properties(*scene_root);
    pop_group();

    // Clear Color and Post Processing per-scene overrides are intentionally not
    // surfaced here for now (the Scene_settings fields remain and still
    // serialize). Re-add add_entry rows for scene_settings.clear_color /
    // .post_processing when their per-scene effect is wired up.
}

namespace {

[[nodiscard]] auto format_bytes(const std::uint64_t bytes) -> std::string
{
    if (bytes >= (std::uint64_t{1} << 20)) {
        return fmt::format("{:.2f} MiB", static_cast<double>(bytes) / static_cast<double>(1u << 20));
    }
    if (bytes >= (std::uint64_t{1} << 10)) {
        return fmt::format("{:.1f} KiB", static_cast<double>(bytes) / static_cast<double>(1u << 10));
    }
    return fmt::format("{} B", bytes);
}

[[nodiscard]] auto get_drop_label(const Prepared_drop drop) -> const char*
{
    switch (drop) {
        case Prepared_drop::unreferenced_items: return "Drop Unreferenced";
        case Prepared_drop::target_items:       return "Drop PC Items";
        case Prepared_drop::all_items:          return "Drop All Items";
        case Prepared_drop::prepared_asset:     return "Delete Prepared Asset";
        default:                                return "?";
    }
}

} // anonymous namespace

void Properties::prepared_status_properties(Scene_root& scene_root)
{
    // The change sites mark the status stale (Prepared_keys); Update and Refresh compute it, the drops queue a status job.
    if (
        scene_root.get_source_path().empty() ||
        scene_root.is_prepared_run() ||
        (scene_root.get_source_format() == Scene_source_format::usd) ||
        (m_context.scene_save_service == nullptr)
    ) {
        add_entry(Property_row_id::properties_prepared_status, "Prepared Status", []() {
            ImGui::TextUnformatted("no editor asset (save the scene; USD and prepared runs have none)");
        }, "The editor asset lives beside the scene's source file.");
        return;
    }
    const std::weak_ptr<Scene_root> weak_scene_root = scene_root.shared_from_this();
    add_entry(Property_row_id::properties_prepared_status_2, "Prepared Status", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        const bool pending = root->is_prepared_status_pending();
        const bool stale   = root->is_prepared_status_stale();
        ImGui::BeginDisabled(pending || !stale);
        if (ImGui::Button("Update")) {
            root->get_prepared_keys().request_update();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(root->get_prepared_keys().is_job_pending());
        if (ImGui::Button("Refresh")) {
            refresh_prepared_status(m_context, *root);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (pending) {
            ImGui::TextUnformatted("checking...");
        } else if (stale) {
            ImGui::TextUnformatted(root->get_prepared_status() ? "out of date" : "not computed");
        } else if (!root->get_prepared_status_error().empty()) {
            ImGui::TextUnformatted(root->get_prepared_status_error().c_str());
        } else if (root->get_prepared_status()) {
            ImGui::TextUnformatted("current");
        }
    }, "The keys the scene asks for against the editor asset and the prepared asset (pc). An edit they depend on marks the status out of date; Update computes it again. Refresh also lists the stores again, for a change another editor or a file copy made.");

    const std::shared_ptr<const Prepared_status_report> status = scene_root.get_prepared_status();
    if (status) {
        add_entry(Property_row_id::properties_prepared_asset_matches, "Prepared Asset Matches", [status]() {
            if (status->matches) {
                ImGui::TextUnformatted("yes");
            } else {
                ImGui::Text("no: %s", status->mismatch.c_str());
            }
        }, "Whether the prepared asset holds exactly the items Export would leave in it.");
        add_entry(Property_row_id::properties_editor_asset, "Editor Asset", [status]() {
            ImGui::Text("%s (%s)", erhe::file::to_string(status->editor_asset_path).c_str(), format_bytes(status->editor_asset_bytes).c_str());
        });
        add_entry(Property_row_id::properties_prepared_asset, "Prepared Asset", [status]() {
            if (status->prepared_asset_exists) {
                ImGui::Text(
                    "%s (%s, %llu items)",
                    erhe::file::to_string(status->prepared_asset_path).c_str(),
                    format_bytes(status->prepared_asset_bytes).c_str(),
                    static_cast<unsigned long long>(status->prepared_item_count)
                );
            } else {
                ImGui::Text("%s (absent)", erhe::file::to_string(status->prepared_asset_path).c_str());
            }
        });
        for (const auto& [kind, kind_status] : status->kinds) {
            const char* const kind_label =
                (kind == erhe::asset_store::Item_kind::local_mesh)   ? "Mesh Items" :
                (kind == erhe::asset_store::Item_kind::world_mesh)   ? "World-Space Mesh Items" :
                (kind == erhe::asset_store::Item_kind::raytrace_bvh) ? "BVH Items" :
                (kind == erhe::asset_store::Item_kind::texture)      ? "Texture Items" :
                (kind == erhe::asset_store::Item_kind::basis_texture) ? "Basis Texture Items" :
                (kind == erhe::asset_store::Item_kind::scene)        ? "Scene Items" :
                (kind == erhe::asset_store::Item_kind::navigation_mesh) ? "Navigation Mesh Items" :
                (kind == erhe::asset_store::Item_kind::graph_bake)   ? "Graph Bake Items" : erhe::asset_store::c_str(kind);
            add_entry({Property_row_id::properties_prepared_item_kind, static_cast<uint64_t>(kind)}, kind_label, [kind_status]() {
                ImGui::Text(
                    "present %zu, missing %zu; stored %llu (%s), unreferenced %llu (%s)",
                    kind_status.present, kind_status.missing,
                    static_cast<unsigned long long>(kind_status.stored_count), format_bytes(kind_status.stored_bytes).c_str(),
                    static_cast<unsigned long long>(kind_status.unreferenced_count), format_bytes(kind_status.unreferenced_bytes).c_str()
                );
            }, "Present and missing: the keys the scene asks for, against the editor asset. Unreferenced: editor asset items the scene does not ask for.");
        }
    }

    add_entry(Property_row_id::properties_drop, "Drop", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        const bool armed = (m_armed_drop_scene.lock() == root) && (m_armed_drop != Prepared_drop::none);
        if (armed) {
            ImGui::Text("%s?", get_drop_label(m_armed_drop));
            ImGui::SameLine();
            if (ImGui::Button("Confirm")) {
                request_prepared_status(m_context, root, Prepare_target::pc, std::filesystem::path{}, m_armed_drop, {}, {});
                m_armed_drop = Prepared_drop::none;
                m_armed_drop_scene.reset();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                m_armed_drop = Prepared_drop::none;
                m_armed_drop_scene.reset();
            }
            return;
        }
        ImGui::BeginDisabled(root->get_prepared_keys().is_job_pending());
        bool first = true;
        for (const Prepared_drop drop : {Prepared_drop::unreferenced_items, Prepared_drop::target_items, Prepared_drop::all_items, Prepared_drop::prepared_asset}) {
            if (!first) {
                ImGui::SameLine();
            }
            first = false;
            if (ImGui::Button(get_drop_label(drop))) {
                m_armed_drop       = drop;
                m_armed_drop_scene = root;
            }
        }
        ImGui::EndDisabled();
    }, "Removes items from the editor asset (then VACUUM), or deletes the prepared asset; Export makes them again (R8.13).");
}

void Properties::variant_properties(Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    // One combo per variant set the scene carries
    // (doc/erhe/usd_compatibility_design.md X4). Change-driven: the combo is drawn
    // from the table, and only a change queues the switch. A set a variant
    // block declares is listed below the set carrying that block, indented and
    // named by the block, and is editable only while that block is the
    // selected one - its variants reach the scene through nothing else
    // (doc/plans/usd_compatibility.md, "Variant opinions a variant set does
    // not carry").
    Variant_table&                  variant_table = scene_root.get_variant_table();
    const std::vector<Variant_set>& sets          = variant_table.get_sets();
    for (const Variant_set& set : sets) {
        const std::shared_ptr<erhe::Item_base> prim = set.prim.lock();
        if (!prim) {
            continue; // the carrying prim is gone; the table drops the set on the removal message
        }
        const Variant_set_key key  = set.get_key();
        const bool            live = variant_table.is_live(set);
        // How deep the chain of blocks this set is declared inside runs, which
        // is how far its row is indented. The table lists a set after the set
        // carrying the block it is declared in, so the rows read as the tree
        // they are.
        std::size_t depth = 0;
        for (const Variant_set* enclosing = variant_table.find_enclosing_set(set);
             (enclosing != nullptr) && (depth <= sets.size());
             enclosing = variant_table.find_enclosing_set(*enclosing))
        {
            ++depth;
        }
        // A set the scene's root prim carries has the empty path (a glTF
        // asset's one variant list, X4): label it by the prim's name.
        const std::string prim_label = key.prim_path.empty() ? prim->get_name() : key.prim_path;
        std::string label = key.enclosing_set_name.empty()
            ? (prim_label + " : " + key.set_name)
            : (std::string(4 * depth, ' ') + key.enclosing_set_name + "=" + key.enclosing_variant_name + " : " + key.set_name);
        std::string tooltip = key.enclosing_set_name.empty()
            ? std::string{"Which variant of this variant set the scene has selected."}
            : fmt::format(
                "Which variant of this variant set the scene has selected. The set is declared inside the '{}' "
                "block of '{}'{}",
                key.enclosing_variant_name,
                key.enclosing_set_name,
                live ? "." : ", which is not the selected block: select it to bring this set in."
            );
        add_entry(
            {Property_row_id::properties_variant_set, static_cast<uint64_t>(&set - sets.data())},
            std::move(label),
            [this, &scene_root, &set, key, live]() {
                if (!live) {
                    ImGui::BeginDisabled();
                }
                if (ImGui::BeginCombo("##", set.selected.c_str())) {
                    for (const Variant& variant : set.variants) {
                        const bool is_selected = (variant.name == set.selected);
                        if (ImGui::Selectable(variant.name.c_str(), is_selected) && !is_selected) {
                            const std::string error = scene_root.select_variant(
                                m_context, key, variant.name, Scene_root::Variant_switch_mode::undoable
                            );
                            if (!error.empty()) {
                                log_scene->warn("select variant: {}", error);
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
                if (!live) {
                    ImGui::EndDisabled();
                }
            },
            std::move(tooltip)
        );
    }
}

void Properties::light_properties(erhe::scene::Light& light)
{
    ERHE_PROFILE_FUNCTION();

    // The authored light state (type, cast shadow, spot angles, range,
    // intensity, color, temperature) and the derived rows (flux, the
    // blackbody swatch: computed properties, D26) are drawn by the generic
    // property rows (Dependency_property_rows); every write re-resolves the
    // scene light set through the Light property callback
    // (doc/erhe/property_system.md D19). Only the diagnostic remains here.
    const erhe::scene::Light::Type type = light.get_light_type();
    if ((type == erhe::scene::Light::Type::point) && (light.get_range() <= 0.0f)) {
        add_entry(Property_row_id::properties_warning, "Warning", [](){
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 160, 32, 255));
            ImGui::TextWrapped("Point light range is 0: it reaches nowhere, so it emits no light and casts no shadow. Set a positive range.");
            ImGui::PopStyleColor();
        });
    }

    // Ambient light color is a scene property now (issues #237 / #240); it is
    // shown in Scene properties (Properties::scene_properties), not per light.
}

void Properties::skin_properties(erhe::scene::Skin& skin)
{
    ERHE_PROFILE_FUNCTION();

    // The skeleton name and the joint count are the skin's computed
    // properties; the joint names follow as rows of the same "Skin" group.
    auto& skin_data = skin.skin_data;
    for (std::size_t joint_index = 0, joint_end = skin_data.joints.size(); joint_index < joint_end; ++joint_index) {
        auto& joint = skin_data.joints[joint_index];
        const Property_row_key joint_key{Property_row_id::properties_skin_joint, joint_index};
        if (!joint) {
            add_entry(joint_key, "", [](){ ImGui::TextUnformatted("(missing joint)"); });
        } else {
            add_entry(joint_key, "", [&joint](){ ImGui::TextUnformatted(joint->get_name().c_str()); });
        }
    }
}

auto layer_name(const erhe::scene::Layer_id layer_id) -> const char*
{
    switch (layer_id) {
        case Mesh_layer_id::brush       : return "brush";
        case Mesh_layer_id::content     : return "content";
        case Mesh_layer_id::sky         : return "sky";
        case Mesh_layer_id::controller  : return "controller";
        case Mesh_layer_id::tool        : return "tool";
        case Mesh_layer_id::rendertarget: return "rendertarget";
        default:                          return "?";
    }
}

void Properties::texture_properties(const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    ERHE_PROFILE_FUNCTION();

    if (!texture) {
        return;
    }

    // The size and format are the texture's computed properties, drawn as
    // the "Texture" group's property rows above this preview.
    add_entry(Property_row_id::properties_preview, "Preview", [this, texture](){
        // TODO Draw to available size respecting aspect ratio
        m_context.imgui_renderer->image(
            erhe::imgui::Draw_texture_parameters{
                .texture_reference = texture, //texture.get(),
                .width             = texture->get_width(),
                .height            = texture->get_height(),
                // Uploaded image content: identity UVs, not the render-target UVs
                .uv0               = glm::vec2{0.0f, 0.0f},
                .uv1               = glm::vec2{1.0f, 1.0f},
                .debug_label       = "Properties::texture_properties()"
            }
        );
    });
}

void Properties::geometry_properties(erhe::geometry::Geometry& geometry)
{
    ERHE_PROFILE_FUNCTION();

    push_group(Property_row_id::properties_geometry, "Geometry", ImGuiTreeNodeFlags_None, m_indent);

    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    add_entry(Property_row_id::properties_vertices, "Vertices", [&geo_mesh](){
        int vertex_count = static_cast<int>(geo_mesh.vertices.nb());
        ImGui::InputInt("##", &vertex_count, 0, 0, ImGuiInputTextFlags_ReadOnly);
    });
    add_entry(Property_row_id::properties_facets, "Facets", [&geo_mesh](){
        int facet_count = static_cast<int>(geo_mesh.facets.nb());
        ImGui::InputInt("##", &facet_count,  0, 0, ImGuiInputTextFlags_ReadOnly);
    });
    add_entry(Property_row_id::properties_edges, "Edges", [&geo_mesh](){
        int edge_count = static_cast<int>(geo_mesh.edges.nb());
        ImGui::InputInt("##", &edge_count,   0, 0, ImGuiInputTextFlags_ReadOnly);
    });
    add_entry(Property_row_id::properties_corners, "Corners", [&geo_mesh](){
        int corner_count = static_cast<int>(geo_mesh.facet_corners.nb());
        ImGui::InputInt("##", &corner_count, 0, 0, ImGuiInputTextFlags_ReadOnly);
    });

    pop_group();
}

void Properties::buffer_mesh_properties(const Property_row_id group, const char* label, const erhe::primitive::Buffer_mesh* buffer_mesh)
{
    ERHE_PROFILE_FUNCTION();

    if (buffer_mesh == nullptr) {
        return;
    }

    push_group(group, label, ImGuiTreeNodeFlags_None, m_indent);

    add_entry(Property_row_id::properties_fill_triangles, "Fill Triangles", [=](){ ImGui::Text("%zu", buffer_mesh->triangle_fill_indices.get_triangle_count()); });
    add_entry(Property_row_id::properties_edge_lines, "Edge Lines",     [=](){ ImGui::Text("%zu", buffer_mesh->edge_line_indices.get_line_count()); });
    add_entry(Property_row_id::properties_corner_points, "Corner Points",  [=](){ ImGui::Text("%zu", buffer_mesh->corner_point_indices.get_point_count()); });
    if (m_context.developer_mode) {
        add_entry(Property_row_id::properties_centroid_points, "Centroid Points", [=](){ ImGui::Text("%zu", buffer_mesh->polygon_centroid_indices.get_point_count()); });
    }
    add_entry(Property_row_id::properties_indices, "Indices",     [=](){ ImGui::Text("%zu", buffer_mesh->index_buffer_range.count); });
    add_entry(Property_row_id::properties_index_bytes, "Index Bytes", [=](){ ImGui::Text("%zu", buffer_mesh->index_buffer_range.get_byte_size()); });
    for (size_t i = 0, end = buffer_mesh->vertex_buffer_ranges.size(); i < end; ++i) {
        const erhe::primitive::Buffer_range& vertex_buffer_range = buffer_mesh->vertex_buffer_ranges.at(i);
        if (vertex_buffer_range.count > 0) {
            while (m_vertex_stream_labels.size() <= i) {
                m_vertex_stream_labels.push_back(fmt::format("Vertex stream {}", m_vertex_stream_labels.size()));
            }
            push_group({Property_row_id::properties_vertex_stream, i}, m_vertex_stream_labels.at(i).c_str(), ImGuiTreeNodeFlags_DefaultOpen, m_indent);
            add_entry(Property_row_id::properties_vertices_2, "Vertices",     [=](){ ImGui::Text("%zu", vertex_buffer_range.count); });
            add_entry(Property_row_id::properties_vertex_bytes, "Vertex Bytes", [=](){ ImGui::Text("%zu", vertex_buffer_range.get_byte_size()); });
            pop_group();
        }
    }

    // The chain an optimized variant built with a LOD request carries (doc/editor/lod.md).
    const erhe::primitive::Lod_chain& lod_chain = buffer_mesh->lod_chain;
    if (!lod_chain.is_empty()) {
        static constexpr std::array<const char*, erhe::primitive::max_lod_levels> c_level_labels{
            "Level 0", "Level 1", "Level 2", "Level 3", "Level 4", "Level 5", "Level 6", "Level 7"
        };
        push_group(Property_row_id::properties_level_of_detail, "Level of Detail", ImGuiTreeNodeFlags_DefaultOpen, m_indent);
        add_entry(Property_row_id::properties_levels, "Levels",             [=](){ ImGui::Text("%zu", lod_chain.level_count); });
        if (lod_chain.generation_seconds > 0.0f) { // 0 for a chain loaded from a file
            add_entry(Property_row_id::properties_generation_seconds, "Generation Seconds", [=](){ ImGui::Text("%.3f", lod_chain.generation_seconds); });
        }
        for (std::size_t level = 0; level < lod_chain.level_count; ++level) {
            const erhe::primitive::Lod_level& lod_level = lod_chain.levels[level];
            add_entry({Property_row_id::properties_lod_level, level}, c_level_labels[level], [=](){
                ImGui::Text("%zu triangles, error %.5f", lod_level.index_range.get_triangle_count(), lod_level.error);
            });
        }
        pop_group();
    }

    if (buffer_mesh->bounding_box.is_valid_3d()) {
        const glm::vec3 size = buffer_mesh->bounding_box.max - buffer_mesh->bounding_box.min;
        const float volume = buffer_mesh->bounding_box.volume();
        add_entry(Property_row_id::properties_bounding_box_size, "Bounding box size",   [=](){ ImGui::Text("%f, %f, %f", size.x, size.y, size.z); });
        add_entry(Property_row_id::properties_bounding_box_volume, "Bounding box volume", [=](){ ImGui::Text("%f", volume); });
    }
    if (buffer_mesh->bounding_sphere.radius > 0.0f) {
        add_entry(Property_row_id::properties_bounding_sphere_radius, "Bounding sphere radius", [=](){ ImGui::Text("%f", buffer_mesh->bounding_sphere.radius); });
        add_entry(Property_row_id::properties_bounding_sphere_volume, "Bounding sphere volume", [=](){ ImGui::Text("%f", buffer_mesh->bounding_sphere.volume()); });
    }

    pop_group();
}

void Properties::primitive_raytrace_properties(erhe::primitive::Primitive_raytrace* primitive_raytrace)
{
    if (!m_context.developer_mode) {
        return;
    }
    if (primitive_raytrace == nullptr) {
        return;
    }
    const erhe::primitive::Buffer_mesh& buffer_mesh = primitive_raytrace->get_raytrace_mesh();
    buffer_mesh_properties(Property_row_id::properties_raytrace_buffer_mesh, "Raytrace Buffer Mesh", &buffer_mesh);
}

void Properties::shape_properties(const Property_row_id group, const char* label, erhe::primitive::Primitive_shape* shape, const Shape_kind shape_kind)
{
    ERHE_PROFILE_FUNCTION();

    if (shape == nullptr) {
        return;
    }

    if (m_context.developer_mode) {
        push_group(group, label, ImGuiTreeNodeFlags_None, m_indent);
    }

    // The render shape's geometry counts are the primitive's computed
    // properties ("Geometry" group of the primitive's rows); the other
    // shapes list theirs here.
    if (shape_kind == Shape_kind::other) {
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = shape->get_geometry_const();
        if (geometry) {
            geometry_properties(*geometry.get());
        }
    }

    if (m_context.developer_mode) {
        primitive_raytrace_properties(&shape->get_raytrace());
        pop_group();
    }
}

// The rows of the "Primitives" group (a shared property group hook): one
// nested group per primitive with its registered sub-object rows, its shapes
// and buffer meshes.
void Properties::mesh_primitive_properties(erhe::scene::Mesh& mesh)
{
    ERHE_PROFILE_FUNCTION();

    auto* scene_root = static_cast<Scene_root*>(mesh.get_item_host());
    if (scene_root == nullptr) {
        // Mesh host not set
        return;
    }

    const std::shared_ptr<erhe::Item_base> mesh_shared = mesh.shared_from_this();

    const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh.get_primitives();
    const std::size_t primitive_count = mesh_primitives.size();

    for (size_t primitive_index = 0; primitive_index < primitive_count; ++primitive_index) {
        const erhe::scene::Mesh_primitive& mesh_primitive = mesh_primitives.at(primitive_index);
        while (m_primitive_labels.size() <= primitive_index) {
            m_primitive_labels.push_back(fmt::format("Primitive {}", m_primitive_labels.size()));
        }
        push_group({Property_row_id::properties_primitive, primitive_index}, m_primitive_labels.at(primitive_index).c_str(), ImGuiTreeNodeFlags_DefaultOpen, m_indent);
        // The primitive's registered properties (its material, the geometry
        // counts): generic rows on the property sub-object
        // (doc/erhe/property_system.md D29), undo through
        // Property_set_operation on (mesh, primitive index).
        m_dependency_rows.add_sub_object_rows(*this, mesh_shared, static_cast<std::size_t>(primitive_index));
        if (m_context.developer_mode) {
            if (mesh_primitive.material) {
                // The slot in this mesh's scene root's FORWARD set - the one
                // the bucket path binds. A mesh in a root that also has a draw
                // list holds a different slot in that root's draw-list set;
                // get_draw_lists over MCP reports that one.
                const std::optional<uint32_t> slot =
                    scene_root->get_material_set().get_slot(mesh_primitive.material.get());
                add_entry(
                    Property_row_id::properties_material_slot_forward_set, "Material Slot (forward set)",
                    [slot](){
                        if (slot.has_value()) {
                            ImGui::Text("%u", slot.value());
                        } else {
                            ImGui::TextUnformatted("-");
                        }
                    }
                );
            }
        }

        erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
        if (primitive.render_shape) {
            shape_properties(Property_row_id::properties_render_shape, "Render shape", primitive.render_shape.get(), Shape_kind::render);
            buffer_mesh_properties(Property_row_id::properties_renderable_buffer_mesh, "Renderable Buffer Mesh", &primitive.render_shape->get_renderable_mesh());
        }
        // Inspecting a primitive should show what is actually resident, so list
        // the optimized build separately whenever one is live.
        if (primitive.optimized_render_shape) {
            shape_properties(Property_row_id::properties_optimized_render_shape, "Optimized render shape", primitive.optimized_render_shape.get(), Shape_kind::other);
            buffer_mesh_properties(Property_row_id::properties_optimized_buffer_mesh, "Optimized Buffer Mesh", &primitive.optimized_render_shape->get_renderable_mesh());
        }
        if (m_context.developer_mode && primitive.collision_shape) {
            shape_properties(Property_row_id::properties_collision_shape_group, "Collision shape", primitive.collision_shape.get(), Shape_kind::other);
        }
        pop_group();
    }
}

// The rows of the developer-mode "Mesh Raytrace" group (a shared property
// group hook).
void Properties::mesh_raytrace_properties(erhe::scene::Mesh& mesh)
{
    ERHE_PROFILE_FUNCTION();

    const auto* mesh_rt_scene = mesh.get_rt_scene();
    if (mesh_rt_scene != nullptr) {
        add_entry(Property_row_id::properties_rt_scene, "RT Scene", [=](){ ImGui::TextUnformatted(mesh_rt_scene->debug_label().data()); });
    }
    const auto& rt_primitives = mesh.get_rt_primitives();
    const std::size_t rt_primitive_count = rt_primitives.size();
    if (!rt_primitives.empty()) {
        push_group(Property_row_id::properties_raytrace_primitives, "Raytrace Primitives", ImGuiTreeNodeFlags_None, m_indent);
        for (size_t rt_primitive_index = 0; rt_primitive_index < rt_primitive_count; ++rt_primitive_index) {
            while (m_rt_primitive_labels.size() <= rt_primitive_index) {
                m_rt_primitive_labels.push_back(fmt::format("Raytrace Primitive {}", m_rt_primitive_labels.size()));
            }
            const auto& rt_primitive = rt_primitives.at(rt_primitive_index);

            const auto* rt_instance = rt_primitive->rt_instance.get();
            const auto* rt_scene    = rt_primitive->rt_scene.get();
            push_group({Property_row_id::properties_raytrace_primitive, rt_primitive_index}, m_rt_primitive_labels.at(rt_primitive_index).c_str(), ImGuiTreeNodeFlags_DefaultOpen, m_indent);
            add_entry(Property_row_id::properties_mesh, "Mesh",            [&](){ ImGui::TextUnformatted((rt_primitive->mesh != nullptr) ? rt_primitive->mesh->get_name().c_str() : "(nullptr)"); });
            add_entry(Property_row_id::properties_primitive_index, "Primitive Index", [&](){ ImGui::Text("%zu", rt_primitive->primitive_index); });
            add_entry(Property_row_id::properties_rt_instance, "RT Instance",     [=](){ ImGui::TextUnformatted((rt_instance != nullptr) ? rt_instance->debug_label().data() : "(nullptr)"); });
            add_entry(Property_row_id::properties_rt_scene_2, "RT Scene",        [=](){ ImGui::TextUnformatted((rt_scene != nullptr) ? rt_scene->debug_label().data() : "(nullptr)"); });
            pop_group();
        }
        pop_group();
    }
}

// The developer-mode diagnostic rows of a mesh outside any group.
void Properties::mesh_properties(erhe::scene::Mesh& mesh)
{
    ERHE_PROFILE_FUNCTION();

    if (m_context.developer_mode) {
        add_entry(Property_row_id::properties_layer_id, "Layer ID", [&](){ ImGui::Text("%u %s", static_cast<unsigned int>(mesh.layer_id), layer_name(mesh.layer_id)); });
    }
}

void Properties::kit_piece_properties(const std::shared_ptr<erhe::scene::Mesh>& piece)
{
    ERHE_PROFILE_FUNCTION();

    if (!piece || !carries_kit_piece(*piece)) {
        return;
    }
    m_kit_piece_editor.update(piece);
    add_entry(Property_row_id::properties_shape, "Shape", [this]() {
        ImGui::TextUnformatted(m_kit_piece_editor.get_shape_text().c_str());
        const Kit_shape_definition* const shape = m_kit_piece_editor.get_shape();
        if ((shape != nullptr) && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s\n%s", shape->id.c_str(), shape->description.c_str());
        }
    });
    const Kit_shape_definition* const shape = m_kit_piece_editor.get_shape();
    if (shape == nullptr) {
        add_entry(Property_row_id::properties_problem, "Problem", [this]() { kit_message_line(m_kit_piece_editor.get_problem()); });
        return;
    }
    for (std::size_t i = 0, end = shape->parameters.size(); i < end; ++i) {
        add_entry({Property_row_id::properties_kit_parameter, i}, std::string{shape->parameters[i].name}, [this, i]() {
            m_kit_piece_editor.on_edit(kit_parameter_row(m_kit_piece_editor.get_values(), i, Kit_row_label::recorded, m_kit_piece_editor.get_lengths()));
        });
    }
    if (shape->id == "basic.stairs") {
        add_entry(Property_row_id::properties_layout, "Layout", [this]() { kit_stairs_line(m_kit_piece_editor.get_values()); });
    }
    if (!m_kit_piece_editor.get_message().empty()) {
        add_entry(Property_row_id::properties_message, "Message", [this]() { kit_message_line(m_kit_piece_editor.get_message()); });
    }
    // S7.1: the support the piece is attached to (doc/editor/level_tools.md "Surface attachments").
    if (!m_kit_piece_editor.get_surface_attachment_text().empty()) {
        add_entry(Property_row_id::properties_kit_surface_attachment, "On", [this]() {
            ImGui::TextUnformatted(m_kit_piece_editor.get_surface_attachment_text().c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", "The support of the piece's surface attachment: active while it is the piece's parent, else inert.");
            }
        });
    }
    // C6.3, C9: the piece's connections, each with Remove, and Detach of them all and of the surface attachment
    // (doc/editor/level_tools.md "Connections").
    kit_connection_properties(
        m_kit_piece_editor.get_connection_rows(),
        m_kit_piece_editor.get_surface_attachment_text().empty() ? Kit_detach_row::with_connections : Kit_detach_row::shown
    );
    // U33: the piece switch and one switch per connector of the shape (doc/editor/level_tools.md "Connector switches").
    const std::vector<Kit_connector>& connectors = m_kit_piece_editor.get_connectors();
    if (connectors.empty()) {
        return;
    }
    add_entry(Property_row_id::properties_kit_connectors, "Connectors", [this]() {
        bool enabled = m_kit_piece_editor.get_connector_switches().connectors_enabled;
        if (ImGui::Checkbox("##", &enabled)) {
            m_kit_piece_editor.set_piece_connectors(enabled ? Kit_connector_state::enabled : Kit_connector_state::disabled);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", "Off disables every connector of the piece: none joins, snaps or is drawn.");
        }
    });
    for (std::size_t i = 0, end = connectors.size(); i < end; ++i) {
        const char* const         name  = connectors[i].name;
        const Kit_connector_types types = connectors[i].types;
        add_entry({Property_row_id::properties_kit_connector, i}, fmt::format("Connector {}", name), [this, name, types]() {
            const Kit_connector_switches& switches = m_kit_piece_editor.get_connector_switches();
            bool enabled = !switches.is_disabled(name);
            ImGui::BeginDisabled(!switches.connectors_enabled);
            if (ImGui::Checkbox("##", &enabled)) {
                m_kit_piece_editor.set_connector(name, enabled ? Kit_connector_state::enabled : Kit_connector_state::disabled);
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", "The connector joins and snaps when this and Connectors are both on.");
            }
            // C1.7: the connector types it accepts, one word each (no per-frame text building).
            for (unsigned int t = 0; t < c_connector_type_count; ++t) {
                if (types.contains(static_cast<Kit_connector_type>(t))) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", c_str(static_cast<Kit_connector_type>(t)));
                }
            }
        });
    }
}

void Properties::kit_connection_properties(Kit_connection_rows& connection_rows, const Kit_detach_row detach_row)
{
    const std::vector<Kit_connection_rows::Row>& rows = connection_rows.get_rows();
    for (std::size_t i = 0, end = rows.size(); i < end; ++i) {
        add_entry({Property_row_id::properties_kit_attachment, i}, fmt::format("Connection {}", rows[i].connector), [&connection_rows, i]() {
            const std::vector<Kit_connection_rows::Row>& current = connection_rows.get_rows();
            if (i >= current.size()) {
                return;
            }
            if (ImGui::SmallButton("Remove")) {
                connection_rows.remove_connection(current[i].connector);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", "Removes this connection, whichever piece records it (one undo entry); both pieces stay where they are.");
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(current[i].text.c_str());
        });
    }
    if (!rows.empty() || (detach_row == Kit_detach_row::shown)) {
        add_entry(Property_row_id::properties_kit_connectors_detach, "Detach", [&connection_rows]() {
            if (ImGui::SmallButton("Detach")) {
                connection_rows.detach();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", "Removes every connection of the node and its surface attachment (one undo entry); a surface attached piece moves to its home keeping its place in the world.");
            }
        });
    }
}

void Properties::kit_layout_properties(const std::shared_ptr<erhe::scene::Node>& layout)
{
    ERHE_PROFILE_FUNCTION();

    if (!layout || !carries_kit_layout(*layout)) {
        return;
    }
    Kit_layout_editor& editor = m_kit_layout_editor;
    editor.update(layout);
    if (!editor.is_ready()) {
        return;
    }
    if (!editor.get_problem().empty()) {
        add_entry(Property_row_id::properties_kit_layout_problem, "Problem", [&editor]() { kit_message_line(editor.get_problem()); });
        return;
    }
    add_entry(Property_row_id::properties_kit_layout_state, "Layout", [&editor]() { editor.state_line(); });
    for (const Kit_layout_row row : get_layout_rows(editor.get_pattern())) {
        add_entry({Property_row_id::properties_kit_layout_pattern, static_cast<uint64_t>(row)}, get_layout_row_name(row), [&editor, row]() { editor.pattern_row(row); });
    }
    add_entry(Property_row_id::properties_kit_layout_run, "Run", [&editor]() { editor.run_line(); });
    // A stairs layout places no item: its staircase is generated from the curve.
    const bool stairs = (editor.get_pattern().kind == Repeat_pattern_kind::stairs) || (editor.get_pattern().kind == Repeat_pattern_kind::floor);
    const std::span<const Kit_layout_item_rows> items = stairs ? std::span<const Kit_layout_item_rows>{} : editor.get_items();
    for (std::size_t i = 0, end = items.size(); i < end; ++i) {
        push_group({Property_row_id::properties_kit_layout_item, i}, std::string{items[i].label}, ImGuiTreeNodeFlags_DefaultOpen, m_indent);
        add_entry(Property_row_id::properties_kit_layout_item_shape, "Shape", [&editor, i]() { editor.item_shape_line(i); });
        const Kit_shape_definition* const shape = items[i].problem.empty() ? items[i].values.get_shape() : nullptr;
        if (shape != nullptr) {
            for (std::size_t j = 0, parameter_end = shape->parameters.size(); j < parameter_end; ++j) {
                add_entry({Property_row_id::properties_kit_layout_item_parameter, j}, std::string{shape->parameters[j].name}, [&editor, i, j]() { editor.item_parameter_row(i, j); });
            }
            for (std::size_t slot = 0, slot_end = shape->material_slots.size(); slot < slot_end; ++slot) {
                add_entry({Property_row_id::properties_kit_layout_item_material, slot}, shape->material_slots[slot] + " material", [&editor, i, slot]() { editor.item_material_row(i, slot); });
            }
        }
        add_entry(Property_row_id::properties_kit_layout_item_weight, "Weight", [&editor, i]() { editor.item_weight_row(i); });
        add_entry(Property_row_id::properties_kit_layout_item_remove, "Remove Item", [&editor, i]() { editor.item_remove_button(i); });
        pop_group();
    }
    if (!stairs) {
        add_entry(Property_row_id::properties_kit_layout_add_item, "Add Shape Item", [&editor]() { editor.add_item_button(); });
    }
    for (const Kit_layout_setting_row row : get_layout_setting_rows(editor.get_pattern())) {
        add_entry({Property_row_id::properties_kit_layout_setting, static_cast<uint64_t>(row)}, get_layout_setting_name(row), [&editor, row]() { editor.setting_row(row); });
    }
    add_entry(Property_row_id::properties_kit_layout_lock, "Lock", [&editor]() { editor.lock_buttons(); });
    if (!editor.get_message().empty()) {
        add_entry(Property_row_id::properties_kit_layout_message, "Message", [&editor]() { editor.message_line(); });
    }
    // C6.3, C9.2: a floor layout is a connection end: its connections, each with Remove, and Detach.
    if (is_floor_layout(*layout)) {
        m_floor_connection_rows.update(layout);
        kit_connection_properties(m_floor_connection_rows);
    }
}

void Properties::curve_edit(const std::shared_ptr<erhe::scene::Curve>& curve, const erhe::math::Curve_path& after, const char* const what)
{
    if (ImGui::IsItemActivated()) {
        m_curve_edit_before = curve->get_path();
        if (m_context.level_kits != nullptr) {
            m_context.level_kits->begin_layout_preview(curve);
        }
    }
    if (ImGui::IsItemEdited()) {
        curve->set_path(after);
    }
    if (ImGui::IsItemDeactivated() && (m_context.level_kits != nullptr)) {
        m_context.level_kits->end_layout_preview();
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_context.operation_stack->queue(std::make_shared<Curve_set_operation>(curve, m_curve_edit_before, curve->get_path(), what));
    }
}

void Properties::curve_properties(const std::shared_ptr<erhe::scene::Curve>& curve)
{
    ERHE_PROFILE_FUNCTION();

    if (!curve) {
        return;
    }
    add_entry(Property_row_id::properties_curve_closed, "Closed", [this, curve]() {
        bool closed = (curve->get_path().closure == erhe::math::Curve_closure::closed);
        if (ImGui::Checkbox("##", &closed)) {
            erhe::math::Curve_path after = curve->get_path();
            after.closure = closed ? erhe::math::Curve_closure::closed : erhe::math::Curve_closure::open;
            m_context.operation_stack->queue(std::make_shared<Curve_set_operation>(curve, curve->get_path(), after, closed ? "close" : "open"));
        }
    });
    add_entry(Property_row_id::properties_curve_point_count, "Points", [curve]() {
        ImGui::Text("%zu", curve->get_path().points.size());
    });
    add_entry(Property_row_id::properties_curve_length, "Length", [curve]() {
        ImGui::Text("%.4f", curve->get_table().get_length());
    });
    // The point edits of the curve tool (doc/editor/curves.md "Viewport editing"); its target is the selected curve.
    Curve_tool* const curve_tool = m_context.curve_tool;
    if ((curve_tool != nullptr) && (curve_tool->get_target_curve() == curve)) {
        add_entry(Property_row_id::properties_curve_edit, "Add Point", [curve_tool]() {
            const bool open = curve_tool->can_run(Curve_tool_action::add_point_at_start);
            ImGui::BeginDisabled(!open);
            if (ImGui::SmallButton("At Start")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::add_point_at_start));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("At End")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::add_point_at_end));
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Extends an open curve along its end tangent.\nCtrl+click on the curve in a viewport inserts a point there.");
            }
        });
        add_entry(Property_row_id::properties_curve_selected_points, "Selected Points", [curve_tool]() {
            ImGui::BeginDisabled(!curve_tool->can_run(Curve_tool_action::set_kind_corner));
            if (ImGui::SmallButton("Corner")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::set_kind_corner));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Smooth")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::set_kind_smooth));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Free")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::set_kind_free));
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!curve_tool->can_run(Curve_tool_action::remove_points));
            if (ImGui::SmallButton("Remove")) {
                static_cast<void>(curve_tool->run(Curve_tool_action::remove_points));
            }
            ImGui::EndDisabled();
        });
    }
    const std::size_t point_count = curve->get_path().points.size();
    for (std::size_t i = 0; i < point_count; ++i) {
        while (m_curve_point_labels.size() <= i) {
            m_curve_point_labels.push_back(fmt::format("Point {}", m_curve_point_labels.size()));
        }
        push_group({Property_row_id::properties_curve_point, i}, m_curve_point_labels.at(i).c_str(), ImGuiTreeNodeFlags_DefaultOpen, m_indent);
        add_entry({Property_row_id::properties_curve_position, i}, "Position", [this, curve, i]() {
            erhe::math::Curve_path after = curve->get_path();
            if (i >= after.points.size()) {
                return;
            }
            ImGui::DragFloat3("##", &after.points[i].position.x, 0.01f);
            curve_edit(curve, after, "point position");
        });
        add_entry({Property_row_id::properties_curve_kind, i}, "Kind", [this, curve, i]() {
            const erhe::math::Curve_path& before = curve->get_path();
            if (i >= before.points.size()) {
                return;
            }
            static constexpr const char* c_kind_strings[] = { "Corner", "Smooth", "Free" };
            int kind = static_cast<int>(before.points[i].kind);
            if (ImGui::Combo("##", &kind, c_kind_strings, 3)) {
                erhe::math::Curve_path after = before;
                erhe::math::set_curve_point_kind(after.points, i, after.closure, static_cast<erhe::math::Curve_point_kind>(kind));
                m_context.operation_stack->queue(std::make_shared<Curve_set_operation>(curve, before, after, "point kind"));
            }
        });
        if (curve->get_path().points[i].kind != erhe::math::Curve_point_kind::corner) {
            const auto handle_row = [this, curve, i](const erhe::math::Curve_handle handle) {
                erhe::math::Curve_path after = curve->get_path();
                if (i >= after.points.size()) {
                    return;
                }
                erhe::math::Curve_point& point = after.points[i];
                glm::vec3 offset = (handle == erhe::math::Curve_handle::in) ? point.in_handle : point.out_handle;
                if (ImGui::DragFloat3("##", &offset.x, 0.01f)) {
                    erhe::math::set_curve_handle(point, handle, offset);
                }
                curve_edit(curve, after, "point handle");
            };
            add_entry({Property_row_id::properties_curve_in_handle, i}, "In Handle", [handle_row]() { handle_row(erhe::math::Curve_handle::in); });
            add_entry({Property_row_id::properties_curve_out_handle, i}, "Out Handle", [handle_row]() { handle_row(erhe::math::Curve_handle::out); });
        }
        pop_group();
    }
}

void Properties::brush_placement_properties(const erhe::scene::Node& node)
{
    ERHE_PROFILE_FUNCTION();

    // The brush, facet and corner are generic rows of the node itself
    // (doc/erhe/property_system.md 4.11); the polygon counts of the brush
    // are the rows of the "Polygons" group (a shared property group hook).
    const std::optional<Brush_placement_data> placement = read_brush_placement(node);
    if (!placement.has_value()) {
        return;
    }
    const std::shared_ptr<Brush>& brush = placement.value().brush;
    if (!brush) {
        return;
    }
    const std::map<GEO::index_t, std::vector<GEO::index_t>>& facets = brush->get_corner_count_to_facets();
    for (const auto& i : facets) {
        const GEO::index_t corner_count  = i.first;
        const std::size_t  polygon_count = i.second.size();

        while (m_ngon_labels.size() <= corner_count) {
            m_ngon_labels.push_back(fmt::format("{}-gons", m_ngon_labels.size()));
        }

        add_entry(
            {Property_row_id::properties_ngon, corner_count},
            m_ngon_labels.at(corner_count).c_str(),
            [polygon_count]() {
                ImGui::Text("%zu", polygon_count);
            }
        );
    }
}

void Properties::on_begin()
{
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 0.0f);
}

void Properties::on_end()
{
    ImGui::PopStyleVar();
}

void Properties::node_physics_properties(const erhe::scene::Node& node)
{
    ERHE_PROFILE_FUNCTION();

    erhe::physics::IRigid_body* rigid_body = get_node_rigid_body(node);
    if (rigid_body == nullptr) {
        return;
    }

    const glm::mat4 transform = rigid_body->get_world_transform();
    const glm::vec3 pos       = glm::vec3{transform * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};

    add_entry(Property_row_id::properties_rigid_body, "Rigid Body", [=](){ ImGui::TextUnformatted(rigid_body->get_debug_label()); });
    add_entry(Property_row_id::properties_position, "Position",   [=](){ ImGui::Text("%.2f, %.2f, %.2f", pos.x, pos.y, pos.z); });

    //bool allow_sleeping = rigid_body->get_allow_sleeping();
    //ImGui::Text("Allow Sleeping: %s", allow_sleeping ? "Yes" : "No");
    //if (allow_sleeping && ImGui::Button("Disallow Sleeping")) {
    //    rigid_body->set_allow_sleeping(false);
    //}
    //if (!allow_sleeping && ImGui::Button("Allow Sleeping")) {
    //    rigid_body->set_allow_sleeping(true);
    //}

    const std::shared_ptr<erhe::physics::ICollision_shape> collision_shape = rigid_body->get_collision_shape();
    if (collision_shape) {
        const glm::vec3 com = collision_shape->get_center_of_mass();
        add_entry(Property_row_id::properties_collision_shape, "Collision Shape",      [=](){ ImGui::TextUnformatted(collision_shape->describe().c_str()); });
        add_entry(Property_row_id::properties_local_center_of_mass, "Local Center of Mass", [=](){ ImGui::Text("%.2f, %.2f, %.2f", com.x, com.y, com.z); });
    }

    // Static bodies have no motion properties (Jolt).
    if (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_static) {
        add_entry(Property_row_id::properties_local_inertia, "Local Inertia", [rigid_body](){
            const glm::mat4 local_inertia = rigid_body->get_local_inertia();
            ImGui::Text("%.3f, %.3f, %.3f", local_inertia[0][0], local_inertia[1][1], local_inertia[2][2]);
        });
    }
    // The authored rigid body state (motion mode, trigger, mass, gravity
    // factor, initial velocities, center of mass, physics material,
    // collision filter, collision mesh) is the generic rows of the same
    // "Rigid Body" group (doc/erhe/property_system.md 4.26), drawn above
    // these.
}


// The warning row of a joint settings item whose limits Box3D does not
// simulate exactly (erhe::physics::describe_box3d_incompatibility), shown
// whatever backend this editor is built with: the settings are the
// erhe::physics joint contract, and this says whether they are portable.
void Properties::node_navigation_properties(const std::shared_ptr<erhe::scene::Node>& node)
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(node.get());
    if (!scene_root || (node == scene_root->get_scene().get_root_node())) {
        return;
    }
    add_entry(Property_row_id::properties_navigation_seed, "Navigation Seed", [this, node]() {
        bool is_seed = ((node->get_flag_bits() & Editor_item_flags::navigation_seed) != 0u);
        if (ImGui::Checkbox("##", &is_seed)) {
            const std::shared_ptr<Operation> operation = make_navigation_seed_operation(
                std::vector<std::shared_ptr<erhe::Item_base>>{node},
                is_seed ? Navigation_seed_state::marked : Navigation_seed_state::unmarked
            );
            if (operation) {
                m_context.operation_stack->queue(operation);
            }
        }
    }, "The node's origin is a navigation seed: a place the viewer can stand, from which the navigation mesh's reachable area is flooded.");
}

// The seed change sites of the scene's "Navigation" group (doc/editor/navigation.md "Seeds").
void Properties::navigation_seed_properties(Scene_root& scene_root)
{
    const std::weak_ptr<Scene_root> weak_scene_root = scene_root.shared_from_this();
    add_entry(Property_row_id::properties_seeds, "Seeds", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        ImGui::Text("%zu", root->get_navigation_seed_count());
    }, "The scene's navigation seed nodes (Properties > Navigation Seed on a node).");
    add_entry(Property_row_id::properties_selected, "Selected", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        if (ImGui::Button("Mark Selected As Seeds")) {
            static_cast<void>(queue_mark_selected_navigation_seeds(m_context, *root, Navigation_seed_state::marked));
        }
        ImGui::SameLine();
        if (ImGui::Button("Unmark Selected")) {
            static_cast<void>(queue_mark_selected_navigation_seeds(m_context, *root, Navigation_seed_state::unmarked));
        }
    }, "Marks or unmarks the selected nodes of this scene as navigation seeds, one undo step.");
    add_entry(Property_row_id::properties_seed_nodes, "Seed Nodes", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        if (ImGui::Button("Select Seeds")) {
            select_navigation_seeds(m_context, *root);
        }
        ImGui::SameLine();
        const std::optional<glm::vec3> camera_position = get_navigation_seed_camera_position(m_context, *root);
        ImGui::BeginDisabled(!camera_position.has_value());
        if (ImGui::Button("Add Seed At Camera") && camera_position.has_value()) {
            static_cast<void>(queue_add_navigation_seed(m_context, *root, camera_position.value()));
        }
        ImGui::EndDisabled();
    }, "Select Seeds replaces the selection with the seed nodes. Add Seed At Camera adds an empty node 'Navigation Seed' at the camera of the last hovered viewport showing this scene, one undo step.");
}

// doc/editor/navigation.md "Job": the rows exist with ERHE_USE_DETOUR, Build with ERHE_USE_RECAST.
void Properties::navigation_mesh_properties(Scene_root& scene_root)
{
#if defined(ERHE_USE_DETOUR)
    const std::weak_ptr<Scene_root> weak_scene_root = scene_root.shared_from_this();
    add_entry(Property_row_id::properties_navigation_mesh, "Navigation Mesh", [weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
        ImGui::TextWrapped("%s", root->get_navigation().get_status_text().c_str());
    }, "The scene's navigation mesh: polygons, islands, reachable area, tiles and build time, and why it is stale.");
    add_entry(Property_row_id::properties_navigation_build, "Navigation Build", [this, weak_scene_root]() {
        const std::shared_ptr<Scene_root> root = weak_scene_root.lock();
        if (!root) {
            return;
        }
#   if defined(ERHE_USE_RECAST)
        if (ImGui::Button("Build")) {
            const std::string refusal = get_navigation_build_refusal(*root);
            if (refusal.empty()) {
                request_navigation_build(m_context, root, {}, {});
            } else {
                log_operations->warn("{}", refusal);
            }
        }
        ImGui::SameLine();
#   endif
        if (ImGui::Button("Clear")) {
            // Clear detaches the visualization node: not at ImGui time (doc/editor/coding_rules.md "ImGui-time work").
            m_context.imgui_windows->queue([this, weak_scene_root]() {
                const std::shared_ptr<Scene_root> queued_root = weak_scene_root.lock();
                if (queued_root) {
                    clear_navigation(m_context, *queued_root);
                }
            });
        }
    }, "Build queues Build Navigation Mesh (Mesh menu): the scene is read-only while it runs. Clear removes the navigation mesh and its saved item.");
#else
    static_cast<void>(scene_root);
#endif
}

void Properties::joint_limits_portability(const erhe::physics::Physics_joint_settings& settings)
{
    const std::optional<std::string> note = erhe::physics::describe_box3d_incompatibility(settings.get_axis_limits());
    if (!note.has_value()) {
        return;
    }
    add_entry(Property_row_id::properties_box3d, "Box3D", [text = note.value()](){
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 160, 32, 255));
        ImGui::TextWrapped("Not fully Box3D compatible: %s", text.c_str());
        ImGui::PopStyleColor();
    });
}

void Properties::joint_properties(Joint& joint)
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<erhe::physics::Physics_joint_settings> settings = joint.get_settings();
    if (settings) {
        joint_limits_portability(*settings);
    }

    // The two frame nodes, the joint settings and the collision flag are
    // generic property rows (doc/erhe/property_system.md section 4.17); the
    // actions and the diagnostic remain here.
    add_entry(
        Property_row_id::properties_connect, "Connect",
        [this, &joint]() {
            if (ImGui::Button("Connect to Selected Node", ImVec2{-FLT_MIN, 0.0f})) {
                const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_context.selection->get_selected_items();
                const std::shared_ptr<erhe::scene::Node> frame_0 = joint.get_body_0();
                for (const std::shared_ptr<erhe::Item_base>& selected_item : selected_items) {
                    const std::shared_ptr<erhe::scene::Node> selected_node = std::dynamic_pointer_cast<erhe::scene::Node>(selected_item);
                    if (selected_node && (selected_node != frame_0)) {
                        joint.set_body_1(selected_node);
                        break;
                    }
                }
            }
        },
        "Names the first selected node other than the joint's first frame node as the second frame node"
    );

    add_entry(Property_row_id::properties_constraint, "Constraint", [&joint]() {
        ImGui::TextUnformatted((joint.get_constraint() != nullptr) ? "Created" : "Pending");
    });

    add_entry(
        Property_row_id::properties_rebuild, "Rebuild",
        [&joint]() {
            if (ImGui::Button("Rebuild Joint", ImVec2{-FLT_MIN, 0.0f})) {
                joint.rebuild();
            }
        },
        "Recreates the constraint, re-capturing the joint frames; use after moving the nodes"
    );
}

// Developer diagnostics (R3 of doc/editor/properties_window.md): the
// whole flag word as text. The authored bits are property rows
// (Item_base::lock_edit_property and the other flag bridges); the rest are
// transient presentation state and not editable here.
void Properties::item_flags(const std::shared_ptr<erhe::Item_base>& item)
{
    ERHE_PROFILE_FUNCTION();

    add_entry(Property_row_id::properties_flags, "Flags", [item]() {
        ImGui::TextWrapped("%s", erhe::Item_flags::to_string(item->get_flag_bits()).c_str());
    });
}

[[nodiscard]] auto show_item_details(const erhe::Item_base* const item)
{
    return !erhe::is<Rendertarget_mesh>(item);
}

// The per-item part of the window (R3 / R5 of
// doc/editor/properties_window.md): the read-only diagnostics of the
// item's class, the actions, and the list editors that have no property
// form (the scene's settings block, a collision filter's system lists,
// joint limits and drives), all drawn per item and
// disabled while the item is sealed.
void Properties::item_diagnostics(const std::shared_ptr<erhe::Item_base>& item)
{
    // The ungrouped diagnostic rows of an item; the grouped ones are the
    // shared property group hooks registered in the constructor.
    const auto& joint            = std::dynamic_pointer_cast<Joint                  >(item);
    const auto& joint_settings   = std::dynamic_pointer_cast<erhe::physics::Physics_joint_settings>(item);
    const auto& light            = std::dynamic_pointer_cast<erhe::scene::Light     >(item);
    const auto& mesh             = std::dynamic_pointer_cast<erhe::scene::Mesh      >(item);
    const auto& node             = std::dynamic_pointer_cast<erhe::scene::Node      >(item);

    const bool edit_disabled = item->is_lock_edit();
    if (edit_disabled) {
        ImGui::BeginDisabled();
    }
    if (joint)            { joint_properties(*joint); }
    if (joint_settings)   { joint_limits_portability(*joint_settings); }
    if (light)            { light_properties(*light); }
    if (mesh)             { mesh_properties(*mesh); }
    if (node)             { node_navigation_properties(node); }
    if (edit_disabled) {
        ImGui::EndDisabled();
    }
}

void Properties::item_properties(const std::shared_ptr<erhe::Item_base>& item_in)
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<erhe::Item_base>& item = item_in;
    if (!item) {
        return;
    }
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Framed;
    if (!erhe::is<Rendertarget_mesh>(item.get())) {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }

    // TODO: Avoid formatting this label every frame. Store it somewhere; storage needs to
    //       be able to handle multiple items. Avoid storing the label in the item, as that
    //       would require adding a string member to all items, and most items don't need it.
    std::string group_label = fmt::format(
        "{} {}",
        item->get_type_name().data(),
        item->get_name()
    );
    push_group({Property_row_id::properties_item, item->get_id()}, group_label.c_str(), flags, m_indent);
    if (show_item_details(item.get()) && m_context.developer_mode) {
        add_entry(Property_row_id::properties_id, "Id", [item]() { ImGui::Text("%u", static_cast<unsigned int>(item->get_id())); });
        item_flags(item);
    }

    item_diagnostics(item);

    // The registered rows of the item, the values of its attached groups
    // among them (doc/erhe/property_system.md section 4.23).
    dependency_properties(item);

    pop_group();
}

void Properties::dependency_properties(const std::shared_ptr<erhe::Item_base>& item)
{
    m_dependency_rows.add_rows(*this, std::vector<std::shared_ptr<erhe::Item_base>>{item});
}

// The material preview and the BRDF slice for a selected material; the
// material rows themselves are the registered rows of its section.
void Properties::material_properties(const std::vector<std::shared_ptr<erhe::Item_base>>& items)
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<erhe::primitive::Material> selected_material = get<erhe::primitive::Material>(items);
    m_inspected_material = selected_material;
    if (!selected_material) {
        return;
    }

    const auto  available_size = ImGui::GetContentRegionAvail();
    const float area_size_0    = std::min(available_size.x, available_size.y);
    const int   area_size      = std::max(1, static_cast<int>(area_size_0));
    // ImGui time: request the preview and the slice; Material_preview::update
    // and Brdf_slice::update render / apply them in the prepare phase, and
    // the draws below show the previous render (doc/editor/render_thread.md
    // section 2.6).
    m_context.material_preview->request_preview(selected_material, area_size);
    m_context.material_preview->show_preview();

    if ((m_context.brdf_slice != nullptr) && (m_context.brdf_slice->get_node() != nullptr)) {
        if (ImGui::TreeNodeEx("BRDF Slice", ImGuiTreeNodeFlags_None)) {
            m_context.brdf_slice->show_brdf_slice(selected_material, area_size);
            ImGui::TreePop();
        }
    }
}

auto Properties::effective_items() -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    const std::shared_ptr<erhe::Item_base> target = m_target.lock();
    if (target) {
        m_target_items.clear();
        m_target_items.push_back(target);
        return m_target_items;
    }

    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_context.selection->get_selected_items();

    // Individual mode shows one section per item: the active item
    // (doc/editor/active_item.md D5) comes first, the rest keep selection order.
    // Combined mode groups by owner type, where the order does not show.
    if (m_selection_mode != Selection_mode::individual) {
        return selected_items;
    }
    const std::shared_ptr<erhe::Item_base> active_item = m_context.selection->get_active_item();
    if (!active_item) {
        return selected_items;
    }
    const std::vector<std::shared_ptr<erhe::Item_base>>::const_iterator i = std::find(selected_items.begin(), selected_items.end(), active_item);
    if (i == selected_items.end()) {
        return selected_items;
    }
    m_ordered_items.clear();
    m_ordered_items.reserve(selected_items.size());
    m_ordered_items.push_back(active_item);
    for (const std::shared_ptr<erhe::Item_base>& item : selected_items) {
        if (item != active_item) {
            m_ordered_items.push_back(item);
        }
    }
    return m_ordered_items;
}

void Properties::set_target(const std::shared_ptr<erhe::Item_base>& item)
{
    m_target = item;
    reset_terrain_grid_state();
}

void Properties::target_selector_imgui()
{
    static const char* const c_selection_mode_names[] = {"Individual", "Combined"};
    int selection_mode = static_cast<int>(m_selection_mode);
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("Individual").x + ImGui::GetFrameHeight() + 3.0f * ImGui::GetStyle().FramePadding.x);
    if (ImGui::Combo("##selection_mode", &selection_mode, c_selection_mode_names, IM_ARRAYSIZE(c_selection_mode_names))) {
        m_selection_mode = static_cast<Selection_mode>(selection_mode);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Multi-selection: Individual shows every item on its own; Combined edits the items of each type together");
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("Pin");
    ImGui::SameLine();
    const bool was_pinned = !m_target.expired();
    std::shared_ptr<erhe::Item_base> value = m_target.lock();
    Item_reference_options options;
    options.none_text                   = "(selection)";
    options.show_select_button          = false;
    // Any item type: the widget iterates the type bits, so an all-ones mask
    // accepts every leaf payload (plus content-library assets, unwrapped).
    if (item_reference_imgui(m_context, "properties_target", value, ~uint64_t{0}, options)) {
        m_target = value;
    }
    if (was_pinned) {
        ImGui::SameLine();
        ImGui::TextDisabled("(pinned)");
    }
    ImGui::Separator();
}

void Properties::hidden()
{
    m_dependency_rows.abandon_edit();
    m_kit_layout_editor.abandon_edit();
    cancel_terrain_blend_preview();
}

void Properties::imgui()
{
    ERHE_PROFILE_FUNCTION();

    reset();

    target_selector_imgui();

    const std::vector<std::shared_ptr<erhe::Item_base>>& items = effective_items();

    const bool combined = (items.size() > 1) && (m_selection_mode == Selection_mode::combined);
    if (!combined) {
        int id = 0;
        for (const auto& item : items) {
            ImGui::PushID(id++);
            ERHE_DEFER( ImGui::PopID(); );
            ERHE_VERIFY(item);
            item_properties(item);
        }
    } else {
        // Multi-selection: one row set per selected property owner type
        // (the items of one type edit together, with mixed-value display
        // and one operation per edit), in the order the types first appear,
        // so an item of a different type never hides another's rows.
        for (std::vector<std::shared_ptr<erhe::Item_base>>& group : m_type_groups) {
            group.clear();
        }
        std::size_t group_count = 0;
        const auto add_to_group = [this, &group_count](const std::shared_ptr<erhe::Item_base>& item) {
            const erhe::property::Owner_type owner_type = item->get_property_owner_type();
            std::size_t group_index = 0;
            while ((group_index < group_count) && (m_type_groups[group_index].front()->get_property_owner_type() != owner_type)) {
                ++group_index;
            }
            if (group_index == group_count) {
                if (m_type_groups.size() == group_count) {
                    m_type_groups.emplace_back();
                }
                ++group_count;
            }
            m_type_groups[group_index].push_back(item);
        };
        for (const std::shared_ptr<erhe::Item_base>& selected : items) {
            add_to_group(selected);
        }
        for (std::size_t group_index = 0; group_index < group_count; ++group_index) {
            const std::vector<std::shared_ptr<erhe::Item_base>>& group = m_type_groups[group_index];
            // One section per owner type of the selection: its key and the type.
            push_group(
                {Property_row_id::properties_combined_items, combine_property_row_scope(m_context.selection->get_selection_key(), group.front()->get_property_owner_type())},
                (group_count == 1)
                    ? fmt::format("Properties ({} items)", group.size())
                    : fmt::format("{} Properties ({} item{})", group.front()->get_type_name(), group.size(), (group.size() == 1) ? "" : "s"),
                ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed,
                m_indent
            );
            m_dependency_rows.add_rows(*this, group);
            pop_group();
        }
        // The rows hold their own snapshot; the scratch must not pin the
        // items between frames (scene-close leak class).
        for (std::vector<std::shared_ptr<erhe::Item_base>>& group : m_type_groups) {
            group.clear();
        }
    }

    const auto selected_animation = get<erhe::scene::Animation>(items);
    if (selected_animation) {
        animation_properties(selected_animation);
    }

    const auto selected_skin = get<erhe::scene::Skin>(items);
    if (selected_skin) {
        skin_properties(*selected_skin.get());
    }

    show_entries();
    m_dependency_rows.end_lost_edit();
    end_lost_terrain_blend_edit();
    m_kit_layout_editor.end_lost_edit();

    material_properties(items);

    // The active-item-first scratch must not pin the selection between frames
    // (scene-close leak class); the capacity is kept.
    m_ordered_items.clear();
}

}
