#include "texture_graph/bake_profile.hpp"
#include "texture_graph/graph_bake_store.hpp"

#include "texture_graph/bake_encode_jobs.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "assets/derived_data_cache.hpp"
#include "assets/editor_asset.hpp"
#include "assets/item_keys.hpp"
#include "assets/prepared_keys.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "scene/generated/graph_bake_format.hpp"
#include "scene/generated/scene_settings.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_asset_store/item_kind.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/zstd_codec.hpp"
#include "erhe_hash/content_hash.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <array>
#include <chrono>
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

// The store lives as long as its editor asset.
[[nodiscard]] auto make_editor_asset_container(const std::shared_ptr<Editor_asset>& editor_asset) -> Bake_container
{
    if (!editor_asset) {
        return {};
    }
    return Bake_container{
        .kind         = Bake_container_kind::editor_asset,
        .store        = std::shared_ptr<Asset_store>{editor_asset, &editor_asset->get_store()},
        .editor_asset = editor_asset
    };
}

// The size limit of the cache database in a prepared run of the scene.
[[nodiscard]] auto get_cache_limit_bytes(const Scene_settings& scene_settings) -> std::uint64_t
{
#if defined(ERHE_OS_ANDROID)
    const int limit_mib = scene_settings.cache_limit_quest_mib;
#else
    const int limit_mib = scene_settings.cache_limit_pc_mib;
#endif
    return static_cast<std::uint64_t>(std::max(limit_mib, 0)) * 1024 * 1024;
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
    return source.stored && source.stored->container.store && read_uncompressed_item(*source.stored->container.store, source.stored->key, out);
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

auto make_graph_bake_use_key(const erhe::hash::Content_hash& bake_key, const Bake_use& use, const Block_family family) -> std::optional<Key>
{
    if (use.variance.has_value() && !use.variance->normal_key.has_value()) {
        return std::nullopt;
    }
    const Bake_slot_policy policy       = get_bake_slot_policy(use.slot, family);
    const bool             has_channels = (policy.layout != Bake_channel_layout::rgba); // which takes the bake as it is
    Graph_bake_block_key_inputs inputs{
        .bake_key       = bake_key,
        .block_format   = policy.format,
        .slot           = c_str(use.slot),
        .first_channel  = has_channels ? static_cast<std::uint32_t>(use.channels[0]) : 0u,
        .second_channel = has_channels ? static_cast<std::uint32_t>(use.channels[1]) : 0u,
        .recipe         = c_bake_encode_recipe_version,
        .encoder        = use.encoder,
        .mip_filter     = use.mip.filter,
        .mip_lobes      = use.mip.lobes,
        .mip_kaiser_alpha = use.mip.kaiser_alpha
    };
    if (use.variance.has_value()) {
        inputs.variance = Graph_bake_variance_key_inputs{
            .normal_key       = use.variance->normal_key.value(),
            .normal_scale     = use.variance->normal_scale,
            .strength         = use.variance->strength
        };
    }
    return make_graph_bake_block_key(inputs);
}

auto make_bake_encode_key(const std::uint64_t bake_serial, const Bake_use& use, const Block_family family) -> Key
{
    // A serial names every bake of one render of a node; the slot tells them apart.
    erhe::hash::Xxh3_128_hasher hasher;
    hasher.update_u64_le(bake_serial);
    const erhe::hash::Content_hash bakes = hasher.finish();
    Bake_use identified = use;
    if (identified.variance.has_value()) {
        identified.variance->normal_key = bakes;
    }
    return make_graph_bake_use_key(bakes, identified, family).value();
}

void Graph_bake_store::Background_task::finish()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_done = true;
    m_condition.notify_all();
}

void Graph_bake_store::Background_task::wait()
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_condition.wait(lock, [this]() -> bool { return m_done; });
}

auto Graph_bake_store::Background_task::is_done() -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_done;
}

Graph_bake_store::Graph_bake_store(App_context& context)
    : m_context{context}
    , m_cache  {std::make_shared<Derived_data_cache>(std::filesystem::path{"cache"} / "derived_data.erhe_cache")}
{
}

Graph_bake_store::~Graph_bake_store() noexcept
{
    if (m_task) {
        m_task->wait();
    }
}

