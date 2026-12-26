#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/glsl_to_spirv.hpp"
#include "erhe_graphics/glsl_format_source.hpp"
#include "erhe_graphics/glsl_includer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/shader_variant_report.hpp"
#include "erhe_graphics/spirv_cache.hpp"
#include "erhe_graphics/spirv_target.hpp"
#include "erhe_file/file.hpp"
#include "erhe_hash/hash.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_graphics/gl/gl_shader_stages.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
# include "erhe_graphics/vulkan/vulkan_device_requirements.hpp"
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

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include "glslang/Public/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"
#include <glslang/MachineIndependent/localintermediate.h>
#include <glslang/build_info.h>
#include <SPIRV/GlslangToSpv.h>
#include <SPIRV/disassemble.h>
#include <spirv-tools/libspirv.hpp>
#include <spirv-tools/optimizer.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graphics {

[[nodiscard]] auto to_glslang(const Shader_type shader_type) -> ::EShLanguage
{
    switch (shader_type) {
        case Shader_type::vertex_shader:   return EShLanguage::EShLangVertex;
        case Shader_type::fragment_shader: return EShLanguage::EShLangFragment;
        case Shader_type::geometry_shader: return EShLanguage::EShLangGeometry;
        case Shader_type::compute_shader:  return EShLanguage::EShLangCompute;
        default: {
            ERHE_FATAL("TODO");
        }
    }
}

[[nodiscard]] auto glslang_stage_name(::EShLanguage language) -> const char*
{
    switch (language) {
        case EShLanguage::EShLangVertex:   return "vertex";
        case EShLanguage::EShLangFragment: return "fragment";
        case EShLanguage::EShLangGeometry: return "geometry";
        case EShLanguage::EShLangCompute:  return "compute";
        default:                           return "unknown";
    }
}

[[nodiscard]] auto get_built_in_resources(Device& graphics_device) -> ::TBuiltInResource
{
    ::TBuiltInResource resources = *::GetDefaultResources();

    const size_t MaxFragmentUniformVectors = graphics_device.get_info().max_fragment_uniform_vectors;
    const size_t MaxVertexUniformVectors   = graphics_device.get_info().max_vertex_uniform_vectors;

    resources.maxVertexUniformVectors      = static_cast<int>(MaxVertexUniformVectors);
    resources.maxVertexUniformComponents   = static_cast<int>(MaxVertexUniformVectors * 4);
    resources.maxFragmentUniformVectors    = static_cast<int>(MaxFragmentUniformVectors);
    resources.maxFragmentUniformComponents = static_cast<int>(MaxFragmentUniformVectors * 4);
    return resources;
}

namespace {

// Every glslang setting that changes the SPIR-V produced for the same GLSL
// source lives here, at file scope, so that compile_settings_hash() below
// can fold all of them into the Spirv_cache key: a change to any of them
// changes the key, and no manual cache version tag has to be bumped.

// What portable modules are compiled for, and every module of a backend whose device has no Vulkan version.
#if defined(ERHE_GRAPHICS_API_METAL) || defined(ERHE_GRAPHICS_API_VULKAN)
constexpr Spirv_target c_default_target{};
#else
constexpr Spirv_target c_default_target{
    .client         = glslang::EShClient::EShClientOpenGL,
    .client_version = glslang::EShTargetClientVersion::EShTargetOpenGL_450,
    .spirv_version  = glslang::EShTargetLanguageVersion::EShTargetSpv_1_6,
    .tools_env      = SPV_ENV_OPENGL_4_5,
    .name           = "opengl4.5"
};
#endif

[[nodiscard]] auto get_target(const Device& device) -> Spirv_target
{
#if defined(ERHE_GRAPHICS_API_VULKAN)
    return get_vulkan_spirv_target(device.get_info().vulkan_api_version);
#else
    static_cast<void>(device);
    return c_default_target;
#endif
}

[[nodiscard]] auto get_tools_env(const std::span<const unsigned int> spirv) -> spv_target_env
{
#if defined(ERHE_GRAPHICS_API_METAL) || defined(ERHE_GRAPHICS_API_VULKAN)
    return get_vulkan_spirv_target_of_module(spirv).tools_env;
#else
    static_cast<void>(spirv);
    return c_default_target.tools_env;
#endif
}

constexpr int                                 c_env_input_version  = 100;
constexpr glslang::EShTargetLanguage          c_env_target         = glslang::EShTargetLanguage::EShTargetSpv;
constexpr int                                 c_default_version    = 100;
constexpr bool                                c_forward_compatible = true;

constexpr unsigned int c_parse_messages{
    EShMsgSpvRules             | // issue messages for SPIR-V generation
    EShMsgDebugInfo            | // save debug information
  //EShMsgBuiltinSymbolTable   | // print the builtin symbol table
    EShMsgEnhanced             | // enhanced message readability
    EShMsgDisplayErrorColumn     // Display error message column aswell as line
};

constexpr unsigned int c_link_messages{
  //EShMsgAST                  | // print the AST intermediate representation
    EShMsgSpvRules             | // issue messages for SPIR-V generation
    EShMsgDebugInfo            | // save debug information
  //EShMsgBuiltinSymbolTable   | // print the builtin symbol table
    EShMsgEnhanced             | // enhanced message readability
    EShMsgAbsolutePath         | // Output Absolute path for messages
    EShMsgDisplayErrorColumn     // Display error message column aswell as line
};

// Android builds carry no debug info; Non-semantic debug info is further
// gated per device by get_spirv_options().
#if defined(ERHE_OS_ANDROID)
constexpr bool c_spirv_debug_info = false;
#else
constexpr bool c_spirv_debug_info = true;
#endif

const glslang::SpvOptions c_spirv_options{
    .generateDebugInfo                = c_spirv_debug_info,
    .stripDebugInfo                   = false,
    .disableOptimizer                 = true,
    .optimizeSize                     = false,
    .disassemble                      = false,
    // glslang's own validation pass; the optimized modules are validated in
    // optimize_spirv() below.
    .validate                         = false,
    .emitNonSemanticShaderDebugInfo   = c_spirv_debug_info,
    .emitNonSemanticShaderDebugSource = c_spirv_debug_info,
    .compileOnly                      = false,
    .optimizerAllowExpandedIDBound    = false
};

// Field by field (not the raw struct bytes, whose padding is unspecified).
auto hash_spv_options(const glslang::SpvOptions& options, uint64_t seed) -> uint64_t
{
    seed = erhe::hash::hash(static_cast<uint8_t>(options.generateDebugInfo),                seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.stripDebugInfo),                   seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.disableOptimizer),                 seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.optimizeSize),                     seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.disassemble),                      seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.validate),                         seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.emitNonSemanticShaderDebugInfo),   seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.emitNonSemanticShaderDebugSource), seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.compileOnly),                      seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(options.optimizerAllowExpandedIDBound),    seed);
    return seed;
}

