// The builds of Shader_variant_cache: shader stages and the pipelines of a specialized variant
// (doc/erhe/shader_variants.md "Background builds").

#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <tuple>

namespace erhe::scene_renderer {

auto Shader_variant_cache::make_create_info(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format
) const -> erhe::graphics::Shader_stages_create_info
{
    erhe::graphics::Shader_stages_create_info create_info{
        .name             = "standard",
        .defines          = key.get_defines(),
        .define_constants = key.get_define_constants(),
        .vertex_format    = vertex_format,
        .view_count       = key.get(Shader_int::SHADER_MULTIVIEW_COUNT)
    };
    if (key.get(Shader_bool::VARIANT_SHADOW_TINT)) {
        const bool after_map = key.get(Shader_bool::VARIANT_SHADOW_DISTANCE) || key.get(Shader_bool::VARIANT_SHADOW_CUBE);
        create_info.fragment_outputs = after_map
            ? &m_program_interface.shadow_tint_after_map_fragment_outputs
            : &m_program_interface.shadow_tint_fragment_outputs;
    }
    return create_info;
}

auto Shader_variant_cache::build_stages(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format
) -> Built_stages
{
    // Any thread compiles: a resolution (get(), acquire()) or a frame batch's build_request() on a worker thread.
    const erhe::graphics::Scoped_worker_context worker_context{m_graphics_device};
    // On the compiling thread: the build's errors go into the cache's log line, not the device's callback (D13.3).
    const erhe::graphics::Shader_error_capture error_capture{m_graphics_device};
    erhe::graphics::Shader_stages_prototype prototype = m_program_interface.make_prototype(make_create_info(key, vertex_format));
    {
        ERHE_PROFILE_SCOPE("compile_shaders");
        prototype.compile_shaders();
    }
    bool linked = false;
    {
        ERHE_PROFILE_SCOPE("link_program");
        linked = prototype.link_program();
    }

    // Taken before the prototype is consumed, for the watches of this build. Kept on failure too,
    // so an edit that fixes the source queues the entry again.
    Built_stages built;
    built.dependencies = prototype.get_dependencies();
    built.dependency_paths.reserve(built.dependencies.size());
    for (const erhe::graphics::Shader_dependency& dependency : built.dependencies) {
        built.dependency_paths.push_back(dependency.path);
    }
    std::sort(built.dependency_paths.begin(), built.dependency_paths.end());
    if (linked) {
        ERHE_PROFILE_SCOPE("make Reloadable_shader_stages");
        built.stages = std::make_unique<erhe::graphics::Reloadable_shader_stages>(m_graphics_device, std::move(prototype));
        if (!built.stages->shader_stages.is_valid()) {
            built.stages.reset();
        }
    }
    built.errors = error_capture.get_errors();
    return built;
}

auto Shader_variant_cache::set_variant_watch_locked(
    Shader_variant&                           variant,
    const std::vector<std::filesystem::path>& paths
) -> std::pair<Shader_variant_watch*, bool>
{
    if (paths.empty()) {
        return {nullptr, false};
    }
    const auto [watch, created] = get_watch_locked(paths);
    const bool covered = std::find(watch->generics.begin(), watch->generics.end(), variant.generic) != watch->generics.end();
    if (variant.watch != watch) {
        if (variant.watch != nullptr) {
            std::erase(variant.watch->variants, &variant);
        }
        variant.watch = watch;
        if (!covered) {
            watch->variants.push_back(&variant);
        }
    }
    return {watch, created};
}

// Background worker: builds the entries of the start list until it is empty.
void Shader_variant_cache::run_build_task()
{
    ERHE_PROFILE_FUNCTION();
    std::vector<Shader_variant_pipeline_use> uses;
    for (;;) {
        Shader_variant* variant    = nullptr;
        uint64_t        generation = 0;
        uses.clear();
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            Shader_variant_queue_entry* const entry = m_stopped ? nullptr : m_queue.take();
            if (entry == nullptr) {
                break;
            }
            variant = static_cast<Shader_variant*>(entry);
            set_state_locked(*variant, Shader_variant_state::building);
            generation = variant->source_generation;
            for (const Shader_variant_pipeline_use& use : variant->generic->uses) {
                if (use.applies_to(variant->key)) {
                    uses.push_back(use);
                }
            }
        }
        build_variant(*variant, generation, uses);
    }
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        ERHE_VERIFY(m_running_task_count > 0);
        --m_running_task_count;
    }
    m_tasks_changed.notify_all();
}

