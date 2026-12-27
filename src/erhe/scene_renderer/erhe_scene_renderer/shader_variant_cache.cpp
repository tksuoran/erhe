#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_hash/hash.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <tuple>

namespace erhe::scene_renderer {

auto c_str(const Shader_variant_path path) -> const char*
{
    switch (path) {
        case Shader_variant_path::specialized_only:         return "specialized_only";
        case Shader_variant_path::generic_then_specialized: return "generic_then_specialized";
        case Shader_variant_path::generic_only:             return "generic_only";
        default:                                            return "?";
    }
}

auto c_str(const Shader_variant_state state) -> const char*
{
    switch (state) {
        case Shader_variant_state::unbuilt:   return "unbuilt";
        case Shader_variant_state::queued:    return "queued";
        case Shader_variant_state::building:  return "building";
        case Shader_variant_state::built:     return "built";
        case Shader_variant_state::published: return "published";
        case Shader_variant_state::failed:    return "failed";
        default:                              return "?";
    }
}

auto c_str(const Shader_variant_draw draw) -> const char*
{
    switch (draw) {
        case Shader_variant_draw::specialized: return "specialized";
        case Shader_variant_draw::generic:     return "generic";
        case Shader_variant_draw::error:       return "error";
        case Shader_variant_draw::none:        return "none";
        default:                               return "?";
    }
}

auto c_str(const Shader_variant_use_blend blend) -> const char*
{
    switch (blend) {
        case Shader_variant_use_blend::any:       return "any";
        case Shader_variant_use_blend::unblended: return "unblended";
        case Shader_variant_use_blend::blended:   return "blended";
        default:                                  return "?";
    }
}

auto Shader_variant_pipeline_use::applies_to(const Shader_key& key) const -> bool
{
    switch (blend) {
        case Shader_variant_use_blend::any:       return true;
        case Shader_variant_use_blend::unblended: return key.get_blending_class() != erhe::primitive::Blending_class::translucent;
        case Shader_variant_use_blend::blended:   return key.get_blending_class() == erhe::primitive::Blending_class::translucent;
        default:                                  return false;
    }
}

Shader_variant_generic::Shader_variant_generic(const Shader_key& key_in, const erhe::dataformat::Vertex_format* vertex_format_in)
    : key          {key_in}
    , vertex_format{vertex_format_in}
{
}

Shader_variant_generic::~Shader_variant_generic() noexcept = default;

Shader_variant::Shader_variant(
    const Shader_key&                      key_in,
    const erhe::dataformat::Vertex_format* vertex_format_in,
    Shader_variant_generic*                generic_in
)
    : key          {key_in}
    , vertex_format{vertex_format_in}
    , generic      {generic_in}
{
}

Shader_variant::~Shader_variant() noexcept = default;

Shader_variant_cache::Shader_variant_cache(
    erhe::graphics::Device& graphics_device,
    Program_interface&      program_interface
)
    : m_graphics_device  {graphics_device}
    , m_program_interface{program_interface}
{
    m_graphics_device.get_shader_monitor().add_reload_observer(*this);
}

Shader_variant_cache::~Shader_variant_cache() noexcept
{
    stop_builds();
    if (m_observer_registered) {
        m_graphics_device.remove_render_pipeline_observer(*this);
    }
    erhe::graphics::Shader_monitor& monitor = m_graphics_device.get_shader_monitor();
    monitor.remove_reload_observer(*this);
    for (erhe::graphics::Reloadable_shader_stages* stages : m_monitored) {
        monitor.remove(*stages);
    }
    for (const auto& [paths, watch] : m_watches) {
        if (watch.watch_id != 0) {
            monitor.remove_watch(watch.watch_id);
        }
    }
}

void Shader_variant_cache::set_overdraw_weight_provider(Overdraw_weight_provider provider)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_overdraw_weight_provider = std::move(provider);
    m_overdraw_weights.clear();
    ++m_overdraw_weight_serial;
}

auto Shader_variant_cache::find_collect_locked(const std::thread::id thread) -> Collect*
{
    for (Collect& collect : m_collects) {
        if (collect.thread == thread) {
            return &collect;
        }
    }
    return nullptr;
}

void Shader_variant_cache::start_collect_locked(const Shader_variant_collect_mode mode)
{
    ERHE_VERIFY(find_collect_locked(std::this_thread::get_id()) == nullptr);
    Collect* collect = find_collect_locked(std::thread::id{});
    if (collect == nullptr) {
        collect = &m_collects.emplace_back();
    }
    collect->thread = std::this_thread::get_id();
    collect->mode   = mode;
    collect->requests.clear();
    collect->keys.clear();
}

void Shader_variant_cache::begin_collect(const Shader_variant_collect_mode mode)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    start_collect_locked(mode);
}

auto Shader_variant_cache::try_begin_collect(const Shader_variant_collect_mode mode) -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const bool other_collects = std::any_of(m_collects.begin(), m_collects.end(), [](const Collect& collect) -> bool { return collect.thread != std::thread::id{}; });
    if (other_collects) {
        return false;
    }
    start_collect_locked(mode);
    return true;
}

auto Shader_variant_cache::is_collecting() const -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const std::thread::id thread = std::this_thread::get_id();
    return std::any_of(m_collects.begin(), m_collects.end(), [thread](const Collect& collect) -> bool { return collect.thread == thread; });
}

auto Shader_variant_cache::end_collect() -> std::vector<Shader_variant_request>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    Collect* const collect = find_collect_locked(std::this_thread::get_id());
    ERHE_VERIFY(collect != nullptr);
    collect->thread = std::thread::id{};
    collect->keys.clear();
    return std::move(collect->requests);
}

void Shader_variant_cache::build_request(const Shader_variant_request& request)
{
    if (request.kind == Shader_variant_request_kind::generic) {
        static_cast<void>(ensure_generic(make_generic_key(request.key, request.vertex_format), request.vertex_format));
        return;
    }
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const std::unordered_map<Shader_key, std::unique_ptr<Shader_variant>, Shader_key_hash>::const_iterator it = m_variants.find(request.key);
        if ((it != m_variants.end()) && (it->second->state != Shader_variant_state::unbuilt)) {
            return;
        }
    }
    // Not through resolve(): on a generic path a specialized_keys request would build its generic shader there.
    static_cast<void>(resolve_specialized(request.key, request.vertex_format, Resolve_use::get, Shader_variant_need::none));
}

