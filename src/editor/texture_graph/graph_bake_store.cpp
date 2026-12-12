#include "texture_graph/graph_bake_store.hpp"

#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "app_context.hpp"
#include "assets/editor_asset.hpp"
#include "assets/item_keys.hpp"
#include "assets/prepared_keys.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "scene/generated/graph_bake_format.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_asset_store/item_kind.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/zstd_codec.hpp"
#include "erhe_profile/profile.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <utility>

namespace editor {

using erhe::asset_store::Asset_store;
using erhe::asset_store::Item_kind;
using erhe::asset_store::Key;

namespace {

// Bakes are written once and read at every load: a fast level; level 6 is 5 % smaller and several times slower.
constexpr int c_bake_zstd_level = 3;

constexpr std::array<erhe::dataformat::Format, 8> c_item_formats{
    erhe::dataformat::Format::format_8_vec4_unorm, erhe::dataformat::Format::format_8_vec4_srgb,
    erhe::dataformat::Format::format_bc7_srgb,     erhe::dataformat::Format::format_bc5_unorm,
    erhe::dataformat::Format::format_bc4_unorm,    erhe::dataformat::Format::format_bc7_unorm,
    erhe::dataformat::Format::format_astc_4x4_srgb, erhe::dataformat::Format::format_astc_4x4_unorm
};

[[nodiscard]] auto find_item_format(const std::string_view name) -> erhe::dataformat::Format
{
    for (const erhe::dataformat::Format format : c_item_formats) {
        if (name == erhe::dataformat::c_str(format)) {
            return format;
        }
    }
    return erhe::dataformat::Format::format_undefined;
}

[[nodiscard]] auto get_image_byte_count(const Graph_bake_image& image) -> std::size_t
{
    return erhe::dataformat::get_mip_chain_byte_count(
        image.format, static_cast<std::size_t>(image.width), static_cast<std::size_t>(image.height), static_cast<std::size_t>(image.level_count)
    );
}

[[nodiscard]] auto make_meta(const Graph_bake_image& image) -> std::string
{
    return nlohmann::json{
        {"format",      erhe::dataformat::c_str(image.format)},
        {"width",       image.width},
        {"height",      image.height},
        {"level_count", image.level_count}
    }.dump();
}

[[nodiscard]] auto put_image(erhe::asset_store::Write_transaction& transaction, const Key& key, const Graph_bake_image& image) -> bool
{
    const std::vector<std::uint8_t> payload = erhe::graphics::zstd_compress(image.data, c_bake_zstd_level);
    return !payload.empty() && transaction.put(erhe::asset_store::Item_data{
        .key     = key,
        .kind    = Item_kind::graph_bake,
        .target  = {},
        .stamp   = "zstd",
        .meta    = make_meta(image),
        .info    = {},
        .payload = std::as_bytes(std::span<const std::uint8_t>{payload})
    });
}

// The uncompressed item under key, as a bake of it is.
[[nodiscard]] auto read_uncompressed_item(Asset_store& store, const Bake_key& key, Graph_bake_image& out) -> bool
{
    return
        key.key.has_value() && read_graph_bake_item(store, make_graph_bake_key(key.key.value()), out) &&
        (out.width == key.size) && (out.height == key.size) && (out.level_count == 1) && (out.format == to_dataformat(key.format));
}

[[nodiscard]] auto make_stored_bake_target(Asset_store& store, const Bake_key& key, Texture_renderer& renderer) -> std::shared_ptr<erhe::graphics::Texture>
{
    Graph_bake_image image;
    if (!read_uncompressed_item(store, key, image)) {
        return {};
    }
    return renderer.make_bake_target(image.width, image.height, Texture_target_options{.format = key.format, .mipmap = Texture_target_mipmap::generated}, image.data);
}

} // anonymous namespace

auto read_bake_source(const Bake_source& source, Texture_renderer& renderer, Graph_bake_image& out) -> bool
{
    if (source.texture) {
        out.format      = source.texture->get_pixelformat();
        out.width       = source.texture->get_width();
        out.height      = source.texture->get_height();
        out.level_count = 1;
        return renderer.read_level_0(*source.texture, out.data);
    }
    return source.stored && read_uncompressed_item(source.stored->editor_asset->get_store(), source.stored->key, out);
}

auto read_graph_bake_item(Asset_store& store, const Key& key, Graph_bake_image& out) -> bool
{
    const std::optional<erhe::asset_store::Item_info> info = store.get_info(key);
    if (!info.has_value()) {
        return false;
    }
    const nlohmann::json meta = nlohmann::json::parse(info->meta, nullptr, false);
    if (meta.is_object()) {
        out.format      = find_item_format(meta.value("format", std::string{}));
        out.width       = meta.value("width", 0);
        out.height      = meta.value("height", 0);
        out.level_count = meta.value("level_count", 0);
    }
    constexpr int max_size = 16384;
    const bool valid =
        meta.is_object() && (info->kind == Item_kind::graph_bake) && (out.format != erhe::dataformat::Format::format_undefined) &&
        (out.width > 0) && (out.width <= max_size) && (out.height > 0) && (out.height <= max_size) && (out.level_count > 0) && (out.level_count <= 15);
    std::vector<std::uint8_t> payload(valid ? static_cast<std::size_t>(info->payload_size) : 0);
    if (valid) {
        out.data.resize(get_image_byte_count(out));
    }
    if (!valid || !store.read_payload(key, 0, std::as_writable_bytes(std::span<std::uint8_t>{payload})) || !erhe::graphics::zstd_decompress(payload, out.data)) {
        log_textures->warn("Texture graph bake item {} of '{}' cannot be read; it is removed and made again", key.to_hex(), store.get_path().string());
        static_cast<void>(store.remove(key));
        return false;
    }
    return true;
}

auto make_graph_bake_use_key(const erhe::hash::Content_hash& bake_key, const Bake_use& use, const Block_family family) -> Key
{
    const Bake_slot_policy policy       = get_bake_slot_policy(use.slot, family);
    const bool             has_channels = (policy.layout != Bake_channel_layout::rgba); // which takes the bake as it is
    return make_graph_bake_block_key(Graph_bake_block_key_inputs{
        .bake_key       = bake_key,
        .block_format   = policy.format,
        .slot           = c_str(use.slot),
        .first_channel  = has_channels ? static_cast<std::uint32_t>(use.channels[0]) : 0u,
        .second_channel = has_channels ? static_cast<std::uint32_t>(use.channels[1]) : 0u,
        .recipe         = c_bake_encode_recipe_version
    });
}

Graph_bake_store::Graph_bake_store(App_context& context)
    : m_context{context}
{
}

Graph_bake_store::~Graph_bake_store() noexcept
{
    if (m_task) {
        std::unique_lock<std::mutex> lock{m_task->mutex};
        m_task->condition.wait(lock, [this]() -> bool { return m_task->done; });
    }
}

auto Graph_bake_store::find_editor_asset(const Graph_texture& graph_texture) const -> std::shared_ptr<Editor_asset>
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(&graph_texture);
    if (!scene_root || scene_root->get_source_path().empty() || (m_context.editor_asset_registry == nullptr)) {
        return {};
    }
    return m_context.editor_asset_registry->find(scene_root->get_source_path());
}

