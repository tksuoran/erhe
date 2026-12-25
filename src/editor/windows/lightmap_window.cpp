#include "windows/lightmap_window.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"

#include "app_context.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "operations/lightmap_tile_overrides_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "renderers/lightmap_baker.hpp"
#include "renderers/lightmap_partitioner.hpp"
#include "renderers/lightmap_report.hpp"
#include "renderers/lightmap_streamer.hpp"
#include "renderers/lightmap_tile_io.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"

#include "scene/scene_root.hpp"
#include "tools/selection_tool.hpp"
#include "windows/viewport_config_window.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/thread_roles.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <span>
#include <unordered_map>

namespace editor {

namespace {

// Lightmapped, non-skinned content mesh nodes of the active scene, as
// operation items (skinned meshes are excluded from baking - they have no
// static BLAS either).
[[nodiscard]] auto collect_lightmapped_mesh_nodes(App_context& context) -> std::vector<std::shared_ptr<erhe::Item_base>>
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    const std::shared_ptr<Scene_root> scene_root = context.selection->get_active_scene_root();
    if (!scene_root) {
        return items;
    }
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : scene_root->layers().content()->meshes) {
        if (!mesh || mesh->skin) {
            continue;
        }
        if ((mesh->get_flag_bits() & erhe::Item_flags::lightmapped) == 0u) {
            continue;
        }
        erhe::scene::Node* const node = mesh.get();
        if (node == nullptr) {
            continue;
        }
        std::shared_ptr<erhe::Item_base> item = std::dynamic_pointer_cast<erhe::Item_base>(node->shared_from_this());
        if (item) {
            items.push_back(std::move(item));
        }
    }
    return items;
}

// Manifest for the CURRENT layout: tile bounds/density/payload names plus
// the region identity table (world-space pieces persist the SOURCE mesh
// identity + (tile, piece_ordinal); they are re-created deterministically by
// Prepare World-Space Tiles, so the streamer resolves them through the live
// partition - the piece node names never hit the manifest). Shared by the
// batch bake and the incremental save paths.
[[nodiscard]] auto build_tile_manifest(
    App_context&                        context,
    const Lightmap_baker::Atlas_layout& layout
) -> std::shared_ptr<Lightmap_tile_io::Manifest>
{
    auto manifest = std::make_shared<Lightmap_tile_io::Manifest>();
    manifest->tile_size        = layout.get_tile_size();
    // Owning-scene stamp: consumers reject sets from a different scene
    // (unsaved scenes share the untitled.lightmap directory).
    const std::shared_ptr<Scene_root> scene_root = context.selection->get_active_scene_root();
    if (scene_root) {
        // The file of an opened scene without an id (an imported or old one) gets it with the next save.
        const bool file_has_no_id = !scene_root->get_source_path().empty() && scene_root->get_scene_settings().scene_id.empty();
        manifest->scene_id = scene_root->get_scene_id();
        if (file_has_no_id && (context.lightmap_report != nullptr)) {
            context.lightmap_report->add_warning(
                Lightmap_report::Stage::persist,
                "manifest.json",
                "the scene file has no scene id yet - save the scene, or it will not use these tiles when it is opened again"
            );
        }
    }
    manifest->bake_hash        = (context.lightmap_baker != nullptr)
        ? context.lightmap_baker->get_bake_parameters_hash()
        : 0u;
    manifest->tiles.resize(static_cast<std::size_t>(layout.get_tile_count()));
    for (int tile = 0; tile < layout.get_tile_count(); ++tile) {
        Lightmap_tile_io::Tile_entry& entry = manifest->tiles[static_cast<std::size_t>(tile)];
        const Lightmap_baker::Tile& layout_tile = layout.tiles[static_cast<std::size_t>(tile)];
        entry.id               = tile;
        entry.level            = layout_tile.key.level;
        entry.ix               = layout_tile.key.ix;
        entry.iz               = layout_tile.key.iz;
        entry.texels_per_meter = layout_tile.texels_per_meter;
        // Content union when there is content; the grid cell box otherwise
        // (an empty tile's default Aabb would serialize garbage extents).
        const erhe::math::Aabb& bounds = layout_tile.world_bounds.is_valid_3d() ? layout_tile.world_bounds : layout_tile.cell_bounds;
        entry.bounds_min       = bounds.min;
        entry.bounds_max       = bounds.max;
        entry.density_scale    = layout_tile.density_scale;
        entry.payload          = Lightmap_tile_io::payload_name(layout_tile.key.level, layout_tile.key.ix, layout_tile.key.iz);
    }
    for (const Lightmap_baker::Instance_region& region : layout.regions) {
        if (!region.mesh || (region.tile < 0) || (region.tile >= layout.get_tile_count())) {
            continue;
        }
        const erhe::scene::Mesh* identity_mesh = region.mesh.get();
        if ((region.piece_ordinal >= 0) && (context.lightmap_partitioner != nullptr)) {
            for (const Lightmap_partitioner::Original_entry& entry : context.lightmap_partitioner->get_entries()) {
                if (entry.piece_mesh == region.mesh) {
                    identity_mesh = entry.original_mesh.get();
                    break;
                }
            }
        }
        manifest->tiles[static_cast<std::size_t>(region.tile)].regions.push_back(
            Lightmap_tile_io::Region_entry{
                .node_path       = Lightmap_tile_io::node_path(identity_mesh),
                .node_index_path = Lightmap_tile_io::node_index_path(identity_mesh),
                .mesh_name       = identity_mesh->get_name(),
                .primitive_index = (region.piece_ordinal >= 0) ? region.source_primitive_index : region.primitive_index,
                .piece_ordinal   = region.piece_ordinal,
                .uv_scale_offset = region.uv_scale_offset // tile-local
            }
        );
    }
    return manifest;
}

// Writes one tile's payload and rewrites the manifest, so any interruption
// leaves a consistent set on disk. Errors land in the Problems list.
[[nodiscard]] auto persist_tile_payload(
    const std::filesystem::path&      directory,
    const Lightmap_tile_io::Manifest& manifest,
    const int                         tile,
    const int                         width,
    const int                         height,
    std::span<const uint16_t>         rgba16,
    const uint32_t                    sweeps,
    Lightmap_report* const            report
) -> bool
{
    std::string error;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        if (report != nullptr) {
            report->add_error(Lightmap_report::Stage::persist, directory.string(), ec.message());
        }
        return false;
    }
    const Lightmap_tile_io::Tile_entry& entry = manifest.tiles[static_cast<std::size_t>(tile)];
    const bool payload_ok = Lightmap_tile_io::write_tile_payload(
        directory / entry.payload,
        width,
        height,
        rgba16,
        manifest.bake_hash,
        entry.bounds_min,
        entry.bounds_max,
        sweeps,
        &error
    );
    if (!payload_ok) {
        if (report != nullptr) {
            report->add_error(Lightmap_report::Stage::persist, entry.payload, error);
        }
        return false;
    }
    if (!Lightmap_tile_io::write_manifest(directory, manifest, &error)) {
        if (report != nullptr) {
            report->add_error(Lightmap_report::Stage::persist, "manifest.json", error);
        }
        return false;
    }
    return true;
}