void Shader_variant_cache::reset_walk_needs()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_queue.reset_walk_needs();
}

auto Shader_variant_cache::get_overdraw_weight_serial() const -> uint64_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_overdraw_weight_serial;
}

auto Shader_variant_cache::get_overdraw_weight(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> uint32_t
{
    Overdraw_weight_provider provider;
    uint64_t                 serial = 0;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto it = m_overdraw_weights.find(key);
        if (it != m_overdraw_weights.end()) {
            return it->second;
        }
        provider = m_overdraw_weight_provider;
        serial   = m_overdraw_weight_serial;
    }
    uint32_t weight = 0;
    if (provider) {
        Shader_key twin = key;
        twin.set(Shader_int::OVERDRAW, static_cast<uint32_t>(Overdraw_count::off));
        weight = provider("standard", get_variant_defines(twin, vertex_format));
    }
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (serial == m_overdraw_weight_serial) { // else the weight is of a replaced provider
        m_overdraw_weights.emplace(key, weight);
    }
    return weight;
}

auto Shader_variant_cache::get_variant_defines(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format
) const -> std::vector<std::pair<std::string, std::string>>
{
    // As build_stages() and Program_interface::make_prototype() make the create info.
    erhe::graphics::Shader_stages_create_info create_info = make_create_info(key, vertex_format);
    m_program_interface.add_program_defines(create_info.defines);
    return create_info.get_variant_defines();
}

auto Shader_variant_cache::normalize_key(const Shader_key& key_in, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_key
{
    // A cost counting variant carries its OVERDRAW off twin's weight (doc/plans/shader_cost.md B2).
    Shader_key key = key_in;
    key.set(Shader_int::OVERDRAW_WEIGHT, 0);
    if (key.get(Shader_int::OVERDRAW) == static_cast<uint32_t>(Overdraw_count::cost)) {
        key.set(Shader_int::OVERDRAW_WEIGHT, get_overdraw_weight(key, vertex_format));
    }
    return key;
}

auto Shader_variant_cache::get(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format
) -> erhe::graphics::Reloadable_shader_stages*
{
    ERHE_PROFILE_SCOPE("Shader_variant_cache::get");
    return resolve(key, vertex_format, Resolve_use::get, Shader_variant_need::none).stages;
}

auto Shader_variant_cache::acquire(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_variant_resolution
{
    return resolve(key, vertex_format, Resolve_use::acquire, Shader_variant_need::none);
}

void Shader_variant_cache::release(Shader_variant* const variant)
{
    if (variant == nullptr) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_mutex};
    variant->release_holder();
}

auto Shader_variant_cache::request(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Shader_variant_need              need
) -> Shader_variant_resolution
{
    return resolve(key, vertex_format, Resolve_use::request, need);
}

void Shader_variant_cache::note_drawn(Shader_variant* const variant, const uint64_t frame_index)
{
    variant->stamp_drawn(frame_index);
}

auto Shader_variant_cache::uses_generic_locked(const Shader_key& key) const -> bool
{
    if (m_path == Shader_variant_path::specialized_only) {
        return false;
    }
    // The measurement modes measure the specialized variants; the SDF raymarch renderer builds its own programs.
    return
        (key.get(Shader_int::OVERDRAW) == static_cast<uint32_t>(Overdraw_count::off)) &&
        !key.get(Shader_bool::FLAT_DRAW_COLOR) &&
        !key.get(Shader_bool::VARIANT_SDF_RAYMARCH);
}

auto Shader_variant_cache::resolve(
    const Shader_key&                      key_in,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Resolve_use                      use,
    const Shader_variant_need              need
) -> Shader_variant_resolution
{
    const Shader_key key = normalize_key(key_in, vertex_format);
    bool generic = false;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const std::unordered_map<Shader_key, std::unique_ptr<Shader_variant>, Shader_key_hash>::const_iterator it = m_variants.find(key);
        if (it != m_variants.end()) {
            Shader_variant& variant = *it->second;
            const bool generic_mode = (variant.generic != nullptr) && (m_path != Shader_variant_path::specialized_only);
            if (generic_mode || (variant.state == Shader_variant_state::published)) {
                return resolution_locked(variant, use, need);
            }
            if (variant.state == Shader_variant_state::failed) {
                return failed_resolution_locked(variant, use, need); // built again after a stale mark (D13.2)
            }
            // An entry of a generic path that specialized_only has not built yet: built below.
        } else {
            generic = uses_generic_locked(key);
        }
        // A key whose generic shader an earlier walk built needs no build: resolved below, as outside a collect.
        const Shader_key collect_key = generic ? make_generic_key(key, vertex_format) : key;
        Collect* const collect = find_collect_locked(std::this_thread::get_id());
        if ((collect != nullptr) && !(generic && m_generics.contains(collect_key))) {
            if ((collect->mode == Shader_variant_collect_mode::specialized_keys) && (m_path == Shader_variant_path::generic_then_specialized)) {
                if (collect->keys.insert(key).second) {
                    collect->requests.push_back(Shader_variant_request{.key = key, .vertex_format = vertex_format, .kind = Shader_variant_request_kind::specialized});
                }
                return {};
            }
            // A generic path builds one generic shader per generic key; its entries are made by the resolve walk.
            const Shader_variant_request_kind kind = generic ? Shader_variant_request_kind::generic : Shader_variant_request_kind::specialized;
            if (collect->keys.insert(collect_key).second) {
                collect->requests.push_back(Shader_variant_request{.key = key, .vertex_format = vertex_format, .kind = kind});
            }
            return {};
        }
    }
    return generic
        ? resolve_generic    (key, vertex_format, use, need)
        : resolve_specialized(key, vertex_format, use, need);
}