auto Shader_variant_cache::begin_pipeline_use(const Shader_variant& variant, const Shader_variant_pipeline_use& use) -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    // on_base_render_pipeline_destroyed() removes the uses of a base before it is freed.
    if (!is_use_known(variant.generic->uses, use) || is_base_destroying_locked(use.base)) {
        return false;
    }
    m_bases_in_build.push_back(use.base);
    return true;
}

auto Shader_variant_cache::is_use_known(const std::vector<Shader_variant_pipeline_use>& uses, const Shader_variant_pipeline_use& use) -> bool
{
    return std::any_of(
        uses.begin(), uses.end(),
        [&use](const Shader_variant_pipeline_use& other) -> bool { return other.hash == use.hash; }
    );
}

auto Shader_variant_cache::make_light_shading_twin_key(const Shader_key& generic_key) -> Shader_key
{
    Shader_key twin_key = generic_key;
    twin_key.set(Shader_bool::LIGHT_SHADING_CLUSTERED, !generic_key.get(Shader_bool::LIGHT_SHADING_CLUSTERED));
    return twin_key;
}

auto Shader_variant_cache::is_base_destroying_locked(const erhe::graphics::Base_render_pipeline* const base) const -> bool
{
    return std::find(m_bases_destroying.begin(), m_bases_destroying.end(), base) != m_bases_destroying.end();
}

void Shader_variant_cache::end_pipeline_use(erhe::graphics::Base_render_pipeline* const base)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const std::vector<erhe::graphics::Base_render_pipeline*>::iterator it = std::find(m_bases_in_build.begin(), m_bases_in_build.end(), base);
        ERHE_VERIFY(it != m_bases_in_build.end());
        m_bases_in_build.erase(it);
    }
    m_tasks_changed.notify_all();
}

// Background worker, outside the mutex; the entry's key, vertex format and generic entry do not change.
void Shader_variant_cache::build_variant(
    Shader_variant&                           variant,
    const uint64_t                            source_generation,
    std::vector<Shader_variant_pipeline_use>& uses
)
{
    ERHE_PROFILE_FUNCTION();
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    log_startup->info("Shader_variant_cache miss: compiling new specialized variant (key {:016x})", variant.key.get_hash());
    if (log_startup->should_log(spdlog::level::trace)) {
        log_startup->trace("Shader_variant_cache miss key:\n{}", variant.key.describe());
    }

    Built_stages                          built;
    erhe::graphics::Base_render_pipeline* base_in_build = nullptr;
    std::string                           pipeline_errors; // of the pipelines the build creates
    const std::optional<std::string> exception = erhe::task::run_caught(
        [this, &variant, &uses, &built, &base_in_build, &pipeline_errors]() {
            const erhe::graphics::Scoped_worker_context worker_context{m_graphics_device};
            const erhe::graphics::Shader_error_capture  error_capture{m_graphics_device}; // pipeline creation errors (D13.3)
            built = build_stages(variant.key, variant.vertex_format);
            if (!built.stages) {
                return;
            }
            // The pipelines the first draw after the switch finds (doc/erhe/shader_variants.md "Background builds").
            for (const Shader_variant_pipeline_use& use : uses) {
                if (!begin_pipeline_use(variant, use)) {
                    continue;
                }
                base_in_build = use.base;
                static_cast<void>(use.base->create_pipeline_like(use.create_info, &built.stages->shader_stages));
                base_in_build = nullptr;
                end_pipeline_use(use.base);
            }
            pipeline_errors = error_capture.get_errors();
        }
    );
    if (base_in_build != nullptr) { // create_pipeline_like() threw
        end_pipeline_use(base_in_build);
    }
    const std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - start_time;

    bool                  failed     = false;
    Shader_variant_watch* read_watch = nullptr; // of the paths this build read
    bool                  new_watch  = false;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        std::tie(read_watch, new_watch) = set_variant_watch_locked(variant, built.dependency_paths);
        if (variant.source_generation != source_generation) {
            // A source changed during the build: discarded, queued again.
            if (built.stages) {
                m_retired.push_back(std::move(built.stages));
            }
            set_state_locked(variant, Shader_variant_state::unbuilt);
            queue_locked(variant);
        } else if (!built.stages || exception.has_value() || !pipeline_errors.empty()) {
            if (built.stages) {
                m_retired.push_back(std::move(built.stages)); // its pipelines may exist
            }
            set_state_locked(variant, Shader_variant_state::failed);
            ++m_drain_failed;
            failed = true;
        } else {
            if (variant.specialized) {
                m_stages_owners.erase(&variant.specialized->shader_stages);
                m_retired.push_back(std::move(variant.specialized));
            }
            variant.specialized = std::move(built.stages);
            variant.build_ms    = std::chrono::duration<float, std::milli>(elapsed).count();
            m_stages_owners.insert_or_assign(
                &variant.specialized->shader_stages,
                Stages_owner{.generic = variant.generic}
            );
            set_state_locked(variant, Shader_variant_state::built);
            m_built.push_back(&variant);
            ++m_drain_built;
        }
    }
    if (new_watch) {
        register_watch(*read_watch, built.dependencies);
    } else if (read_watch != nullptr) {
        note_watch_reads(*read_watch, built.dependencies);
    }
    if (failed) {
        log_startup->warn(
            "Shader_variant_cache: specialized variant failed to build; its draws keep the generic shader:\n{}{}{}{}",
            variant.key.describe(), built.errors, pipeline_errors, exception.value_or(std::string{})
        );
    }
}

