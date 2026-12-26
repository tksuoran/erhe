#pragma once

#include "erhe_graphics/shader_dependency.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/gl/gl_objects.hpp"
#if defined(ERHE_SPIRV)
#include "erhe_graphics/glsl_to_spirv.hpp"
#endif

#include <filesystem>
#include <map>
#include <string>

namespace erhe::graphics {

class Device;
class Gl_shader;

// NOTE: There is no Shader_stages_prototype (non-impl)
class Shader_stages_prototype_impl final
{
public:
    Shader_stages_prototype_impl (Device& device, Shader_stages_create_info&& create_info);
    Shader_stages_prototype_impl (Device& device, const Shader_stages_create_info& create_info);
    ~Shader_stages_prototype_impl() noexcept = default;
    Shader_stages_prototype_impl (const Shader_stages_prototype_impl&) = delete;
    void operator=               (const Shader_stages_prototype_impl&) = delete;
    Shader_stages_prototype_impl (Shader_stages_prototype_impl&&) = default;

    [[nodiscard]] auto name       () const -> const std::string&;
    [[nodiscard]] auto create_info() const -> const Shader_stages_create_info&;
    [[nodiscard]] auto is_valid   () -> bool;

    void compile_shaders();
    auto link_program   () -> bool;
    void dump_reflection() const;

    [[nodiscard]] auto get_final_source(const Shader_stage& shader, std::optional<unsigned int> gl_name) -> std::string;
    [[nodiscard]] auto get_dependencies() -> std::vector<Shader_dependency>&;

private:
    void post_link();

    [[nodiscard]] auto compile     (const Shader_stage& shader) -> Gl_shader;
    [[nodiscard]] auto post_compile(const Shader_stage& shader, Gl_shader& gl_shader) -> bool;

    static constexpr int state_init                       = 0;
    static constexpr int state_shader_compilation_started = 1;
    static constexpr int state_program_link_started       = 2;
    static constexpr int state_ready                      = 3;
    static constexpr int state_fail                       = 4;

    friend class Shader_stages_impl;
    friend class Reloadable_shader_stages;

    Device&                                             m_device;
    Gl_program                                          m_handle;
    Shader_stages_create_info                           m_create_info;
    std::vector<Gl_shader>                              m_prelink_shaders;
    int                                                 m_state{state_init};
    Shader_resource                                     m_default_uniform_block;
    std::map<std::string, Shader_resource, std::less<>> m_resources;
    std::map<unsigned int, std::string>                 m_final_sources;
    std::vector<Shader_dependency>                      m_dependencies;
    Gl_publication_sync                                 m_publication_sync; // set when linked on a worker context
#if defined(ERHE_SPIRV)
    Glslang_shader_stages                               m_glslang_shader_stages;
#endif
};

class Shader_stages_impl
{
public:
    Shader_stages_impl(Device& device, Shader_stages_prototype&& prototype);
    Shader_stages_impl(Device& device, const std::string& non_functional_name);
    Shader_stages_impl(Shader_stages_impl&& old) noexcept;
    Shader_stages_impl& operator=(Shader_stages_impl&& old) noexcept;

    // Reloads program by consuming prototype
    void reload    (Shader_stages_prototype&& prototype);
    void invalidate();
    [[nodiscard]] auto name                () const -> const std::string&;
    [[nodiscard]] auto gl_name             () const -> unsigned int;
    [[nodiscard]] auto is_valid            () const -> bool;
    [[nodiscard]] auto get_bind_group_layout() const -> const Bind_group_layout*;

    // Consumer half of the publication of a program linked on a worker context
    // (doc/erhe/gl_worker_thread_contexts.md); a no-op once consumed or for main-built programs.
    void wait_publication() const;

private:
    void publish_if_worker();

    Device&                     m_device;
    Gl_program                  m_handle;
    std::string                 m_name;
    bool                        m_is_valid{false};
    std::vector<Gl_shader>      m_attached_shaders;
    mutable Gl_publication_sync m_publication_sync; // mutable: consumed through const Shader_stages&
};

class Shader_stages_impl_hash
{
public:
    [[nodiscard]] auto operator()(const Shader_stages_impl& shader_stages) const noexcept -> std::size_t
    {
        return static_cast<std::size_t>(shader_stages.gl_name());
    }
};

[[nodiscard]] auto operator==(const Shader_stages_impl& lhs, const Shader_stages_impl& rhs) noexcept -> bool;
[[nodiscard]] auto operator!=(const Shader_stages_impl& lhs, const Shader_stages_impl& rhs) noexcept -> bool;

class Shader_stages_tracker;

// RAII guard that temporarily binds a program and restores the
// previously-bound program on destruction, keeping the
// Shader_stages_tracker cache in sync with real GL state. Use this
// for setup code that needs to glUseProgram a program for non-render
// purposes (e.g. setting sampler uniforms after link_program on
// GLSL < 4.30) so the cache that backs
// Render_command_encoder::set_render_pipeline does not desynchronize
// from GL.
class Program_binding_guard final
{
public:
    Program_binding_guard(Shader_stages_tracker& tracker, unsigned int program);
    ~Program_binding_guard() noexcept;
    Program_binding_guard(const Program_binding_guard&)            = delete;
    Program_binding_guard& operator=(const Program_binding_guard&) = delete;
    Program_binding_guard(Program_binding_guard&& other) noexcept;
    void operator=(Program_binding_guard&&)                        = delete;

private:
    Shader_stages_tracker* m_tracker;
    unsigned int           m_saved_program;
};

class Shader_stages_tracker
{
public:
    void reset  ();
    void execute(const Shader_stages* state);
    [[nodiscard]] auto get_draw_id_uniform_location() const -> int;

    // Save the currently-bound program, glUseProgram(program), and
    // return a guard that restores the saved program on destruction.
    [[nodiscard]] auto push_program(unsigned int program) -> Program_binding_guard;

    // Diagnostic accessor for the cached "currently-bound program"
    // value. Lets debug code compare the tracker's belief against
    // glGet(GL_CURRENT_PROGRAM) without exposing the raw member.
    [[nodiscard]] auto cached_program_for_diagnostic() const -> unsigned int { return m_last; }

    friend class Program_binding_guard;

private:
    unsigned int m_last{0};
};

} // namespace erhe::graphics
