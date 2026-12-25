#include "tools/clipboard.hpp"
#include "config/generated/editor_settings_config.hpp"

#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "editor_log.hpp"
#include "app_message_bus.hpp"
#include "items.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "prefabs/prefab_library.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_root.hpp"
#include "schematic/schematic_copied_links.hpp"
#include "scene/scene_view.hpp"
#include "terrain/terrain.hpp"
#include "tools/tools.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_profile//profile.hpp"

#include <algorithm>
#include <functional>

namespace editor {

namespace {

// Collects, without duplicates, the materials of every mesh in the subtree
// that have NO live home - not known to the asset manager (no defining
// scene record, no loaded container, not builtin) and not hosted - i.e. the
// pasted content whose ownership the paste site must decide (R5.2b: mesh
// registration never claims ownership). Materials with a live home keep it
// and get a reference listing from register_mesh.
void collect_orphan_materials(
    const std::shared_ptr<erhe::Hierarchy>&                  hierarchy,
    Asset_manager* const                                     asset_manager,
    std::vector<std::shared_ptr<erhe::primitive::Material>>& out_materials
)
{
    if (!hierarchy) {
        return;
    }
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(hierarchy);
    if (mesh) {
        for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
            const std::shared_ptr<erhe::primitive::Material>& material = primitive.material;
            if (!material || (material->get_item_host() != nullptr)) {
                continue;
            }
            if ((asset_manager != nullptr) && asset_manager->is_managed(*material)) {
                continue;
            }
            if (std::find(out_materials.begin(), out_materials.end(), material) == out_materials.end()) {
                out_materials.push_back(material);
            }
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
        collect_orphan_materials(child, asset_manager, out_materials);
    }
}

// Collects everything a held clipboard item keeps alive: the item subtree
// itself plus, transitively, mesh materials, skins and material textures.
// See Clipboard::collect_pinned_items.
void collect_clipboard_pins(const std::shared_ptr<erhe::Item_base>& item, std::unordered_set<const erhe::Item_base*>& out_pinned)
{
    if (!item) {
        return;
    }
    const auto insert = [&out_pinned](const erhe::Item_base& kept_item) {
        out_pinned.insert(&kept_item);
    };
    out_pinned.insert(item.get());
    visit_items_kept_by(*item, insert);
    {
        const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(item);
        if (mesh) {
            if (mesh->skin) {
                out_pinned.insert(mesh->skin.get());
            }
            for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
                const std::shared_ptr<erhe::primitive::Material>& material = primitive.material;
                if (!material) {
                    continue;
                }
                out_pinned.insert(material.get());
                visit_items_kept_by(*material, insert);
            }
        }
    }
    const std::shared_ptr<erhe::Hierarchy> hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
    if (hierarchy) {
        for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
            collect_clipboard_pins(child, out_pinned);
        }
    }
}

// Collects, without duplicates, every manager-owned asset type reachable
// from a clipboard item: the item itself when it is one, and the pasted
// meshes' primitive materials. See Clipboard::update_asset_userships.
void collect_managed_assets(const std::shared_ptr<erhe::Item_base>& item, std::vector<std::shared_ptr<erhe::Item_base>>& out_assets)
{
    if (!item) {
        return;
    }
    const auto consider = [&out_assets](const std::shared_ptr<erhe::Item_base>& candidate) {
        if (!candidate || !is_manager_owned_asset_type(asset_type_from_item(*candidate))) {
            return;
        }
        if (std::find(out_assets.begin(), out_assets.end(), candidate) == out_assets.end()) {
            out_assets.push_back(candidate);
        }
    };
    consider(item);
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(item);
    if (mesh) {
        for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
            consider(primitive.material);
        }
    }
    const std::shared_ptr<erhe::Hierarchy> hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
    if (hierarchy) {
        for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
            collect_managed_assets(child, out_assets);
        }
    }
}

// The loaded prefab whose template owns the given material, if any: a pasted
// prefab-instance subtree carries the template's shared, deliberately
// unhosted materials.
auto find_owning_prefab(
    App_context&                                      context,
    const std::shared_ptr<erhe::primitive::Material>& material
) -> std::shared_ptr<Prefab>
{
    if (context.prefab_library == nullptr) {
        return {};
    }
    for (const auto& [key, prefab] : context.prefab_library->get_prefabs()) {
        if (!prefab) {
            continue;
        }
        const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = prefab->materials;
        if (std::find(materials.begin(), materials.end(), material) != materials.end()) {
            return prefab;
        }
    }
    return {};
}

} // namespace

Clipboard_paste_command::Clipboard_paste_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Clipboard.paste"}
    , m_context{context}
{
}