auto Graph_bake_store::get_family() -> const std::optional<Block_family>&
{
    if (!m_family_known) {
        m_family       = get_block_family(*m_context.graphics_device);
        m_family_known = true;
    }
    return m_family;
}

auto Graph_bake_store::read_compressed(
    Asset_store&                         store,
    const std::shared_ptr<Editor_asset>& editor_asset,
    const std::span<const Node_bake>     bakes,
    Texture_renderer&                    renderer,
    std::vector<Installed_bake>&         out
) -> bool
{
    out.clear();
    const std::optional<Block_family>& family = get_family();
    if (!family.has_value()) {
        return false;
    }
    Graph_bake_image image;
    for (const Node_bake& bake : bakes) {
        if (bake.uses.empty()) {
            return false; // no slot samples a compressed version of it
        }
        Installed_bake& installed = out.emplace_back();
        installed.source.stored = std::make_shared<const Stored_bake>(Stored_bake{.editor_asset = editor_asset, .key = bake.key});
        for (const Bake_use& use : bake.uses) {
            if (
                !read_graph_bake_item(store, make_graph_bake_use_key(bake.key.key.value(), use, family.value()), image) ||
                (image.width != bake.key.size) || (image.height != bake.key.size) || (image.format != get_bake_slot_policy(use.slot, family.value()).format)
            ) {
                return false;
            }
            std::shared_ptr<erhe::graphics::Texture> texture = renderer.make_texture(image.format, image.width, image.height, image.level_count, image.data, bake.key.channel);
            if (!texture) {
                return false;
            }
            texture->set_texture_properties(get_bake_texture_properties(use.slot, family.value()));
            installed.compressed.push_back(Compressed_slot{.slot = use.slot, .texture = std::move(texture)});
        }
    }
    return true;
}

