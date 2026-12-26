#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace erhe::scene_renderer {

Shader_variant_cache::Shader_variant_cache(
    erhe::graphics::Device& graphics_device,
    Program_interface&      program_interface
)
    : m_graphics_device  {graphics_device}
    , m_program_interface{program_interface}
{
}

Shader_variant_cache::~Shader_variant_cache() noexcept
{
    erhe::graphics::Shader_monitor& monitor = m_graphics_device.get_shader_monitor();
    for (auto& [key, entry] : m_entries) {
        monitor.remove(*entry);
    }
}

void Shader_variant_cache::set_overdraw_weight_provider(Overdraw_weight_provider provider)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_overdraw_weight_provider = std::move(provider);
    m_overdraw_weights.clear();
    ++m_overdraw_weight_serial;
}

void Shader_variant_cache::begin_collect()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    ERHE_VERIFY(m_collect_thread == std::thread::id{});
    m_collect_thread = std::this_thread::get_id();
    m_collected.clear();
    m_collected_keys.clear();
}

auto Shader_variant_cache::end_collect() -> std::vector<Shader_variant_request>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    ERHE_VERIFY(m_collect_thread == std::this_thread::get_id());
    m_collect_thread = std::thread::id{};
    m_collected_keys.clear();
    return std::move(m_collected);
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
        // The twin's identity as get() and make_prototype() build its create info.
        erhe::graphics::Shader_stages_create_info twin_create_info{
            .name          = "standard",
            .defines       = twin.get_defines(),
            .vertex_format = vertex_format
        };
        m_program_interface.add_program_defines(twin_create_info.defines);
        weight = provider(twin_create_info.name, twin_create_info.get_variant_defines());
    }
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (serial == m_overdraw_weight_serial) { // else the weight is of a replaced provider
        m_overdraw_weights.emplace(key, weight);
    }
    return weight;
}

auto Shader_variant_cache::get(
    const Shader_key&                      shader_key_in,
    const erhe::dataformat::Vertex_format* vertex_format
) -> erhe::graphics::Reloadable_shader_stages*
{
    ERHE_PROFILE_SCOPE("Shader_variant_cache::get");
    // A cost counting variant carries its OVERDRAW off twin's weight (doc/plans/shader_cost.md B2).
    Shader_key shader_key = shader_key_in;
    if (shader_key.get(Shader_int::OVERDRAW) == static_cast<uint32_t>(Overdraw_count::cost)) {
        shader_key.set(Shader_int::OVERDRAW_WEIGHT, 0);
        shader_key.set(Shader_int::OVERDRAW_WEIGHT, get_overdraw_weight(shader_key, vertex_format));
    } else {
        shader_key.set(Shader_int::OVERDRAW_WEIGHT, 0);
    }
    std::size_t entry_count = 0;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto it = m_entries.find(shader_key);
        if (it != m_entries.end()) {
            erhe::graphics::Reloadable_shader_stages* entry = it->second.get();
            ERHE_VERIFY(entry->shader_stages.is_valid());
            return entry;
        }
        if (m_collect_thread == std::this_thread::get_id()) {
            if (m_collected_keys.insert(shader_key).second) {
                m_collected.push_back(Shader_variant_request{.key = shader_key, .vertex_format = vertex_format});
            }
            return nullptr;
        }
        entry_count = m_entries.size();
    }

    // Cache miss: compile a new variant. Logged so the prewarm acceptance
    // check ("no Shader_variant_cache::get() compile-on-miss in the first
    // 5 frames") can be verified by grepping logs/log.txt for this line.
    // The key description shows which variant axes drove the miss, so
    // gaps in the prewarm walk can be identified without re-instrumenting;
    // it is a multi-line dump, so it is emitted at trace level only.
    log_startup->info("Shader_variant_cache miss: compiling new variant (entries now {})", entry_count + 1);
    if (log_startup->should_log(spdlog::level::trace)) {
        log_startup->trace("Shader_variant_cache miss key:\n{}", shader_key.describe());
    }

    erhe::graphics::Shader_stages_create_info create_info{
        .name             = "standard",
        .defines          = shader_key.get_defines(),
        .define_constants = shader_key.get_define_constants(),
        .vertex_format    = vertex_format,
        .view_count       = shader_key.get(Shader_int::SHADER_MULTIVIEW_COUNT)
    };
    if (shader_key.get(Shader_bool::VARIANT_SHADOW_TINT)) {
        const bool after_map = shader_key.get(Shader_bool::VARIANT_SHADOW_DISTANCE) || shader_key.get(Shader_bool::VARIANT_SHADOW_CUBE);
        create_info.fragment_outputs = after_map
            ? &m_program_interface.shadow_tint_after_map_fragment_outputs
            : &m_program_interface.shadow_tint_fragment_outputs;
    }

    erhe::graphics::Shader_stages_prototype prototype = m_program_interface.make_prototype(std::move(create_info));
    {
        ERHE_PROFILE_SCOPE("compile_shaders");
        prototype.compile_shaders();
    }
    bool linked = false;
    {
        ERHE_PROFILE_SCOPE("link_program");
        linked = prototype.link_program();
    }
    if (!linked) {
        return nullptr;
    }

    // Taken before the prototype is consumed: the shader monitor watches
    // these files, and would otherwise read every source again to find them.
    // Each stage lists the includes it shares with the other stages.
    std::vector<std::filesystem::path> dependency_paths = prototype.get_dependency_paths();
    std::sort(dependency_paths.begin(), dependency_paths.end());
    dependency_paths.erase(std::unique(dependency_paths.begin(), dependency_paths.end()), dependency_paths.end());
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages> entry;
    {
        ERHE_PROFILE_SCOPE("make Reloadable_shader_stages");
        entry = std::make_unique<erhe::graphics::Reloadable_shader_stages>(m_graphics_device, std::move(prototype));
    }
    erhe::graphics::Reloadable_shader_stages* entry_ptr = entry.get();
    const bool valid = linked && entry_ptr->shader_stages.is_valid();

    if (!valid) {
        return nullptr;
    }

    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const auto [it, inserted] = m_entries.try_emplace(shader_key, std::move(entry));
        if (!inserted) {
            return it->second.get();
        }
    }

    // Register for hot reload unconditionally so a future edit to the
    // .vert / .frag source can recover a variant whose initial compile
    // failed. Stable pointer guaranteed by the unique_ptr; entries are
    // only ever freed in the cache's destructor (clear() invalidates in
    // place), so the monitor's Shader_stages* stays valid for the
    // cache's whole lifetime.
    {
        ERHE_PROFILE_SCOPE("Shader_monitor::add");
        m_graphics_device.get_shader_monitor().add(*entry_ptr, dependency_paths);
    }

    return entry_ptr;
}

} // namespace erhe::scene_renderer