auto Graph_bake_store::find_container(const Graph_texture& graph_texture) -> Bake_container
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(&graph_texture);
    if (!scene_root) {
        return {};
    }
    if (scene_root->is_prepared_run()) {
        return Bake_container{.kind = Bake_container_kind::cache, .store = m_cache->get_store(), .editor_asset = {}};
    }
    if (scene_root->get_source_path().empty() || (m_context.editor_asset_registry == nullptr)) {
        return {};
    }
    return make_editor_asset_container(m_context.editor_asset_registry->find(scene_root->get_source_path()));
}

auto Graph_bake_store::can_encode(const Bake_use& use, const std::optional<Block_family>& family) const -> bool
{
    return family.has_value() && can_encode_bake(get_bake_slot_policy(use.slot, family.value()).format);
}

auto Graph_bake_store::read_blocks(
    Graph_texture&                  graph_texture,
    const Bake_container&           container,
    const erhe::hash::Content_hash& bake_key,
    const Bake_use&                 use,
    const Block_family              family,
    Graph_bake_image&               out
) -> bool
{
    const std::optional<Key> key = make_graph_bake_use_key(bake_key, use, family);
    if (!key.has_value() || !read_graph_bake_item(*container.store, key.value(), out)) {
        return false;
    }
    if (container.kind == Bake_container_kind::cache) {
        add_cache_use(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()), key.value());
    }
    return true;
}

auto Graph_bake_store::read_compressed(
    const Bake_container&              container,
    const Node_bake&                   bake,
    const std::optional<Block_family>& family,
    Texture_renderer&                  renderer,
    Installed_bake&                    out
) -> bool
{
    if (!family.has_value() || bake.uses.empty() || !bake.key.key.has_value()) {
        return false;
    }
    out.source.stored = std::make_shared<const Stored_bake>(Stored_bake{.container = container, .key = bake.key});
    Graph_bake_image image;
    for (const Bake_use& use : bake.uses) {
        const std::optional<Key> key = make_graph_bake_use_key(bake.key.key.value(), use, family.value());
        if (
            !key.has_value() || !read_graph_bake_item(*container.store, key.value(), image) ||
            (image.width != bake.key.size) || (image.height != bake.key.size) || (image.format != get_bake_slot_policy(use.slot, family.value()).format)
        ) {
            return false;
        }
        std::shared_ptr<erhe::graphics::Texture> texture = renderer.make_texture(image.format, image.width, image.height, image.level_count, image.data, bake.key.channel);
        if (!texture) {
            return false;
        }
        texture->set_texture_properties(get_bake_texture_properties(use.slot, family.value()));
        out.compressed.push_back(Compressed_slot{.slot = use.slot, .texture = std::move(texture)});
    }
    return true;
}

auto Graph_bake_store::has_variance_source(const Bake_container& container, const Node_bake& bake, const std::optional<Block_family>& family) const -> bool
{
    return std::all_of(
        bake.uses.begin(), bake.uses.end(),
        [this, &container, &bake, &family](const Bake_use& use) -> bool {
            if (!use.variance.has_value() || !can_encode(use, family) || !bake.key.key.has_value()) {
                return true;
            }
            const std::optional<Key> key = make_graph_bake_use_key(bake.key.key.value(), use, family.value());
            return key.has_value() && (container.store->contains(key.value()) || container.store->contains(make_graph_bake_key(use.variance->normal_key.value())));
        }
    );
}

auto Graph_bake_store::read_node_compressed(
    const Bake_container&              container,
    const std::span<const Node_bake>   bakes,
    const std::optional<Block_family>& family,
    Texture_renderer&                  renderer,
    std::vector<Installed_bake>&       out
) -> bool
{
    out.clear();
    bool ok = true;
    // Every bake is read, also after a failure: each damaged item is removed, so it is stored again.
    for (const Node_bake& bake : bakes) {
        Installed_bake installed;
        if (!read_compressed(container, bake, family, renderer, installed)) {
            // No compressed version serves it: no slot samples it, or nothing here encodes one.
            const bool uncompressed = ((container.kind == Bake_container_kind::cache) && has_variance_source(container, bake, family)) || bake.uses.empty();
            installed = Installed_bake{};
            installed.source.texture = uncompressed ? make_stored_bake_target(*container.store, bake.key, renderer) : std::shared_ptr<erhe::graphics::Texture>{};
            ok = ok && installed.source.texture;
        }
        out.push_back(std::move(installed));
    }
    return ok;
}