// The Spirv_cache key component for the settings above plus the linked
// glslang version (the same source compiles to different SPIR-V across
// glslang versions).
auto compute_compile_settings_hash(const glslang::SpvOptions& spirv_options, const Spirv_target& target) -> uint64_t
{
    uint64_t seed = erhe::hash::c_seed;
    seed = erhe::hash::hash(static_cast<uint64_t>(GLSLANG_VERSION_MAJOR), seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(GLSLANG_VERSION_MINOR), seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(GLSLANG_VERSION_PATCH), seed);
    seed = erhe::hash::hash(GLSLANG_VERSION_FLAVOR, std::strlen(GLSLANG_VERSION_FLAVOR), seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(target.client),         seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(target.client_version), seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(c_env_input_version),   seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(c_env_target),          seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(target.spirv_version),  seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(c_default_version),     seed);
    seed = erhe::hash::hash(static_cast<uint8_t>(c_forward_compatible),   seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(c_parse_messages),      seed);
    seed = erhe::hash::hash(static_cast<uint64_t>(c_link_messages),       seed);
    seed = hash_spv_options(spirv_options, seed);
    return seed;
}

// SPIR-V optimization (Graphics_config::spirv_optimization; doc/erhe/graphics.md
// "SPIR-V optimization"): the optimized modules are cached under their own
// key, which also folds in the SPIRV-Tools version (its performance pass
// sequence changes between releases).
auto compute_optimized_compile_settings_hash(const uint64_t compile_settings_hash) -> uint64_t
{
    const char* const spirv_tools_version = spvSoftwareVersionString();
    uint64_t seed = erhe::hash::hash(spirv_tools_version, std::strlen(spirv_tools_version), compile_settings_hash);
    seed = erhe::hash::hash(static_cast<uint8_t>(1), seed); // performance passes, interface preserved
    return seed;
}

// Non-semantic debug info makes glslang declare SPV_KHR_relaxed_extended_instruction
// in large shaders, so it is emitted only where the module's consumer accepts that
// (doc/erhe/graphics.md "SPIR-V debug info").
enum class Non_semantic_debug_info : unsigned int { off = 0, on = 1 };

[[nodiscard]] auto get_non_semantic_debug_info(const Device& device) -> Non_semantic_debug_info
{
    if (!c_spirv_debug_info) {
        return Non_semantic_debug_info::off;
    }
#if defined(ERHE_GRAPHICS_API_OPENGL)
    static_cast<void>(device);
    return Non_semantic_debug_info::on; // the GL driver compiles the GLSL; the SPIR-V only feeds reports
#else
    return device.get_info().shader_relaxed_extended_instruction ? Non_semantic_debug_info::on : Non_semantic_debug_info::off;
#endif
}

[[nodiscard]] auto get_spirv_options_for(const Non_semantic_debug_info non_semantic_debug_info) -> glslang::SpvOptions
{
    const bool emit = (non_semantic_debug_info == Non_semantic_debug_info::on);
    glslang::SpvOptions options = c_spirv_options;
    options.emitNonSemanticShaderDebugInfo   = emit;
    options.emitNonSemanticShaderDebugSource = emit;
    return options;
}

[[nodiscard]] auto get_spirv_options(const Device& device) -> glslang::SpvOptions
{
    return get_spirv_options_for(get_non_semantic_debug_info(device));
}

// Indexed by Non_semantic_debug_info and by whether the optimizer runs
using Compile_settings_hashes = std::array<std::array<uint64_t, 2>, 2>;