void Shader_variant_cache::queue_background_generics(const std::span<const Shader_variant_request> requests)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if ((m_path != Shader_variant_path::generic_then_specialized) || (m_executor == nullptr) || m_stopped) {
        return;
    }
    for (const Shader_variant_request& request : requests) {
        if ((request.kind != Shader_variant_request_kind::specialized) || !uses_generic_locked(request.key)) {
            continue;
        }
        const Shader_key generic_key = make_generic_key(request.key, request.vertex_format);
        if (m_generics.contains(generic_key)) {
            continue;
        }
        m_background_generics.try_emplace(generic_key, Background_generic{.vertex_format = request.vertex_format});
    }
}

void Shader_variant_cache::start_background_generics()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    start_background_task_locked();
}

void Shader_variant_cache::start_background_task_locked()
{
    // A running task takes the work queued meanwhile.
    if (
        m_background_generics_running || m_stopped || (m_executor == nullptr) ||
        (m_background_generics.empty() && m_generic_pipeline_work.empty())
    ) {
        return;
    }
    m_background_generics_running = true;
    erhe::task::spawn(*m_executor, [this]() { run_background_generics_task(); });
}

namespace {

// Whether the shader of a generic key shades lights, so LIGHT_SHADING_CLUSTERED selects its light loop.
[[nodiscard]] auto shades_lights(const Shader_key& key) -> bool
{
    return
        (key.get(Shader_int::SHADER_DEBUG) == static_cast<uint32_t>(Shader_debug::none)) &&
        !key.get(Shader_bool::VARIANT_DEPTH_ONLY) &&
        !key.get(Shader_bool::VARIANT_ID_RENDER) &&
        !key.get(Shader_bool::VARIANT_SHADOW_DISTANCE) &&
        !key.get(Shader_bool::VARIANT_SHADOW_CUBE) &&
        !key.get(Shader_bool::VARIANT_SHADOW_TINT) &&
        !key.get(Shader_bool::VARIANT_POINTS) &&
        !key.get(Shader_bool::VARIANT_PVS_DEPTH) &&
        !key.get(Shader_bool::VARIANT_PVS_ID) &&
        !key.get(Shader_bool::FLAT_DRAW_COLOR);
}

} // namespace