auto Graph_bake_store::install(Graph_texture& graph_texture, Texture_renderer& renderer, const Graph_bake_format format) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<Editor_asset> editor_asset = find_editor_asset(graph_texture);
    if (!editor_asset) {
        return 0;
    }
    Asset_store&                store           = editor_asset->get_store();
    std::size_t                 installed_count = 0;
    std::vector<Node_bake>      bakes;
    std::vector<Installed_bake> installed;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        bakes.clear();
        installed.clear();
        node->resolve_bake_references();
        node->collect_bakes(bakes);
        const bool stored = !bakes.empty() && std::all_of(
            bakes.begin(), bakes.end(),
            [&store](const Node_bake& bake) -> bool { return bake.key.key.has_value() && store.contains(make_graph_bake_key(bake.key.key.value())); }
        );
        if (!stored) {
            continue;
        }
        if ((format != Graph_bake_format::native_compressed) || !read_compressed(store, editor_asset, bakes, renderer, installed)) {
            installed.clear();
            // Every item is read, also after a failure: each damaged one is removed, so the bake stores them all again.
            for (const Node_bake& bake : bakes) {
                std::shared_ptr<erhe::graphics::Texture> texture = make_stored_bake_target(store, bake.key, renderer);
                if (texture) {
                    installed.push_back(Installed_bake{.source = Bake_source{.texture = std::move(texture), .stored = {}}, .compressed = {}});
                }
            }
            if (installed.size() != bakes.size()) {
                continue;
            }
        }
        node->clear_preview_needs_render();
        node->install_bakes(m_context, renderer, installed);
        ++installed_count;
    }
    if (installed_count > 0) {
        log_textures->info("Texture graph '{}': the bakes of {} output node(s) are from the editor asset", graph_texture.get_name(), installed_count);
    }
    return installed_count;
}

auto Graph_bake_store::restore(Texture_graph_node& node, Texture_renderer& renderer) -> bool
{
    bool ok = true;
    const std::span<const std::shared_ptr<const Stored_bake>> released = node.get_released_bakes();
    for (std::size_t i = 0, end = released.size(); i < end; ++i) {
        const std::shared_ptr<const Stored_bake> stored = released[i];
        if (!stored) {
            continue;
        }
        const std::shared_ptr<erhe::graphics::Texture> texture = make_stored_bake_target(stored->editor_asset->get_store(), stored->key, renderer);
        if (texture) {
            node.restore_bake(i, texture);
        } else {
            ok = false;
        }
    }
    return ok;
}

void Graph_bake_store::release_stored(const Graph_texture& graph_texture, Texture_graph_node& node)
{
    const std::shared_ptr<Editor_asset> editor_asset = find_editor_asset(graph_texture);
    if (!editor_asset) {
        return; // without a stored copy the uncompressed bakes stay
    }
    std::vector<Node_bake> bakes;
    node.collect_bakes(bakes);
    for (const Node_bake& bake : bakes) {
        if (bake.source.texture && bake.key.key.has_value() && editor_asset->get_store().contains(make_graph_bake_key(bake.key.key.value()))) {
            node.release_bake(bake.index, std::make_shared<const Stored_bake>(Stored_bake{.editor_asset = editor_asset, .key = bake.key}));
        }
    }
}