// Restore-on-activate: validate the saved payload for `tile` against the
// CURRENT bake parameters and region packing, then hand the pixels back to
// the baker (Lightmap_baker::restore_tile) so a previously baked tile
// reappears instantly instead of visibly re-baking from black. Any mismatch
// quietly declines - the tile then re-bakes from scratch exactly as before.
[[nodiscard]] auto try_restore_tile_from_disk(App_context& context, const int tile) -> bool
{
    Lightmap_baker* const baker = context.lightmap_baker;
    if (baker == nullptr) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = context.selection->get_active_scene_root();
    if (!scene_root) {
        return false;
    }
    const Lightmap_baker::Atlas_layout& layout = baker->get_layout();
    if ((tile < 0) || (tile >= layout.get_tile_count())) {
        return false;
    }
    const std::filesystem::path directory = Lightmap_tile_io::find_directory_for_scene(scene_root->get_source_path());
    std::error_code ec;
    if (!std::filesystem::exists(directory / "manifest.json", ec) || ec) {
        return false; // nothing baked to disk yet - the common quiet case
    }
    Lightmap_tile_io::Manifest saved;
    if (!Lightmap_tile_io::read_manifest(directory, saved, nullptr)) {
        return false;
    }
    if (saved.scene_id != scene_root->get_scene_id()) {
        return false; // another scene's set (shared untitled.lightmap)
    }
    if ((saved.bake_hash != baker->get_bake_parameters_hash()) ||
        (saved.tile_size != layout.get_tile_size())) {
        return false;
    }
    // Grid-keyed match: the saved set may have been written by a layout
    // with different tile ordering; the quadtree key is the identity.
    const Lightmap_baker::Tile& layout_tile = layout.tiles[static_cast<std::size_t>(tile)];
    const auto saved_it = std::find_if(
        saved.tiles.begin(),
        saved.tiles.end(),
        [&layout_tile](const Lightmap_tile_io::Tile_entry& entry) {
            return (entry.level == layout_tile.key.level) && (entry.ix == layout_tile.key.ix) && (entry.iz == layout_tile.key.iz);
        }
    );
    if (saved_it == saved.tiles.end()) {
        return false;
    }
    const Lightmap_tile_io::Tile_entry& saved_entry = *saved_it;
    if (saved_entry.texels_per_meter != layout_tile.texels_per_meter) {
        return false; // cell size / tile texture size changed since the save
    }
    // The payload maps texel-for-texel only when the tile's region packing
    // is unchanged; compare region identity + tile-local uv rects against a
    // manifest entry built from the current layout (floats round-trip the
    // JSON manifest exactly, so equality is exact).
    const std::shared_ptr<Lightmap_tile_io::Manifest> current = build_tile_manifest(context, layout);
    const Lightmap_tile_io::Tile_entry& current_entry = current->tiles[static_cast<std::size_t>(tile)];
    if ((saved_entry.regions.size() != current_entry.regions.size()) ||
        (saved_entry.bounds_min != current_entry.bounds_min) ||
        (saved_entry.bounds_max != current_entry.bounds_max)) {
        return false;
    }
    for (std::size_t i = 0; i < saved_entry.regions.size(); ++i) {
        const Lightmap_tile_io::Region_entry& a = saved_entry.regions[i];
        const Lightmap_tile_io::Region_entry& b = current_entry.regions[i];
        if ((a.node_index_path != b.node_index_path) ||
            (a.node_path       != b.node_path)       ||
            (a.mesh_name       != b.mesh_name)       ||
            (a.primitive_index != b.primitive_index) ||
            (a.piece_ordinal   != b.piece_ordinal)   ||
            (a.uv_scale_offset != b.uv_scale_offset)) {
            return false;
        }
    }
    int                   width{0};
    int                   height{0};
    std::vector<uint16_t> rgba16;
    uint32_t              sweeps{0};
    if (!Lightmap_tile_io::read_tile_payload(directory / saved_entry.payload, width, height, rgba16, nullptr, &sweeps, nullptr)) {
        return false; // absent payload = tile never baked; not an error
    }
    return baker->restore_tile(tile, width, height, std::span<const uint16_t>{rgba16.data(), rgba16.size()}, sweeps);
}

} // anonymous namespace

Lightmap_window::Lightmap_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context
)
    : Imgui_window{imgui_renderer, imgui_windows, "Lightmap", "lightmap", true}
    , m_context   {app_context}
{
}

auto Lightmap_window::reorder_charts_by_bake(const int tile) -> bool
{
    if ((m_context.lightmap_baker == nullptr) || (m_context.lightmap_partitioner == nullptr)) {
        return false;
    }
    Lightmap_partitioner& partitioner = *m_context.lightmap_partitioner;
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root ||
        !partitioner.is_prepared() ||
        (partitioner.get_scene_root() != scene_root.get()) ||
        partitioner.is_prepare_in_flight()) {
        return false;
    }
    // Baked-luminance keys, measured on the current layout's piece
    // geometries (optionally restricted to one spatial tile; the active-
    // set filter is applied per region below). Standalone atlas readback -
    // callers defer to update() for a safe point.
    std::unordered_map<const erhe::geometry::Geometry*, std::vector<float>> keys =
        m_context.lightmap_baker->build_chart_order_keys((tile >= 0) ? tile : -1);
    if (keys.empty()) {
        return false; // no bake yet - nothing to order by
    }
    // Re-key from piece geometry to piece identity (source mesh, source
    // primitive index, tile): the re-prepare clips NEW piece geometries;
    // the identity routes each key vector to the matching new piece
    // (deterministic clip preserves facet order for unchanged sources).
    auto chart_order = std::make_shared<Lightmap_partitioner::Params::Chart_order>();
    const Lightmap_baker::Atlas_layout& layout = m_context.lightmap_baker->get_layout();
    for (const Lightmap_baker::Instance_region& region : layout.regions) {
        if (!region.mesh || (region.piece_ordinal < 0)) {
            continue;
        }
        if ((tile == c_reorder_active_tiles) && !m_context.lightmap_baker->is_tile_active(region.tile)) {
            continue; // inactive tiles keep their packing (and disk restore)
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = region.mesh->get_primitives();
        if (region.primitive_index >= primitives.size()) {
            continue;
        }
        const erhe::primitive::Primitive* const primitive = primitives[region.primitive_index].primitive.get();
        if ((primitive == nullptr) || !primitive->render_shape) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitive->render_shape->get_geometry();
        if (!geometry) {
            continue;
        }
        const auto keys_it = keys.find(geometry.get());
        if (keys_it == keys.end()) {
            continue;
        }
        const erhe::scene::Mesh* source_mesh = nullptr;
        for (const Lightmap_partitioner::Original_entry& entry : partitioner.get_entries()) {
            if (entry.piece_mesh == region.mesh) {
                source_mesh = entry.original_mesh.get();
                break;
            }
        }
        if (source_mesh == nullptr) {
            continue;
        }
        (*chart_order)[{source_mesh, region.source_primitive_index, region.tile}] = std::move(keys_it->second);
    }
    if (chart_order->empty()) {
        return false;
    }
    // Re-prepare with the order keys; the affected pieces re-unwrap with
    // charts packed in luminance order. Deliberately does NOT bake: until
    // the next bake the reordered tiles sample the stale atlas, the
    // expected "needs a rebake" state (unaffected tiles' packing is
    // unchanged, so they restore from disk). Migrating the baked texels to
    // their new locations instead is queued future work (prompt queue).
    return launch_prepare(std::move(chart_order));
}

auto Lightmap_window::start_bake_to_disk() -> bool
{
    if (m_context.operation_stack->refuse_during_play("Batch Process All Tiles")) { // its files must not hold played poses
        return false;
    }
    // Baking reads the base variants (deferred ones get built).
    request_deferred_base_builds_in_all_scenes(m_context);
    if (m_context.lightmap_baker == nullptr) {
        return false;
    }
    Lightmap_baker& baker = *m_context.lightmap_baker;
    if (baker.is_offline_bake_active()) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return false;
    }
    const Lightmap_config& config = m_context.editor_settings->lightmap;
    baker.set_tile_config(config.tile_texture_size, config.resident_tile_budget);
    if (baker.get_layout().get_tile_count() == 0) {
        // Needs a prepared world-space partition (the only layout source).
        if (!baker.update_layout(*scene_root.get(), config.uv_min_chart_texels)) {
            return false;
        }
    }
    const Lightmap_baker::Atlas_layout& layout = baker.get_layout();
    const std::filesystem::path directory =
        Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());

    // Full manifest up front (the layout is fixed for the whole bake); the
    // sink persists each tile as it completes, so an interrupted bake
    // leaves a consistent set on disk.
    std::shared_ptr<Lightmap_tile_io::Manifest> manifest = build_tile_manifest(m_context, layout);

    Lightmap_report* const report = m_context.lightmap_report;
    if (report != nullptr) {
        report->clear_stage(Lightmap_report::Stage::bake);
        report->clear_stage(Lightmap_report::Stage::persist);
    }
    const uint32_t offline_sweeps = static_cast<uint32_t>(std::max(1, config.offline_sweeps));
    return baker.start_offline_bake(
        *scene_root.get(),
        offline_sweeps,
        [directory, manifest, report, offline_sweeps](
            const int                    tile,
            const int                    width,
            const int                    height,
            const std::vector<uint16_t>& rgba16
        ) -> bool {
            return persist_tile_payload(
                directory,
                *manifest,
                tile,
                width,
                height,
                std::span<const uint16_t>{rgba16.data(), rgba16.size()},
                offline_sweeps,
                report
            );
        }
    );
}

