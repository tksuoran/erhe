#include "prefabs/prefab_library.hpp"
#include "level/kit_piece.hpp"
#include "editor_item_bits.hpp"

#include "assets/asset_load_task.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_paths.hpp"

#include "app_context.hpp"
#include "assets/load_memory_budget.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "parsers/gltf.hpp"
#include "parsers/usd.hpp"
#include "erhe_scene/xform_op.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/generated/gltf_source_reference.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"

#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_uid.hpp"
#include "erhe_gltf/image_transfer.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/instance_override.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <mutex>
#include <span>
#include <tuple>

namespace editor {

auto Prefab_variant_set_key::operator<(const Prefab_variant_set_key& rhs) const -> bool
{
    return std::tie(relative_path, set_name) < std::tie(rhs.relative_path, rhs.set_name);
}

auto Prefab_variant_set_key::operator==(const Prefab_variant_set_key& rhs) const -> bool
{
    return std::tie(relative_path, set_name) == std::tie(rhs.relative_path, rhs.set_name);
}

namespace {

// Point meshes in the subtree at the given content layer (prefab templates
// are parsed without a destination scene), refresh their raytrace
// primitives, and collect the mesh-carrying nodes when requested (for the
// raytrace kickoff operation).
void retarget_meshes(
    const std::shared_ptr<erhe::Hierarchy>&        item,
    const erhe::scene::Layer_id                    content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items
)
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(item.get());
    if (mesh) {
        mesh->layer_id = content_layer_id;
        mesh->update_rt_primitives();
        if (out_mesh_node_items != nullptr) {
            out_mesh_node_items->push_back(item);
        }
    }
    // Any prim parents any (doc/erhe/usd_compatibility_design.md U4), so the walk is
    // over the Hierarchy: a `Scope` or a typeless prim in the middle of a USD
    // template holds meshes below it.
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        if (child) {
            retarget_meshes(child, content_layer_id, out_mesh_node_items);
        }
    }
}

// Seal a cloned instance subtree: the interior prims are
// not user-editable (editing prefab content requires opening the prefab's
// own scene; changes propagate to instances on reload). The instance root
// node itself stays editable - moving / renaming / deleting the instance as
// a whole is a normal scene edit. lock_viewport_selection additionally
// keeps box-select and other direct-pick paths off the interior; click
// selection resolves to the instance root (get_outermost_prefab_instance_node).
void seal_instance_subtree(const std::shared_ptr<erhe::Hierarchy>& item)
{
    constexpr uint64_t seal_flags =
        erhe::Item_flags::lock_edit               |
        editor::Editor_item_flags::lock_viewport_selection |
        editor::Editor_item_flags::lock_viewport_transform;
    item->enable_flag_bits(seal_flags);
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        if (child) {
            seal_instance_subtree(child);
        }
    }
}

// The reference layer of one instance item (doc/erhe/property_system.md D33): the
// clone reads its template counterpart, and every local value the clone
// carries only because the copy brought it over is cleared, so what the
// template authored reports Value_source::reference and a local value on the
// clone is an override the user made.
//
// Bridged properties (D18: the transform, the name) keep their local value:
// they have no layers to fall back to.
void clear_locals_supplied_by_reference(erhe::property::Dependency_object& clone, const erhe::property::Dependency_object& counterpart)
{
    const erhe::property::Owner_type owner_type = clone.get_property_owner_type();

    std::vector<const erhe::property::Dependency_property*> candidates;
    clone.for_each_local_value(
        [&candidates](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
            static_cast<void>(value);
            candidates.push_back(&property);
        }
    );

    for (const erhe::property::Dependency_property* property : candidates) {
        if (property->is_read_only()) {
            continue;
        }
        const erhe::property::Property_metadata& metadata = property->get_metadata(owner_type);
        if (metadata.bridge.is_bound() || metadata.is_computed()) {
            continue; // D18 / D26: no layer to fall back to
        }
        // What the reference layer reads is what the counterpart supplies
        // itself (D33); a value the counterpart merely inherits or defaults
        // to is not carried, and clearing would move the effective value.
        const erhe::property::Value_source counterpart_source = counterpart.get_value_source(*property);
        const bool counterpart_supplies =
            (counterpart_source == erhe::property::Value_source::local)      ||
            (counterpart_source == erhe::property::Value_source::expression) ||
            (counterpart_source == erhe::property::Value_source::style)      ||
            (counterpart_source == erhe::property::Value_source::computed)   ||
            (counterpart_source == erhe::property::Value_source::reference);
        if (!counterpart_supplies) {
            continue;
        }
        if (!(counterpart.get_value(*property) == clone.get_value(*property))) {
            continue; // the copy's value is not what the reference supplies
        }
        clone.clear_value(*property);
    }
}

// Link one cloned instance item to the template item it was cloned from and
// clear the locals the reference now supplies, then recurse in lockstep
// through the children. The clone is a deep copy of the template item
// (Hierarchy's copy constructor, child order preserved), which drops every
// entry whose clone() yields nothing, so the walk iterates the TEMPLATE list
// and skips the same entries (is_clonable). What is left must pair up exactly:
// any other mismatch is a bug in the clone path, not a case to tolerate.
void link_instance_to_template(
    const std::shared_ptr<erhe::Item_base>& clone,
    const std::shared_ptr<erhe::Item_base>& template_item
)
{
    ERHE_VERIFY(clone);
    ERHE_VERIFY(template_item);
    ERHE_VERIFY(clone->get_type_name() == template_item->get_type_name());

    clone->set_reference(template_item);
    clear_locals_supplied_by_reference(*clone, *template_item);

    const erhe::Hierarchy* template_hierarchy = dynamic_cast<const erhe::Hierarchy*>(template_item.get());
    const erhe::Hierarchy* clone_hierarchy    = dynamic_cast<const erhe::Hierarchy*>(clone.get());
    if ((template_hierarchy == nullptr) || (clone_hierarchy == nullptr)) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& template_children = template_hierarchy->get_children();
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& clone_children    = clone_hierarchy->get_children();
    std::size_t clone_index = 0;
    for (const std::shared_ptr<erhe::Hierarchy>& template_child : template_children) {
        if (!template_child->is_clonable()) {
            continue;
        }
        ERHE_VERIFY(clone_index < clone_children.size());
        link_instance_to_template(clone_children[clone_index], template_child);
        ++clone_index;
    }
    ERHE_VERIFY(clone_index == clone_children.size());
}