void Graph_bake_store::add_cache_use(const std::weak_ptr<erhe::Item_base>& graph, const Key& key)
{
    m_cache_changed = true;
    const bool known = std::any_of(
        m_cache_uses.begin(), m_cache_uses.end(),
        [&key, &graph](const Cache_use& use) -> bool {
            return (use.key == key) && !use.graph.owner_before(graph) && !graph.owner_before(use.graph);
        }
    );
    if (!known) {
        m_cache_uses.push_back(Cache_use{.graph = graph, .key = key});
    }
}

void Graph_bake_store::add_cache_uses(const std::weak_ptr<Graph_texture>& graph_texture, const Node_bake& bake, const std::optional<Block_family>& family)
{
    add_cache_use(graph_texture, make_graph_bake_key(bake.key.key.value()));
    if (family.has_value()) {
        for (const Bake_use& use : bake.uses) {
            if (const std::optional<Key> key = make_graph_bake_use_key(bake.key.key.value(), use, family.value()); key.has_value()) {
                add_cache_use(graph_texture, key.value());
            }
        }
    }
}

auto Graph_bake_store::install(Graph_texture& graph_texture, Texture_renderer& renderer, const Graph_bake_format format) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    const Bake_container container = find_container(graph_texture);
    if (!container.store) {
        return 0;
    }
    const std::optional<Block_family> family = m_context.texture_graph_baker->get_block_family(graph_texture);
    const bool                  cached          = (container.kind == Bake_container_kind::cache);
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
            [&container, cached](const Node_bake& bake) -> bool {
                return bake.key.key.has_value() && (cached || container.store->contains(make_graph_bake_key(bake.key.key.value())));
            }
        );
        if (!stored) {
            continue;
        }
        if ((format != Graph_bake_format::native_compressed) || !read_node_compressed(container, bakes, family, renderer, installed)) {
            installed.clear();
            // Every item is read, also after a failure: each damaged one is removed, so the bake stores them all again.
            for (const Node_bake& bake : bakes) {
                std::shared_ptr<erhe::graphics::Texture> texture = make_stored_bake_target(*container.store, bake.key, renderer);
                if (texture) {
                    installed.push_back(Installed_bake{.source = Bake_source{.texture = std::move(texture), .stored = {}}, .compressed = {}});
                }
            }
            if (installed.size() != bakes.size()) {
                continue;
            }
        }
        if (cached) {
            for (const Node_bake& bake : bakes) {
                add_cache_uses(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()), bake, family);
            }
        }
        node->clear_preview_needs_render();
        node->install_bakes(m_context, renderer, installed);
        ++installed_count;
    }
    if (installed_count > 0) {
        log_textures->info(
            "Texture graph '{}': the bakes of {} output node(s) are from the {}",
            graph_texture.get_name(), installed_count, cached ? "cache database" : "editor asset"
        );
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
        const std::shared_ptr<erhe::graphics::Texture> texture =
            stored->container.store ? make_stored_bake_target(*stored->container.store, stored->key, renderer) : std::shared_ptr<erhe::graphics::Texture>{};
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
    const Bake_container container = find_container(graph_texture);
    if (container.kind == Bake_container_kind::none) {
        return; // without a stored copy the uncompressed bakes stay
    }
    const bool cached = (container.kind == Bake_container_kind::cache);
    std::vector<Node_bake> bakes;
    node.collect_bakes(bakes);
    for (const Node_bake& bake : bakes) {
        if (bake.source.texture && bake.key.key.has_value() && (cached || container.store->contains(make_graph_bake_key(bake.key.key.value())))) {
            node.release_bake(bake.index, std::make_shared<const Stored_bake>(Stored_bake{.container = container, .key = bake.key}));
        }
    }
}

void Graph_bake_store::request_store(const std::shared_ptr<Graph_texture>& graph_texture, const Bake_container& container, std::function<void()>&& on_done)
{
    Request& request = m_requests.emplace_back(Request{.graph_texture = graph_texture, .container = container, .on_done = std::move(on_done), .bakes = {}, .encodes = {}});
    m_context.texture_graph_baker->collect_encode_jobs(*graph_texture, request.encodes);
}