auto Lightmap_window::save_tile_to_disk(const int tile) -> bool
{
    if (m_context.lightmap_baker == nullptr) {
        return false;
    }
    Lightmap_baker& baker = *m_context.lightmap_baker;
    const Lightmap_baker::Atlas_layout& layout = baker.get_layout();
    if ((tile < 0) || (tile >= layout.get_tile_count())) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return false;
    }
    std::vector<uint16_t> rgba16;
    if (!baker.read_back_tile(tile, rgba16)) {
        return false; // not resident / not published - nothing to save
    }
    const std::filesystem::path directory =
        Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());
    const std::shared_ptr<Lightmap_tile_io::Manifest> manifest = build_tile_manifest(m_context, layout);
    const int tile_size = layout.get_tile_size();
    const bool saved = persist_tile_payload(
        directory,
        *manifest,
        tile,
        tile_size,
        tile_size,
        std::span<const uint16_t>{rgba16.data(), rgba16.size()},
        baker.get_tile_sweeps(tile),
        m_context.lightmap_report
    );
    if (saved) {
        baker.mark_tile_saved(tile);
        // The disk set changed; make the streamer re-read the manifest the
        // next time it owns the lightmap binding.
        if (m_context.lightmap_streamer != nullptr) {
            m_context.lightmap_streamer->invalidate();
        }
        log_render->info("Lightmap_window: tile {} saved to {}", tile, directory.string());
    }
    return saved;
}

auto Lightmap_window::clear_all_tiles() -> bool
{
    if (m_context.lightmap_baker == nullptr) {
        return false;
    }
    if (m_context.lightmap_baker->is_offline_bake_active()) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return false;
    }
    m_context.lightmap_baker->clear_tiles();
    const std::filesystem::path directory = Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());
    std::string error;
    const int removed = Lightmap_tile_io::delete_tile_set(directory, &error);
    if (removed < 0) {
        if (m_context.lightmap_report != nullptr) {
            m_context.lightmap_report->add_error(Lightmap_report::Stage::persist, directory.string(), error);
        }
    } else {
        log_render->info("Lightmap_window: Clear All Tiles removed {} files from {}", removed, directory.string());
    }
    // The disk set is gone; drop the streamer's residency and make it
    // notice the missing manifest.
    if (m_context.lightmap_streamer != nullptr) {
        m_context.lightmap_streamer->invalidate();
    }
    return true;
}

auto Lightmap_window::save_all_tiles() -> std::size_t
{
    if (m_context.lightmap_baker == nullptr) {
        return 0;
    }
    const int tile_count = m_context.lightmap_baker->get_layout().get_tile_count();
    std::size_t saved = 0;
    for (int tile = 0; tile < tile_count; ++tile) {
        // save_tile_to_disk() quietly skips tiles with no resident
        // published content (there is nothing in memory to persist for
        // them - bake or batch-process to fill those).
        if (save_tile_to_disk(tile)) {
            ++saved;
        }
    }
    log_render->info("Lightmap_window: Save All Tiles saved {} of {} tiles", saved, tile_count);
    return saved;
}

namespace {

// Current override list of the active scene as grid keys.
[[nodiscard]] auto read_tile_overrides(Scene_root& scene_root) -> std::vector<Lightmap_tile_key>
{
    std::vector<Lightmap_tile_key> keys;
    for (const Lightmap_tile_override& value : scene_root.get_scene_settings().lightmap_tile_overrides) {
        keys.emplace_back(value.level, value.ix, value.iz);
    }
    return keys;
}

// Is the key a leaf of the current override set? Level 0 cells are implicit
// leaves unless an override covers them (merge ancestor) or splits them
// (subdivide descendants); non-zero levels are leaves exactly when stored.
[[nodiscard]] auto is_override_leaf(const Lightmap_tile_key& key, const std::vector<Lightmap_tile_key>& overrides) -> bool
{
    if (key.level != 0) {
        return std::find(overrides.begin(), overrides.end(), key) != overrides.end();
    }
    for (const Lightmap_tile_key& stored : overrides) {
        if ((stored.level < 0) && stored.contains(key)) {
            return false; // merged away
        }
        if ((stored.level > 0) && key.contains(stored)) {
            return false; // subdivided
        }
    }
    return true;
}

} // anonymous namespace

auto Lightmap_window::subdivide_tile(const Lightmap_tile_key& key) -> std::string
{
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return "no active scene";
    }
    constexpr int max_level = 6;
    if (key.level >= max_level) {
        return fmt::format("subdivision limit reached (level {})", max_level);
    }
    std::vector<Lightmap_tile_key> overrides = read_tile_overrides(*scene_root.get());
    if (!is_override_leaf(key, overrides)) {
        return fmt::format("({},{},{}) is not a current leaf tile", key.level, key.ix, key.iz);
    }
    std::erase(overrides, key);
    for (const Lightmap_tile_key& child : key.children()) {
        if (child.level != 0) {
            overrides.push_back(child);
        }
        // level 0 children (subdividing a merged tile) are the default -
        // removing the merge override alone restores them.
    }
    apply_tile_overrides(std::move(overrides));
    return {};
}

auto Lightmap_window::merge_tile(const Lightmap_tile_key& key) -> std::string
{
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return "no active scene";
    }
    constexpr int min_level = -6;
    const Lightmap_tile_key parent = key.parent();
    if (parent.level <= min_level) {
        return fmt::format("merge limit reached (level {})", min_level);
    }
    std::vector<Lightmap_tile_key> overrides = read_tile_overrides(*scene_root.get());
    for (const Lightmap_tile_key& child : parent.children()) {
        if (!is_override_leaf(child, overrides)) {
            return fmt::format(
                "sibling ({},{},{}) is not a leaf - merge or subdivide its children to a uniform level first",
                child.level, child.ix, child.iz
            );
        }
    }
    for (const Lightmap_tile_key& child : parent.children()) {
        std::erase(overrides, child);
    }
    if (parent.level != 0) {
        overrides.push_back(parent);
    }
    apply_tile_overrides(std::move(overrides));
    return {};
}

void Lightmap_window::apply_tile_overrides(std::vector<Lightmap_tile_key>&& overrides)
{
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return;
    }
    // Deterministic order: the tick hashes the list, and the scene file
    // should not churn on no-op round trips.
    std::sort(overrides.begin(), overrides.end());
    std::vector<Lightmap_tile_override> after;
    after.reserve(overrides.size());
    for (const Lightmap_tile_key& key : overrides) {
        after.push_back(Lightmap_tile_override{.level = key.level, .ix = key.ix, .iz = key.iz});
    }
    // Queued, not executed now: the callers sit in the ImGui iteration.
    m_context.operation_stack->queue(
        std::make_shared<Lightmap_tile_overrides_operation>(
            Lightmap_tile_overrides_operation::Parameters{
                .scene_root = scene_root,
                .before     = scene_root->get_scene_settings().lightmap_tile_overrides,
                .after      = std::move(after)
            }
        )
    );
}