// Give one cloned instance item, and in lockstep its children (the walk of
// link_instance_to_template), the uid derived from the carrier's and the
// template item's (R6.2); runs before the clone enters a scene.
void derive_instance_uids(
    erhe::Item_base&       clone,
    const erhe::Item_base& template_item,
    const std::string&     carrier_uid
)
{
    clone.set_gltf_uid(erhe::gltf::make_derived_gltf_uid(fmt::format("{}|{}", carrier_uid, template_item.get_gltf_uid())));

    const erhe::Hierarchy* template_hierarchy = dynamic_cast<const erhe::Hierarchy*>(&template_item);
    const erhe::Hierarchy* clone_hierarchy    = dynamic_cast<const erhe::Hierarchy*>(&clone);
    if ((template_hierarchy == nullptr) || (clone_hierarchy == nullptr)) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& clone_children = clone_hierarchy->get_children();
    std::size_t clone_index = 0;
    for (const std::shared_ptr<erhe::Hierarchy>& template_child : template_hierarchy->get_children()) {
        if (!template_child->is_clonable()) {
            continue;
        }
        ERHE_VERIFY(clone_index < clone_children.size());
        derive_instance_uids(*clone_children[clone_index], *template_child, carrier_uid);
        ++clone_index;
    }
    ERHE_VERIFY(clone_index == clone_children.size());
}

} // namespace

Prefab_library::Prefab_library(App_context& context)
    : m_context{context}
{
}

auto Prefab_library::get_prefabs() const -> const std::map<Prefab_key, std::shared_ptr<Prefab>>&
{
    return m_prefabs;
}

auto Prefab_library::owns_material(const erhe::primitive::Material& material) const -> bool
{
    const erhe::primitive::Material*                          item = &material;
    std::shared_ptr<const erhe::property::Dependency_object>  counterpart;
    while (item != nullptr) {
        for (const std::pair<const Prefab_key, std::shared_ptr<Prefab>>& entry : m_prefabs) {
            if (!entry.second) {
                continue;
            }
            for (const std::shared_ptr<erhe::primitive::Material>& candidate : entry.second->materials) {
                if (candidate.get() == item) {
                    return true;
                }
            }
        }
        counterpart = item->get_reference();
        item        = dynamic_cast<const erhe::primitive::Material*>(counterpart.get());
    }
    return false;
}

namespace {

// What a Prefab_key names, for logs: the file, plus the prim inside it when
// the template is one prim of a USD file.
[[nodiscard]] auto to_string(const Prefab_key& key) -> std::string
{
    const std::string file_and_prim = key.prim_path.empty()
        ? erhe::file::to_string(key.source_path)
        : fmt::format("{}{}", erhe::file::to_string(key.source_path), key.prim_path);
    return key.variant_selections.empty()
        ? file_and_prim
        : fmt::format("{} {{{}}}", file_and_prim, to_string(key.variant_selections));
}

// The display name of a template: the file name, and the prim path with it
// when the template is one prim of a USD file.
[[nodiscard]] auto make_prefab_name(const Prefab_key& key) -> std::string
{
    return key.prim_path.empty()
        ? erhe::file::to_string(key.source_path.filename())
        : fmt::format("{}{}", erhe::file::to_string(key.source_path.filename()), key.prim_path);
}

} // namespace

auto Prefab_library::reduce_variant_selections(
    const std::filesystem::path&                 path,
    const std::string&                           prim_path,
    const std::vector<erhe::Composition_variant_selection>& variant_selections
) const -> std::vector<erhe::Composition_variant_selection>
{
    if (variant_selections.empty()) {
        return variant_selections;
    }
    const auto known = m_consumed_variant_sets.find(std::pair<std::filesystem::path, std::string>{path, prim_path});
    if (known == m_consumed_variant_sets.end()) {
        // Nothing is loaded from this file and prim yet, so which sets it
        // declares is not known: the whole selection stands, and the load
        // below reports what it consumed.
        return variant_selections;
    }
    std::vector<erhe::Composition_variant_selection> result;
    result.reserve(variant_selections.size());
    for (const erhe::Composition_variant_selection& entry : variant_selections) {
        if (known->second.count(Prefab_variant_set_key{entry.relative_path, entry.set_name}) != 0) {
            result.push_back(entry);
        }
    }
    return result;
}

void Prefab_library::remember_consumed_variant_sets(
    const std::filesystem::path&               path,
    const std::string&                         prim_path,
    const std::vector<Prefab_variant_set_key>& consumed_variant_sets
)
{
    std::set<Prefab_variant_set_key>& known =
        m_consumed_variant_sets[std::pair<std::filesystem::path, std::string>{path, prim_path}];
    for (const Prefab_variant_set_key& entry : consumed_variant_sets) {
        known.insert(entry);
    }
}

auto Prefab_library::make_key(
    const std::filesystem::path&                 path,
    const std::string&                           prim_path,
    const std::vector<erhe::Composition_variant_selection>& variant_selections
) const -> Prefab_key
{
    const std::filesystem::path canonical_path = make_asset_path_key(path);
    return Prefab_key{
        canonical_path,
        prim_path,
        reduce_variant_selections(canonical_path, prim_path, variant_selections)
    };
}