auto Shader_variant_cache::resolution_locked(
    Shader_variant&           variant,
    const Resolve_use         use,
    const Shader_variant_need need
) -> Shader_variant_resolution
{
    const bool generic_mode = (variant.generic != nullptr) && (m_path != Shader_variant_path::specialized_only);
    if (generic_mode) {
        if (use == Resolve_use::get) {
            variant.stamp_resolved(m_frame_index);
        }
        queue_locked(variant);
    }
    if (use == Resolve_use::acquire) {
        variant.add_holder();
    } else if (use == Resolve_use::request) {
        m_queue.tag_walk_need(variant, need);
    }
    if (variant.state == Shader_variant_state::published) {
        // A monitored entry is invalid after a failed reload, until an edit fixes it (D14.1).
        ERHE_VERIFY(variant.specialized && (variant.monitored || variant.specialized->shader_stages.is_valid()));
        return Shader_variant_resolution{.stages = variant.specialized.get(), .variant = &variant, .stand_in = false};
    }
    return Shader_variant_resolution{
        .stages   = (variant.generic != nullptr) ? variant.generic->stages.get() : nullptr,
        .variant  = &variant,
        .stand_in = true
    };
}

auto Shader_variant_cache::failed_resolution_locked(
    Shader_variant&           variant,
    const Resolve_use         use,
    const Shader_variant_need need
) -> Shader_variant_resolution
{
    // Held as any resolution, so the `dropped` change of a fixing edit finds its holders.
    if (use == Resolve_use::acquire) {
        variant.add_holder();
    } else if (use == Resolve_use::request) {
        m_queue.tag_walk_need(variant, need);
    }
    return Shader_variant_resolution{.stages = nullptr, .variant = &variant, .stand_in = false};
}

auto Shader_variant_cache::resolve_specialized(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Resolve_use                      use,
    const Shader_variant_need              need
) -> Shader_variant_resolution
{
    std::size_t entry_count = 0;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        entry_count = m_variants.size();
    }
    // The prewarm acceptance check and the bench script count these lines; the key dump is multi-line, so trace only.
    log_startup->info("Shader_variant_cache miss: compiling new specialized variant (entries now {})", entry_count + 1);
    if (log_startup->should_log(spdlog::level::trace)) {
        log_startup->trace("Shader_variant_cache miss key:\n{}", key.describe());
    }

    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    Built_stages built = build_stages(key, vertex_format);
    if (!built.stages) {
        return fail_specialized(key, vertex_format, use, need, built);
    }
    const float build_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start_time).count();

    erhe::graphics::Reloadable_shader_stages* const stages = built.stages.get();
    bool                                            stored = false;
    Shader_variant_resolution                       resolution{};
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto [it, inserted] = m_variants.try_emplace(key);
        if (inserted) {
            it->second = std::make_unique<Shader_variant>(key, vertex_format, nullptr);
            ++m_state_counts[static_cast<std::size_t>(Shader_variant_state::unbuilt)];
        }
        Shader_variant& variant = *it->second;
        if ((variant.state == Shader_variant_state::unbuilt) || (variant.state == Shader_variant_state::failed)) {
            variant.specialized = std::move(built.stages);
            variant.monitored   = true;
            variant.build_ms    = build_ms;
            set_state_locked(variant, Shader_variant_state::published);
            m_monitored.push_back(stages);
            if (variant.generic == nullptr) { // its pipelines are uses of a background generic
                m_stages_owners.insert_or_assign(&stages->shader_stages, Stages_owner{.variant = &variant});
            }
            stored = true;
        }
        resolution = resolution_locked(variant, use, need);
    }

    // Registered for hot reload: the entry and its stages live as long as the cache.
    if (stored) {
        ERHE_PROFILE_SCOPE("Shader_monitor::add");
        m_graphics_device.get_shader_monitor().add(*stages, erhe::graphics::Shader_reload_errors::log);
    }
    return resolution;
}

auto Shader_variant_cache::fail_specialized(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Resolve_use                      use,
    const Shader_variant_need              need,
    const Built_stages&                    built
) -> Shader_variant_resolution
{
    Shader_variant_watch*     read_watch = nullptr; // of the paths this build read
    bool                      new_watch  = false;
    bool                      failed     = false;
    Shader_variant_resolution resolution{};
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto [it, inserted] = m_variants.try_emplace(key);
        if (inserted) {
            it->second = std::make_unique<Shader_variant>(key, vertex_format, nullptr);
            ++m_state_counts[static_cast<std::size_t>(Shader_variant_state::unbuilt)];
        }
        Shader_variant& variant = *it->second;
        if (variant.state == Shader_variant_state::unbuilt) {
            set_state_locked(variant, Shader_variant_state::failed);
            std::tie(read_watch, new_watch) = set_variant_watch_locked(variant, built.dependency_paths);
            failed = true;
        }
        // Another thread's build of the key may have succeeded meanwhile.
        resolution = (variant.state == Shader_variant_state::failed)
            ? failed_resolution_locked(variant, use, need)
            : resolution_locked(variant, use, need);
    }
    if (new_watch) {
        register_watch(*read_watch, built.dependencies);
    } else if (read_watch != nullptr) {
        note_watch_reads(*read_watch, built.dependencies);
    }
    if (failed) {
        log_startup->warn("Shader_variant_cache: specialized variant failed to build; its draws use the error shader:\n{}{}", key.describe(), built.errors);
    }
    return resolution;
}

auto Shader_variant_cache::ensure_generic(
    const Shader_key&                      generic_key,
    const erhe::dataformat::Vertex_format* vertex_format
) -> Shader_variant_generic*
{
    std::size_t generic_count = 0;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const std::unordered_map<Shader_key, std::unique_ptr<Shader_variant_generic>, Shader_key_hash>::const_iterator it = m_generics.find(generic_key);
        if (it != m_generics.end()) {
            return it->second.get();
        }
        generic_count = m_generics.size();
    }

    log_startup->info("Shader_variant_cache miss: compiling new generic variant (generic shaders now {})", generic_count + 1);
    if (log_startup->should_log(spdlog::level::trace)) {
        log_startup->trace("Shader_variant_cache miss key:\n{}", generic_key.describe());
    }
    Built_stages built = build_stages(generic_key, vertex_format);
    return store_generic(generic_key, vertex_format, std::move(built), Generic_origin::synchronous_build).first;
}