void Lightmap_window::on_tile_overrides_changed(Scene_root& scene_root)
{
    log_render->info("Lightmap_window: {} tile overrides applied", scene_root.get_scene_settings().lightmap_tile_overrides.size());
    if ((m_context.lightmap_partitioner != nullptr) &&
        m_context.lightmap_partitioner->is_prepared() &&
        (m_context.lightmap_partitioner->get_scene_root() == &scene_root) &&
        !m_context.lightmap_partitioner->is_prepare_in_flight()) {
        launch_prepare();
    }
}

auto Lightmap_window::launch_prepare(std::shared_ptr<const Lightmap_partitioner::Params::Chart_order> chart_order) -> bool
{
    if (m_context.operation_stack->refuse_during_play("Prepare World-Space Tiles")) { // it replaces the scene's meshes
        return false;
    }
    if ((m_context.lightmap_partitioner == nullptr) || (m_context.editor_settings == nullptr)) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return false;
    }
    const Lightmap_config& config = m_context.editor_settings->lightmap;
    const uint64_t source_hash = m_context.lightmap_partitioner->get_source_state_hash();
    const bool launched = m_context.lightmap_partitioner->request_prepare(
        *scene_root.get(),
        Lightmap_partitioner::Params{
            .min_face_texels  = config.uv_min_chart_texels,
            .hard_angles_deg  = config.hard_angles_deg,
            .gutter_texels    = config.uv_gutter_texels,
            .min_chart_texels = config.uv_min_chart_texels,
            .parameterizer    = static_cast<erhe::geometry::operation::Atlas_parameterizer>(std::clamp(config.uv_parameterizer, 0, 4)),
            .packer           = static_cast<erhe::geometry::operation::Atlas_packer>(std::clamp(config.uv_packer, 0, 2)),
            .chart_order      = std::move(chart_order)
        },
        config.tile_texture_size,
        config.resident_tile_budget
    );
    if (launched) {
        m_launched_source_state_hash = source_hash;
        m_context.lightmap_partitioner->set_render_with_lightmaps(config.render_with_lightmaps);
    }
    return launched;
}

void Lightmap_window::update()
{
    // Deferred requests (offline tile bake, save / restore drains, auto
    // re-prepare, reorder): standalone submits and scene-side commits,
    // prepare phase (or outside a frame).
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    // The buttons' requests, in the order the buttons sit in the window.
    if (m_revert_tiling_requested) {
        m_revert_tiling_requested = false;
        if ((m_context.lightmap_partitioner != nullptr) && !m_context.operation_stack->refuse_during_play("Revert Tiling")) {
            m_context.lightmap_partitioner->revert();
        }
    }
    if (m_bake_to_disk_requested) {
        m_bake_to_disk_requested = false;
        static_cast<void>(start_bake_to_disk());
    }
    if (m_save_all_requested) {
        m_save_all_requested = false;
        if (!m_context.operation_stack->refuse_during_play("Save All Tiles")) {
            static_cast<void>(save_all_tiles());
        }
    }
    if (m_clear_all_requested) {
        m_clear_all_requested = false;
        if (!m_context.operation_stack->refuse_during_play("Clear All Tiles")) {
            static_cast<void>(clear_all_tiles());
        }
    }

    // Offline bake-to-disk: one tile per frame; each call blocks for that
    // tile's full bake (standalone submits), the UI stays live between
    // tiles.
    if ((m_context.lightmap_baker != nullptr) && m_context.lightmap_baker->is_offline_bake_active()) {
        const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
        if (scene_root) {
            m_context.lightmap_baker->offline_tick(*scene_root.get());
        } else {
            m_context.lightmap_baker->cancel_offline_bake();
        }
    }

    // Save-on-evict drain: the residency swap parks tiles with unsaved
    // published content instead of dropping them (see
    // Lightmap_baker::set_save_on_evict); persist them here - a safe point
    // in the frame for standalone readback submits - then release them for
    // eviction. A failed save is released too (the error is already in
    // Problems); holding the slot forever would deadlock residency.
    if (m_context.lightmap_baker != nullptr) {
        for (;;) {
            const int tile = m_context.lightmap_baker->take_tile_pending_save();
            if (tile < 0) {
                break;
            }
            save_tile_to_disk(tile);
            m_context.lightmap_baker->mark_tile_saved(tile);
        }
    }

    // Restore-on-activate drain (after the saves, so a payload evicted this
    // frame is on disk before other tiles validate against the manifest):
    // tiles that just gained a display slot come back from disk instead of
    // visibly re-baking from black. A declined restore (no payload / stale
    // parameters / changed packing) re-bakes from scratch as before.
    if (m_context.lightmap_baker != nullptr) {
        for (;;) {
            const int tile = m_context.lightmap_baker->take_tile_pending_restore();
            if (tile < 0) {
                break;
            }
            if (try_restore_tile_from_disk(m_context, tile)) {
                log_render->info("Lightmap_window: tile {} restored from disk", tile);
            }
        }
    }

    // Auto-re-prepare: a partitioned source that moved or had its geometry
    // swapped leaves stale world-space pieces. Debounced on the source
    // state hash so a drag re-prepares once, after it settles; the old
    // pieces + old lightmap keep rendering until the async commit. Saving
    // the resident tiles first lets restore-on-activate bring the
    // unaffected tiles straight back after the commit (their region tables
    // re-validate; the edited tiles decline and re-bake).
    if ((m_context.lightmap_partitioner != nullptr) &&
        m_context.lightmap_partitioner->is_prepared() &&
        !m_context.lightmap_partitioner->is_prepare_in_flight() &&
        (m_context.lightmap_partitioner->get_scene_root() != nullptr) &&
        (m_context.selection != nullptr) &&
        (m_context.selection->get_active_scene_root().get() == m_context.lightmap_partitioner->get_scene_root())) {
        constexpr int c_stable_frames_to_reprepare = 60;
        if (m_context.lightmap_partitioner->count_stale_sources() > 0) {
            const uint64_t source_hash = m_context.lightmap_partitioner->get_source_state_hash();
            if (source_hash == m_source_state_hash) {
                m_source_stable_frames = std::min(m_source_stable_frames + 1, c_stable_frames_to_reprepare);
            } else {
                m_source_state_hash     = source_hash;
                m_source_stable_frames  = 0;
            }
            const std::size_t async_ops =
                m_context.get_async_in_flight_count();
            const bool playing = m_context.operation_stack->is_any_scene_playing(); // the re-prepare waits for the stop
            if ((m_source_stable_frames >= c_stable_frames_to_reprepare) && (async_ops == 0) && (source_hash != m_launched_source_state_hash) && !playing) {
                m_source_stable_frames = 0;
                save_all_tiles();
                if (launch_prepare()) {
                    log_render->info("Lightmap_window: stale sources settled - auto re-prepare launched");
                }
            }
        } else {
            m_source_stable_frames = 0;
        }
    }

    if (m_reorder_requested_tile == INT_MIN) {
        return;
    }
    // Wait for in-flight operations first (matching the button's disabled
    // state; the request may have been set the frame before ops appeared).
    const std::size_t in_flight =
        m_context.get_async_in_flight_count();
    if (in_flight > 0) {
        return; // retry next frame
    }
    const int reorder_tile = m_reorder_requested_tile;
    m_reorder_requested_tile = INT_MIN;
    reorder_charts_by_bake(reorder_tile);
}