void Graph_bake_store::request_store(const std::shared_ptr<Graph_texture>& graph_texture, const std::shared_ptr<Editor_asset>& editor_asset, std::function<void()>&& on_done)
{
    m_requests.push_back(Request{.graph_texture = graph_texture, .editor_asset = editor_asset, .on_done = std::move(on_done), .bakes = {}});
}

void Graph_bake_store::store_scene(Scene_root& scene_root, const std::filesystem::path& source_path, const std::filesystem::path& record_path)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library || source_path.empty() || (m_context.editor_asset_registry == nullptr)) {
        return;
    }
    const std::vector<std::shared_ptr<Graph_texture>> graph_textures = content_library->get_all<Graph_texture>();
    if (graph_textures.empty()) {
        return;
    }
    std::error_code error_code;
    const std::filesystem::path canonical_path = std::filesystem::weakly_canonical(source_path, error_code);
    const std::shared_ptr<Editor_asset> editor_asset = m_context.editor_asset_registry->get(error_code ? source_path : canonical_path, record_path);
    if (!editor_asset) {
        log_textures->error("Texture graph bakes of '{}' are not stored: '{}' has no writable editor asset", scene_root.get_name(), source_path.string());
        return;
    }
    for (const std::shared_ptr<Graph_texture>& graph_texture : graph_textures) {
        const std::weak_ptr<Graph_texture> weak_graph_texture = graph_texture;
        // A bake that is stored now may leave the GPU.
        request_store(graph_texture, editor_asset, [this, weak_graph_texture]() { m_context.texture_graph_baker->request_format_update(weak_graph_texture); });
    }
}

void Graph_bake_store::collect(Request& request)
{
    request.collected = true;
    const std::shared_ptr<Graph_texture> graph_texture = request.graph_texture.lock();
    if (!graph_texture || graph_texture->has_pending_bake()) {
        return; // gone, or edited since: the next save stores it
    }
    std::vector<Node_bake> bakes;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        bakes.clear();
        node->collect_bakes(bakes);
        for (Node_bake& bake : bakes) {
            if (bake.source.has_bake() && bake.key.key.has_value()) {
                request.bakes.push_back(Pending_bake{.node = node->node_from_this(), .bake = std::move(bake)});
            }
        }
    }
}

auto Graph_bake_store::start_task(Request& request, Pending_bake& pending, Texture_renderer& renderer) -> bool
{
    const Node_bake& bake = pending.bake;
    // Baked again since: the texture no longer shows what the key names.
    const std::shared_ptr<erhe::graph::Node> node_owner = pending.node.lock();
    const Texture_graph_node* const          node       = dynamic_cast<const Texture_graph_node*>(node_owner.get());
    if ((node == nullptr) || (node->get_bake_serial() != bake.bake_serial)) {
        return false;
    }
    const std::optional<Block_family>& family = get_family();
    const Asset_store& store  = request.editor_asset->get_store();
    const erhe::hash::Content_hash& bake_key = bake.key.key.value();
    std::shared_ptr<Task> task = std::make_shared<Task>();
    task->store_uncompressed = !store.contains(make_graph_bake_key(bake_key));
    if (family.has_value()) {
        task->family = family.value();
        for (const Bake_use& use : bake.uses) {
            const bool encodes = can_encode_bake(m_context.block_compressor, get_bake_slot_policy(use.slot, task->family).format);
            if (encodes && (bake.source.get_format() == get_bake_format(use.slot)) && !store.contains(make_graph_bake_use_key(bake_key, use, task->family))) {
                task->uses.push_back(use);
            }
        }
    }
    if (!task->store_uncompressed && task->uses.empty()) {
        return false;
    }
    if (m_context.join_render_phase) {
        m_context.join_render_phase(); // the bake's frame may still render (frame pipelining)
    }
    task->name = bake.source.texture ? bake.source.texture->get_name() : std::string{bake.key.channel};
    if (!read_bake_source(bake.source, renderer, task->image)) {
        log_textures->warn("Texture graph bake '{}' could not be read; it is not stored", task->name);
        return false;
    }
    task->editor_asset      = request.editor_asset;
    task->key               = bake.key;
    task->block_compressor  = m_context.block_compressor;
    m_task = task;
    if (m_context.background_executor != nullptr) {
        m_context.background_executor->silent_async([task]() { run_task(*task); });
    } else {
        run_task(*task);
    }
    return true;
}