auto Shader_variant_cache::store_generic(
    const Shader_key&                        generic_key,
    const erhe::dataformat::Vertex_format*   vertex_format,
    Built_stages                             built,
    const Generic_origin                     origin
) -> std::pair<Shader_variant_generic*, bool>
{
    erhe::graphics::Reloadable_shader_stages* monitor_stages = nullptr;
    Shader_variant_watch*                     read_watch     = nullptr; // of the paths this build read
    bool                                      new_watch      = false;
    bool                                      failed_here    = false;
    bool                                      inserted       = false;
    Shader_variant_generic*                   generic        = nullptr;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto [it, inserted_here] = m_generics.try_emplace(generic_key);
        inserted = inserted_here;
        std::vector<Shader_variant_pipeline_use> uses;
        std::size_t                              created_count = 0; // of uses, the leading ones whose pipelines exist
        const std::unordered_map<Shader_key, Background_generic, Shader_key_hash>::iterator background = m_background_generics.find(generic_key);
        if (background != m_background_generics.end()) {
            uses = std::move(background->second.created);
            if (origin == Generic_origin::background_build) {
                // Uses recorded after its build's last pipeline get theirs created on the stored generic.
                created_count = uses.size();
                for (const Shader_variant_pipeline_use& use : background->second.uses) {
                    if (!is_use_known(uses, use)) {
                        uses.push_back(use);
                    }
                }
            }
            m_background_generics.erase(background); // its build, when it runs, finds it gone and stops
        }
        if (inserted) {
            it->second = std::make_unique<Shader_variant_generic>(generic_key, vertex_format);
            monitor_stages = built.stages.get();
            failed_here    = (monitor_stages == nullptr);
            if (!failed_here) {
                it->second->uses = std::move(uses);
            }
            store_generic_stages_locked(*it->second, std::move(built.stages));
            if (!failed_here && (origin == Generic_origin::background_build)) {
                it->second->created_use_count = created_count;
                queue_generic_pipelines_locked(*it->second);
            }
            // Covers the builds of its entries from their start, before they know their own paths.
            std::tie(read_watch, new_watch) = add_generic_watch_locked(*it->second, built.dependency_paths);
        } else if (built.stages) {
            m_retired.push_back(std::move(built.stages)); // its pipelines may exist
        }
        generic = it->second.get();
    }

    if (failed_here) {
        log_startup->error("Shader_variant_cache: generic variant failed to build; its draws use the error shader:\n{}{}", generic_key.describe(), built.errors);
    }
    if (monitor_stages != nullptr) {
        ERHE_PROFILE_SCOPE("Shader_monitor::add");
        m_graphics_device.get_shader_monitor().add(*monitor_stages, erhe::graphics::Shader_reload_errors::log);
    }
    if (new_watch) {
        register_watch(*read_watch, built.dependencies);
    } else if (read_watch != nullptr) {
        note_watch_reads(*read_watch, built.dependencies);
    }
    return {generic, inserted};
}

auto Shader_variant_cache::resolve_generic(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Resolve_use                      use,
    const Shader_variant_need              need
) -> Shader_variant_resolution
{
    Shader_variant_generic* const generic = ensure_generic(make_generic_key(key, vertex_format), vertex_format);

    const std::lock_guard<std::mutex> lock{m_mutex};
    const auto [it, inserted] = m_variants.try_emplace(key);
    if (inserted) {
        it->second = std::make_unique<Shader_variant>(key, vertex_format, generic);
        ++m_state_counts[static_cast<std::size_t>(Shader_variant_state::unbuilt)];
        ++m_generic_variant_count;
        generic->variants.push_back(it->second.get());
    }
    return resolution_locked(*it->second, use, need);
}

void Shader_variant_cache::store_generic_stages_locked(
    Shader_variant_generic&                                   generic,
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages> stages
)
{
    if (!stages) {
        return;
    }
    generic.stages = std::move(stages);
    generic.created_use_count = 0; // the pipelines of the old stages
    m_stages_owners.insert_or_assign(
        &generic.stages->shader_stages,
        Stages_owner{.generic = &generic}
    );
    m_monitored.push_back(generic.stages.get());
}

auto Shader_variant_cache::add_generic_watch_locked(
    Shader_variant_generic&                   generic,
    const std::vector<std::filesystem::path>& paths
) -> std::pair<Shader_variant_watch*, bool>
{
    if (paths.empty()) {
        return {nullptr, false};
    }
    const auto [watch, created] = get_watch_locked(paths);
    if (std::find(watch->generics.begin(), watch->generics.end(), &generic) == watch->generics.end()) {
        watch->generics.push_back(&generic);
    }
    return {watch, created};
}

void Shader_variant_cache::set_state_locked(Shader_variant& variant, const Shader_variant_state state)
{
    const Shader_variant_state old_state = variant.state;
    ERHE_VERIFY(m_state_counts[static_cast<std::size_t>(old_state)] > 0);
    --m_state_counts[static_cast<std::size_t>(old_state)];
    ++m_state_counts[static_cast<std::size_t>(state)];
    if (variant.generic != nullptr) {
        if (old_state == Shader_variant_state::published) {
            --m_generic_published_count;
        }
        if (state == Shader_variant_state::published) {
            ++m_generic_published_count;
        }
    }
    variant.state = state;
}

void Shader_variant_cache::queue_locked(Shader_variant& variant)
{
    if (
        (variant.state != Shader_variant_state::unbuilt) ||
        (variant.generic == nullptr) ||
        (m_path != Shader_variant_path::generic_then_specialized) ||
        (m_executor == nullptr) ||
        m_stopped
    ) {
        return;
    }
    if (!m_drain_active) {
        m_drain_active = true;
        m_drain_start  = std::chrono::steady_clock::now();
        m_drain_start_frame = m_frame_index;
        m_drain_built  = 0;
        m_drain_failed = 0;
    }
    m_queue.push(variant);
    set_state_locked(variant, Shader_variant_state::queued);
}