void Lightmap_window::imgui()
{
    Lightmap_config& config = m_context.editor_settings->lightmap;
    const Operation_stack& operation_stack = *m_context.operation_stack;
    const Play_hold        play_hold       = operation_stack.get_play_hold(); // asked once per frame

    // UV unwrap and atlas layout are CPU-only and stay usable; everything
    // that shoots rays (bakes and their tunables) is held when the baker's
    // ray query pipeline is unavailable.
    const bool bake_supported = (m_context.lightmap_baker != nullptr) && m_context.lightmap_baker->is_bake_supported();
    if (!bake_supported) {
        const bool capture_layer =
            (m_context.graphics_device != nullptr) &&
            m_context.graphics_device->get_info().ray_query_disabled_by_capture_layer;
        if (capture_layer) {
            ImGui::TextColored(
                ImVec4{1.0f, 0.8f, 0.2f, 1.0f},
                "Baking disabled: Xcode GPU frame-capture layer is loaded (no GPU ray tracing)."
            );
            ImGui::TextUnformatted(
                "The capture layer crashes Metal acceleration structure builds.\n"
                "Fix: Edit Scheme > Run > Options > GPU Frame Capture = Disabled, then relaunch.\n"
                "UV generation and atlas layout still work."
            );
        } else {
            ImGui::TextColored(
                ImVec4{1.0f, 0.8f, 0.2f, 1.0f},
                "Baking disabled: GPU ray tracing is not supported by this device / backend."
            );
        }
        ImGui::Separator();
    }

    const std::vector<std::shared_ptr<erhe::Item_base>> lightmapped = collect_lightmapped_mesh_nodes(m_context);
    ImGui::Text("Lightmapped meshes in active scene: %zu", lightmapped.size());
    if (lightmapped.empty()) {
        ImGui::TextUnformatted("Enable the \"Lightmapped\" flag on content meshes (Properties window) to include them.");
    }

    {
        // With a live partition an edit of the grid prepares the tiles again.
        const Play_gate_scope play_gate{operation_stack, play_hold, "Edit lightmap grid", Play_gate_extent::group};
        // Grid density: cell size (m) x tile texture size = the nominal
        // texel density of every level-0 tile. A live partition was clipped
        // against the old grid, so a committed cell-size edit re-prepares.
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::DragFloat("Cell size (m)", &config.cell_size_m, 0.25f, 0.25f, 1024.0f, "%.2f")) {
            m_context.app_settings->settings_store().touch();
            apply_lightmap_settings(m_context);
        }
        const bool cell_size_edited = ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "World-space side of one lightmap grid cell (quadtree level 0), anchored at the\n"
                "world origin. Nominal texel density = tile texture size / cell size; subdivide /\n"
                "merge individual tiles below to change density locally. With a live partition,\n"
                "releasing the drag re-prepares the world-space tiles."
            );
        }
        if (cell_size_edited &&
            (m_context.lightmap_partitioner != nullptr) &&
            m_context.lightmap_partitioner->is_prepared() &&
            !m_context.lightmap_partitioner->is_prepare_in_flight()) {
            launch_prepare();
        }
        // Tile texture size: power-of-two combo (the baker clamps anyway).
        const char* const tile_size_names[]  = { "256", "512", "1024", "2048", "4096", "8192" };
        const int         tile_size_values[] = {  256,   512,   1024,   2048,   4096,   8192  };
        int tile_size_index = 3;
        for (int i = 0; i < IM_ARRAYSIZE(tile_size_values); ++i) {
            if (config.tile_texture_size == tile_size_values[i]) {
                tile_size_index = i;
                break;
            }
        }
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::Combo("Tile texture size", &tile_size_index, tile_size_names, IM_ARRAYSIZE(tile_size_names))) {
            config.tile_texture_size = tile_size_values[tile_size_index];
            m_context.app_settings->settings_store().touch();
            apply_lightmap_settings(m_context);
            if ((m_context.lightmap_partitioner != nullptr) &&
                m_context.lightmap_partitioner->is_prepared() &&
                !m_context.lightmap_partitioner->is_prepare_in_flight()) {
                launch_prepare();
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Texel side of one spatial lightmap tile (and of every resident display slot).\n"
                "Together with the cell size this sets each tile's nominal texel density\n"
                "(density flexes down per tile only when content does not fit). With a live\n"
                "partition, changing it re-prepares the world-space tiles."
            );
        }
    }
    {
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::DragInt("Resident tiles", &config.resident_tile_budget, 0.1f, 1, 64)) {
            m_context.app_settings->settings_store().touch();
            apply_lightmap_settings(m_context);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "How many tiles may be GPU-resident at once (9 = 3x3 around the camera).\n"
                "The nearest tiles stream in / bake; the rest render unlit. Bounds total\n"
                "lightmap memory regardless of world size."
            );
        }
    }

    // Unwrap method knobs (doc/reference/geogram_atlas_packing_feature_request.md):
    // exposed so unwrap defects (overlapping / folded UV triangles, see the
    // Lightmap Texture window's overlap check) can be iterated on live.
    {
        const char* const parameterizer_names[] = { "Projection", "LSCM", "Spectral LSCM", "ABF++", "Per-facet" };
        const char* const packer_names[]        = { "None", "Tetris", "xatlas" };
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::Combo("UV parameterizer", &config.uv_parameterizer, parameterizer_names, IM_ARRAYSIZE(parameterizer_names))) {
            m_context.app_settings->settings_store().touch();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Chart parameterizer for the world-space piece unwraps. ABF++ is the Geogram\n"
                "default. Per-facet: every facet is its own chart (no Geogram; zero overlaps by\n"
                "construction, no shared texels - doc/plans/lightmap/seam_driven_unwrap.md)."
            );
        }
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::Combo("UV packer", &config.uv_packer, packer_names, IM_ARRAYSIZE(packer_names))) {
            m_context.app_settings->settings_store().touch();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Geogram chart packer; with texel density > 0 erhe repacks charts itself,\nbut the packer still affects chart normalization.");
        }
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::DragFloat("Chart gutter (texels)", &config.uv_gutter_texels, 0.25f, 0.0f, 16.0f, "%.2f")) {
            m_context.app_settings->settings_store().touch();
            apply_lightmap_settings(m_context);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Minimum empty space between charts, in texels at the expected density (erhe's own packing).");
        }
        // Leak condition: filter taps reach outside the chart (bilinear 1
        // texel, bicubic 2); each chart owns only half the gutter, so the
        // gutter must be at least twice the filter reach.
        const float required_gutter = config.bicubic_sampling ? 4.0f : 2.0f;
        if (config.uv_gutter_texels < required_gutter) {
            ImGui::TextColored(
                ImVec4{1.0f, 0.8f, 0.2f, 1.0f},
                "Gutter %.1f < %.0f texels: %s taps will read the neighboring chart's light (cross-chart leak)",
                config.uv_gutter_texels,
                required_gutter,
                config.bicubic_sampling ? "bicubic" : "bilinear"
            );
        }
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::DragFloat("Min chart size (texels)", &config.uv_min_chart_texels, 0.25f, 0.0f, 16.0f, "%.2f")) {
            m_context.app_settings->settings_store().touch();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Charts smaller than this (shorter side, in texels at the expected density) are scaled up\n"
                "(capped 16x) so every chart contains at least one texel center and bakes valid data.\n"
                "0 disables. Matters most for per-facet unwraps of dense meshes."
            );
        }
    }

    // In-flight guard: queued mesh operations swap source primitives when
    // the main thread executes them; a swap landing mid-partition or
    // between a layout and its bake would act on stale geometry. Hold
    // prepare / bake until the workers AND the operation stack drain.
    const std::size_t async_ops =
        m_context.get_async_in_flight_count();
    const bool async_busy = async_ops > 0;
    const bool prepare_in_flight =
        (m_context.lightmap_partitioner != nullptr) &&
        m_context.lightmap_partitioner->is_prepare_in_flight();
    if (async_busy && !prepare_in_flight) {
        ImGui::TextColored(ImVec4{1.0f, 0.8f, 0.2f, 1.0f}, "Mesh operations in flight: %zu - layout / prepare / bake disabled", async_ops);
    }

    // World-space partition (the front door, no preconditions): make every
    // lightmapped mesh/primitive instance unique, bake its transform into
    // world space and clip it against a geometry-only spatial split
    // estimate; each piece is unwrapped fresh and the partitioned relayout
    // packs the measured piece UVs. Pieces render from the "Lightmap
    // Pieces" group with per-piece atlas mappings. Prepare runs
    // asynchronously on the app executor; the old partition stays live
    // until the commit, and an in-flight job holds pending_async_ops so
    // every async_busy gate below covers it.
    if ((m_context.lightmap_baker != nullptr) && (m_context.lightmap_partitioner != nullptr)) {
        ImGui::SeparatorText("World-Space Tiles");
        Lightmap_partitioner& partitioner = *m_context.lightmap_partitioner;
        if (prepare_in_flight) {
            const Lightmap_partitioner::Prepare_progress progress = partitioner.get_prepare_progress();
            ImGui::Text("Preparing: %zu / %zu regions", progress.regions_done, progress.regions_total);
            const float fraction = (progress.regions_total > 0)
                ? static_cast<float>(progress.regions_done) / static_cast<float>(progress.regions_total)
                : 0.0f;
            ImGui::ProgressBar(fraction, ImVec2{-1.0f, 0.0f});
            if (!progress.cancel_requested) {
                if (ImGui::Button("Cancel Prepare")) {
                    partitioner.cancel_prepare();
                }
            } else {
                ImGui::TextUnformatted("Cancelling...");
            }
        }
        ImGui::BeginDisabled(async_busy);
        if (gated_button("Prepare World-Space Tiles", operation_stack, play_hold, "Prepare World-Space Tiles")) {
            // launch_prepare stores render_with_lightmaps now; the commit's
            // apply_visibility() applies it.
            launch_prepare();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Self-contained: uniquifies every lightmapped mesh instance, bakes its\n"
                "transform into world space, clips it against the tile planes (shared cut\n"
                "vertices are binary exact) and unwraps each piece fresh. On commit the\n"
                "display atlas clears to white and a single bake iteration runs, then pauses.\n"
                "Originals stay in the scene for revert / re-prepare."
            );
        }
        if (partitioner.is_prepared()) {
            ImGui::SameLine();
            if (gated_button("Revert Tiling", operation_stack, play_hold, "Revert Tiling")) {
                m_revert_tiling_requested = true; // served by update() (M2)
            }
            if (partitioner.is_prepared()) {
                std::size_t piece_count = 0;
                for (const Lightmap_partitioner::Original_entry& entry : partitioner.get_entries()) {
                    piece_count += entry.pieces.size();
                }
                ImGui::Text(
                    "%zu meshes -> %zu pieces in %d tiles",
                    partitioner.get_entries().size(), piece_count, partitioner.get_tile_count()
                );
                const std::size_t stale_count = partitioner.count_stale_sources();
                if (stale_count > 0) {
                    ImGui::TextColored(
                        ImVec4{1.0f, 0.8f, 0.2f, 1.0f},
                        "%zu source meshes changed since the clip - re-preparing automatically once edits settle",
                        stale_count
                    );
                }
                if (ImGui::Checkbox("Render with lightmaps", &config.render_with_lightmaps)) {
                    // Global control mirrored with the per-view Visual Style
                    // shadow mode: ON sets every scene view to Baked Lightmaps
                    // (which also disables its shadow-map updates), OFF back to
                    // Shadow Maps. This also re-applies the partitioner proxy
                    // swap and touches the settings store.
                    Viewport_config_window::set_shadow_mode_all_views(
                        m_context,
                        config.render_with_lightmaps ? Shadow_mode::baked_lightmaps : Shadow_mode::shadow_maps
                    );
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "ON: the world-space piece meshes render (every lightmapped mesh, regardless\n"
                        "of which tiles are loaded; non-resident tiles fall back to white).\n"
                        "OFF: the original meshes render.\n"
                        "Mirrors the Visual Style 'Shadows' mode of every scene view\n"
                        "(Baked Lightmaps when on, Shadow Maps when off)."
                    );
                }
                // Reorder Charts By Bake (per-facet mode only: the order
                // keys are indexed by facet id == chart id). Deferred to
                // update() - the atlas readback must not run mid-ImGui.
                const bool reorder_available = (config.uv_parameterizer == 4) && bake_supported;
                ImGui::BeginDisabled(!reorder_available);
                if (gated_button("Reorder Charts By Bake", operation_stack, play_hold, "Reorder charts")) {
                    m_reorder_requested_tile = c_reorder_all_tiles;
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Leak camouflage (per-facet mode, needs a bake): re-prepare with the piece\n"
                        "charts packed in baked-luminance order, so similarly lit facets are atlas\n"
                        "neighbors and cross-chart filter-tap / dilation pollution picks up similar\n"
                        "values. The commit clears the atlas to white and bakes a single iteration;\n"
                        "keep baking for a converged result."
                    );
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!reorder_available);
                if (gated_button("Reorder Active Charts", operation_stack, play_hold, "Reorder charts")) {
                    m_reorder_requested_tile = c_reorder_active_tiles;
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Reorder Charts By Bake, restricted to the ACTIVE tiles (the camera-clamped\n"
                        "resident set that is currently gathering). The other tiles keep their\n"
                        "packing, so their saved bakes restore from disk untouched."
                    );
                }
                if (m_context.lightmap_baker != nullptr) {
                    const Lightmap_baker::Atlas_layout& tile_layout = m_context.lightmap_baker->get_layout();
                    ImGui::Text(
                        "Atlas: %d spatial tiles of %d^2, %zu regions, %d resident slots (%d x %d display)",
                        tile_layout.get_tile_count(), tile_layout.get_tile_size(), tile_layout.regions.size(),
                        tile_layout.get_slot_count(), tile_layout.width, tile_layout.height
                    );
                }
                // Per-tile density control: subdivide = 4 half-size cells
                // (2x nominal texel density), merge = the tile + its 3
                // siblings into their parent (half density). Overrides
                // persist in the scene; both trigger an async re-prepare.
                if ((m_context.lightmap_baker != nullptr) && ImGui::TreeNode("Tiles (subdivide / merge to control density)")) {
                    const Lightmap_baker::Atlas_layout& tile_layout = m_context.lightmap_baker->get_layout();
                    for (int tile = 0; tile < tile_layout.get_tile_count(); ++tile) {
                        const Lightmap_baker::Tile& layout_tile = tile_layout.tiles[static_cast<std::size_t>(tile)];
                        const float cell = layout_tile.key.cell_size(m_context.lightmap_baker->get_cell_size());
                        ImGui::PushID(tile);
                        ImGui::Text(
                            "(%d, %d, %d)  %.3g m  %.0f texels/m%s%s",
                            layout_tile.key.level, layout_tile.key.ix, layout_tile.key.iz,
                            cell,
                            layout_tile.texels_per_meter * layout_tile.density_scale,
                            (layout_tile.density_scale < 0.999f) ? " (flexed)" : "",
                            layout_tile.has_content ? "" : " (empty)"
                        );
                        ImGui::SameLine();
                        if (gated_small_button("Subdivide", operation_stack, play_hold, "Subdivide tile")) {
                            const std::string error = subdivide_tile(layout_tile.key);
                            if (!error.empty() && (m_context.lightmap_report != nullptr)) {
                                m_context.lightmap_report->add_warning(Lightmap_report::Stage::layout, "subdivide", error);
                            }
                        }
                        ImGui::SameLine();
                        if (gated_small_button("Merge", operation_stack, play_hold, "Merge tiles")) {
                            const std::string error = merge_tile(layout_tile.key);
                            if (!error.empty() && (m_context.lightmap_report != nullptr)) {
                                m_context.lightmap_report->add_warning(Lightmap_report::Stage::layout, "merge", error);
                            }
                        }
                        ImGui::SameLine();
                        ImGui::BeginDisabled(!reorder_available);
                        if (gated_small_button("Reorder", operation_stack, play_hold, "Reorder charts")) {
                            // This tile only; the other tiles re-unwrap in
                            // default order, so their packing (and disk
                            // restore) is unaffected.
                            m_reorder_requested_tile = tile;
                        }
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    }
                    ImGui::TreePop();
                }
                if ((m_context.lightmap_baker != nullptr) && ImGui::TreeNode("Regions")) {
                    for (const Lightmap_baker::Instance_region& region : m_context.lightmap_baker->get_layout().regions) {
                        ImGui::Text(
                            "%s[%zu]: %d x %d at (%d, %d), %.2f m^2, UV coverage %.0f%%",
                            region.mesh ? region.mesh->get_name().c_str() : "<gone>",
                            region.primitive_index,
                            region.width, region.height,
                            region.x, region.y,
                            region.world_area,
                            100.0f * region.uv_coverage
                        );
                    }
                    ImGui::TreePop();
                }
            }
        }
        ImGui::EndDisabled();
    }

    // Failures / warnings from every pipeline stage (UV unwrap runs on
    // worker threads and used to fail silently into the log). Newest last.
    if ((m_context.lightmap_report != nullptr) && !m_context.lightmap_report->empty()) {
        const std::vector<Lightmap_report::Entry> entries = m_context.lightmap_report->snapshot();
        std::size_t error_count   = 0;
        std::size_t warning_count = 0;
        for (const Lightmap_report::Entry& entry : entries) {
            if (entry.is_warning) {
                ++warning_count;
            } else {
                ++error_count;
            }
        }
        ImGui::SeparatorText("Problems");
        ImGui::Text("%zu error(s), %zu warning(s)", error_count, warning_count);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) {
            m_context.lightmap_report->clear();
        }
        for (const Lightmap_report::Entry& entry : entries) {
            const ImVec4 color = entry.is_warning ? ImVec4{1.0f, 0.8f, 0.2f, 1.0f} : ImVec4{1.0f, 0.35f, 0.3f, 1.0f};
            ImGui::TextColored(
                color,
                "[%s] %s: %s",
                Lightmap_report::c_str(entry.stage),
                entry.subject.c_str(),
                entry.message.c_str()
            );
        }
        ImGui::Separator();
    }

    // Interactive bake (plan section 3a): while on, the editor tick records
    // a budgeted gather slice + publish into every frame.
    if (m_context.lightmap_baker != nullptr) {
        ImGui::BeginDisabled(!bake_supported);
        // Bake mode: applies to every bake path (interactive, one-shot,
        // bake-to-disk) - the gather reads it each dispatch; changing it
        // restarts accumulation (Lightmap_baker::set_options).
        {
            const char* const bake_mode_names[] = { "Direct only", "Direct + indirect bounce" };
            int bake_mode = config.indirect_bounce ? 1 : 0;
            ImGui::SetNextItemWidth(180.0f);
            if (ImGui::Combo("Bake mode", &bake_mode, bake_mode_names, IM_ARRAYSIZE(bake_mode_names))) {
                config.indirect_bounce = (bake_mode == 1);
                m_context.app_settings->settings_store().touch();
                apply_lightmap_settings(m_context);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Direct only: explicit light sampling with shadow rays.\n"
                    "Direct + indirect bounce: adds one cosine-weighted hemisphere bounce ray\n"
                    "per sample. Respected by every bake (interactive, one-shot, bake-to-disk);\n"
                    "changing it restarts accumulation."
                );
            }
        }
        // Play/pause toggle + single-step + state text for the interactive
        // bake. Stop PAUSES (accumulation and sweep counts are kept and the
        // viewport keeps showing the published bake); Start resumes where
        // it paused; Reset is the explicit restart.
        const bool baking = m_context.lightmap_baker->is_baking_enabled();
        // A bake reads the scene: none starts during a play, a running one can stop.
        const Play_hold start_hold = baking ? Play_hold::none : play_hold;
        if (gated_button(baking ? "Stop###bake_toggle" : "Start###bake_toggle", operation_stack, start_hold, "Lightmap bake")) {
            m_context.lightmap_baker->set_baking_enabled(!baking);
            if (!baking) {
                // Baking reads the base variants (deferred ones get built).
                request_deferred_base_builds_in_all_scenes(m_context);
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Interactive progressive bake: light accumulates across frames while you\n"
                "edit; light/mesh edits restart convergence. Stop pauses - accumulation is\n"
                "kept, the resident tiles autosave to <scene>.lightmap/, and Start continues\n"
                "where it paused (Reset restarts)."
            );
        }
        ImGui::SameLine();
        if (gated_button("Single Iteration", operation_stack, play_hold, "Lightmap bake")) {
            m_context.lightmap_baker->request_single_iteration();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Advance the bake by one sweep: every active tile reaches at least the\n"
                "current minimum sweep count + 1, then pause (autosaving like Stop). Tiles\n"
                "already ahead wait for the others, so repeated presses advance all tiles\n"
                "in lockstep. While baking: finish the current sweep, then pause."
            );
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            m_context.lightmap_baker->request_reset();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Restart accumulation (keeps atlas layout and G-buffer).");
        }
        ImGui::SameLine();
        if (baking) {
            ImGui::TextColored(ImVec4{0.4f, 0.9f, 0.4f, 1.0f}, "Baking");
        } else if (m_context.lightmap_baker->has_published_display()) {
            ImGui::TextColored(ImVec4{0.9f, 0.8f, 0.4f, 1.0f}, "Paused");
        } else {
            ImGui::TextUnformatted("Stopped");
        }
        if (m_context.lightmap_baker->is_baking_enabled() || (m_context.lightmap_baker->get_sweep_count() > 0)) {
            const int tile_count = m_context.lightmap_baker->get_layout().get_tile_count();
            if (tile_count > 1) {
                ImGui::Text(
                    "Sweeps: %u (tile %d/%d, row %d)",
                    m_context.lightmap_baker->get_sweep_count(),
                    m_context.lightmap_baker->get_cursor_tile(),
                    tile_count,
                    m_context.lightmap_baker->get_cursor_row()
                );
            } else {
                ImGui::Text(
                    "Sweeps: %u (row %d)",
                    m_context.lightmap_baker->get_sweep_count(),
                    m_context.lightmap_baker->get_cursor_row()
                );
            }
        }
        // Camera clamp for multi-tile layouts: gather only the N spatial
        // tiles nearest the viewport camera; the rest keep their last
        // publish and release their accumulation memory.
        if (m_context.lightmap_baker->get_layout().get_tile_count() > 1) {
            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragInt("Active tiles", &config.active_tile_budget, 0.1f, 0, m_context.lightmap_baker->get_layout().get_tile_count());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Bake only the N spatial tiles nearest the viewport camera (0 = the whole\n"
                    "resident set). Far tiles keep showing their last published lighting and\n"
                    "free their accumulation memory."
                );
            }
        }
        ImGui::EndDisabled(); // !bake_supported (interactive bake)

        // Tile debugging: see and grab what the residency ranking picked.
        {
            const Lightmap_baker::Atlas_layout& layout = m_context.lightmap_baker->get_layout();
            bool show_tile_bounds = m_context.lightmap_baker->get_show_tile_bounds();
            if (ImGui::Checkbox("Show tile bounds", &show_tile_bounds)) {
                m_context.lightmap_baker->set_show_tile_bounds(show_tile_bounds);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Draw every spatial tile's world bounds as x-ray wireframe boxes in the\n"
                    "viewport: white = active (gathering), cyan = resident (display slot, not\n"
                    "gathering), purple = not resident."
                );
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(layout.regions.empty());
            if (ImGui::Button("Select Active Tile Meshes")) {
                std::vector<std::shared_ptr<erhe::Item_base>> items;
                for (const Lightmap_baker::Instance_region& region : layout.regions) {
                    if (!region.mesh || (region.tile < 0) || (region.tile >= layout.get_tile_count())) {
                        continue;
                    }
                    if (layout.tiles[static_cast<std::size_t>(region.tile)].slot < 0) {
                        continue;
                    }
                    erhe::scene::Node* const node = region.mesh.get();
                    if (node == nullptr) {
                        continue;
                    }
                    std::shared_ptr<erhe::Item_base> item = std::dynamic_pointer_cast<erhe::Item_base>(node->shared_from_this());
                    if (item && (std::find(items.begin(), items.end(), item) == items.end())) {
                        items.push_back(std::move(item));
                    }
                }
                m_context.selection->set_selection(items);
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Set the scene selection to every mesh node whose region lives in an active (slot-holding) tile.");
            }
        }
    }

    // Tile persistence: the batch bake processes every spatial tile (not
    // just the resident ones) one tile at a time; Save All persists what
    // the interactive baker currently holds in memory. Evictions save
    // automatically (see Lightmap_window::update).
    if (m_context.lightmap_baker != nullptr) {
        ImGui::SeparatorText("Tile Persistence");
        ImGui::BeginDisabled(!bake_supported || async_busy);
        const bool offline_active = m_context.lightmap_baker->is_offline_bake_active();
        if (!offline_active) {
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::DragInt("Sweeps per tile", &config.offline_sweeps, 0.25f, 1, 1024)) {
                m_context.app_settings->settings_store().touch();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Accumulation sweeps gathered per tile before it is written to disk.");
            }
            if (gated_button("Batch Process All Tiles", operation_stack, play_hold, "Batch Process All Tiles")) {
                m_bake_to_disk_requested = true; // served by update() (M2)
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Bake every spatial tile in turn (one tile per frame; each tile: G-buffer +\n"
                    "N gather sweeps + resolve) and write tile_<N>.lmt + manifest.json into\n"
                    "<scene>.lightmap/. Only one tile's working set is resident at a time, so any\n"
                    "world size bakes within the fixed memory budget."
                );
            }
            ImGui::SameLine();
            if (gated_button("Save All Tiles", operation_stack, play_hold, "Save All Tiles")) {
                m_save_all_requested = true; // served by update() (M2)
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Write every resident tile's CURRENT published lightmap (interactive bake\n"
                    "state) to <scene>.lightmap/ right now. Non-resident tiles have no content in\n"
                    "memory - use Batch Process All Tiles to bake and persist those. Evicted\n"
                    "tiles are saved automatically."
                );
            }
            ImGui::SameLine();
            if (gated_button("Clear All Tiles", operation_stack, play_hold, "Clear All Tiles")) {
                m_clear_all_requested = true; // served by update() (M2)
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Forget all baked content: the display clears to white, accumulation\n"
                    "restarts, and the on-disk tile set (<scene>.lightmap/) is DELETED.\n"
                    "Rebake with Start / Single Iteration / Batch Process."
                );
            }
        } else {
            const Lightmap_baker::Offline_progress& progress = m_context.lightmap_baker->get_offline_progress();
            ImGui::Text("Baking tile %d/%d (%u sweeps per tile)", progress.tiles_done + 1, progress.tile_count, progress.target_sweeps);
            const float fraction = (progress.tile_count > 0)
                ? static_cast<float>(progress.tiles_done) / static_cast<float>(progress.tile_count)
                : 0.0f;
            ImGui::ProgressBar(fraction, ImVec2{-1.0f, 0.0f});
            if (ImGui::Button("Cancel")) {
                m_context.lightmap_baker->cancel_offline_bake();
            }
        }
        ImGui::EndDisabled();
    }

    // Optional features (all on by default; off = A/B comparison and
    // debugging). The baker picks the changes up through
    // Lightmap_baker::set_options, which handles the required invalidation;
    // bicubic sampling is a pure viewport toggle.
    ImGui::SeparatorText("Features");
    ImGui::BeginDisabled(!bake_supported);
    bool touched = false;
    touched |= ImGui::Checkbox("Terminator fix", &config.terminator_fix);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Phong-tessellated smooth sample positions (shadow-terminator fix).\nToggling re-rasters the G-buffer and restarts accumulation.");
    }
    {
        const char* const supersample_names[] = { "Off", "16 points (4x4)", "64 points (8x8)" };
        ImGui::SetNextItemWidth(140.0f);
        touched |= ImGui::Combo("Supersampled ray origins", &config.supersample_points, supersample_names, IM_ARRAYSIZE(supersample_names));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Frostbite Flux texel supersampling: regular grid of sample points per texel;\n"
                "every shadow/bounce ray starts from a uniform-randomly picked valid point instead\n"
                "of one fixed origin per texel. Integrates partial-coverage texels and softens\n"
                "direct-shadow aliasing. 64 points is the Flux default; 16 halves the cost of the\n"
                "page-sized RGBA32F origin target (grid-side x resolution per axis while baking).\n"
                "Changing re-rasters the G-buffer and restarts accumulation."
            );
        }
    }
    {
        const char* const coverage_names[] = { "Conservative raster", "9-tap jitter", "25-tap jitter" };
        ImGui::SetNextItemWidth(140.0f);
        touched |= ImGui::Combo("Texel coverage", &config.coverage_mode, coverage_names, IM_ARRAYSIZE(coverage_names));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "G-buffer texel coverage strategy: native conservative rasterization (one pass),\n"
                "or re-render each region with sub-texel jitter offsets spanning half a texel\n"
                "(9 = 3x3 grid, 25 = 5x5 grid; denser edge coverage, slower G-buffer bake).\n"
                "Changing re-rasters the G-buffer and restarts accumulation."
            );
        }
        const bool conservative_supported =
            (m_context.graphics_device != nullptr) &&
            m_context.graphics_device->get_info().use_conservative_rasterization;
        if ((config.coverage_mode == 0) && !conservative_supported) {
            ImGui::TextColored(
                ImVec4{1.0f, 0.8f, 0.2f, 1.0f},
                "Conservative rasterization not supported by this device - falling back to 9-tap jitter"
            );
        }
    }
    touched |= ImGui::Checkbox("Denoise (JNLM)", &config.denoise);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Joint non-local means denoise of the published atlas at each per-sweep publish.");
    }
    touched |= ImGui::Checkbox("Dilation", &config.dilation);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Flood valid texels into chart padding at publish so filtering never reads unbaked (black) texels.");
    }
    touched |= ImGui::Checkbox("Seam blend", &config.seam_blend);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Blend both sides of every UV seam edge toward each other at publish.");
    }
    touched |= ImGui::Checkbox("Bicubic sampling", &config.bicubic_sampling);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Viewport lightmap filtering: cubic B-spline reconstruction instead of bilinear.\nApplies immediately; no rebake needed.");
    }
    ImGui::EndDisabled(); // !bake_supported (Features)
    if (touched) {
        m_context.app_settings->settings_store().touch();
        apply_lightmap_settings(m_context);
    }
}