void Shader_variant_cache::queue_drawn_generics_locked()
{
    if ((m_path != Shader_variant_path::generic_then_specialized) || (m_executor == nullptr) || m_stopped) {
        return;
    }
    std::size_t pipeline_generics = 0;
    std::size_t twins             = 0;
    for (const std::pair<const Shader_key, std::unique_ptr<Shader_variant_generic>>& entry : m_generics) {
        const Shader_key&       key     = entry.first;
        Shader_variant_generic& generic = *entry.second;
        if (!generic.stages || generic.uses.empty()) {
            continue;
        }
        // Held by a draw list, or resolved by a per-frame caller during the drain.
        const bool drawn = std::any_of(
            generic.variants.begin(), generic.variants.end(),
            [this](const Shader_variant* variant) -> bool {
                const std::optional<uint64_t> used_frame = variant->get_used_frame();
                return (variant->get_holder_count() > 0) || (used_frame.has_value() && (used_frame.value() >= m_drain_start_frame));
            }
        );
        if (!drawn) {
            continue;
        }
        if (!generic.pipelines_queued && (generic.created_use_count < generic.uses.size())) {
            generic.pipelines_queued = true;
            m_generic_pipeline_work.push_back(&generic);
            ++pipeline_generics;
        }
        if (shades_lights(key)) {
            const Shader_key twin_key = make_light_shading_twin_key(key);
            if (!m_generics.contains(twin_key)) {
                const bool inserted = m_background_generics.try_emplace(
                    twin_key,
                    Background_generic{.vertex_format = generic.vertex_format, .uses = generic.uses}
                ).second;
                if (inserted) {
                    ++twins;
                }
            }
        }
    }
    if ((pipeline_generics == 0) && (twins == 0)) {
        return;
    }
    log_startup->info(
        "Shader_variant_cache: after the drain, {} drawn generic shader(s) get their pipelines and {} light shading twin(s) build in the background",
        pipeline_generics, twins
    );
    start_background_task_locked();
}

void Shader_variant_cache::queue_scene_walk_generics(const std::span<const Shader_variant_request> requests)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if ((m_path != Shader_variant_path::generic_then_specialized) || (m_executor == nullptr) || m_stopped) {
        return;
    }
    for (const Shader_variant_request& request : requests) {
        if ((request.kind != Shader_variant_request_kind::specialized) || !uses_generic_locked(request.key)) {
            continue;
        }
        const Shader_key generic_key = make_generic_key(request.key, request.vertex_format);
        if (m_generics.contains(generic_key)) {
            continue;
        }
        const Background_generic held{.vertex_format = request.vertex_format, .held = true};
        if (m_background_generics.try_emplace(generic_key, held).second) {
            m_scene_walk_generics.push_back(generic_key);
        }
    }
    if (!m_scene_walk_generics.empty()) {
        m_scene_walk_frame = m_frame_index;
    }
}

void Shader_variant_cache::start_scene_walk_generics_locked()
{
    m_scene_walk_frame.reset();
    std::size_t drawn = 0;
    std::size_t twins = 0;
    for (const Shader_key& generic_key : m_scene_walk_generics) {
        const std::unordered_map<Shader_key, Background_generic, Shader_key_hash>::iterator it = m_background_generics.find(generic_key);
        if ((it == m_background_generics.end()) || !it->second.held) {
            continue;
        }
        it->second.held = false;
        // No draw of the scene recorded a pipeline on it: a later edit's frame queues it again.
        if (it->second.uses.empty()) {
            m_background_generics.erase(it);
            continue;
        }
        ++drawn;
        if (!shades_lights(generic_key)) {
            continue;
        }
        const Shader_key twin_key = make_light_shading_twin_key(generic_key);
        if (m_generics.contains(twin_key)) {
            continue;
        }
        const Background_generic twin{.vertex_format = it->second.vertex_format, .uses = it->second.uses};
        if (m_background_generics.try_emplace(twin_key, twin).second) {
            ++twins;
        }
    }
    m_scene_walk_generics.clear();
    if ((drawn == 0) && (twins == 0)) {
        return;
    }
    log_startup->info(
        "Shader_variant_cache: after the scene walk, {} drawn generic shader(s) and {} light shading twin(s) build in the background",
        drawn, twins
    );
    start_background_task_locked();
}

auto Shader_variant_cache::record_generic_use_locked(const Shader_key& generic_key, const Shader_variant_pipeline_use& use) -> bool
{
    // Its build creates the pipelines of uses by index until it stores the generic.
    const std::unordered_map<Shader_key, Background_generic, Shader_key_hash>::iterator background = m_background_generics.find(generic_key);
    if (background != m_background_generics.end()) {
        if (is_use_known(background->second.uses, use)) {
            return false;
        }
        background->second.uses.push_back(use);
        return true;
    }
    if ((m_path != Shader_variant_path::generic_then_specialized) || (m_executor == nullptr) || m_stopped) {
        return false;
    }
    const std::unordered_map<Shader_key, std::unique_ptr<Shader_variant_generic>, Shader_key_hash>::iterator stored = m_generics.find(generic_key);
    if ((stored == m_generics.end()) || !stored->second->stages || is_use_known(stored->second->uses, use)) {
        return false;
    }
    stored->second->uses.push_back(use);
    queue_generic_pipelines_locked(*stored->second);
    return true;
}