[[nodiscard]] auto make_compile_settings_hashes(const Spirv_target& target) -> Compile_settings_hashes
{
    const uint64_t off_hash = compute_compile_settings_hash(get_spirv_options_for(Non_semantic_debug_info::off), target);
    const uint64_t on_hash  = compute_compile_settings_hash(get_spirv_options_for(Non_semantic_debug_info::on),  target);
    return Compile_settings_hashes{{
        {{ off_hash, compute_optimized_compile_settings_hash(off_hash) }},
        {{ on_hash,  compute_optimized_compile_settings_hash(on_hash)  }}
    }};
}

[[nodiscard]] auto get_compile_settings_hash(const Device& device) -> uint64_t
{
#if defined(ERHE_GRAPHICS_API_VULKAN)
    static const std::array<Compile_settings_hashes, 3> hashes_by_version{
        make_compile_settings_hashes(get_vulkan_spirv_target(vulkan_version_1_1)),
        make_compile_settings_hashes(get_vulkan_spirv_target(vulkan_version_1_2)),
        make_compile_settings_hashes(get_vulkan_spirv_target(vulkan_version_1_3))
    };
    const uint32_t                 version = device.get_info().vulkan_api_version;
    const Compile_settings_hashes& hashes  = hashes_by_version[(version >= vulkan_version_1_3) ? 2 : (version >= vulkan_version_1_2) ? 1 : 0];
#else
    static const Compile_settings_hashes hashes = make_compile_settings_hashes(c_default_target);
#endif
    const unsigned int non_semantic = static_cast<unsigned int>(get_non_semantic_debug_info(device));
    const unsigned int optimized    = device.get_graphics_config().spirv_optimization ? 1u : 0u;
    return hashes[non_semantic][optimized];
}


// Graphics_config::spirv_cache_records (doc/erhe/graphics.md "SPIR-V cache records").
[[nodiscard]] auto use_cache_records(const Device& device) -> bool
{
    const std::string& setting = device.get_graphics_config().spirv_cache_records;
    if (setting == "on") {
        return true;
    }
    if (setting == "off") {
        return false;
    }
#if defined(ERHE_OS_ANDROID)
    return false;
#else
    return true;
#endif
}

// variants/manifest.json "tools": what produced the recorded modules.
[[nodiscard]] auto get_report_tools(const Device& device) -> Shader_variant_report_tools
{
    const Device_info& info = device.get_info();
    const char* texture_heap_path = "unknown";
    switch (info.texture_heap_path) {
        case Texture_heap_path::opengl_bindless_textures:  texture_heap_path = "opengl_bindless_textures";  break;
        case Texture_heap_path::opengl_sampler_array:      texture_heap_path = "opengl_sampler_array";      break;
        case Texture_heap_path::metal_argument_buffer:     texture_heap_path = "metal_argument_buffer";     break;
        case Texture_heap_path::vulkan_descriptor_indexing: texture_heap_path = "vulkan_descriptor_indexing"; break;
        case Texture_heap_path::vulkan_sampler_array:      texture_heap_path = "vulkan_sampler_array";      break;
    }
    return Shader_variant_report_tools{
#if defined(ERHE_GRAPHICS_API_VULKAN)
        .api                 = "vulkan",
#elif defined(ERHE_GRAPHICS_API_METAL) || defined(ERHE_GRAPHICS_API_METAL4)
        .api                 = "metal",
#elif defined(ERHE_GRAPHICS_API_OPENGL)
        .api                 = "opengl",
#else
        .api                 = "none",
#endif
        .glslang_version     = fmt::format("{}.{}.{}{}", GLSLANG_VERSION_MAJOR, GLSLANG_VERSION_MINOR, GLSLANG_VERSION_PATCH, GLSLANG_VERSION_FLAVOR),
        .spirv_tools_version = spvSoftwareVersionString(),
        .spirv_target_env    = get_target(device).name,
        .spirv_optimization  = device.get_graphics_config().spirv_optimization,
        .texture_heap_path   = texture_heap_path,
        .texture_heap_size   = info.texture_heap_size
    };
}

// Whether optimize() removes the names and source lines of a module.
enum class Debug_info : unsigned int { keep = 0, strip = 1 };

// spirv-opt's performance passes with the entry point interface preserved
// (the stages of a program are optimized one at a time, so no stage may
// drop an input or output the other side declares). Returns the optimized
// module, or nothing when the optimizer fails or its output does not
// validate; the caller then keeps the unoptimized module.
[[nodiscard]] auto optimize(const std::span<const unsigned int> spirv, const std::string_view label, const Debug_info debug_info) -> std::optional<std::vector<unsigned int>>
{
    std::string messages;
    const spvtools::MessageConsumer consumer = [&messages](
        const spv_message_level_t level,
        const char*,
        const spv_position_t&     position,
        const char*               message
    ) {
        if (level <= SPV_MSG_WARNING) {
            messages += fmt::format("  word {}: {}\n", position.index, message);
        }
    };

    const spv_target_env tools_env = get_tools_env(spirv);
    spvtools::Optimizer optimizer{tools_env};
    optimizer.SetMessageConsumer(consumer);
    if (debug_info == Debug_info::strip) {
        optimizer.RegisterPass(spvtools::CreateStripDebugInfoPass());
        optimizer.RegisterPass(spvtools::CreateStripNonSemanticInfoPass());
    }
    optimizer.RegisterPerformancePasses(true);
    spvtools::OptimizerOptions optimizer_options{};
    optimizer_options.set_run_validator(false);
    std::vector<unsigned int> optimized;
    if (!optimizer.Run(spirv.data(), spirv.size(), &optimized, optimizer_options)) {
        log_program->error("SPIR-V optimization of {} failed; using the unoptimized module:\n{}", label, messages);
        return {};
    }

    spvtools::SpirvTools tools{tools_env};
    tools.SetMessageConsumer(consumer);
    if (!tools.Validate(optimized)) {
        log_program->error("Optimized SPIR-V of {} does not validate; using the unoptimized module:\n{}", label, messages);
        return {};
    }
    return optimized;
}