auto Graph_bake_store::is_store_requested(const Graph_texture& graph_texture) const -> bool
{
    return std::any_of(
        m_requests.begin(), m_requests.end(),
        [&graph_texture](const Request& request) -> bool { return request.graph_texture.lock().get() == &graph_texture; }
    );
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
        request_store(graph_texture, make_editor_asset_container(editor_asset), [this, weak_graph_texture]() { m_context.texture_graph_baker->request_format_update(weak_graph_texture); });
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
    const std::shared_ptr<Graph_texture>     graph_texture = request.graph_texture.lock();
    if ((node == nullptr) || !graph_texture || (node->get_bake_serial() != bake.bake_serial)) {
        return false;
    }
    const std::optional<Block_family> family = m_context.texture_graph_baker->get_block_family(*graph_texture);
    const Asset_store& store  = *request.container.store;
    const bool         cached = (request.container.kind == Bake_container_kind::cache);
    const erhe::hash::Content_hash& bake_key = bake.key.key.value();
    std::shared_ptr<Store_task> task = std::make_shared<Store_task>();
    task->name = bake.source.texture ? bake.source.texture->get_name() : std::string{bake.key.channel};
    bool compressed = family.has_value() && !bake.uses.empty(); // every slot samples a compressed version
    if (family.has_value()) {
        task->family = family.value();
        for (const Bake_use& use : bake.uses) {
            const std::optional<Key> key = make_graph_bake_use_key(bake_key, use, task->family);
            if (!key.has_value() || !can_encode(use, family) || (bake.source.get_format() != get_bake_format(use.slot))) {
                compressed = false;
            } else if (!store.contains(key.value())) {
                const Key encode_key = make_bake_encode_key(bake.bake_serial, use, task->family);
                const std::vector<Shared_encode>::const_iterator shared = std::find_if(
                    request.encodes.begin(), request.encodes.end(), [&encode_key](const Shared_encode& entry) -> bool { return entry.key == encode_key; }
                );
                if (shared != request.encodes.end()) {
                    task->shared_encodes.push_back(Shared_encode{.key = key.value(), .job = shared->job});
                } else {
                    task->uses.push_back(use);
                }
            }
        }
    }
    // The normal bake's own task may have run or be skipped, so this one reads and owns its pixels.
    const std::vector<Bake_use>::iterator variance_use = std::find_if(
        task->uses.begin(), task->uses.end(), [](const Bake_use& use) -> bool { return use.variance.has_value(); }
    );
    if (variance_use != task->uses.end()) {
        if (m_context.join_render_phase) {
            m_context.join_render_phase(); // the bake's frame may still render (frame pipelining)
        }
        if (!read_bake_source(variance_use->variance->normal, renderer, task->variance_normal)) {
            log_textures->error("Texture graph bake '{}' is stored without its {} version: the normal bake that widens it could not be read", task->name, c_str(variance_use->slot));
            task->uses.erase(variance_use);
            compressed = false;
        } else {
            variance_use->variance->normal = {}; // the worker must not hold the last reference to a texture
        }
    }
    // The cache holds what the device samples, the editor asset both versions.
    task->store_uncompressed = !(cached && compressed) && !store.contains(make_graph_bake_key(bake_key));
    if (cached) {
        add_cache_uses(request.graph_texture, bake, family);
    }
    if (!task->store_uncompressed && task->uses.empty() && task->shared_encodes.empty()) {
        return false;
    }
    if (m_context.join_render_phase) {
        m_context.join_render_phase(); // the bake's frame may still render (frame pipelining)
    }
    if (!read_bake_source(bake.source, renderer, task->image)) {
        log_textures->warn("Texture graph bake '{}' could not be read; it is not stored", task->name);
        return false;
    }
    task->container        = request.container;
    task->cache            = cached ? m_cache : std::shared_ptr<Derived_data_cache>{};
    task->key              = bake.key;
    task->block_compressor = m_context.block_compressor;
    run_in_background(task, [task]() { run_store_task(*task); });
    return true;
}