void Shader_variant_cache::record_twin_use_locked(const Shader_key& generic_key, const Shader_variant_pipeline_use& use)
{
    if (!shades_lights(generic_key)) {
        return;
    }
    static_cast<void>(record_generic_use_locked(make_light_shading_twin_key(generic_key), use));
}

void Shader_variant_cache::queue_generic_pipelines_locked(Shader_variant_generic& generic)
{
    if ((m_path != Shader_variant_path::generic_then_specialized) || (m_executor == nullptr) || m_stopped) {
        return;
    }
    // A generic in create_generic_pipelines() takes the uses added meanwhile.
    if (generic.pipelines_queued || (m_generic_pipelines_in_build == &generic) || (generic.created_use_count >= generic.uses.size())) {
        return;
    }
    generic.pipelines_queued = true;
    m_generic_pipeline_work.push_back(&generic);
    start_background_task_locked();
}

auto Shader_variant_cache::take_generic_pipelines_locked() -> Shader_variant_generic*
{
    m_generic_pipelines_in_build = nullptr;
    if (m_stopped || (m_path != Shader_variant_path::generic_then_specialized)) {
        for (Shader_variant_generic* const generic : m_generic_pipeline_work) {
            generic->pipelines_queued = false;
        }
        m_generic_pipeline_work.clear();
        return nullptr;
    }
    if (m_generic_pipeline_work.empty()) {
        return nullptr;
    }
    Shader_variant_generic* const generic = m_generic_pipeline_work.back();
    m_generic_pipeline_work.pop_back();
    generic->pipelines_queued    = false;
    m_generic_pipelines_in_build = generic;
    return generic;
}

// Background worker: the pipelines of the generic's uses past created_use_count, by index (draws may add uses).
void Shader_variant_cache::create_generic_pipelines(Shader_variant_generic& generic)
{
    ERHE_PROFILE_FUNCTION();
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    std::size_t pipeline_count = 0;
    for (;;) {
        Shader_variant_pipeline_use      use{};
        const erhe::graphics::Shader_stages* stages = nullptr;
        std::size_t                      index  = 0;
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            index = generic.created_use_count;
            const bool base_destroying = (index < generic.uses.size()) && is_base_destroying_locked(generic.uses[index].base);
            if (m_stopped || !generic.stages || generic.reloading || base_destroying || (index >= generic.uses.size())) {
                m_generic_pipelines_in_build = nullptr; // end_reload() or a destroyed base queues the generic again
                break;
            }
            use    = generic.uses[index];
            stages = &generic.stages->shader_stages;
            generic.creating_pipeline = true; // begin_reload() waits for it
            m_bases_in_build.push_back(use.base); // on_base_render_pipeline_destroyed() waits for it
        }
        const std::optional<std::string> exception = erhe::task::run_caught(
            [this, &use, stages]() {
                const erhe::graphics::Scoped_worker_context worker_context{m_graphics_device};
                static_cast<void>(use.base->create_pipeline_like(use.create_info, stages));
            }
        );
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            generic.creating_pipeline = false;
            // A destroyed base reset the count meanwhile: the loop starts over. A failed use is skipped: its draw retries it.
            if (generic.created_use_count == index) {
                generic.created_use_count = index + 1;
            }
        }
        end_pipeline_use(use.base);
        if (exception.has_value()) {
            log_startup->warn("Shader_variant_cache: a generic pipeline failed in the background, use skipped: {}", exception.value());
            continue;
        }
        ++pipeline_count;
    }
    if (pipeline_count > 0) {
        log_startup->info(
            "Shader_variant_cache: {} pipeline(s) of a drawn generic variant (key {:016x}) created in {:.1f} ms",
            pipeline_count,
            generic.key.get_hash(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count()
        );
    }
}

auto Shader_variant_cache::take_background_generic_locked(
    Shader_key&                             generic_key,
    const erhe::dataformat::Vertex_format*& vertex_format
) -> bool
{
    if (m_stopped || (m_path != Shader_variant_path::generic_then_specialized)) {
        m_background_generics.clear(); // the keys keep their specialized variants
        return false;
    }
    for (std::pair<const Shader_key, Background_generic>& entry : m_background_generics) {
        Background_generic& background = entry.second;
        if (!background.started && !background.held) {
            background.started = true;
            generic_key        = entry.first;
            vertex_format      = background.vertex_format;
            return true;
        }
    }
    return false;
}