auto Prefab_library::get_or_load(
    const std::filesystem::path&                 path,
    const std::string&                           prim_path,
    const std::vector<erhe::Composition_variant_selection>& variant_selections
) -> std::shared_ptr<Prefab>
{
    const std::filesystem::path canonical_path = make_asset_path_key(path);

    std::error_code error_code;
    const bool exists = std::filesystem::exists(find_asset_file(canonical_path), error_code);
    if (!exists || error_code) {
        log_parsers->error("Prefab source file not found: {}", erhe::file::to_string(canonical_path));
        return {};
    }

    // The selection the template is keyed on is the part of the arc's
    // selection the target consumes, which is known once one template of this
    // file and prim has been loaded. Until then the whole selection is used
    // and the load reports what it consumed: entries it turns out not to
    // consume leave the key (the template composed the same without them), and
    // a set this reduction dropped that the load turns out to consume is put
    // back and the load redone. Each redo puts back at least one entry, so
    // this runs at most variant_selections.size() + 1 times, and a redo at all
    // needs a file whose variant branches declare different variant sets.
    std::vector<erhe::Composition_variant_selection> load_selections =
        reduce_variant_selections(canonical_path, prim_path, variant_selections);
    for (;;) {
        Prefab_key key{canonical_path, prim_path, load_selections};

        // Before the lookup: a template that a reload rebuilds is in both.
        // glTF 2.1 strictly prohibits cyclical references between assets, and a
        // USD reference cycle is prohibited the same way; a cycle here would
        // otherwise recurse forever through reference resolution.
        const auto cycle = std::find(m_active_load_stack.begin(), m_active_load_stack.end(), key);
        if (cycle != m_active_load_stack.end()) {
            std::string cycle_description;
            for (auto i = cycle; i != m_active_load_stack.end(); ++i) {
                cycle_description += to_string(*i);
                cycle_description += " -> ";
            }
            cycle_description += to_string(key);
            log_parsers->error("Prefab reference cycle detected: {}", cycle_description);
            return {};
        }

        const auto existing = m_prefabs.find(key);
        if (existing != m_prefabs.end()) {
            record_reference(key);
            return existing->second;
        }

        std::shared_ptr<Prefab> prefab = std::make_shared<Prefab>();
        prefab->source_path        = key.source_path;
        prefab->prim_path          = key.prim_path;
        prefab->variant_selections = key.variant_selections;
        prefab->name               = make_prefab_name(key);
        if (!load_template(*prefab)) {
            log_parsers->error("Prefab '{}' produced no nodes - not caching", to_string(key));
            return {};
        }

        remember_consumed_variant_sets(canonical_path, prim_path, prefab->consumed_variant_sets);
        const std::vector<erhe::Composition_variant_selection> corrected =
            reduce_variant_selections(canonical_path, prim_path, variant_selections);
        if (corrected != load_selections) {
            const bool selects_more = std::any_of(
                corrected.cbegin(), corrected.cend(),
                [&load_selections](const erhe::Composition_variant_selection& entry) {
                    return std::find(load_selections.cbegin(), load_selections.cend(), entry) == load_selections.cend();
                }
            );
            if (selects_more) {
                // A set this load selected nothing for turned out to be one
                // the template consumes: what was loaded is not what the arc
                // asked for.
                log_parsers->info(
                    "Prefab '{}' consumes variant sets this load left unselected - reloading with {{{}}}",
                    to_string(key),
                    to_string(corrected)
                );
                m_references.erase(key); // what the abandoned load instantiated
                load_selections = corrected;
                continue;
            }
            // The load consumed less than it was given: the entries it did not
            // consume select nothing in it, so what was loaded IS the template
            // of the smaller key.
            key = Prefab_key{canonical_path, prim_path, corrected};
            const auto same = m_prefabs.find(key);
            if (same != m_prefabs.end()) {
                record_reference(key);
                return same->second;
            }
            // What this template instantiated was recorded against the key it
            // was loaded under; reload walks the reference graph by key, so
            // the record moves with it.
            const auto references = m_references.find(Prefab_key{canonical_path, prim_path, load_selections});
            if (references != m_references.end()) {
                std::set<Prefab_key>& moved = m_references[key];
                moved.insert(references->second.cbegin(), references->second.cend());
                m_references.erase(references);
            }
            prefab->variant_selections = corrected;
        }

        m_prefabs.emplace(key, prefab);
        record_reference(key);
        log_parsers->info("Prefab loaded: {}", to_string(key));
        return prefab;
    }
}

void Prefab_library::get_or_load_async(
    const std::filesystem::path&                       path,
    std::function<void(const std::shared_ptr<Prefab>&)> on_ready
)
{
    get_or_load_async(path, std::string{}, std::vector<erhe::Composition_variant_selection>{}, std::move(on_ready));
}

void Prefab_library::get_or_load_async(
    const std::filesystem::path&                        path,
    const std::string&                                  prim_path,
    const std::vector<erhe::Composition_variant_selection>&        variant_selections,
    std::function<void(const std::shared_ptr<Prefab>&)> on_ready
)
{
    const std::filesystem::path canonical_path = make_asset_path_key(path);
    const Prefab_key            key = make_key(canonical_path, prim_path, variant_selections);

    // Cycle detection still works on the call stack here: a nested prefab
    // load runs synchronously inside finish_load_template, so anything that
    // reaches this while a template is being finished is on the stack.
    const auto cycle = std::find(m_active_load_stack.begin(), m_active_load_stack.end(), key);
    if (cycle != m_active_load_stack.end()) {
        std::string cycle_description;
        for (auto i = cycle; i != m_active_load_stack.end(); ++i) {
            cycle_description += to_string(*i);
            cycle_description += " -> ";
        }
        cycle_description += to_string(key);
        log_parsers->error("Prefab reference cycle detected: {}", cycle_description);
        on_ready({});
        return;
    }

    // Already loaded: no task, no frame of latency.
    const auto existing = m_prefabs.find(key);
    if (existing != m_prefabs.end()) {
        record_reference(key);
        on_ready(existing->second);
        return;
    }

    std::error_code error_code;
    const bool exists = std::filesystem::exists(find_asset_file(canonical_path), error_code);
    if (!exists || error_code) {
        log_parsers->error("Prefab source file not found: {}", erhe::file::to_string(canonical_path));
        on_ready({});
        return;
    }

    // Only the glTF parse has an asynchronous path; a USD template is loaded
    // inline (doc/erhe/usd_compatibility_design.md X1).
    if ((m_context.asset_manager == nullptr) || is_usd_file_extension(canonical_path)) {
        on_ready(get_or_load(canonical_path, prim_path, variant_selections));
        return;
    }

    const std::string prefab_name = make_prefab_name(key);
    Asset_load_request request{
        .path            = canonical_path,
        .prefab_template = true,
        .root_node_name  = prefab_name
    };
    std::shared_ptr<Asset_load_handle> handle = m_context.asset_manager->queue_load(
        std::move(request),
        [this, key, canonical_path, prefab_name, on_ready](const Asset_load_result& result) {
            // A second request for the same path may have completed while
            // this one was in flight (both were queued before either
            // finished): keep the cached one, drop this parse.
            const auto already = m_prefabs.find(key);
            if (already != m_prefabs.end()) {
                record_reference(key);
                on_ready(already->second);
                return;
            }
            if (!result.prepared_parse) {
                on_ready({}); // failed or cancelled
                return;
            }
            std::shared_ptr<Prefab> prefab = std::make_shared<Prefab>();
            prefab->source_path = canonical_path;
            prefab->name        = prefab_name;
            const bool ok = finish_load_template(
                *prefab,
                std::move(result.prepared_parse->gltf_data),
                result.prepared_parse->root_node
            );
            if (!ok) {
                log_parsers->error("Prefab '{}' produced no nodes - not caching", erhe::file::to_string(canonical_path));
                on_ready({});
                return;
            }
            m_prefabs.emplace(key, prefab);
            record_reference(key);
            log_parsers->info("Prefab loaded (async): {}", erhe::file::to_string(canonical_path));
            on_ready(prefab);
        }
    );
    if (!handle) {
        // async_gltf_load is off
        const std::shared_ptr<Prefab> prefab = get_or_load(canonical_path, prim_path, variant_selections);
        if (!prefab) {
            m_context.asset_manager->report_failed_load(canonical_path, "the prefab did not load");
        }
        on_ready(prefab);
    }
}