[[nodiscard]] auto get_portable_spirv_options() -> glslang::SpvOptions
{
    glslang::SpvOptions options = get_spirv_options_for(Non_semantic_debug_info::off);
    options.generateDebugInfo = false;
    return options;
}

} // anonymous namespace

auto optimize_spirv(const std::span<const unsigned int> spirv, const std::string_view label) -> std::optional<std::vector<unsigned int>>
{
    return optimize(spirv, label, Debug_info::keep);
}

auto get_portable_compile_settings_hash() -> uint64_t
{
    static const uint64_t hash = erhe::hash::hash(
        static_cast<uint8_t>(Debug_info::strip),
        compute_optimized_compile_settings_hash(compute_compile_settings_hash(get_portable_spirv_options(), c_default_target))
    );
    return hash;
}

auto compile_portable_program(Device& device, const Portable_program_source& source) -> std::vector<Shader_stage_module>
{
    Spirv_cache&                     cache = device.get_spirv_cache();
    std::vector<Shader_stage_module> modules;
    const std::chrono::steady_clock::time_point lookup_begin = std::chrono::steady_clock::now();
    for (const Portable_program_source::Stage& stage : source.stages) {
        std::vector<unsigned int> cached = cache.get(stage.source, stage.type, get_portable_compile_settings_hash());
        if (cached.empty()) {
            break;
        }
        modules.push_back(Shader_stage_module{.type = stage.type, .spirv = std::move(cached)});
    }
    if (modules.size() == source.stages.size()) {
        device.get_build_statistics_accumulator().add(Build_kind::spirv_cache_hit, modules.size(), std::chrono::steady_clock::now() - lookup_begin);
        return modules;
    }
    modules.clear();
    const Scoped_build_time build_time{device.get_build_statistics_accumulator(), Build_kind::spirv_compile};

    // Before the program, which refers to them.
    std::vector<std::unique_ptr<glslang::TShader>> shaders;
    glslang::TProgram                              program;
    for (const Portable_program_source::Stage& stage : source.stages) {
        const EShLanguage  language = to_glslang(stage.type);
        glslang::TShader&  shader   = *shaders.emplace_back(std::make_unique<glslang::TShader>(language));
        const char* const  string   = stage.source.data();
        const int          length   = static_cast<int>(stage.source.size());
        shader.setStringsWithLengths(&string, &length, 1);
        shader.setEnvInput (glslang::EShSource::EShSourceGlsl, language, c_default_target.client, c_env_input_version);
        shader.setEnvClient(c_default_target.client, c_default_target.client_version);
        shader.setEnvTarget(c_env_target, c_default_target.spirv_version);
        if (!shader.parse(::GetDefaultResources(), c_default_version, c_forward_compatible, static_cast<const EShMessages>(c_parse_messages))) {
            log_glsl->warn("Portable program '{}': the {} stage does not compile:\n{}", source.name, glslang_stage_name(language), shader.getInfoLog());
            return {};
        }
        program.addShader(&shader);
    }
    if (!program.link(static_cast<const EShMessages>(c_link_messages))) {
        log_program->warn("Portable program '{}' does not link:\n{}", source.name, program.getInfoLog());
        return {};
    }
    for (const Portable_program_source::Stage& stage : source.stages) {
        const EShLanguage         language = to_glslang(stage.type);
        spv::SpvBuildLogger       logger;
        glslang::SpvOptions       options = get_portable_spirv_options();
        std::vector<unsigned int> spirv;
        GlslangToSpv(*program.getIntermediate(language), spirv, &logger, &options);
        std::optional<std::vector<unsigned int>> optimized = optimize(spirv, source.name, Debug_info::strip);
        if (!optimized.has_value()) {
            return {}; // logged
        }
        cache.put(stage.source, stage.type, get_portable_compile_settings_hash(), optimized.value());
        modules.push_back(Shader_stage_module{.type = stage.type, .spirv = std::move(optimized.value())});
    }
    return modules;
}

auto get_spirv_tools_version() -> std::string
{
    return spvSoftwareVersionString();
}