// Background worker: one task at a time, so the generics take one worker beside the specialized builds.
void Shader_variant_cache::run_background_generics_task()
{
    ERHE_PROFILE_FUNCTION();
    for (;;) {
        Shader_key                             generic_key{};
        const erhe::dataformat::Vertex_format* vertex_format{nullptr};
        Shader_variant_generic*                generic      {nullptr};
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            if (!take_background_generic_locked(generic_key, vertex_format)) {
                // The generics of edit keys first: the pipeline work is for edits to come.
                generic = take_generic_pipelines_locked();
                if (generic == nullptr) {
                    m_background_generics_running = false;
                    break;
                }
            }
        }
        if (generic != nullptr) {
            create_generic_pipelines(*generic);
            continue;
        }
        build_background_generic(generic_key, vertex_format);
    }
    m_tasks_changed.notify_all();
}

// Its pipelines are created before the generic shader is stored, so no frame draws on it without them.
void Shader_variant_cache::build_background_generic(const Shader_key& generic_key, const erhe::dataformat::Vertex_format* const vertex_format)
{
    ERHE_PROFILE_FUNCTION();
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    log_startup->info("Shader_variant_cache: building background generic variant (key {:016x})", generic_key.get_hash());
    Built_stages                          built;
    std::size_t                           pipeline_count = 0;
    erhe::graphics::Base_render_pipeline* base_in_build  = nullptr;
    const std::optional<std::string> exception = erhe::task::run_caught(
        [this, &generic_key, vertex_format, &built, &pipeline_count, &base_in_build]() {
            const erhe::graphics::Scoped_worker_context worker_context{m_graphics_device};
            built = build_stages(generic_key, vertex_format);
            if (!built.stages) {
                return;
            }
            // By index: the frames that run meanwhile may record more uses.
            for (std::size_t index = 0; ; ++index) {
                Shader_variant_pipeline_use use{};
                {
                    const std::lock_guard<std::mutex> lock{m_mutex};
                    const std::unordered_map<Shader_key, Background_generic, Shader_key_hash>::iterator it = m_background_generics.find(generic_key);
                    if (
                        m_stopped ||
                        (m_path != Shader_variant_path::generic_then_specialized) ||
                        (it == m_background_generics.end()) ||
                        (index >= it->second.uses.size())
                    ) {
                        break;
                    }
                    use = it->second.uses[index];
                    if (is_base_destroying_locked(use.base)) {
                        continue; // on_base_render_pipeline_destroyed() removes its uses
                    }
                    m_bases_in_build.push_back(use.base); // on_base_render_pipeline_destroyed() waits for it
                }
                base_in_build = use.base;
                static_cast<void>(use.base->create_pipeline_like(use.create_info, &built.stages->shader_stages));
                base_in_build = nullptr;
                {
                    const std::lock_guard<std::mutex> lock{m_mutex};
                    const std::unordered_map<Shader_key, Background_generic, Shader_key_hash>::iterator it = m_background_generics.find(generic_key);
                    if (it != m_background_generics.end()) {
                        it->second.created.push_back(use);
                    }
                }
                end_pipeline_use(use.base);
                ++pipeline_count;
            }
        }
    );
    if (base_in_build != nullptr) { // create_pipeline_like() threw
        end_pipeline_use(base_in_build);
    }
    if (exception.has_value()) {
        // Its keys keep building specialized; the stages stay unused, their pipelines may exist.
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_background_generics.erase(generic_key);
        if (built.stages) {
            m_retired.push_back(std::move(built.stages));
        }
        return;
    }
    const std::pair<Shader_variant_generic*, bool> stored = store_generic(generic_key, vertex_format, std::move(built), Generic_origin::background_build);
    log_startup->info(
        "Shader_variant_cache: background generic variant (key {:016x}) and {} pipeline(s) built in {:.1f} ms{}",
        generic_key.get_hash(),
        pipeline_count,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count(),
        stored.second ? "" : " (the key had one meanwhile)"
    );
}

} // namespace erhe::scene_renderer