auto Prefab_library::load_template(Prefab& prefab) -> bool
{
    if (is_usd_file_extension(prefab.source_path)) {
        return load_usd_template(prefab);
    }

    ERHE_VERIFY(m_context.graphics_device != nullptr);
    ERHE_VERIFY(m_context.foreground_executor != nullptr);
    ERHE_VERIFY(m_context.current_command_buffer != nullptr);

    auto template_root = std::make_shared<erhe::scene::Xform>(prefab.name);
    template_root->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);

    erhe::gltf::Image_transfer image_transfer{*m_context.graphics_device};
    erhe::gltf::Gltf_parse_arguments parse_arguments{
        .executor        = *m_context.foreground_executor,
        .device_options  = make_gltf_device_options(m_context, *m_context.graphics_device),
        .root_node       = template_root,
        .mesh_layer_id   = 0, // instances are retargeted to the destination scene's content layer
        .path            = find_asset_file(prefab.source_path),
        .fix_spot_lights = m_context.fix_gltf_spot_lights,
        .content_hashes  = erhe::gltf::Gltf_content_hash_load::compute,
        .triangle_soup_reload = get_triangle_soup_reload(m_context)
    };
    erhe::gltf::Gltf_data gltf_data = erhe::gltf::parse_gltf(parse_arguments);
    // parse_gltf creates no GPU objects (async-asset-loading plan step 3);
    // this is the synchronous path, so drain residency in full.
    gltf_data.image_residency.drain(gltf_data, *m_context.graphics_device, image_transfer);

    return finish_load_template(prefab, std::move(gltf_data), template_root);
}

auto Prefab_library::load_usd_template(Prefab& prefab) -> bool
{
    ERHE_VERIFY(m_context.graphics_device != nullptr);

    // On the stack while the template's own arcs are resolved, so a USD
    // reference cycle is caught exactly as a glTF one is.
    m_active_load_stack.push_back(prefab.get_key());
    Usd_prefab_template usd_template = load_usd_prefab_template(
        m_context, *this, find_asset_file(prefab.source_path), prefab.prim_path, prefab.variant_selections
    );
    m_active_load_stack.pop_back();

    if (!usd_template.error.empty()) {
        log_parsers->error("Prefab '{}': {}", prefab.name, usd_template.error);
        return false;
    }
    if (!usd_template.root || usd_template.root->get_children().empty()) {
        return false;
    }

    // A fresh holding scene every time, as the glTF path does.
    prefab.holding_scene = std::make_shared<erhe::scene::Scene>(fmt::format("prefab holding scene: {}", prefab.name), nullptr);
    prefab.template_root = usd_template.root;
    prefab.template_root->set_parent(prefab.holding_scene->get_root_node());
    prefab.gltf_data     = erhe::gltf::Gltf_data{};
    prefab.materials     = std::move(usd_template.materials);
    prefab.consumed_variant_sets = std::move(usd_template.consumed_variant_sets);
    return true;
}

auto Prefab_library::finish_load_template(
    Prefab&                                   prefab,
    erhe::gltf::Gltf_data&&                   gltf_data,
    const std::shared_ptr<erhe::scene::Node>& template_root
) -> bool
{
    const erhe::property::Sealed_write_scope load_scope; // finishes the items that the file locks
    ERHE_VERIFY(m_context.current_command_buffer != nullptr);

    // A fresh holding scene / template root every time: reload discards the
    // previous template wholesale (existing instance clones keep their own
    // copies alive until they are refreshed). The parse produced an UNHOSTED
    // template_root (that is what makes an asynchronous parse safe); hosting
    // it here reproduces the ordering the synchronous path always had -
    // everything below runs with the template hosted.
    prefab.holding_scene = std::make_shared<erhe::scene::Scene>(fmt::format("prefab holding scene: {}", prefab.name), nullptr);
    prefab.template_root = template_root;
    prefab.template_root->set_parent(prefab.holding_scene->get_root_node());
    prefab.gltf_data = std::move(gltf_data);
    prefab.materials = prefab.gltf_data.materials;

    m_active_load_stack.push_back(prefab.get_key());

    const bool has_nodes = std::any_of(
        prefab.gltf_data.nodes.begin(),
        prefab.gltf_data.nodes.end(),
        [](const std::shared_ptr<erhe::scene::Node>& node) { return static_cast<bool>(node); }
    );
    if (!has_nodes) {
        m_active_load_stack.pop_back();
        return false;
    }

    finalize_imported_meshes(m_context, make_import_build_info(m_context), prefab.gltf_data, nullptr);

    // glTF 2.1: resolve external assets inside the template, so instance
    // clones reproduce nested content. This runs while this path is still
    // on the active load stack, so reference cycles through the recursive
    // get_or_load are detected.
    // Nested prefab templates: the holding scene has no content library
    // (templates host nothing), so no reference entries to add.
    prefab.unresolved_sources = resolve_external_assets(*this, prefab.gltf_data, 0, nullptr, nullptr);

    m_active_load_stack.pop_back();

    if (!prefab.gltf_data.skins.empty() || !prefab.gltf_data.animations.empty()) {
        log_parsers->warn(
            "Prefab '{}' contains skins/animations; instances are static for now (joint/animation target remapping is not implemented)",
            prefab.name
        );
    }
    for (const erhe::scene::Loaded_animation_sequence& loaded : prefab.gltf_data.sequences) {
        log_parsers->warn("Prefab '{}': instances do not carry the sequence '{}'", prefab.name, loaded.sequence->get_name());
    }
    return true;
}

void Prefab_library::record_reference(const Prefab_key& referenced_key)
{
    if (m_active_load_stack.empty()) {
        return; // top-level load (scene import / instantiate), not a prefab template
    }
    const Prefab_key& referencing_key = m_active_load_stack.back();
    if (referencing_key == referenced_key) {
        return;
    }
    m_references[referencing_key].insert(referenced_key);
}

auto Prefab_library::collect_affected_in_dependency_order(const std::vector<Prefab_key>& seeds) const -> std::vector<Prefab_key>
{
    // Transitive closure over reverse references.
    std::set<Prefab_key> affected;
    affected.insert(seeds.begin(), seeds.end());
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& [referencing_path, referenced_paths] : m_references) {
            if (affected.contains(referencing_path)) {
                continue;
            }
            for (const Prefab_key& referenced_key : referenced_paths) {
                if (affected.contains(referenced_key)) {
                    affected.insert(referencing_path);
                    grew = true;
                    break;
                }
            }
        }
    }

    // Topological order: referenced before referencing, so rebuilding a
    // template always clones already-rebuilt nested templates.
    std::vector<Prefab_key> order;
    std::set<Prefab_key>    placed;
    while (placed.size() < affected.size()) {
        bool progressed = false;
        for (const Prefab_key& candidate : affected) {
            if (placed.contains(candidate)) {
                continue;
            }
            bool ready = true;
            const auto references = m_references.find(candidate);
            if (references != m_references.end()) {
                for (const Prefab_key& referenced_key : references->second) {
                    if (affected.contains(referenced_key) && !placed.contains(referenced_key)) {
                        ready = false;
                        break;
                    }
                }
            }
            if (ready) {
                order.push_back(candidate);
                placed.insert(candidate);
                progressed = true;
            }
        }
        if (!progressed) {
            // Cannot happen with an acyclic reference graph (glTF 2.1
            // prohibits cycles and loading rejects them); guard against an
            // infinite loop anyway and surface the inconsistency.
            log_parsers->error("Prefab reference graph inconsistency: cycle among loaded prefabs");
            for (const Prefab_key& candidate : affected) {
                if (!placed.contains(candidate)) {
                    order.push_back(candidate);
                    placed.insert(candidate);
                }
            }
        }
    }
    return order;
}