void Clipboard_paste_command::try_ready()
{
    if (m_context.clipboard->try_ready()) {
        set_ready();
    }
}

auto Clipboard_paste_command::try_call() -> bool
{
    // A graph editor holding the edit focus pastes its own clipboard (doc/editor/selection.md "Edit focus").
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    if (graph_editor != nullptr) {
        return graph_editor->request_paste();
    }
    return m_context.clipboard->try_paste();
}

Clipboard::Clipboard(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus)
    : m_paste_command{commands, context}
    , m_context      {context}
{
    ERHE_PROFILE_FUNCTION();

    commands.register_command(&m_paste_command);
    commands.bind_command_to_key(&m_paste_command, erhe::window::Key_insert, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_shift);
    commands.bind_command_to_key(&m_paste_command, erhe::window::Key_v,      erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_menu(&m_paste_command, "Edit.Paste");
    m_paste_command.set_host(this);

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [&](Hover_scene_view_message& message) {
            // A closed viewport's Scene_view is being destroyed: drop any cached
            // pointer to it so try_ready() / get_hierarchy() do not dereference a
            // dead Scene_view (#256).
            if (message.destroyed_scene_view != nullptr) {
                if (m_hover_scene_view == message.destroyed_scene_view) {
                    m_hover_scene_view = nullptr;
                }
                if (m_last_hover_scene_view == message.destroyed_scene_view) {
                    m_last_hover_scene_view = nullptr;
                }
            }
            m_hover_scene_view = message.scene_view;
            if (message.scene_view != nullptr) {
                m_last_hover_scene_view = message.scene_view;
                m_last_hover_scene_item_tree = nullptr;
            }
        }
    );
    m_hover_scene_item_tree_subscription = app_message_bus.hover_scene_item_tree.subscribe(
        [&](Hover_scene_item_tree_message& message) {
            m_last_hover_scene_item_tree = message.scene_root.get();
            if (message.scene_root) {
                m_last_hover_scene_view = nullptr;
            }
        }
    );
}

auto Clipboard::try_ready() -> bool
{
    // TODO Paste into content library
    Selection& selection = *m_context.selection;
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_selected_items();

    // Any prim takes pasted children (doc/erhe/usd_compatibility_design.md C5).
    const std::shared_ptr<erhe::Typed> target_prim = get<erhe::Typed>(selected_items);
    return !m_contents.empty() && target_prim;
}

[[nodiscard]] auto Clipboard::resolve_paste_target() -> std::shared_ptr<erhe::Hierarchy>
{
    if (m_last_hover_scene_item_tree != nullptr) {
        const std::shared_ptr<erhe::Hierarchy>& root = m_last_hover_scene_item_tree->get_scene().get_root_node();
        if (root) {
            return root;
        }
    }

    Selection& selection = *m_context.selection;
    // doc/editor/active_item.md D6: the paste target is the active hierarchy
    // item.
    const std::shared_ptr<erhe::Hierarchy> active_hierarchy = selection.get_active_item_as<erhe::Hierarchy>();
    if (active_hierarchy) {
        return active_hierarchy;
    }

    // Paste is a command: it targets the active scene's selection (plus
    // non-hosted items), never a hierarchy selected in another scene.
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_command_target_selection();
    const std::shared_ptr<erhe::Hierarchy>& selected_hierarchy = get<erhe::Hierarchy>(selected_items);
    if (selected_hierarchy) {
        return selected_hierarchy;
    }

    if (m_last_hover_scene_view != nullptr) {
        const std::shared_ptr<Scene_root> scene_root = m_last_hover_scene_view->get_scene_root();
        if (scene_root) {
            const erhe::scene::Scene& scene = scene_root->get_scene();
            std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
            const std::shared_ptr<erhe::Hierarchy>& hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(root_node);
            if (hierarchy) {
                return hierarchy;
            }
        }
    }
    return {};
}

auto Clipboard::try_paste() -> bool
{
    const std::shared_ptr<erhe::Hierarchy>& target = resolve_paste_target();
    if (!target) {
        return false;
    }
    const std::size_t index_in_parent = target->get_child_count();
    return try_paste(target, index_in_parent);
}