void Shader_variant_cache::publish_locked(Shader_variant& variant)
{
    set_state_locked(variant, Shader_variant_state::published);
    m_changes.push_back(Shader_variant_change{.variant = &variant, .stages = variant.specialized.get(), .stand_in = false});
}

void Shader_variant_cache::set_build_executor(tf::Executor& executor, const std::size_t concurrency)
{
    if (!m_graphics_device.supports_worker_contexts()) {
        log_startup->info("Shader_variant_cache: no worker contexts, specialized variants are not built in the background");
        return;
    }
    // A concurrency of 0 would start no build while the queue is evaluated at every frame boundary.
    ERHE_VERIFY(concurrency > 0);
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_executor    = &executor;
    m_concurrency = concurrency;
    queue_needed_locked();
}

void Shader_variant_cache::queue_needed_locked()
{
    if (m_path != Shader_variant_path::generic_then_specialized) {
        return;
    }
    for (auto& [key, variant] : m_variants) {
        if ((variant->state == Shader_variant_state::unbuilt) && (m_queue.evaluate_need(*variant, m_frame_index) != Shader_variant_need::none)) {
            queue_locked(*variant);
        }
    }
}

void Shader_variant_cache::set_switch_limit(const std::size_t switch_limit)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_switch_limit = switch_limit;
}

void Shader_variant_cache::set_path(const Shader_variant_path path)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_pending_path = path;
}

auto Shader_variant_cache::get_path() const -> Shader_variant_path
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_path;
}

void Shader_variant_cache::apply_path_locked(std::unique_lock<std::mutex>& lock, const Shader_variant_path path)
{
    if (path == m_path) {
        return;
    }
    log_startup->info("Shader_variant_cache: path {} -> {}", c_str(m_path), c_str(path));
    m_path = path;
    switch (path) {
        case Shader_variant_path::generic_only: {
            for (Shader_variant_queue_entry* const entry : m_queue.get_queued()) {
                set_state_locked(*static_cast<Shader_variant*>(entry), Shader_variant_state::unbuilt);
            }
            m_queue.clear();
            // Back to the stand-in; the specialized object is kept for a later publish.
            for (auto& [key, variant] : m_variants) {
                if ((variant->generic != nullptr) && (variant->state == Shader_variant_state::published)) {
                    set_state_locked(*variant, Shader_variant_state::built);
                    m_built.push_back(variant.get());
                    m_changes.push_back(Shader_variant_change{.variant = variant.get(), .stages = variant->generic->stages.get(), .stand_in = true});
                }
            }
            break;
        }
        case Shader_variant_path::generic_then_specialized: {
            queue_needed_locked();
            // The pipeline work another path dropped, or a generic stored meanwhile left.
            for (std::pair<const Shader_key, std::unique_ptr<Shader_variant_generic>>& entry : m_generics) {
                if (entry.second->stages) {
                    queue_generic_pipelines_locked(*entry.second);
                }
            }
            break;
        }
        case Shader_variant_path::specialized_only: {
            // The remaining stand-ins build synchronously at their next resolution.
            for (Shader_variant_queue_entry* const entry : m_queue.get_queued()) {
                set_state_locked(*static_cast<Shader_variant*>(entry), Shader_variant_state::unbuilt);
            }
            m_queue.clear();
            wait_for_builds_locked(lock);
            // Built entries publish below; holders of the other stand-ins resolve them again.
            for (auto& [key, variant] : m_variants) {
                if (
                    (variant->generic != nullptr) &&
                    (variant->state != Shader_variant_state::published) &&
                    (variant->state != Shader_variant_state::built)
                ) {
                    m_changes.push_back(Shader_variant_change{.variant = variant.get(), .kind = Shader_variant_change_kind::dropped});
                }
            }
            break;
        }
        default: {
            break;
        }
    }
}

void Shader_variant_cache::publish_built_locked()
{
    if (m_built.empty() || (m_path == Shader_variant_path::generic_only)) {
        return;
    }
    std::size_t count = m_built.size();
    if ((m_path == Shader_variant_path::generic_then_specialized) && (count > m_switch_limit)) {
        count = m_switch_limit;
        std::partial_sort(
            m_built.begin(),
            m_built.begin() + static_cast<std::ptrdiff_t>(count),
            m_built.end(),
            [this](const Shader_variant* const lhs, const Shader_variant* const rhs) -> bool {
                const Shader_variant_need lhs_need = m_queue.evaluate_need(*lhs, m_frame_index);
                const Shader_variant_need rhs_need = m_queue.evaluate_need(*rhs, m_frame_index);
                return (lhs_need != rhs_need) ? (lhs_need < rhs_need) : (lhs->get_queue_order() < rhs->get_queue_order());
            }
        );
    }
    for (std::size_t i = 0; i < count; ++i) {
        publish_locked(*m_built[i]);
    }
    m_built.erase(m_built.begin(), m_built.begin() + static_cast<std::ptrdiff_t>(count));
}

void Shader_variant_cache::start_builds_locked(const uint64_t frame_index)
{
    if (
        (m_path != Shader_variant_path::generic_then_specialized) ||
        (m_executor == nullptr) ||
        m_stopped ||
        m_queue.get_queued().empty()
    ) {
        return;
    }
    m_queue.choose_start_list(frame_index, m_concurrency, m_state_counts[static_cast<std::size_t>(Shader_variant_state::building)]);
    for (Shader_variant_queue_entry* const entry : m_queue.get_dropped()) {
        set_state_locked(*static_cast<Shader_variant*>(entry), Shader_variant_state::unbuilt);
    }
    std::size_t start_count = m_queue.get_start_list().size();
    while ((m_running_task_count < m_concurrency) && (start_count > 0)) {
        ++m_running_task_count;
        --start_count;
        erhe::task::spawn(*m_executor, [this]() { run_build_task(); });
    }
}