// The record stores the unoptimized module only when the cached one is the
// optimized one; the other module is recomputed (optimize_spirv() is a
// function of the unoptimized module).
auto make_report_stage(
    const Spirv_cache_record&           record,
    const std::span<const unsigned int> cached_module,
    const Shader_type                   type,
    const std::string_view              label
) -> Shader_variant_report_stage
{
    const std::vector<unsigned int> cached{cached_module.begin(), cached_module.end()};
    Shader_variant_report_stage stage{
        .type            = type,
        .main_name       = record.main_name,
        .main_source     = record.main_source,
        .preamble        = record.preamble,
        .spirv           = record.unoptimized_spirv.empty() ? cached : record.unoptimized_spirv,
        .optimized_spirv = {}
    };
    if (!record.unoptimized_spirv.empty()) {
        stage.optimized_spirv = cached;
    } else {
        std::optional<std::vector<unsigned int>> optimized = optimize_spirv(stage.spirv, label);
        if (optimized.has_value()) {
            stage.optimized_spirv = std::move(optimized.value());
        }
    }
    return stage;
}

Glslang_shader_stages::Glslang_shader_stages(Shader_stages_prototype_impl& shader_stages_prototype, Spirv_cache* cache)
    : m_shader_stages_prototype{shader_stages_prototype}
    , m_cache{cache}
{
    // Log the linked glslang version once per process so we can confirm
    // the SPIR-V we ship was produced by the version we pinned in
    // CMakeLists.txt (and not, for example, served from a stale cache
    // entry built by an earlier glslang).
    static std::once_flag logged_glslang_version;
    std::call_once(logged_glslang_version, []() {
        log_program->info(
            "glslang version: {}.{}.{}{}",
            GLSLANG_VERSION_MAJOR,
            GLSLANG_VERSION_MINOR,
            GLSLANG_VERSION_PATCH,
            GLSLANG_VERSION_FLAVOR
        );
    });
}

Glslang_shader_stages::~Glslang_shader_stages() noexcept = default;

auto Glslang_shader_stages::compile_shader(Device& device, const Shader_stage& shader) -> bool
{
    const EShLanguage language = to_glslang(shader.type);

    const Shader_stages_create_info& create_info = m_shader_stages_prototype.create_info();
    const Scoped_build_time build_time{device.get_build_statistics_accumulator(), Build_kind::spirv_compile};

    // Build the synthesized preamble by calling final_source() with both
    // the shader paths AND inline source cleared, so neither the file-loader
    // branch nor the inline-source append branch in final_source() emits
    // the shader body. Otherwise the body would end up in both the preamble
    // (served via #include) and main_source below, causing redefinition
    // errors for any top-of-shader declarations (varyings, etc.).
    std::string preamble;
    {
        Shader_stage preamble_shader = shader;
        preamble_shader.paths.clear();
        preamble_shader.source.clear();
        preamble = create_info.final_source(device, preamble_shader, nullptr, std::nullopt);
    }

    // #version must be the first non-comment line of a GLSL translation unit,
    // so it has to live at the top of the main string we hand to glslang, not
    // inside the preamble served by the includer. Split the first line off
    // the preamble; everything after it becomes the preamble body.
    std::string version_line;
    std::string preamble_body;
    {
        const std::size_t nl = preamble.find('\n');
        if (nl == std::string::npos) {
            version_line = preamble;
            preamble.clear();
        } else {
            version_line = preamble.substr(0, nl + 1);
            preamble_body = preamble.substr(nl + 1);
        }
    }

    static constexpr const char* c_preamble_include_name = "erhe_preamble.glsl";

    // Read the top-level shader file raw -- do NOT pre-expand #includes. The
    // glslang Includer resolves them during parse so each one becomes its own
    // named source string (and thus its own DebugSource with Text).
    std::string main_source;
    std::filesystem::path main_path;
    std::filesystem::path primary_dir;
    std::filesystem::file_time_type main_write_time{};
    if (!shader.paths.empty()) {
        main_path = shader.paths.front();
        // Resolve against create_info.extra_include_paths when the path
        // does not exist as-is. Matches the fallback order in
        // Glsl_file_loader::read_shader_source_file so callers that pass
        // a bare filename (e.g. Tile_renderer with "tile.vert") resolve
        // the same way on the glslang path as on the legacy load path.
        std::error_code error_code;
        if (!std::filesystem::exists(main_path, error_code)) {
            for (const std::filesystem::path& extra : create_info.extra_include_paths) {
                const std::filesystem::path candidate = extra / main_path.filename();
                if (std::filesystem::exists(candidate, error_code)) {
                    main_path = candidate;
                    break;
                }
            }
        }
        primary_dir = main_path.parent_path();
        main_write_time  = get_shader_file_write_time(main_path); // before the read
        auto file_source = erhe::file::read("Glslang_shader_stages::compile_shader", main_path);
        if (file_source.has_value()) {
            main_source = std::move(file_source.value());
        } else {
            m_last_compile_log = fmt::format("Failed to read shader source file {}", main_path.string());
            log_glsl->error("{}", m_last_compile_log);
            return false;
        }
    } else if (!shader.source.empty()) {
        main_source = shader.source;
    }

    // Track the top-level file as a monitor dependency.
    if (!main_path.empty()) {
        add_shader_dependency(
            m_shader_stages_prototype.get_dependencies(),
            Shader_dependency{.path = main_path, .write_time = main_write_time}
        );
    }

    std::string main_with_preamble;
    main_with_preamble.reserve(version_line.size() + main_source.size() + 128);
    main_with_preamble += version_line;
    main_with_preamble += "#extension GL_GOOGLE_include_directive : require\n";
    main_with_preamble += "#include \"";
    main_with_preamble += c_preamble_include_name;
    main_with_preamble += "\"\n";
    main_with_preamble += main_source;

    const std::string main_name = !main_path.empty() ? main_path.generic_string() : create_info.name;

    m_glslang_shaders[language].reset();
    m_glslang_shaders[language] = std::make_shared<glslang::TShader>(language);
    glslang::TShader& glslang_shader = *m_glslang_shaders[language].get();

    const char* const source_string = main_with_preamble.data();
    const int         source_length = static_cast<int>(main_with_preamble.size());
    const char* const source_name   = main_name.c_str();
    glslang_shader.setStringsWithLengthsAndNames(&source_string, &source_length, &source_name, 1);

    const Spirv_target target = get_target(device);
    glslang_shader.setEnvInput (glslang::EShSource::EShSourceGlsl, language, target.client, c_env_input_version);
    glslang_shader.setEnvClient(target.client, target.client_version);
    glslang_shader.setEnvTarget(c_env_target, target.spirv_version);

    if ((device.get_shader_variant_report() != nullptr) || use_cache_records(device)) {
        m_report_sources[language] = Report_source{
            .main_name     = main_name,
            .main_source   = main_with_preamble,
            .preamble      = version_line + preamble_body,
            .include_paths = {} // filled after the parse
        };
    }

    Glsl_includer includer{
        primary_dir,
        create_info.extra_include_paths,
        std::move(preamble_body),
        c_preamble_include_name,
        &m_shader_stages_prototype.get_dependencies()
    };

    const ::TBuiltInResource glslang_built_in_resources = get_built_in_resources(device);
    const bool parse_ok = glslang_shader.parse(
        &glslang_built_in_resources,
        c_default_version,
        c_forward_compatible,
        static_cast<const EShMessages>(c_parse_messages),
        includer
    );
    const char* info_log       = glslang_shader.getInfoLog();
    const char* info_debug_log = glslang_shader.getInfoDebugLog();
    if (!parse_ok) {
        const std::string formatted_source = format_source(main_with_preamble);
        // The synthesized preamble (defines + struct/interface declarations,
        // served via the virtual erhe_preamble.glsl include) is where most
        // C++-side declaration mismatches live - dump it too.
        const std::string formatted_preamble = format_source(includer.get_preamble());
        log_glsl->error(
            "glslang parse error in shader = {}\n{}\n{}\n// Synthesized preamble ({}):\n{}\n{}\n{}\n",
            main_name,
            info_log       != nullptr ? info_log       : "",
            info_debug_log != nullptr ? info_debug_log : "",
            c_preamble_include_name,
            formatted_preamble,
            formatted_source,
            info_log       != nullptr ? info_log       : ""
        );
        m_last_compile_log.clear();
        if ((info_log != nullptr) && (info_log[0] != '\0')) {
            m_last_compile_log += info_log;
        }
        if ((info_debug_log != nullptr) && (info_debug_log[0] != '\0')) {
            if (!m_last_compile_log.empty() && m_last_compile_log.back() != '\n') {
                m_last_compile_log += '\n';
            }
            m_last_compile_log += info_debug_log;
        }
        if (m_last_compile_log.empty()) {
            m_last_compile_log = fmt::format(
                "glslang parse returned false but produced no info log for shader = {}",
                main_name
            );
        }
        return false;
    } else if ((info_log != nullptr) && (info_log[0] != '\0')) {
        log_glsl->info("\n{}\n", info_log);
    }

    // A cached stage's record lists the stage's own includes: programs share cached stages.
    if (const auto report_source = m_report_sources.find(language); report_source != m_report_sources.end()) {
        report_source->second.include_paths.clear();
        for (const std::filesystem::path& path : includer.get_included()) {
            report_source->second.include_paths.push_back(path.generic_string());
        }
    }
    return true;
}