auto Clipboard::try_paste(
    const std::shared_ptr<erhe::Hierarchy>& target_parent,
    const std::size_t                       index_in_parent,
    const std::optional<Hover_placement>&   placement
) -> bool
{
    if (!target_parent) {
        return false;
    }
    const std::optional<std::string> layout_refusal = locked_layout_child_refusal(*target_parent);
    if (layout_refusal.has_value()) {
        log_tools->info("Paste refused: {}", layout_refusal.value());
        return false;
    }
    const std::optional<std::string> terrain_refusal = terrain_child_refusal(*target_parent);
    if (terrain_refusal.has_value()) {
        log_tools->info("Paste refused: {}", terrain_refusal.value());
        return false;
    }
    // TODO Paste into content library

    m_context.operation_stack->end_parameter_preview();
    Compound_operation::Parameters compound_parameters{};

    std::vector<std::shared_ptr<erhe::Hierarchy>> pasted_hierarchies;
    std::vector<Hierarchy_copy>                   copies;
    for (const auto& item : m_contents) {
        const auto& src_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
        if (!src_hierarchy) {
            continue;
        }
        std::shared_ptr<erhe::Item_base> clone_of_item = item->clone();
        ERHE_VERIFY(clone_of_item); // the clipboard holds clonable items only (copy_refusal())
        const auto& dst_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(clone_of_item);
        if (dst_hierarchy) {
            remap_copied_surface_attachments(*src_hierarchy, *dst_hierarchy);
            copies.push_back(Hierarchy_copy{.source = src_hierarchy, .copy = dst_hierarchy});
        }

        // Clones keep the source name; pasting is where a duplicate
        // wants a distinguishing name, so rename the pasted root here
        // (descendants keep their names).
        clone_of_item->set_name(item->get_name() + " Copy");

        pasted_hierarchies.push_back(dst_hierarchy);
    }

    // The inserts below keep the world transform a pasted node has, so the move is made here.
    if (placement.has_value()) {
        std::vector<erhe::scene::Node*> pasted_nodes;
        for (const std::shared_ptr<erhe::Hierarchy>& pasted_hierarchy : pasted_hierarchies) {
            erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(pasted_hierarchy.get());
            if (node != nullptr) {
                pasted_nodes.push_back(node);
            }
        }
        place_nodes_at(pasted_nodes, placement.value(), m_context.editor_settings->item_placement.mode);
    }

    // Ownership of materials carried by the pasted meshes is decided HERE
    // (R5.2b: mesh registration never claims ownership). Per ORPHAN
    // material (one with a live home - a defining scene record, a loaded
    // container, hosting - keeps its owner and gets a reference listing
    // from register_mesh):
    // - already listed in the target scene's library (e.g. a prefab template
    //   resource the scene already references): nothing to do;
    // - owned by a loaded prefab template (pasted prefab-instance subtree):
    //   list the template's resources as reference entries, exactly like
    //   scene load / instantiate do (direct, not undoable - matching
    //   the prefab template keeps owning it);
    // - otherwise the source scene is gone AND its record was released: the
    //   target scene claims the definition, undoably with the paste itself
    //   and BEFORE the node insert, so register_mesh sees a definition.
    Scene_root* const target_scene_root = find_scene_root_for_item(m_context, *target_parent);
    if (target_scene_root != nullptr) {
        std::vector<std::shared_ptr<erhe::primitive::Material>> orphan_materials;
        for (const std::shared_ptr<erhe::Hierarchy>& pasted_hierarchy : pasted_hierarchies) {
            collect_orphan_materials(pasted_hierarchy, m_context.asset_manager, orphan_materials);
        }
        const std::shared_ptr<Content_library> content_library = target_scene_root->get_content_library();
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        for (const std::shared_ptr<erhe::primitive::Material>& material : orphan_materials) {
            if (content_library->has_item(*material)) {
                continue;
            }
            const std::shared_ptr<Prefab> owning_prefab = find_owning_prefab(m_context, material);
            if (owning_prefab) {
                // The prefab template owns it; the pasted mesh binding is
                // what gives it a material slot, so the target scene lists
                // nothing (doc/erhe/usd_compatibility_design.md U4).
                continue;
            }
            log_scene->info(
                "Paste re-registers material '{}' into scene '{}': its source scene is gone, so the"
                " target scene becomes the defining scene (undo removes the definition again).",
                material->get_name(),
                target_scene_root->get_name()
            );
            compound_parameters.operations.push_back(
                make_library_attach_operation(
                    m_context,
                    content_library,
                    material,
                    Gltf_source_reference{
                        .item_name = material->get_name(),
                        .item_type = "material"
                    }
                )
            );
        }
    }

    compound_parameters.operations.push_back(std::make_shared<Accept_pasted_sequences_operation>(pasted_hierarchies));
    for (const std::shared_ptr<erhe::Hierarchy>& pasted_hierarchy : pasted_hierarchies) {
        if (target_scene_root != nullptr) {
            set_copied_brush_collision_shapes(*target_scene_root, *pasted_hierarchy);
        }
        compound_parameters.operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context         = m_context,
                    .item            = pasted_hierarchy,
                    .parent          = target_parent,
                    .mode            = Item_insert_remove_operation::Mode::insert,
                    .index_in_parent = index_in_parent
                }
            )
        );
    }
    if (std::shared_ptr<Operation> links = make_copied_links_operation(remap_copied_links(m_content_links, copies)); links) {
        compound_parameters.operations.push_back(std::move(links));
    }
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_parameters))
    );

    return true; // TODO
}