void Shader_variant_cache::check_drain_locked()
{
    if (!m_drain_active) {
        return;
    }
    const bool waiting_publish = !m_built.empty() && (m_path == Shader_variant_path::generic_then_specialized);
    if (
        (m_state_counts[static_cast<std::size_t>(Shader_variant_state::queued)]   != 0) ||
        (m_state_counts[static_cast<std::size_t>(Shader_variant_state::building)] != 0) ||
        waiting_publish
    ) {
        return;
    }
    m_drain_active = false;
    const std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - m_drain_start;
    log_startup->info(
        "Shader variants: queue drained, {} built, {} failed, {} ms since the queue was last empty",
        m_drain_built,
        m_drain_failed,
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
    );
    queue_drawn_generics_locked();
}

void Shader_variant_cache::register_observer()
{
    if (m_observer_registered) {
        return;
    }
    m_graphics_device.add_render_pipeline_observer(*this);
    m_observer_registered = true;
}

void Shader_variant_cache::frame_boundary(const uint64_t frame_index)
{
    ERHE_PROFILE_FUNCTION();
    m_changes.clear();
    bool observe = false;
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        rebuild_failed_generics(lock);
        m_frame_index = frame_index;
        const bool publish_pending = !m_built.empty() && (m_path != Shader_variant_path::generic_only);
        const bool idle =
            !m_pending_path.has_value() &&
            m_stale.empty() &&
            !publish_pending &&
            (m_state_counts[static_cast<std::size_t>(Shader_variant_state::queued)] == 0) &&
            !m_drain_active &&
            !m_scene_walk_frame.has_value();
        if (!idle) {
            if (m_pending_path.has_value()) {
                const Shader_variant_path path = m_pending_path.value();
                m_pending_path.reset();
                apply_path_locked(lock, path);
                observe = (m_path != Shader_variant_path::specialized_only);
            }
            apply_stale_locked();
            publish_built_locked();
            start_builds_locked(frame_index);
            check_drain_locked();
            // The frame after the walk's has drawn the scene and recorded its pipelines.
            if (m_scene_walk_frame.has_value() && (frame_index >= (m_scene_walk_frame.value() + 2))) {
                start_scene_walk_generics_locked();
            }
        }
    }
    // Before the next render phase, so the pipelines of the generic shaders are recorded.
    if (observe) {
        register_observer();
    }
    if (!m_changes.empty()) {
        const std::lock_guard<std::mutex> lock{m_listener_mutex};
        const std::span<const Shader_variant_change> changes{m_changes};
        for (IShader_variant_listener* const listener : m_listeners) {
            listener->on_variants_changed(changes);
        }
    }
}

auto Shader_variant_cache::get_watch_locked(const std::vector<std::filesystem::path>& paths) -> std::pair<Shader_variant_watch*, bool>
{
    const auto [it, inserted] = m_watches.try_emplace(paths);
    if (inserted) {
        it->second.paths = &it->first;
    }
    return {&it->second, inserted};
}

void Shader_variant_cache::register_watch(Shader_variant_watch& watch, const std::span<const erhe::graphics::Shader_dependency> dependencies)
{
    // The key a watch is found by is never modified, so it is read here without the lock.
    Shader_variant_watch* const watch_pointer = &watch;
    erhe::graphics::Shader_monitor& monitor = m_graphics_device.get_shader_monitor();
    const uint64_t watch_id = monitor.add_watch(
        dependencies,
        [this, watch_pointer]() { on_sources_changed(*watch_pointer); }
    );
    std::vector<erhe::graphics::Shader_dependency> unregistered_reads;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        watch.watch_id   = watch_id;
        watch.registered = true;
        std::swap(unregistered_reads, watch.unregistered_reads);
    }
    monitor.note_reads(unregistered_reads);
}

void Shader_variant_cache::note_watch_reads(Shader_variant_watch& watch, const std::span<const erhe::graphics::Shader_dependency> dependencies)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        if (!watch.registered) {
            // A change noted now would miss this watch: register_watch() notes these.
            watch.unregistered_reads.insert(watch.unregistered_reads.end(), dependencies.begin(), dependencies.end());
            return;
        }
    }
    m_graphics_device.get_shader_monitor().note_reads(dependencies);
}

void Shader_variant_cache::on_sources_changed(Shader_variant_watch& watch)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const std::size_t old_stale_count = m_stale.size();
    for (Shader_variant_generic* const generic : watch.generics) {
        if (!generic->stages && !generic->rebuild) {
            generic->rebuild = true; // not monitored: the next frame_boundary() builds it again
            m_generic_rebuilds.push_back(generic);
        }
        for (Shader_variant* const variant : generic->variants) {
            mark_stale_locked(*variant);
        }
    }
    for (Shader_variant* const variant : watch.variants) {
        mark_stale_locked(*variant);
    }
    log_startup->info("Shader_variant_cache: sources changed, {} specialized variants stale", m_stale.size() - old_stale_count);
}

void Shader_variant_cache::rebuild_failed_generics(std::unique_lock<std::mutex>& frame_lock)
{
    if (m_generic_rebuilds.empty()) {
        return;
    }
    std::swap(m_generic_rebuilds, m_generic_rebuild_scratch);
    frame_lock.unlock(); // the builds take the lock themselves
    for (Shader_variant_generic* const generic : m_generic_rebuild_scratch) {
        log_startup->info("Shader_variant_cache: sources changed, building failed generic variant again");
        Built_stages built = build_stages(generic->key, generic->vertex_format);
        erhe::graphics::Reloadable_shader_stages* const stages    = built.stages.get();
        Shader_variant_watch*                           read_watch = nullptr;
        bool                                            new_watch  = false;
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            generic->rebuild = false;
            std::tie(read_watch, new_watch) = add_generic_watch_locked(*generic, built.dependency_paths);
            store_generic_stages_locked(*generic, std::move(built.stages));
            if ((stages != nullptr) && (m_path != Shader_variant_path::specialized_only)) {
                // Their holders drew the error shader.
                for (Shader_variant* const variant : generic->variants) {
                    if (variant->state != Shader_variant_state::published) {
                        m_changes.push_back(Shader_variant_change{.variant = variant, .stages = stages, .stand_in = true});
                    }
                }
            }
        }
        if (stages == nullptr) {
            log_startup->error("Shader_variant_cache: generic variant failed to build; its draws use the error shader:\n{}{}", generic->key.describe(), built.errors);
        } else {
            ERHE_PROFILE_SCOPE("Shader_monitor::add");
            m_graphics_device.get_shader_monitor().add(*stages, erhe::graphics::Shader_reload_errors::log);
        }
        if (new_watch) {
            register_watch(*read_watch, built.dependencies);
        } else if (read_watch != nullptr) {
            note_watch_reads(*read_watch, built.dependencies);
        }
    }
    m_generic_rebuild_scratch.clear();
    frame_lock.lock();
}