void Graph_bake_store::run_task(Task& task)
{
    ERHE_PROFILE_FUNCTION();

    const erhe::hash::Content_hash& bake_key = task.key.key.value();
    std::vector<std::pair<Key, Graph_bake_image>> blocks; // encoded before the write transaction, which holds up other writers
    Bake_layout_pixels layout;
    for (const Bake_use& use : task.uses) {
        make_bake_layout_pixels(task.image.data, task.image.width, task.image.height, use.slot, task.family, use.channels, layout);
        Graph_bake_image image{.format = layout.policy.format, .width = layout.width, .height = layout.height, .data = {}};
        std::string error;
        if (encode_bake(layout, task.block_compressor, image.data, image.level_count, error)) {
            blocks.emplace_back(make_graph_bake_use_key(bake_key, use, task.family), std::move(image));
        } else {
            log_textures->warn("Texture graph bake '{}' is stored without its {} version: {}", task.name, c_str(use.slot), error);
        }
    }
    {
        erhe::asset_store::Write_transaction transaction{task.editor_asset->get_store()};
        bool ok = transaction.is_active();
        if (ok && task.store_uncompressed) {
            ok = put_image(transaction, make_graph_bake_key(bake_key), task.image);
        }
        for (const std::pair<Key, Graph_bake_image>& entry : blocks) {
            ok = ok && put_image(transaction, entry.first, entry.second);
        }
        if (ok && transaction.commit()) {
            log_textures->info("Texture graph bake '{}' stored under {} ({} compressed version(s))", task.name, bake_key.to_hex(), blocks.size());
        } else {
            log_textures->warn("Texture graph bake '{}' is not stored: '{}' took no write", task.name, task.editor_asset->get_asset_path().string());
        }
    }
    task.editor_asset->invalidate_item_catalog();
    const std::lock_guard<std::mutex> lock{task.mutex};
    task.done = true;
    task.condition.notify_all();
}

void Graph_bake_store::update(Texture_renderer& renderer)
{
    if (m_task) {
        {
            const std::lock_guard<std::mutex> lock{m_task->mutex};
            if (!m_task->done) {
                return;
            }
        }
        m_task.reset();
        if (m_context.scene_save_service != nullptr) {
            m_context.scene_save_service->notify_stores_changed();
        }
    }
    while (!m_requests.empty()) {
        Request& request = m_requests.front();
        if (!request.collected) {
            collect(request);
        }
        while (!request.bakes.empty()) {
            Pending_bake pending = std::move(request.bakes.front());
            request.bakes.pop_front();
            if (start_task(request, pending, renderer)) {
                return;
            }
        }
        const std::function<void()> on_done = std::move(request.on_done);
        m_requests.pop_front();
        if (on_done) {
            on_done();
        }
    }
}

auto Graph_bake_store::get_pending_count() const -> std::size_t
{
    return m_requests.size() + ((m_task && m_requests.empty()) ? 1u : 0u);
}

void collect_graph_bake_item_keys(App_context& context, const Scene_root& scene_root, std::vector<Key>& out)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library || (context.graphics_device == nullptr)) {
        return;
    }
    const std::optional<Block_family> family = get_block_family(*context.graphics_device);
    std::vector<Node_bake>            bakes;
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
            bakes.clear();
            node->collect_bakes(bakes);
            for (const Node_bake& bake : bakes) {
                if (!bake.key.key.has_value()) {
                    continue;
                }
                out.push_back(make_graph_bake_key(bake.key.key.value()));
                for (const Bake_use& use : bake.uses) {
                    if (family.has_value() && can_encode_bake(context.block_compressor, get_bake_slot_policy(use.slot, family.value()).format)) {
                        out.push_back(make_graph_bake_use_key(bake.key.key.value(), use, family.value()));
                    }
                }
            }
        }
    }
}

} // namespace editor