void Graph_bake_store::run_in_background(const std::shared_ptr<Background_task>& task, std::function<void()>&& function)
{
    m_task = task;
    if (m_context.background_executor != nullptr) {
        erhe::task::spawn(*m_context.background_executor, [task, function = std::move(function)]() { function(); task->finish(); });
    } else {
        function();
        task->finish();
    }
}

void Graph_bake_store::run_store_task(Store_task& task)
{
    ERHE_PROFILE_FUNCTION();

    const Scoped_bake_span task_span{"store task", task.name};
    const erhe::hash::Content_hash& bake_key = task.key.key.value();
    std::vector<std::pair<Key, std::shared_ptr<const Graph_bake_image>>> blocks; // encoded before the write transaction, which holds up other writers
    Bake_layout_pixels layout;
    for (const Bake_use& use : task.uses) {
        std::string error;
        const std::span<const std::uint8_t> normal_pixels = use.variance.has_value() ? std::span<const std::uint8_t>{task.variance_normal.data} : std::span<const std::uint8_t>{};
        if (!make_bake_layout_pixels(task.image.data, task.image.width, task.image.height, use, task.family, normal_pixels, layout, error)) {
            log_textures->warn("Texture graph bake '{}' is stored without its {} version: {}", task.name, c_str(use.slot), error);
            continue;
        }
        if (!layout.variance_refusal.empty()) {
            log_textures->info("Texture graph bake '{}': its roughness is not widened, the normal bake is {}", task.name, layout.variance_refusal);
        }
        Graph_bake_image image{.format = layout.policy.format, .width = layout.width, .height = layout.height, .data = {}};
        if (encode_bake(layout, use.encoder, task.block_compressor, image.data, image.level_count, image.encoder, error)) {
            log_textures->info("Texture graph bake '{}' encoded as {} ({}, {})", task.name, erhe::dataformat::c_str(image.format), c_str(use.slot), erhe::graphics::c_str(image.encoder));
            blocks.emplace_back(make_graph_bake_use_key(bake_key, use, task.family).value(), std::make_shared<const Graph_bake_image>(std::move(image)));
        } else {
            log_textures->warn("Texture graph bake '{}' is stored without its {} version: {}", task.name, c_str(use.slot), error);
        }
    }
    for (const Shared_encode& shared : task.shared_encodes) {
        shared.job->finish();
        if (const Graph_bake_image* const image = shared.job->get_blocks(); image != nullptr) {
            blocks.emplace_back(shared.key, std::shared_ptr<const Graph_bake_image>{shared.job, image});
        }
    }
    // A cached bake whose encode failed is shown uncompressed.
    const bool store_uncompressed = task.store_uncompressed || (task.cache && (blocks.size() < (task.uses.size() + task.shared_encodes.size())));
    bool ok = false;
    {
        const Scoped_bake_span span{"write", task.name};
        erhe::asset_store::Write_transaction transaction{*task.container.store};
        ok = transaction.is_active();
        if (ok && store_uncompressed) {
            ok = put_image(transaction, make_graph_bake_key(bake_key), task.image);
        }
        for (const std::pair<Key, std::shared_ptr<const Graph_bake_image>>& entry : blocks) {
            ok = ok && put_image(transaction, entry.first, *entry.second);
        }
        ok = ok && transaction.commit();
    }
    if (ok) {
        log_textures->info(
            "Texture graph bake '{}' stored under {} ({} compressed version(s), {} from the encode jobs)",
            task.name, bake_key.to_hex(), blocks.size(), task.shared_encodes.size()
        );
    } else {
        log_textures->warn("Texture graph bake '{}' is not stored: '{}' took no write", task.name, task.container.store->get_path().string());
    }
    if (task.container.editor_asset) {
        task.container.editor_asset->invalidate_item_catalog();
    }
    if (task.cache && !ok) {
        task.cache->check_after_failed_write(task.container.store);
    }
}

auto Graph_bake_store::get_mesh_cache_store() -> std::shared_ptr<const Asset_store>
{
    return m_cache->get_store();
}

void Graph_bake_store::use_mesh_bake(const std::shared_ptr<Graph_mesh>& graph, const Key& key)
{
    add_cache_use(graph, key);
}