void Shader_variant_cache::mark_stale_locked(Shader_variant& variant)
{
    if (variant.monitored) {
        return; // Shader_monitor reloads it in place
    }
    ++variant.source_generation; // a build in flight is discarded at its end
    if (!variant.stale) {
        variant.stale = true;
        m_stale.push_back(&variant);
    }
}

void Shader_variant_cache::retire_specialized_locked(Shader_variant& variant)
{
    if (!variant.specialized) {
        return;
    }
    m_stages_owners.erase(&variant.specialized->shader_stages);
    variant.specialized->shader_stages.invalidate();
    m_retired.push_back(std::move(variant.specialized));
}

void Shader_variant_cache::apply_stale_locked()
{
    for (Shader_variant* const variant : m_stale) {
        variant->stale = false;
        switch (variant->state) {
            case Shader_variant_state::built: {
                std::erase(m_built, variant);
                retire_specialized_locked(*variant);
                set_state_locked(*variant, Shader_variant_state::unbuilt);
                if (m_path == Shader_variant_path::specialized_only) {
                    // Its holders are on the stand-in, which this path does not draw.
                    m_changes.push_back(Shader_variant_change{.variant = variant, .kind = Shader_variant_change_kind::dropped});
                }
                queue_locked(*variant);
                break;
            }
            case Shader_variant_state::published: {
                retire_specialized_locked(*variant);
                set_state_locked(*variant, Shader_variant_state::unbuilt);
                if (m_path == Shader_variant_path::specialized_only) {
                    // Built synchronously at its next resolution, as the other stand-ins of this path.
                    m_changes.push_back(Shader_variant_change{.variant = variant, .kind = Shader_variant_change_kind::dropped});
                } else {
                    m_changes.push_back(Shader_variant_change{.variant = variant, .stages = variant->generic->stages.get(), .stand_in = true});
                }
                queue_locked(*variant);
                break;
            }
            case Shader_variant_state::failed: {
                set_state_locked(*variant, Shader_variant_state::unbuilt);
                if ((variant->generic == nullptr) || (m_path == Shader_variant_path::specialized_only)) {
                    // Its holders draw nothing: built synchronously at its next resolution.
                    m_changes.push_back(Shader_variant_change{.variant = variant, .kind = Shader_variant_change_kind::dropped});
                }
                queue_locked(*variant);
                break;
            }
            default: {
                // queued: its build reads the new sources; building: discarded at its end.
                break;
            }
        }
    }
    m_stale.clear();
}

void Shader_variant_cache::wait_for_builds_locked(std::unique_lock<std::mutex>& lock)
{
    m_tasks_changed.wait(lock, [this]() -> bool { return (m_running_task_count == 0) && !m_background_generics_running; });
}

void Shader_variant_cache::wait_for_builds()
{
    std::unique_lock<std::mutex> lock{m_mutex};
    wait_for_builds_locked(lock);
}

void Shader_variant_cache::stop_builds()
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_stopped = true;
    for (Shader_variant_queue_entry* const entry : m_queue.get_queued()) {
        set_state_locked(*static_cast<Shader_variant*>(entry), Shader_variant_state::unbuilt);
    }
    m_queue.clear();
    wait_for_builds_locked(lock);
}

void Shader_variant_cache::add_listener(IShader_variant_listener& listener)
{
    const std::lock_guard<std::mutex> lock{m_listener_mutex};
    m_listeners.push_back(&listener);
}

void Shader_variant_cache::remove_listener(IShader_variant_listener& listener)
{
    const std::lock_guard<std::mutex> lock{m_listener_mutex};
    std::erase(m_listeners, &listener);
}

auto Shader_variant_cache::get_counts() const -> Shader_variant_counts
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return Shader_variant_counts{
        .queued    = m_state_counts[static_cast<std::size_t>(Shader_variant_state::queued)],
        .building  = m_state_counts[static_cast<std::size_t>(Shader_variant_state::building)],
        .built     = m_state_counts[static_cast<std::size_t>(Shader_variant_state::built)],
        .published = m_state_counts[static_cast<std::size_t>(Shader_variant_state::published)],
        .failed    = m_state_counts[static_cast<std::size_t>(Shader_variant_state::failed)],
        .generic   = m_generics.size(),
        // specialized_only draws no stand-in: an unpublished entry builds at its next resolution.
        .stand_in  = (m_path == Shader_variant_path::specialized_only) ? 0 : (m_generic_variant_count - m_generic_published_count),
        .background_generic_queued   = m_generic_pipeline_work.size() + static_cast<std::size_t>(std::count_if(
            m_background_generics.begin(), m_background_generics.end(),
            [](const std::pair<const Shader_key, Background_generic>& entry) -> bool { return !entry.second.started && !entry.second.held; }
        )),
        .background_generic_building = ((m_generic_pipelines_in_build != nullptr) ? 1u : 0u) + static_cast<std::size_t>(std::count_if(
            m_background_generics.begin(), m_background_generics.end(),
            [](const std::pair<const Shader_key, Background_generic>& entry) -> bool { return entry.second.started; }
        ))
    };
}

auto Shader_variant_cache::get_state(const Shader_variant& variant) const -> Shader_variant_state
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return variant.state;
}

auto Shader_variant_cache::status_locked(const Shader_variant& variant) const -> Shader_variant_status
{
    Shader_variant_draw draw = Shader_variant_draw::none;
    if (variant.state == Shader_variant_state::published) {
        draw = Shader_variant_draw::specialized;
    } else if ((variant.generic != nullptr) && (m_path != Shader_variant_path::specialized_only)) {
        draw = variant.generic->stages ? Shader_variant_draw::generic : Shader_variant_draw::error;
    }
    return Shader_variant_status{.state = variant.state, .draw = draw};
}