namespace {

// Calls visit(item, arc) for every arc at or below `item` until it returns true.
template <typename Visitor>
[[nodiscard]] auto visit_instance_arcs(const erhe::Hierarchy& item, const Visitor& visit) -> bool
{
    for (const erhe::Composition_arc& arc : get_instance_arcs(item)) {
        if (visit(item, arc)) {
            return true;
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        if (visit_instance_arcs(*child, visit)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto make_self_reference_text(const erhe::Hierarchy& item, const erhe::Composition_arc& arc, const std::filesystem::path& target) -> std::string
{
    return fmt::format(
        "'{}' is an instance of '{}', which would then contain itself through '{}'; save to another file or remove the instance",
        item.get_name(), erhe::file::to_string(arc.source_path), erhe::file::to_string(target)
    );
}

// Whether the prim at `prim_path` of the scene's own file is `item` or holds it. An empty path is the default prim.
[[nodiscard]] auto is_held_by_prim(const erhe::Hierarchy& item, const std::string& prim_path) -> bool
{
    const std::string item_path = "/" + item.get_path();
    return prim_path.empty() || (item_path == prim_path) || item_path.starts_with(prim_path + "/");
}

} // anonymous namespace

auto Prefab_library::get_self_reference_refusal(const erhe::scene::Node& root_node, const std::filesystem::path& gltf_path) const -> std::string
{
    const std::filesystem::path target = make_asset_path_key(gltf_path);

    // The files whose loaded templates reach the target.
    std::set<std::filesystem::path> reaching{target};
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [referencing, referenced] : m_references) {
            const bool reaches = std::any_of(referenced.begin(), referenced.end(), [&reaching](const Prefab_key& key) { return reaching.contains(key.source_path); });
            if (reaches && reaching.insert(referencing.source_path).second) {
                grew = true;
            }
        }
    }

    std::string refusal;
    static_cast<void>(visit_instance_arcs(root_node, [&](const erhe::Hierarchy& item, const erhe::Composition_arc& arc) -> bool {
        if (!reaching.contains(make_asset_path_key(arc.source_path))) {
            return false;
        }
        refusal = make_self_reference_text(item, arc, target);
        return true;
    }));
    return refusal;
}

auto Prefab_library::get_usd_self_reference_refusal(
    const erhe::scene::Node&     root_node,
    const std::filesystem::path& scene_source_path,
    const std::filesystem::path& usd_path
) const -> std::string
{
    const std::filesystem::path target      = make_asset_path_key(usd_path);
    const bool                  is_own_file = (make_asset_path_key(scene_source_path) == target);

    // The variant selections do not matter: the templates of one prim differ in them alone.
    using Prim_key = std::pair<std::filesystem::path, std::string>;
    std::string refusal;
    static_cast<void>(visit_instance_arcs(root_node, [&](const erhe::Hierarchy& item, const erhe::Composition_arc& arc) -> bool {
        std::set<Prim_key>    reached{Prim_key{arc.source_path, arc.prim_path}};
        std::vector<Prim_key> pending{reached.begin(), reached.end()};
        while (!pending.empty()) {
            const Prim_key key = pending.back();
            pending.pop_back();
            if ((key.first == target) && (!is_own_file || is_held_by_prim(item, key.second))) {
                refusal = make_self_reference_text(item, arc, target);
                return true;
            }
            for (const auto& [referencing, referenced] : m_references) {
                if ((referencing.source_path != key.first) || (referencing.prim_path != key.second)) {
                    continue;
                }
                for (const Prefab_key& next : referenced) {
                    Prim_key next_key{next.source_path, next.prim_path};
                    if (reached.insert(next_key).second) {
                        pending.push_back(std::move(next_key));
                    }
                }
            }
        }
        return false;
    }));
    return refusal;
}

auto Prefab_library::reload(const std::filesystem::path& path) -> bool
{
    if (m_context.operation_stack->refuse_during_play("Prefab reload")) { // it rebuilds the instances in every scene
        return false;
    }
    const std::filesystem::path canonical_path = make_asset_path_key(path);

    // A file can hold several templates (one per referenced USD prim); a
    // reload of the file rebuilds all of them.
    std::vector<Prefab_key> seeds;
    for (const std::pair<const Prefab_key, std::shared_ptr<Prefab>>& entry : m_prefabs) {
        if (entry.first.source_path == canonical_path) {
            seeds.push_back(entry.first);
        }
    }
    if (seeds.empty()) {
        log_parsers->error("Prefab reload: '{}' is not a loaded prefab", erhe::file::to_string(canonical_path));
        return false;
    }
    ERHE_VERIFY(m_active_load_stack.empty()); // reload is a top-level operation, never re-entered from a load

    const std::vector<Prefab_key> affected = collect_affected_in_dependency_order(seeds);

    std::error_code         error_code;
    bool                    all_ok = true;
    std::vector<Prefab_key> rebuilt_keys;
    for (const Prefab_key& affected_key : affected) {
        const auto it = m_prefabs.find(affected_key);
        if (it == m_prefabs.end()) {
            continue; // reference recorded for a load that later failed; nothing to rebuild
        }
        const bool exists = std::filesystem::exists(find_asset_file(affected_key.source_path), error_code);
        if (!exists || error_code) {
            log_parsers->error("Prefab reload: source file missing: {}", erhe::file::to_string(affected_key.source_path));
            all_ok = false;
            continue;
        }
        // Forward references are re-recorded by the nested get_or_load calls
        // during the template rebuild.
        m_references.erase(affected_key);
        if (!load_template(*it->second)) {
            log_parsers->error("Prefab reload: '{}' produced no nodes; its instances keep the previous content", to_string(affected_key));
            all_ok = false;
            continue;
        }
        rebuilt_keys.push_back(affected_key);
        log_parsers->info("Prefab reloaded: {}", to_string(affected_key));
    }

    refresh_instances(rebuilt_keys);
    return all_ok;
}

auto instantiate_prefab(
    App_context&                              context,
    const std::shared_ptr<Prefab>&            prefab,
    Scene_root&                               scene_root,
    const glm::mat4&                          world_from_node,
    const std::shared_ptr<erhe::Hierarchy>&   parent,
    const std::size_t                         index_in_parent
) -> std::shared_ptr<erhe::scene::Node>
{
    ERHE_VERIFY(prefab);

    constexpr uint64_t node_flags =
        erhe::Item_flags::content |
        editor::Editor_item_flags::expand  |
        erhe::Item_flags::show_in_ui;

    std::shared_ptr<erhe::scene::Node> instance_root = std::make_shared<erhe::scene::Xform>(prefab->name);
    instance_root->enable_flag_bits(node_flags);
    instance_root->set_world_from_node(world_from_node);

    // Clone (including nested prefab content), retarget to the destination
    // scene's content layer, and collect the mesh nodes for the raytrace
    // kickoff.
    std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
    attach_prefab_instance(prefab, instance_root, scene_root.layers().content()->id, &mesh_node_items);

    // The template's textures and materials belong to the template's own
    // tree: the instance's meshes bind them, and the scene's Material_set
    // gives them slots through its per-object membership
    // (Scene_root::enqueue_mesh_materials), so the instancing scene lists
    // nothing (doc/erhe/usd_compatibility_design.md U4).
    std::vector<std::shared_ptr<Operation>> operations;

    std::shared_ptr<erhe::Hierarchy> insert_parent = parent;
    if (!insert_parent) {
        insert_parent = scene_root.get_hosted_scene()->get_root_node();
    }

    operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = context,
                .item            = instance_root,
                .parent          = insert_parent,
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = index_in_parent
            }
        )
    );

    operations.push_back(
        std::make_shared<Async_raytrace_kickoff_operation>(
            std::dynamic_pointer_cast<Scene_root>(scene_root.shared_from_this()),
            std::move(mesh_node_items)
        )
    );

    std::shared_ptr<Compound_operation> compound = std::make_shared<Compound_operation>(
        Compound_operation::Parameters{.operations = std::move(operations)}
    );
    compound->set_description(
        fmt::format("[{}] Instantiate prefab {}", compound->get_serial(), prefab->name)
    );
    context.operation_stack->queue(compound);

    return instance_root;
}