void Graph_bake_store::request_mesh_store(
    const std::shared_ptr<Graph_mesh>& graph,
    const Key&                       key,
    const Graph_mesh_bake_geometry&  geometry
)
{
    use_mesh_bake(graph, key);
    m_mesh_requests.push_back(Mesh_store_request{key, geometry});
}

void Graph_bake_store::on_cache_limit_changed()
{
    m_cache_changed = true;
}

void Graph_bake_store::update_cache_database()
{
    bool          prepared_run = false;
    std::uint64_t limit_bytes  = 0;
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
        if (!scene_root->is_prepared_run() || !content_library) {
            continue;
        }
        const std::vector<std::shared_ptr<Graph_texture>> graph_textures = content_library->get_all<Graph_texture>();
        if (std::any_of(graph_textures.begin(), graph_textures.end(), [](const std::shared_ptr<Graph_texture>& graph_texture) -> bool { return graph_texture->wants_stored_bakes(); })) {
            return; // its items are not known to be in use yet
        }
        const Geometry_graph_window* window = m_context.geometry_graph_window;
        if (window != nullptr) {
            const std::vector<std::shared_ptr<Graph_mesh>> graph_meshes = content_library->get_all<Graph_mesh>();
            if (std::any_of(graph_meshes.begin(), graph_meshes.end(), [window](const std::shared_ptr<Graph_mesh>& graph) {
                return window->is_evaluation_pending(*graph);
            })) {
                return;
            }
        }
        prepared_run = true;
        limit_bytes  = std::max(limit_bytes, get_cache_limit_bytes(scene_root->get_scene_settings()));
    }
    m_cache_changed = false;
    if (!prepared_run) {
        return; // no limit is in force
    }
    const std::shared_ptr<Asset_store> store = m_cache->get_store();
    if (!store) {
        return;
    }
    std::erase_if(m_cache_uses, [](const Cache_use& use) -> bool { return use.graph.expired(); });
    Item_key_set in_use;
    for (const Cache_use& use : m_cache_uses) {
        in_use.insert(use.key);
    }
    const std::int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    run_in_background(
        std::make_shared<Background_task>(),
        [cache = m_cache, store, in_use = std::move(in_use), limit_bytes, now_ms]() {
            if (!update_cache(*store, in_use, limit_bytes, now_ms)) {
                cache->check_after_failed_write(store);
            }
        }
    );
}

void Graph_bake_store::update(Texture_renderer& renderer)
{
    if (m_task) {
        if (!m_task->is_done()) {
            return;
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
    if (!m_mesh_requests.empty()) {
        Mesh_store_request request = std::move(m_mesh_requests.front());
        m_mesh_requests.pop_front();
        run_in_background(std::make_shared<Background_task>(), [cache = m_cache, request = std::move(request)]() {
            const std::shared_ptr<Asset_store> store = cache->get_store();
            if (store) {
                try {
                    const std::optional<Graph_mesh_bake_item> item = encode_graph_mesh_bake(request.geometry);
                    if (item.has_value() && !put_graph_mesh_bake(*store, request.key, *item)) {
                        cache->check_after_failed_write(store);
                    }
                } catch (const std::exception& e) {
                    log_graph_editor->warn("Could not save mesh bake {}: {}", request.key.to_hex(), e.what());
                }
            }
        });
        return;
    }
    if (m_cache_changed && (m_context.app_scenes != nullptr)) {
        update_cache_database();
    }
}

auto Graph_bake_store::get_pending_count() const -> std::size_t
{
    return m_requests.size() + m_mesh_requests.size() + (((m_task || m_cache_changed) && m_requests.empty()) ? 1u : 0u);
}

void collect_graph_bake_item_keys(App_context& context, const Scene_root& scene_root, std::vector<Key>& out)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library || (context.graphics_device == nullptr) || (context.texture_graph_baker == nullptr)) {
        return;
    }
    const std::optional<Block_family> family = context.texture_graph_baker->get_block_family(scene_root);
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
                    if (!family.has_value() || !can_encode_bake(get_bake_slot_policy(use.slot, family.value()).format)) {
                        continue;
                    }
                    if (const std::optional<Key> key = make_graph_bake_use_key(bake.key.key.value(), use, family.value()); key.has_value()) {
                        out.push_back(key.value());
                    }
                }
            }
        }
    }
}

} // namespace editor