void apply_lightmap_settings(App_context& context)
{
    // bicubic_sampling reaches the forward renderer through the frame's
    // Render_settings copy (the render phase hands it over).
    const Lightmap_config& config = context.editor_settings->lightmap;
    if (context.lightmap_baker != nullptr) {
        context.lightmap_baker->set_tile_config(config.tile_texture_size, config.resident_tile_budget);
        context.lightmap_baker->set_cell_size(config.cell_size_m);
        context.lightmap_baker->set_options(
            Lightmap_baker::Bake_options{
                .indirect_bounce = config.indirect_bounce,
                .terminator_fix  = config.terminator_fix,
                .denoise         = config.denoise,
                .dilation        = config.dilation,
                .seam_blend      = config.seam_blend,
                .coverage_mode   = static_cast<Lightmap_baker::Coverage_mode>(std::clamp(config.coverage_mode, 0, 2)),
                // Stored as a combo index (0 = off, 1 = 16 points,
                // 2 = 64 points); the baker takes the grid side.
                .supersample_factor = (config.supersample_points == 2) ? 8 : (config.supersample_points == 1) ? 4 : 0,
                .gutter_texels   = config.uv_gutter_texels
            }
        );
    }
    if (context.lightmap_streamer != nullptr) {
        context.lightmap_streamer->set_budget(config.resident_tile_budget);
    }
}

} // namespace editor