auto Glslang_shader_stages::get_last_compile_log() const -> const std::string&
{
    return m_last_compile_log;
}

auto Glslang_shader_stages::get_last_link_log() const -> const std::string&
{
    return m_last_link_log;
}

auto Glslang_shader_stages::link_program(Device& device) -> bool
{
    if (m_glslang_shaders.empty()) {
        return false;
    }

    const std::chrono::steady_clock::time_point link_begin = std::chrono::steady_clock::now();
    m_glslang_program = std::make_shared<glslang::TProgram>();

    m_active_stages.clear();
    for (const auto& shader : m_glslang_shaders) {
        m_active_stages.insert(shader.first);
        m_glslang_program->addShader(shader.second.get());
    }
    ERHE_VERIFY(!m_active_stages.empty());

    const bool link_ok = m_glslang_program->link(static_cast<const EShMessages>(c_link_messages));
    device.get_build_statistics_accumulator().add(Build_kind::spirv_compile, 0, std::chrono::steady_clock::now() - link_begin);
    const char* const info_log = m_glslang_program->getInfoLog();
    if ((info_log != nullptr) && info_log[0] != '\0') {
        log_program->info("glslang program link info log:\n{}\n", info_log);
    }
    if (!link_ok) {
        log_program->error("glslang program link failed");
        m_last_link_log = (info_log != nullptr) ? info_log : "";
        //// m_state = state_fail;
        return false;
    }

    const Shader_stages_create_info& create_info = m_shader_stages_prototype.create_info();

    // The shader variant browser records a program only when every stage was
    // compiled here, so a recording session reads no cached stages.
    Shader_variant_report* const report = device.get_shader_variant_report();
    bool report_complete = (report != nullptr);
    std::unordered_map<::EShLanguage, Shader_variant_report_stage> report_stages;

    const bool records = use_cache_records(device);
    for (::EShLanguage stage : m_active_stages) {
        const Shader_stage* stage_shader = nullptr;
        for (const Shader_stage& shader : create_info.shaders) {
            if (to_glslang(shader.type) == stage) {
                stage_shader = &shader;
                break;
            }
        }
        const std::string label = fmt::format("{} {} stage", create_info.name, glslang_stage_name(stage));

        const std::chrono::steady_clock::time_point stage_begin = std::chrono::steady_clock::now();

        // Try the cache first per stage. With records on, or while recording,
        // only an entry that carries its record is a hit.
        bool from_cache = false;
        if ((m_cache != nullptr) && (stage_shader != nullptr)) {
            const std::string cache_key = m_cache->get_key(
                m_shader_stages_prototype.get_final_source(*stage_shader, std::nullopt),
                stage_shader->type,
                get_compile_settings_hash(device)
            );
            m_cache_keys[stage] = cache_key;
            std::optional<Spirv_cache_record> record;
            bool usable = true;
            if (report != nullptr) {
                record = m_cache->get_record(cache_key);
                usable = record.has_value();
            } else if (records) {
                usable = m_cache->has_record(cache_key);
            }
            if (usable) {
                std::vector<unsigned int> cached = m_cache->get_module(cache_key);
                if (!cached.empty()) {
                    if (record.has_value()) {
                        report_stages[stage] = make_report_stage(record.value(), cached, stage_shader->type, label);
                    }
                    m_spirv_shaders[stage] = std::move(cached);
                    from_cache = true;
                }
            }
        }

        // The module before the optimizer, kept for the record when the optimized one is cached.
        std::vector<unsigned int> unoptimized_for_record;
        const auto generate = [&](const glslang::SpvOptions& options) {
            spv::SpvBuildLogger       logger;
            auto*                     intermediate  = m_glslang_program->getIntermediate(stage);
            std::vector<unsigned int> spirv_binary;
            glslang::SpvOptions       options_copy = options; // GlslangToSpv takes a non-const pointer
            GlslangToSpv(*intermediate, spirv_binary, &logger, &options_copy);
            const std::string spv_messages = logger.getAllMessages();
            if (!spv_messages.empty()) {
                log_glsl->info("SPIR_V messages::\n{}\n", spv_messages);
            }
            const bool optimize = device.get_graphics_config().spirv_optimization;
            std::optional<std::vector<unsigned int>> optimized;
            if (optimize || (report != nullptr)) {
                optimized = optimize_spirv(spirv_binary, label);
            }
            if (report != nullptr) {
                // The browser shows both modules whichever one is used.
                Report_source& source = m_report_sources[stage];
                Shader_variant_report_stage& report_stage = report_stages[stage];
                report_stage.main_name       = source.main_name;
                report_stage.main_source     = source.main_source;
                report_stage.preamble        = source.preamble;
                report_stage.spirv           = spirv_binary;
                report_stage.optimized_spirv = optimized.has_value() ? optimized.value() : std::vector<unsigned int>{};
            }
            unoptimized_for_record.clear();
            if (optimize && optimized.has_value()) {
                if (records) {
                    unoptimized_for_record = spirv_binary;
                }
                spirv_binary = std::move(optimized.value());
            }
            m_spirv_shaders[stage] = std::move(spirv_binary);
        };
        const auto store_in_cache = [&]() {
            if ((m_cache == nullptr) || (stage_shader == nullptr)) {
                return;
            }
            const std::string source = m_shader_stages_prototype.get_final_source(*stage_shader, std::nullopt);
            m_cache->put(source, stage_shader->type, get_compile_settings_hash(device), m_spirv_shaders[stage]);
            const std::string cache_key = m_cache->get_key(source, stage_shader->type, get_compile_settings_hash(device));
            m_cache_keys[stage] = cache_key;
            const auto report_source = m_report_sources.find(stage);
            if (records && (report_source != m_report_sources.end())) {
                Spirv_cache_record record{
                    .main_name         = report_source->second.main_name,
                    .main_source       = report_source->second.main_source,
                    .preamble          = report_source->second.preamble,
                    .include_paths     = {},
                    .unoptimized_spirv = unoptimized_for_record
                };
                record.include_paths = report_source->second.include_paths;
                m_cache->put_record(cache_key, record);
            }
        };

        if (!from_cache) {
            generate(get_spirv_options(device));
            store_in_cache();
        }
        device.get_build_statistics_accumulator().add(
            from_cache ? Build_kind::spirv_cache_hit : Build_kind::spirv_compile,
            1,
            std::chrono::steady_clock::now() - stage_begin
        );

        if (create_info.dump_spirv_disassembly) {
            std::ostringstream disasm;
            spv::Disassemble(disasm, m_spirv_shaders[stage]);
            log_glsl->info(
                "SPIR-V disassembly for {} {} stage:\n{}\n",
                create_info.name,
                glslang_stage_name(stage),
                disasm.str()
            );
        }
    }

    if (report_complete) {
        // The files the stages' parses included, as a recording from records
        // lists them; the prototype's dependency paths also hold every
        // #include line get_final_source() finds, inactive branches included.
        std::vector<Shader_variant_report_stage> stages;
        std::vector<std::filesystem::path>       include_paths;
        for (const Shader_stage& shader : create_info.shaders) {
            const auto i = report_stages.find(to_glslang(shader.type));
            if (i != report_stages.end()) {
                i->second.type = shader.type;
                stages.push_back(std::move(i->second));
            }
            const auto source = m_report_sources.find(to_glslang(shader.type));
            if (source != m_report_sources.end()) {
                for (const std::string& include : source->second.include_paths) {
                    const std::filesystem::path path{include};
                    if (std::find(include_paths.begin(), include_paths.end(), path) == include_paths.end()) {
                        include_paths.push_back(path);
                    }
                }
            }
        }
        report->add(create_info, stages, include_paths, get_report_tools(device));
    }
    m_report_sources.clear();

    notify_program(device);
    return true;
}

