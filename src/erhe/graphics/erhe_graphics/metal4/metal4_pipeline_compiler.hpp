#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace MTL  { class ComputePipelineState; }
namespace MTL  { class Device; }
namespace MTL  { class Library; }
namespace MTL  { class RenderPipelineState; }
namespace MTL4 { class Archive; }
namespace MTL4 { class Compiler; }
namespace MTL4 { class CompilerTaskOptions; }
namespace MTL4 { class ComputePipelineDescriptor; }
namespace MTL4 { class LibraryFunctionDescriptor; }
namespace MTL4 { class PipelineDataSetSerializer; }
namespace MTL4 { class RenderPipelineDescriptor; }

namespace erhe::graphics {

class Build_statistics_accumulator;

// A library the compiler compiles on a thread of its own (Pipeline_compiler::start_library()).
class Library_build final
{
public:
    Library_build() = default;
    ~Library_build() noexcept;
    Library_build (const Library_build&) = delete;
    void operator=(const Library_build&) = delete;

    void complete(MTL::Library* library, std::string&& error, double milliseconds); // on the compiler's thread

    // Waits for complete(); the caller owns the library, nullptr with out_error set on failure.
    [[nodiscard]] auto take(std::string& out_error) -> MTL::Library*;
    [[nodiscard]] auto get_milliseconds() -> double;

private:
    std::mutex              m_mutex;
    std::condition_variable m_completed_condition;
    MTL::Library*           m_library     {nullptr};
    std::string             m_error;
    double                  m_milliseconds{0.0};
    bool                    m_completed   {false};
};

// The device's MTL4::Compiler (doc/erhe/metal4_backend.md "Shaders and
// pipelines"). Every library and pipeline state of the backend is created
// here. Pipelines are compiled with the archive generations loaded at creation
// as the lookup archives, and the compiler's pipeline data set serializer
// captures every pipeline it creates (archive hits included), so
// write_archive() persists the binaries of all pipelines this run created
// (metal4_pipeline_archive_file.hpp: file names, manifest).
//
// Thread safe: MTL4::Compiler and MTL4::Archive are thread-safe protocols
// (NS_SWIFT_SENDABLE in the Metal headers), m_options is written only in
// the constructor and only read after it, and the statistics are under a
// mutex. write_archive() requires that every thread creating pipelines has
// stopped (the device destructor calls it).
//
// The callers create each distinct pipeline once: Render_pipeline and
// Compute_pipeline at construction, the encoders' per-bind paths through
// Pipeline_state_cache (metal4_pipeline_state_cache.hpp), so the creation
// count of the summary line counts distinct pipelines.
class Pipeline_compiler final
{
public:
    Pipeline_compiler(MTL::Device* device, Build_statistics_accumulator& build_statistics);
    ~Pipeline_compiler() noexcept;
    Pipeline_compiler (const Pipeline_compiler&) = delete;
    void operator=    (const Pipeline_compiler&) = delete;

    // MSL source -> library. Returns nullptr and sets out_error on failure.
    [[nodiscard]] auto new_library(
        std::string_view msl_source,
        std::string_view label,
        std::string&     out_error
    ) -> MTL::Library*;

    // new_library() in two halves: the compiler compiles between them, so one
    // thread has several libraries compile at the same time.
    [[nodiscard]] auto start_library(std::string_view msl_source, std::string_view label) -> std::shared_ptr<Library_build>;
    [[nodiscard]] auto finish_library(Library_build& build, std::string& out_error) -> MTL::Library*;

    // Retained descriptor naming a function of the library; nullptr when the
    // library has no function of that name.
    [[nodiscard]] auto new_function_descriptor(
        MTL::Library*    library,
        std::string_view function_name
    ) -> MTL4::LibraryFunctionDescriptor*;

    [[nodiscard]] auto new_render_pipeline(
        const MTL4::RenderPipelineDescriptor* descriptor,
        std::string&                          out_error
    ) -> MTL::RenderPipelineState*;

    [[nodiscard]] auto new_compute_pipeline(
        const MTL4::ComputePipelineDescriptor* descriptor,
        std::string&                           out_error
    ) -> MTL::ComputePipelineState*;

    // Raw MSL compute kernel (backend-internal kernels) -> pipeline state.
    [[nodiscard]] auto new_compute_pipeline_from_source(
        std::string_view msl_source,
        std::string_view function_name,
        std::string_view label,
        std::string&     out_error
    ) -> MTL::ComputePipelineState*;

    // Logs the startup summary line once: pipelines created, how many of
    // them an archive held, compile time.
    void log_startup_summary();

    // Serializes the captured pipelines as the next archive generation when this
    // run compiled a pipeline no archive held. Called once, at device destruction.
    void write_archive();

private:
    enum class Pipeline_source : unsigned int { compiled, archive };
    void note_pipeline(Pipeline_source source, double milliseconds);
    void open_archives();

    Build_statistics_accumulator&    m_build_statistics;
    MTL::Device*                     m_device    {nullptr};
    MTL4::PipelineDataSetSerializer* m_serializer{nullptr};
    MTL4::Compiler*                  m_compiler  {nullptr};
    std::vector<MTL4::Archive*>      m_archives; // newest generation first
    MTL4::CompilerTaskOptions*       m_options   {nullptr};
    std::filesystem::path            m_archive_directory;
    std::string                      m_archive_stem;

    std::mutex                       m_statistics_mutex;
    bool                             m_startup_window      {true};
    uint64_t                         m_pipeline_count      {0};
    uint64_t                         m_archive_hit_count   {0};
    uint64_t                         m_library_count       {0};
    double                           m_pipeline_time_ms    {0.0};
    double                           m_library_time_ms     {0.0};
};

} // namespace erhe::graphics