namespace {

void collect_prefab_external_assets_visit(
    const erhe::Hierarchy&                                                prim,
    const std::filesystem::path&                                          export_directory,
    std::map<const erhe::scene::Node*, erhe::gltf::Gltf_export_instance>& result
)
{
    const std::span<const erhe::Composition_arc> arcs = get_instance_arcs(prim);
    const erhe::scene::Node* const               node = dynamic_cast<const erhe::scene::Node*>(&prim);
    if (!arcs.empty() && (node != nullptr)) {
        erhe::gltf::Gltf_export_instance instance{};
        for (const erhe::Composition_arc& arc : arcs) {
            const bool is_binary = arc.source_path.extension() == std::filesystem::path{".glb"};
            instance.arcs.push_back(
                erhe::gltf::Gltf_export_external_asset{
                    .path               = make_stored_path(arc.source_path, export_directory),
                    .mime_type          = is_binary ? "model/gltf-binary" : "model/gltf+json",
                    .name               = arc.name,
                    .prim_path          = arc.prim_path,
                    .kind               = arc.kind,
                    .variant_selections = arc.variant_selections
                }
            );
        }
        result.emplace(node, std::move(instance));
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
        if (!arcs.empty() && child->get_reference()) {
            continue; // the content of an arc lives in the referenced file
        }
        collect_prefab_external_assets_visit(*child, export_directory, result);
    }
}

} // namespace

auto collect_prefab_external_assets(
    const erhe::scene::Node&     root_node,
    const std::filesystem::path& export_directory
) -> std::map<const erhe::scene::Node*, erhe::gltf::Gltf_export_instance>
{
    std::map<const erhe::scene::Node*, erhe::gltf::Gltf_export_instance> result;
    collect_prefab_external_assets_visit(root_node, export_directory, result);
    return result;
}

namespace {

// One arc of a carrier node. An arc whose file does not load stays in the record of the carrier, without content, so
// that a save writes it again.
void resolve_external_asset(
    Prefab_library&                                prefab_library,
    const erhe::gltf::Gltf_data&                   gltf_data,
    const erhe::gltf::Gltf_instance_arc&           instance_arc,
    const std::shared_ptr<erhe::scene::Node>&      carrier,
    const erhe::scene::Layer_id                    content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items,
    std::vector<std::filesystem::path>&            out_unresolved
)
{
    if (instance_arc.external_asset_index >= gltf_data.external_assets.size()) {
        log_parsers->error(
            "glTF node '{}': externalAsset index {} out of range ({} entries)",
            carrier->get_name(), instance_arc.external_asset_index, gltf_data.external_assets.size()
        );
        return;
    }
    const erhe::gltf::Gltf_external_asset& external_asset = gltf_data.external_assets[instance_arc.external_asset_index];
    if (external_asset.file_index >= gltf_data.files.size()) {
        log_parsers->error(
            "glTF external asset '{}': file index {} out of range ({} entries)",
            external_asset.name, external_asset.file_index, gltf_data.files.size()
        );
        return;
    }
    const erhe::gltf::Gltf_file_reference& file = gltf_data.files[external_asset.file_index];
    if (file.embedded || file.resolved_path.empty()) {
        log_parsers->error(
            "glTF external asset '{}': embedded or unresolved file references are not supported yet",
            external_asset.name
        );
        out_unresolved.push_back(std::filesystem::path{file.name});
        return;
    }
    const std::shared_ptr<Prefab> prefab = prefab_library.get_or_load(file.resolved_path, instance_arc.prim_path, instance_arc.variant_selections);
    if (!prefab) {
        log_parsers->error(
            "glTF external asset '{}': failed to load {}{} (missing file, no nodes, or reference cycle - see log)",
            external_asset.name, erhe::file::to_string(file.resolved_path), instance_arc.prim_path
        );
        out_unresolved.push_back(file.resolved_path);
        const std::span<const erhe::Composition_arc> existing_arcs = carrier->get_composition_arcs();
        std::vector<erhe::Composition_arc> arcs{existing_arcs.begin(), existing_arcs.end()};
        arcs.push_back(
            erhe::Composition_arc{
                .source_path        = make_asset_path_key(file.resolved_path),
                .prim_path          = instance_arc.prim_path,
                .name               = external_asset.name,
                .kind               = instance_arc.kind,
                .variant_selections = instance_arc.variant_selections
            }
        );
        carrier->set_composition_arcs(std::move(arcs));
        return;
    }
    // The template owns its textures and materials: the instancing scene
    // lists nothing (doc/erhe/usd_compatibility_design.md U4). register_mesh
    // adopts a material only when this scene's container record defines
    // it (Scene_root::is_asset_definition), which a template material is
    // not, and the instance's meshes are what give it a material slot.
    attach_prefab_instance(prefab, carrier, content_layer_id, out_mesh_node_items, instance_arc.kind, &instance_arc.variant_selections);
}

} // namespace