void Glslang_shader_stages::notify_program(Device& device) const
{
    const Shader_stages_create_info& create_info = m_shader_stages_prototype.create_info();
    std::vector<Shader_program_module> modules;
    modules.reserve(create_info.shaders.size());
    for (const Shader_stage& shader : create_info.shaders) {
        const auto i = m_spirv_shaders.find(to_glslang(shader.type));
        if (i != m_spirv_shaders.end()) {
            const auto key = m_cache_keys.find(to_glslang(shader.type));
            modules.push_back(Shader_program_module{
                .type      = shader.type,
                .spirv     = i->second,
                .cache_key = (key != m_cache_keys.end()) ? std::string_view{key->second} : std::string_view{}
            });
        }
    }
    device.notify_shader_program(create_info, modules);
}

auto Glslang_shader_stages::use_stage_modules(Device& device) -> bool
{
    const Shader_stages_create_info& create_info = m_shader_stages_prototype.create_info();
    if (create_info.stage_modules.empty() || !uses_stage_modules(device)) {
        return false;
    }
    ERHE_VERIFY(create_info.stage_modules.size() == create_info.shaders.size());
    for (const Shader_stage_module& module : create_info.stage_modules) {
        m_spirv_shaders[to_glslang(module.type)] = module.spirv;
    }
    notify_program(device);
    return true;
}