auto Clipboard::make_snapshot(const erhe::Item_base& item) -> std::shared_ptr<erhe::Item_base>
{
    std::shared_ptr<erhe::Item_base> clone = item.clone();
    const erhe::Hierarchy* const source = dynamic_cast<const erhe::Hierarchy*>(&item);
    erhe::Hierarchy* const target = dynamic_cast<erhe::Hierarchy*>(clone.get());
    if ((source != nullptr) && (target != nullptr)) {
        remap_copied_surface_attachments(*source, *target);
    }
    return clone;
}

void Clipboard::set_contents(const std::vector<std::shared_ptr<erhe::Item_base>>& items)
{
    m_contents = items;
    m_content_links.clear();
    update_asset_userships();
}

void Clipboard::set_contents(const std::shared_ptr<erhe::Item_base>& item)
{
    m_contents.clear();
    m_contents.push_back(item);
    m_content_links.clear();
    update_asset_userships();
}

void Clipboard::clear()
{
    set_contents(std::vector<std::shared_ptr<erhe::Item_base>>{});
    set_property_contents(erhe::property::Property_set{}, {});
}

void Clipboard::copy_items(const std::vector<std::shared_ptr<erhe::Item_base>>& items)
{
    std::vector<std::shared_ptr<erhe::Item_base>> snapshots;
    std::vector<Hierarchy_copy>                   copies;
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        snapshots.push_back(make_snapshot(*item));
        const std::shared_ptr<erhe::Hierarchy> source = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
        const std::shared_ptr<erhe::Hierarchy> copy   = std::dynamic_pointer_cast<erhe::Hierarchy>(snapshots.back());
        if (source && copy) {
            copies.push_back(Hierarchy_copy{.source = source, .copy = copy});
        }
    }
    set_contents(snapshots);
    m_content_links = find_copied_links(copies);
}

void Clipboard::update_asset_userships()
{
    m_asset_userships.clear();
    if (m_context.asset_manager == nullptr) {
        return;
    }
    std::vector<std::shared_ptr<erhe::Item_base>> assets;
    for (const std::shared_ptr<erhe::Item_base>& item : m_contents) {
        collect_managed_assets(item, assets);
    }
    for (const std::shared_ptr<erhe::Item_base>& asset : assets) {
        Asset_reference& reference = m_asset_userships.emplace_back();
        reference.set_user_label("clipboard");
        reference.adopt(*m_context.asset_manager, asset);
    }
}

void Clipboard::set_property_contents(const erhe::property::Property_set& properties, const std::string_view source_name)
{
    m_property_contents      = properties;
    m_property_contents_name = std::string{source_name};
}

auto Clipboard::get_property_contents_name() const -> const std::string&
{
    return m_property_contents_name;
}

auto Clipboard::get_property_contents() const -> const erhe::property::Property_set&
{
    return m_property_contents;
}

auto Clipboard::has_property_contents() const -> bool
{
    return !m_property_contents.empty();
}

auto Clipboard::uses_geometry(const erhe::geometry::Geometry& geometry) const -> bool
{
    const std::function<bool(const erhe::Item_base*)> is_user = [&is_user, &geometry](const erhe::Item_base* const item) -> bool {
        const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(item);
        if (mesh != nullptr) {
            for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh_primitive.primitive;
                if (primitive && primitive->render_shape && (primitive->render_shape->get_geometry_const().get() == &geometry)) {
                    return true;
                }
            }
        }
        const erhe::Hierarchy* const hierarchy = dynamic_cast<const erhe::Hierarchy*>(item);
        return (hierarchy != nullptr) && std::any_of(
            hierarchy->get_children().begin(), hierarchy->get_children().end(),
            [&is_user](const std::shared_ptr<erhe::Hierarchy>& child) { return is_user(child.get()); }
        );
    };
    return std::any_of(m_contents.begin(), m_contents.end(), [&is_user](const std::shared_ptr<erhe::Item_base>& item) { return is_user(item.get()); });
}

auto Clipboard::get_contents() -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    return m_contents;
}

void Clipboard::collect_pinned_items(std::unordered_set<const erhe::Item_base*>& out_pinned) const
{
    for (const std::shared_ptr<erhe::Item_base>& item : m_contents) {
        collect_clipboard_pins(item, out_pinned);
    }
}

}