auto Shader_variant_cache::get_status(const Shader_variant& variant) const -> Shader_variant_status
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return status_locked(variant);
}

void Shader_variant_cache::for_each_variant(
    const Shader_variant_need_report                       need_report,
    const std::function<void(const Shader_variant_info&)>& visitor
) const
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    for (const auto& [key, variant] : m_variants) {
        Shader_variant_info info{
            .variant       = variant.get(),
            .key           = &variant->key,
            .vertex_format = variant->vertex_format,
            .key_hash      = variant->key.get_hash(),
            .status        = status_locked(*variant),
            .build_ms      = variant->build_ms
        };
        if (variant->generic != nullptr) {
            info.generic_key_hash = variant->generic->key.get_hash();
        }
        if (need_report == Shader_variant_need_report::evaluate) {
            info.need       = m_queue.evaluate_need(*variant, m_frame_index);
            info.used_frame = variant->get_used_frame();
        }
        visitor(info);
    }
}

void Shader_variant_cache::for_each_generic(const std::function<void(const Shader_variant_generic_info&)>& visitor) const
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    for (const auto& [key, generic] : m_generics) {
        visitor(
            Shader_variant_generic_info{
                .key           = &generic->key,
                .vertex_format = generic->vertex_format,
                .key_hash      = generic->key.get_hash(),
                .built         = static_cast<bool>(generic->stages),
                .variant_count = generic->variants.size(),
                .pipeline_uses = generic->uses
            }
        );
    }
}

void Shader_variant_cache::on_render_pipeline_created(
    erhe::graphics::Base_render_pipeline&              base,
    const erhe::graphics::Render_pipeline_create_info& create_info
)
{
    if (create_info.shader_stages == nullptr) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_mutex};
    const std::unordered_map<const erhe::graphics::Shader_stages*, Stages_owner>::const_iterator it = m_stages_owners.find(create_info.shader_stages);
    if (it == m_stages_owners.end()) {
        return;
    }
    const Stages_owner& owner = it->second;
    // Classified by the state it was created on: under a run-time blending mode one generic shader draws every class.
    const bool base_fixes_blend = (base.get_create_info().color_blend != nullptr);
    Shader_variant_pipeline_use use{
        .base        = &base,
        .create_info = create_info,
        .blend       = base_fixes_blend
            ? Shader_variant_use_blend::any
            : (create_info.base.get_color_blend(0).enabled ? Shader_variant_use_blend::blended : Shader_variant_use_blend::unblended)
    };
    use.create_info.shader_stages = nullptr;
    use.hash = erhe::hash::hash(
        static_cast<uint8_t>(use.blend),
        erhe::hash::hash(static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(&base)), use.create_info.get_hash())
    );
    if (owner.generic != nullptr) {
        std::vector<Shader_variant_pipeline_use>& uses = owner.generic->uses;
        if (!is_use_known(uses, use)) {
            uses.push_back(use);
            record_twin_use_locked(owner.generic->key, use);
        }
        return;
    }
    const Shader_key generic_key = make_generic_key(owner.variant->key, owner.variant->vertex_format);
    if (record_generic_use_locked(generic_key, use)) {
        record_twin_use_locked(generic_key, use);
    }
}

void Shader_variant_cache::on_base_render_pipeline_destroyed(erhe::graphics::Base_render_pipeline& base)
{
    std::unique_lock<std::mutex> lock{m_mutex};
    // A pipeline being created on base finishes first; the builds start no other on it.
    m_bases_destroying.push_back(&base);
    m_tasks_changed.wait(
        lock,
        [this, &base]() -> bool {
            return std::find(m_bases_in_build.begin(), m_bases_in_build.end(), &base) == m_bases_in_build.end();
        }
    );
    m_bases_destroying.erase(std::find(m_bases_destroying.begin(), m_bases_destroying.end(), &base));
    for (std::pair<const Shader_key, std::unique_ptr<Shader_variant_generic>>& entry : m_generics) {
        Shader_variant_generic* const generic = entry.second.get();
        if (std::erase_if(generic->uses, [&base](const Shader_variant_pipeline_use& use) -> bool { return use.base == &base; }) > 0) {
            generic->created_use_count = 0; // creating an existing pipeline again finds it
            queue_generic_pipelines_locked(*generic);
        }
    }
    for (std::pair<const Shader_key, Background_generic>& entry : m_background_generics) {
        Background_generic& background = entry.second;
        std::erase_if(background.uses,    [&base](const Shader_variant_pipeline_use& use) -> bool { return use.base == &base; });
        std::erase_if(background.created, [&base](const Shader_variant_pipeline_use& use) -> bool { return use.base == &base; });
    }
}

void Shader_variant_cache::begin_reload(const erhe::graphics::Shader_stages& shader_stages)
{
    std::unique_lock<std::mutex> lock{m_mutex};
    const std::unordered_map<const erhe::graphics::Shader_stages*, Stages_owner>::iterator owner = m_stages_owners.find(&shader_stages);
    if ((owner == m_stages_owners.end()) || (owner->second.generic == nullptr)) {
        return; // no build creates pipelines on other monitored stages
    }
    Shader_variant_generic& generic = *owner->second.generic;
    generic.reloading = true;
    m_tasks_changed.wait(lock, [&generic]() -> bool { return !generic.creating_pipeline; });
}

void Shader_variant_cache::end_reload(const erhe::graphics::Shader_stages& shader_stages)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const std::unordered_map<const erhe::graphics::Shader_stages*, Stages_owner>::iterator owner = m_stages_owners.find(&shader_stages);
    if ((owner == m_stages_owners.end()) || (owner->second.generic == nullptr)) {
        return;
    }
    Shader_variant_generic& generic = *owner->second.generic;
    generic.reloading         = false;
    generic.created_use_count = 0; // the pipelines of the replaced modules are not used again
    if (shader_stages.is_valid()) {
        queue_generic_pipelines_locked(generic);
    }
}

} // namespace erhe::scene_renderer