auto Glslang_shader_stages::try_load_all_from_cache(Device& device) -> bool
{
    if (use_stage_modules(device)) {
        return true;
    }
    if (m_cache == nullptr) {
        return false;
    }
    // With records on only entries that carry their record are hits; a
    // recording session takes the recorded stages from the records.
    Shader_variant_report* const report  = device.get_shader_variant_report();
    const bool                   records = use_cache_records(device);

    const Shader_stages_create_info& create_info = m_shader_stages_prototype.create_info();
    std::unordered_map<::EShLanguage, std::vector<unsigned int>> cached_spirv;
    std::unordered_map<::EShLanguage, std::string>               cache_keys;
    std::vector<Shader_variant_report_stage>                     report_stages;
    std::vector<std::filesystem::path>                           include_paths;

    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    for (const Shader_stage& shader : create_info.shaders) {
        const std::string source   = m_shader_stages_prototype.get_final_source(shader, std::nullopt);
        const EShLanguage language = to_glslang(shader.type);
        const std::string key      = m_cache->get_key(source, shader.type, get_compile_settings_hash(device));

        if ((records || (report != nullptr)) && !m_cache->has_record(key)) {
            return false; // compile: the entry gains its record
        }
        std::vector<unsigned int> spirv = m_cache->get_module(key);
        if (spirv.empty()) {
            return false; // Cache miss on any stage means we must compile all
        }
        if (report != nullptr) {
            const std::optional<Spirv_cache_record> record = m_cache->get_record(key);
            if (!record.has_value()) {
                return false;
            }
            report_stages.push_back(make_report_stage(record.value(), spirv, shader.type, fmt::format("{} {} stage", create_info.name, glslang_stage_name(language))));
            for (const std::string& include : record->include_paths) {
                const std::filesystem::path path{include};
                if (std::find(include_paths.begin(), include_paths.end(), path) == include_paths.end()) {
                    include_paths.push_back(path);
                }
            }
        }
        cached_spirv[language] = std::move(spirv);
        cache_keys[language]   = key;
    }

    // All stages cached
    device.get_build_statistics_accumulator().add(Build_kind::spirv_cache_hit, cached_spirv.size(), std::chrono::steady_clock::now() - begin);
    m_spirv_shaders = std::move(cached_spirv);
    m_cache_keys    = std::move(cache_keys);
    if (report != nullptr) {
        report->add(create_info, report_stages, include_paths, get_report_tools(device));
    }
    notify_program(device);
    return true;
}

auto Glslang_shader_stages::get_spirv_binary(Shader_type type) const -> std::span<const unsigned int>
{
    const EShLanguage language = to_glslang(type);
    const auto i = m_spirv_shaders.find(language);
    if (i == m_spirv_shaders.end()) {
        return {};
    }
    const unsigned int* const data = i->second.data();
    const std::size_t         size = i->second.size();
    return std::span<const unsigned int>(data, size);
}

} // namespace erhe::graphics
