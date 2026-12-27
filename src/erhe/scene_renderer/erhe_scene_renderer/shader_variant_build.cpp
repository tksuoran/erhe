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
    const std::vector<Shader_variant_pipeline_use>& uses = variant.generic->uses;
    const bool recorded = std::any_of(
        uses.begin(), uses.end(),
        [&use](const Shader_variant_pipeline_use& other) -> bool { return other.hash == use.hash; }
    );
    if (recorded) {
        m_bases_in_build.push_back(use.base);
    }
    return recorded;
}

void Shader_variant_cache::end_pipeline_use(erhe::graphics::Base_render_pipeline* const base)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto it = std::find(m_bases_in_build.begin(), m_bases_in_build.end(), base);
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
    // A running task takes the generics queued meanwhile.
    if (m_background_generics_running || m_stopped || (m_executor == nullptr) || m_background_generics.empty()) {
        return;
    }
    m_background_generics_running = true;
    erhe::task::spawn(*m_executor, [this]() { run_background_generics_task(); });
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
    for (auto& [key, background] : m_background_generics) {
        if (!background.started) {
            background.started = true;
            generic_key        = key;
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
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            if (!take_background_generic_locked(generic_key, vertex_format)) {
                m_background_generics_running = false;
                break;
            }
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
                    const auto it = m_background_generics.find(generic_key);
                    if (
                        m_stopped ||
                        (m_path != Shader_variant_path::generic_then_specialized) ||
                        (it == m_background_generics.end()) ||
                        (index >= it->second.uses.size())
                    ) {
                        break;
                    }
                    use = it->second.uses[index];
                    m_bases_in_build.push_back(use.base); // on_base_render_pipeline_destroyed() waits for it
                }
                base_in_build = use.base;
                static_cast<void>(use.base->create_pipeline_like(use.create_info, &built.stages->shader_stages));
                base_in_build = nullptr;
                {
                    const std::lock_guard<std::mutex> lock{m_mutex};
                    const auto it = m_background_generics.find(generic_key);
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
    const std::pair<Shader_variant_generic*, bool> stored = store_generic(generic_key, vertex_format, std::move(built));
    log_startup->info(
        "Shader_variant_cache: background generic variant (key {:016x}) and {} pipeline(s) built in {:.1f} ms{}",
        generic_key.get_hash(),
        pipeline_count,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count(),
        stored.second ? "" : " (the key had one meanwhile)"
    );
}

} // namespace erhe::scene_renderer