auto resolve_external_assets(
    Prefab_library&                                prefab_library,
    const erhe::gltf::Gltf_data&                   gltf_data,
    const erhe::scene::Layer_id                    content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items,
    Content_library*                               content_library
) -> std::vector<std::filesystem::path>
{
    static_cast<void>(content_library); // the templates own their resources
    std::vector<std::filesystem::path> unresolved;
    for (std::size_t node_index = 0, end = gltf_data.node_external_assets.size(); node_index < end; ++node_index) {
        const std::optional<std::size_t>& external_asset_index_opt = gltf_data.node_external_assets[node_index];
        if (!external_asset_index_opt.has_value()) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> carrier =
            (node_index < gltf_data.nodes.size()) ? gltf_data.nodes[node_index] : std::shared_ptr<erhe::scene::Node>{};
        if (!carrier) {
            continue; // node outside the parsed scene
        }
        const std::map<std::size_t, std::vector<erhe::gltf::Gltf_instance_arc>>::const_iterator arcs_it = gltf_data.node_instance_arcs.find(node_index);
        if (arcs_it != gltf_data.node_instance_arcs.end()) {
            for (const erhe::gltf::Gltf_instance_arc& arc : arcs_it->second) {
                resolve_external_asset(prefab_library, gltf_data, arc, carrier, content_layer_id, out_mesh_node_items, unresolved);
            }
        } else {
            const erhe::gltf::Gltf_instance_arc arc{.external_asset_index = external_asset_index_opt.value()};
            resolve_external_asset(prefab_library, gltf_data, arc, carrier, content_layer_id, out_mesh_node_items, unresolved);
        }
    }
    // Once every arc of the file has its content: an override can bind a material that another carrier supplies.
    const erhe::property::Sealed_write_scope load_scope; // an instance of a glTF file is sealed
    for (const auto& [node_index, overrides] : gltf_data.node_instance_overrides) {
        if ((node_index < gltf_data.nodes.size()) && gltf_data.nodes[node_index] && gltf_data.nodes[node_index]->has_composition_arcs()) {
            std::vector<erhe::scene::Instance_override> resolved = overrides;
            for (erhe::scene::Instance_override& entry : resolved) {
                if (entry.material_index.has_value() && (entry.material_index.value() < gltf_data.materials.size())) {
                    entry.material = gltf_data.materials[entry.material_index.value()];
                }
            }
            erhe::scene::apply_instance_overrides(*gltf_data.nodes[node_index], resolved);
        }
    }
    return unresolved;
}

// Pair a carrier prim with the prim its arc named, so the values the carrier
// does not author itself come from the target
// (doc/erhe/property_system.md section 4.23). An applied API schema
// authors its attributes on the prim, so a carrier that applies one states
// its own opinion of some of them and reads the rest from the arc target -
// which is the reference layer's job (X2), the same one the cloned prims use.
// The carrier is not a clone of the target: its local values are what its own
// file authored, they stand as they are, and only what it did not author
// comes from the counterpart, which is also what keeps a save a fixed point.
//
// Only a carrier that authors a value of a node value group is paired: those
// values are the prim's own USD state and have a counterpart in the target,
// while everything else a carrier holds is the editor's own state or the
// arc's placement.
void link_carrier_values_to_target(
    const std::shared_ptr<erhe::scene::Node>& carrier,
    const std::shared_ptr<erhe::Hierarchy>&   target
)
{
    const erhe::scene::Xformable* const target_prim = dynamic_cast<const erhe::scene::Xformable*>(target.get());
    if ((target_prim == nullptr) || carrier->get_reference()) {
        return; // a carrier of an outer instance: its own counterpart stands
    }
    bool authors_group_value = false;
    carrier->for_each_local_value(
        [&authors_group_value](const erhe::property::Dependency_property& property, const erhe::property::Property_value&) {
            if (property.is_attached()) {
                authors_group_value = true;
            }
        }
    );
    if (!authors_group_value) {
        return;
    }
    carrier->set_reference(target);
}

// Append the composition arc naming the prefab to the node and clone the
// prefab's template subtree under it. Mesh clones share the template's
// Primitives (GPU vertex/index ranges in Mesh_memory), so no GPU upload
// happens per instance.
void attach_prefab_instance(
    const std::shared_ptr<Prefab>&                          prefab,
    const std::shared_ptr<erhe::scene::Node>&               node,
    const erhe::scene::Layer_id                             content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>*          out_mesh_node_items,
    const erhe::Composition_arc_kind                        arc_kind,
    const std::vector<erhe::Composition_variant_selection>* authored_variant_selections
)
{
    // The copy of an item that the template locks is sealed.
    const erhe::property::Sealed_write_scope load_scope;

    // The selection the arc records is the arc's, as the file spells it:
    // that is what a USD save writes back on the carrier. The template's own
    // selection is the part of it the template consumes - the rest selects
    // nothing in the template and is left out of its key - so it stands only
    // where the caller has no authored selection to give (an instantiation
    // made in the editor, a glTF prefab).
    //
    // A carrier authors its arcs in order, so a further arc is appended to
    // the ones the prim already holds (doc/erhe/item.md "Composition arcs").
    const erhe::Composition_arc arc{
        .source_path        = prefab->source_path,
        .prim_path          = prefab->prim_path,
        .name               = prefab->name,
        .kind               = arc_kind,
        .variant_selections = (authored_variant_selections != nullptr) ? *authored_variant_selections : prefab->variant_selections
    };
    {
        const std::span<const erhe::Composition_arc> existing_arcs = node->get_composition_arcs();
        std::vector<erhe::Composition_arc> arcs{existing_arcs.begin(), existing_arcs.end()};
        arcs.push_back(arc);
        node->set_composition_arcs(std::move(arcs));
    }

    // A template child is any prim (doc/erhe/usd_compatibility_design.md U4, S1): a
    // USD arc names a `Scope` or a typeless `def` as readily as an `Xform`.
    std::vector<std::shared_ptr<erhe::Hierarchy>> clone_prims;
    const erhe::scene::Xform_op_stack* carrier_stack = node->get_xform_op_stack();
    const bool carrier_supersedes_target_transform =
        is_usd_file_extension(arc.source_path) &&
        (carrier_stack != nullptr) && !carrier_stack->ops.empty();
    for (const std::shared_ptr<erhe::Hierarchy>& child : prefab->template_root->get_children()) {
        if (!child) {
            continue;
        }
        if ((child->get_flag_bits() & erhe::Item_flags::exclude_from_prefab) != 0) {
            continue; // editor-generated helper, never part of prefab content
        }
        const std::shared_ptr<erhe::Item_base> clone = child->clone();
        const std::shared_ptr<erhe::Hierarchy> clone_prim = std::dynamic_pointer_cast<erhe::Hierarchy>(clone);
        if (!clone_prim) {
            log_parsers->warn("Prefab '{}': template child '{}' could not be cloned", prefab->name, child->get_name());
            continue;
        }
        derive_instance_uids(*clone_prim, *child, node->get_gltf_uid());
        // S1.3: a surface attachment inside the template names the instance's node.
        remap_copied_surface_attachments(*child, *clone_prim);
        // Retarget meshes BEFORE parenting: node may already be hosted in a
        // live scene, and parenting registers meshes into
        // the scene by their layer_id at that moment (Scene::register_mesh).
        // With the template's placeholder layer id 0 they would silently
        // land in the brush layer (Mesh_layer_id::brush == 0) and never
        // render as content.
        retarget_meshes(clone_prim, content_layer_id, out_mesh_node_items);
        const std::shared_ptr<erhe::scene::Node> clone_node = std::dynamic_pointer_cast<erhe::scene::Node>(clone_prim);
        if (clone_node) {
            // Node::set_parent preserves the world transform by rewriting the
            // local transform; a prefab clone must instead keep its local
            // (template) transform under its new parent, so restore it after
            // parenting.
            //
            // A USD referencing prim that authors an xformOp stack composes
            // that stack in place of the target prim's own: `xformOpOrder`
            // is one attribute, the referencing layer's opinion is the
            // stronger one, and an op the order does not list applies
            // nothing (doc/erhe/usd_compatibility_design.md X1). The carrier holds
            // the authored stack, so the target's clone - the wrapper's one
            // child, the prim the arc named - takes the identity; a carrier
            // without a stack of its own lets the target's transform stand.
            erhe::scene::Trs_transform parent_from_node = clone_node->parent_from_node_transform();
            if (carrier_supersedes_target_transform) {
                parent_from_node = erhe::scene::Trs_transform{};
            }
            clone_node->set_parent(node);
            clone_node->set_parent_from_node(parent_from_node);
        } else {
            // A prim that carries no transform: what reaches it composes
            // through it to its children.
            clone_prim->Hierarchy::set_parent(node);
        }
        link_instance_to_template(clone_prim, child);
        link_carrier_values_to_target(node, child);
        clone_prims.push_back(clone_prim);
    }

    if (is_sealed_prefab_instance(arc)) {
        for (const std::shared_ptr<erhe::Hierarchy>& clone_prim : clone_prims) {
            seal_instance_subtree(clone_prim);
        }
    }
}

