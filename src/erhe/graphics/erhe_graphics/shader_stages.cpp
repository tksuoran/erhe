#include "erhe_graphics/shader_stages.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_graphics/gl/gl_shader_stages.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
# include "erhe_graphics/vulkan/vulkan_shader_stages.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_METAL4)
# include "erhe_graphics/metal4/metal4_shader_stages.hpp"
#elif defined(ERHE_GRAPHICS_API_METAL)
# include "erhe_graphics/metal/metal_shader_stages.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_NONE)
# include "erhe_graphics/null/null_shader_stages.hpp"
#endif

#include "erhe_graphics/device.hpp"
#if defined(ERHE_GRAPHICS_API_VULKAN)
#   include "erhe_graphics/vulkan/vulkan_device_requirements.hpp"
#endif
#if defined(ERHE_SPIRV)
# include "erhe_graphics/glsl_to_spirv.hpp"
#endif
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <span>
#include <sstream>

namespace erhe::graphics {

using std::string;

auto Reloadable_shader_stages::make_prototype(Device& device) const -> Shader_stages_prototype
{
    ERHE_PROFILE_FUNCTION();
    return build_shader_stages(device, create_info);
}

Reloadable_shader_stages::Reloadable_shader_stages(Device& device, const std::string& non_functional_name)
    : create_info  {}
    , shader_stages{device, non_functional_name}
{
}

Reloadable_shader_stages::Reloadable_shader_stages(Device& graphics_device, const Shader_stages_create_info& create_info)
    : create_info  {create_info}
    , shader_stages{graphics_device, make_prototype(graphics_device)}
{
}

Reloadable_shader_stages::Reloadable_shader_stages(Device& device, Shader_stages_prototype&& prototype)
    : create_info  {prototype.create_info()}
    , shader_stages{device, std::move(prototype)}
{
}

Reloadable_shader_stages::Reloadable_shader_stages(Reloadable_shader_stages&& old) noexcept
    : create_info  {std::move(old.create_info)}
    , shader_stages{std::move(old.shader_stages)}
{
}

Reloadable_shader_stages& Reloadable_shader_stages::operator=(Reloadable_shader_stages&& old) noexcept
{
    create_info   = std::move(old.create_info);
    shader_stages = std::move(old.shader_stages);
    return *this;
}

//
//
//

Shader_stage::Shader_stage(Shader_type type, std::string_view source)
    : type  {type}
    , source{source}
{
}

Shader_stage::Shader_stage(Shader_type type, const std::filesystem::path& path)
    : type {type}
    , paths{path}
{
}

auto Shader_stage::get_description() const -> std::string
{
    std::stringstream ss;
    ss << c_str(type);
    for (const std::filesystem::path& path : paths) {
        ss << " " << path.string();
    }
    return ss.str();
}

//

Shader_stages::Shader_stages(Device& device, const std::string& failed_name)
    : m_impl{std::make_unique<Shader_stages_impl>(device, failed_name)}
{
}

Shader_stages::~Shader_stages() noexcept = default;

Shader_stages::Shader_stages(Shader_stages&&) noexcept = default;

Shader_stages& Shader_stages::operator=(Shader_stages&&) noexcept = default;

Shader_stages::Shader_stages(Device& device, Shader_stages_prototype&& prototype)
    : m_defines     {prototype.create_info().get_variant_defines()} // before the impl consumes the prototype
    , m_dependencies{prototype.get_dependencies()}
{
    m_impl = std::make_unique<Shader_stages_impl>(device, std::move(prototype));
}

auto Shader_stages::get_variant_defines() const -> const std::vector<std::pair<std::string, std::string>>&
{
    return m_defines;
}

auto Shader_stages::get_dependencies() const -> const std::vector<Shader_dependency>&
{
    return m_dependencies;
}

auto Shader_stages::name() const -> const std::string&
{
    return m_impl->name();
}

auto Shader_stages::is_valid() const -> bool
{
    return m_impl->is_valid();
}

auto Shader_stages::get_bind_group_layout() const -> const Bind_group_layout*
{
    return m_impl->get_bind_group_layout();
}

void Shader_stages::invalidate() const
{
    m_impl->invalidate();
}

auto Shader_stages::get_impl() -> Shader_stages_impl&
{
    return *m_impl.get();
}

auto Shader_stages::get_impl() const -> const Shader_stages_impl&
{
    return *m_impl.get();
}

void Shader_stages::reload(Shader_stages_prototype&& prototype) const
{
    m_defines = prototype.create_info().get_variant_defines(); // before the impl consumes the prototype
    m_dependencies = prototype.get_dependencies();
    m_impl->reload(std::move(prototype));
    ++m_reload_serial;
}

auto Shader_stages::get_reload_serial() const -> uint64_t
{
    return m_reload_serial;
}

Shader_stages_prototype::Shader_stages_prototype(Device& device, Shader_stages_create_info&& create_info)
    : m_impl{std::make_unique<Shader_stages_prototype_impl>(device, std::move(create_info))}
{
}

Shader_stages_prototype::Shader_stages_prototype(Device& device, const Shader_stages_create_info& create_info)
    : m_impl{std::make_unique<Shader_stages_prototype_impl>(device, create_info)}
{
}

Shader_stages_prototype::~Shader_stages_prototype() noexcept = default;

Shader_stages_prototype::Shader_stages_prototype(Shader_stages_prototype&&) noexcept = default;

void Shader_stages_prototype::compile_shaders() const
{
    m_impl->compile_shaders();
}

auto Shader_stages_prototype::link_program() const -> bool
{
    return m_impl->link_program();
}

auto Shader_stages_prototype::name() const -> const std::string&
{
    return m_impl->name();
}

auto Shader_stages_prototype::create_info() const -> const Shader_stages_create_info&
{
    return m_impl->create_info();
}

auto Shader_stages_prototype::is_valid() const -> bool
{
    return m_impl->is_valid();
}

auto Shader_stages_prototype::get_final_source(const Shader_stage& shader, std::optional<unsigned int> gl_name) const -> std::string
{
    return m_impl->get_final_source(shader, gl_name);
}

auto Shader_stages_prototype::get_dependencies() const -> const std::vector<Shader_dependency>&
{
    return m_impl->get_dependencies();
}

auto Shader_stages_prototype::get_impl() -> Shader_stages_prototype_impl&
{
    return *m_impl.get();
}

auto Shader_stages_prototype::get_impl() const -> const Shader_stages_prototype_impl&
{
    return *m_impl.get();
}

auto build_shader_stages(Shader_stages_prototype&& prototype) -> Shader_stages_prototype
{
    prototype.compile_shaders();
    prototype.link_program();
    return std::move(prototype);
}

auto build_shader_stages(Device& device, Shader_stages_create_info create_info) -> Shader_stages_prototype
{
    return build_shader_stages(Shader_stages_prototype{device, std::move(create_info)});
}

auto Portable_program_source::get_hash() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
#if defined(ERHE_SPIRV)
    hasher.update_u64_le(get_portable_compile_settings_hash());
#endif
    for (const Stage& stage : stages) {
        hasher.update_u64_le(static_cast<std::uint64_t>(stage.type));
        hasher.update_u64_le(stage.source.size());
        hasher.update(std::as_bytes(std::span<const char>{stage.source.data(), stage.source.size()}));
    }
    return hasher.finish();
}

auto uses_stage_modules(Device& device) -> bool
{
#if defined(ERHE_GRAPHICS_API_VULKAN)
    return
        (device.get_info().vulkan_api_version >= vulkan_version_1_3) && // portable modules are SPIR-V 1.6
        (device.get_shader_variant_report() == nullptr);                // a recording needs the sources of every stage
#else
    static_cast<void>(device); // Metal maps its bindings by the names the modules lack
    return false;
#endif
}

#if !defined(ERHE_SPIRV)
auto compile_portable_program(Device&, const Portable_program_source&) -> std::vector<Shader_stage_module>
{
    return {};
}
#endif

} // namespace erhe::graphics