namespace {

void refresh_instance_subtrees(
    const Prefab_library&                                prefab_library,
    const std::shared_ptr<erhe::scene::Node>&            node,
    const std::map<Prefab_key, std::shared_ptr<Prefab>>& prefabs,
    const std::set<Prefab_key>&                          rebuilt_keys,
    const erhe::scene::Layer_id                          content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>&       mesh_node_items,
    std::set<Prefab_key>&                                refreshed_keys
)
{
    // Every arc the carrier holds is re-instantiated when any of their
    // templates was rebuilt: the whole subtree below a carrier is the
    // content its arcs supply, so it is dropped and re-cloned arc by arc,
    // and the arc list is authored again in the same order. Identifying the
    // arcs by their place in that list is what keeps a refresh from
    // appending duplicates.
    const std::span<const erhe::Composition_arc> carrier_arcs = node->get_composition_arcs();
    if (!carrier_arcs.empty()) {
        const std::vector<erhe::Composition_arc> arcs{carrier_arcs.begin(), carrier_arcs.end()};
        std::vector<Prefab_key>                  keys;
        keys.reserve(arcs.size());
        bool any_rebuilt = false;
        bool all_loaded  = true;
        for (const erhe::Composition_arc& arc : arcs) {
            // The arc records the full selection; the template it came from
            // is keyed on the part of it the target consumes.
            const Prefab_key key = prefab_library.make_key(arc.source_path, arc.prim_path, arc.variant_selections);
            if (rebuilt_keys.contains(key)) {
                any_rebuilt = true;
            }
            if (!prefabs.contains(key)) {
                all_loaded = false;
            }
            keys.push_back(key);
        }
        if (any_rebuilt && !all_loaded) {
            log_parsers->warn(
                "Prefab instance '{}': a template of one of its arcs is not loaded - the instance is left as it is",
                node->get_name()
            );
        } else if (any_rebuilt) {
            // Everything under an instance carrier is prefab content
            // (the same model save and export already use: instance
            // subtrees are never persisted), so drop all children and
            // re-clone from the rebuilt templates. The carrier node's
            // own transform / name / flags are untouched.
            //
            // The overrides the instance holds are read off the clones
            // before they go (doc/erhe/usd_compatibility_design.md X2) and put
            // back on the fresh ones, so a template reload keeps the
            // user's edits inside the instance.
            const std::vector<erhe::scene::Instance_override> overrides =
                erhe::scene::collect_instance_overrides(
                    *node.get(),
                    is_sealed_instance_carrier(*node) ? erhe::scene::Instance_flag_overrides::ignore : erhe::scene::Instance_flag_overrides::collect
                );
            node->set_composition_arcs(std::vector<erhe::Composition_arc>{});
            while (!node->get_children().empty()) {
                const std::shared_ptr<erhe::Hierarchy> child = node->get_children().back();
                child->set_parent(std::shared_ptr<erhe::Hierarchy>{});
            }
            for (std::size_t index = 0, end = arcs.size(); index < end; ++index) {
                attach_prefab_instance(
                    prefabs.find(keys[index])->second,
                    node,
                    content_layer_id,
                    &mesh_node_items,
                    arcs[index].kind,
                    &arcs[index].variant_selections
                );
                refreshed_keys.insert(keys[index]);
            }
            const erhe::property::Sealed_write_scope load_scope; // an instance of a glTF file is sealed
            erhe::scene::apply_instance_overrides(*node, overrides);
        }
        // Instance interiors are sealed; a nested instance is refreshed via
        // its outer template (a nested rebuild always marks every referencing
        // prefab affected too), so never descend past an instance carrier.
        return;
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : node->get_children()) {
        const std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
        if (child_node) {
            refresh_instance_subtrees(
                prefab_library, child_node, prefabs, rebuilt_keys, content_layer_id, mesh_node_items, refreshed_keys
            );
        }
    }
}

} // namespace

void Prefab_library::refresh_instances(const std::vector<Prefab_key>& rebuilt_keys)
{
    if (rebuilt_keys.empty() || (m_context.app_scenes == nullptr)) {
        return;
    }
    const std::set<Prefab_key> rebuilt{rebuilt_keys.begin(), rebuilt_keys.end()};

    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        erhe::scene::Scene* scene = scene_root->get_hosted_scene();
        if (scene == nullptr) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> root_node = scene->get_root_node();
        if (!root_node) {
            continue;
        }

        std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
        std::set<Prefab_key>                          refreshed_keys;
        {
            erhe::Item_host_lock_guard scene_lock{root_node.get()};
            refresh_instance_subtrees(
                *this, root_node, m_prefabs, rebuilt, scene_root->layers().content()->id, mesh_node_items, refreshed_keys
            );
        }
        if (refreshed_keys.empty()) {
            continue;
        }
        log_parsers->info("Prefab reload: refreshed {} prefab(s) in scene '{}'", refreshed_keys.size(), scene_root->get_name());
        on_prefab_instances_reloaded(m_context, scene_root);

        // Build raytrace primitives for the fresh clones (outside the scene
        // lock: the kickoff's async tasks take it themselves).
        Async_raytrace_kickoff_operation kickoff{scene_root, std::move(mesh_node_items)};
        kickoff.execute(m_context);
    }
}

}
