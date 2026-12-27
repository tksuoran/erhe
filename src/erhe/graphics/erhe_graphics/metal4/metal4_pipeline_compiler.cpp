#include "erhe_graphics/build_statistics.hpp"
#include "erhe_graphics/metal4/metal4_pipeline_compiler.hpp"
#include "erhe_graphics/metal4/metal4_pipeline_archive_file.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/scoped_transient_object_pool.hpp"
#include "erhe_verify/verify.hpp"

#include <Metal/Metal.hpp>

#include <fmt/format.h>

#include <sys/sysctl.h>
#include <unistd.h>

#include <chrono>
#include <system_error>
#include <utility>

namespace erhe::graphics {

namespace {

constexpr std::size_t c_max_archive_generations = 8;

// kern.osversion, the OS build ("25A354"); "unknown" when unavailable.
auto get_os_build() -> std::string
{
    char        buffer[64]{};
    std::size_t size = sizeof(buffer);
    if ((sysctlbyname("kern.osversion", buffer, &size, nullptr, 0) != 0) || (size == 0)) {
        return std::string{"unknown"};
    }
    return std::string{buffer};
}

auto make_ns_string(const std::string_view text) -> NS::String*
{
    // Autoreleased; callers hold a Scoped_transient_object_pool.
    const std::string copy{text};
    return NS::String::string(copy.c_str(), NS::UTF8StringEncoding);
}

auto error_string(NS::Error* error) -> std::string
{
    if ((error == nullptr) || (error->localizedDescription() == nullptr)) {
        return std::string{"(no error)"};
    }
    return std::string{error->localizedDescription()->utf8String()};
}

auto elapsed_ms(const std::chrono::steady_clock::time_point begin) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
}

} // anonymous namespace

Pipeline_compiler::Pipeline_compiler(MTL::Device* const device, Build_statistics_accumulator& build_statistics)
    : m_build_statistics{build_statistics}
    , m_device          {device}
{
    ERHE_VERIFY(m_device != nullptr);
    Scoped_transient_object_pool object_pool{};

    m_archive_directory = std::filesystem::path{"pipeline_cache"};
    m_archive_stem      = make_metal4_pipeline_archive_stem(std::string_view{m_device->name()->utf8String()}, get_os_build());

    MTL4::PipelineDataSetSerializerDescriptor* const serializer_descriptor = MTL4::PipelineDataSetSerializerDescriptor::alloc()->init();
    serializer_descriptor->setConfiguration(MTL4::PipelineDataSetSerializerConfigurationCaptureBinaries);
    m_serializer = m_device->newPipelineDataSetSerializer(serializer_descriptor);
    serializer_descriptor->release();
    if (m_serializer == nullptr) {
        log_startup->warn("Metal 4: newPipelineDataSetSerializer failed; the pipeline archive is not written");
    }

    MTL4::CompilerDescriptor* const compiler_descriptor = MTL4::CompilerDescriptor::alloc()->init();
    compiler_descriptor->setLabel(NS::String::string("erhe", NS::UTF8StringEncoding));
    if (m_serializer != nullptr) {
        compiler_descriptor->setPipelineDataSetSerializer(m_serializer);
    }
    NS::Error* error = nullptr;
    m_compiler = m_device->newCompiler(compiler_descriptor, &error);
    compiler_descriptor->release();
    if (m_compiler == nullptr) {
        log_startup->critical("Metal 4: newCompiler failed: {}", error_string(error));
        abort();
    }

    m_options = MTL4::CompilerTaskOptions::alloc()->init();

    open_archives();
}

void Pipeline_compiler::open_archives()
{
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    const std::vector<Metal4_pipeline_archive_generation> generations = find_metal4_pipeline_archive_generations(m_archive_directory, m_archive_stem);
    std::uintmax_t total_size = 0;
    for (const Metal4_pipeline_archive_generation& generation : generations) {
        // newArchive crashes on a file that is not an archive: only an archive its manifest vouches for is opened.
        std::string reason;
        if (!check_metal4_pipeline_archive(generation.path, reason)) {
            log_startup->warn("Metal 4 pipeline archive {} ignored ({})", generation.path.string(), reason);
            continue;
        }
        NS::URL* const       url     = NS::URL::fileURLWithPath(make_ns_string(generation.path.string()));
        NS::Error*           error   = nullptr;
        MTL4::Archive* const archive = m_device->newArchive(url, &error);
        if (archive == nullptr) {
            log_startup->warn("Metal 4 pipeline archive {} ignored (not readable: {})", generation.path.string(), error_string(error));
            continue;
        }
        m_archives.push_back(archive);
        std::error_code      ec;
        const std::uintmax_t size = std::filesystem::file_size(generation.path, ec);
        total_size += ec ? 0 : size;
    }
    if (m_archives.empty()) {
        log_startup->info("Metal 4 pipeline archives {}: none, pipelines are compiled", m_archive_stem);
        return;
    }
    m_options->setLookupArchives(NS::Array::array(reinterpret_cast<const NS::Object* const*>(m_archives.data()), m_archives.size()));
    log_startup->info(
        "Metal 4 pipeline archives {}: {} generations, {} bytes loaded in {:.1f} ms",
        m_archive_stem, m_archives.size(), total_size, elapsed_ms(begin)
    );
}

Pipeline_compiler::~Pipeline_compiler() noexcept
{
    if (m_options != nullptr) {
        m_options->release();
        m_options = nullptr;
    }
    for (MTL4::Archive* const archive : m_archives) {
        archive->release();
    }
    m_archives.clear();
    if (m_compiler != nullptr) {
        m_compiler->release();
        m_compiler = nullptr;
    }
    if (m_serializer != nullptr) {
        m_serializer->release();
        m_serializer = nullptr;
    }
}

auto Pipeline_compiler::new_library(
    const std::string_view msl_source,
    const std::string_view label,
    std::string&           out_error
) -> MTL::Library*
{
    return finish_library(*start_library(msl_source, label), out_error);
}

auto Pipeline_compiler::start_library(const std::string_view msl_source, const std::string_view label) -> std::shared_ptr<Library_build>
{
    Scoped_transient_object_pool object_pool{};
    const std::shared_ptr<Library_build>        build = std::make_shared<Library_build>();
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();

    MTL4::LibraryDescriptor* const descriptor = MTL4::LibraryDescriptor::alloc()->init();
    MTL::CompileOptions*     const options    = MTL::CompileOptions::alloc()->init();
    descriptor->setSource (make_ns_string(msl_source));
    descriptor->setName   (make_ns_string(label));
    descriptor->setOptions(options);
    const MTL::NewLibraryCompletionHandlerFunction on_completed = [build, begin](MTL::Library* const library, NS::Error* const error) {
        build->complete(library, (library != nullptr) ? std::string{} : error_string(error), elapsed_ms(begin));
    };
    m_compiler->newLibrary(descriptor, on_completed);
    options->release();
    descriptor->release();
    return build;
}

auto Pipeline_compiler::finish_library(Library_build& build, std::string& out_error) -> MTL::Library*
{
    MTL::Library* const library = build.take(out_error);
    if (library != nullptr) {
        const std::lock_guard<std::mutex> lock{m_statistics_mutex};
        ++m_library_count;
        m_library_time_ms += build.get_milliseconds();
    }
    return library;
}

Library_build::~Library_build() noexcept
{
    if (m_library != nullptr) {
        m_library->release();
    }
}

void Library_build::complete(MTL::Library* const library, std::string&& error, const double milliseconds)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_library      = (library != nullptr) ? library->retain() : nullptr;
        m_error        = std::move(error);
        m_milliseconds = milliseconds;
        m_completed    = true;
    }
    m_completed_condition.notify_all();
}

auto Library_build::take(std::string& out_error) -> MTL::Library*
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_completed_condition.wait(lock, [this]() { return m_completed; });
    out_error = m_error;
    return std::exchange(m_library, nullptr);
}

auto Library_build::get_milliseconds() -> double
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_milliseconds;
}

auto Pipeline_compiler::new_function_descriptor(
    MTL::Library* const    library,
    const std::string_view function_name
) -> MTL4::LibraryFunctionDescriptor*
{
    ERHE_VERIFY(library != nullptr);
    Scoped_transient_object_pool object_pool{};
    NS::String* const name           = make_ns_string(function_name);
    NS::Array*  const function_names = library->functionNames();
    bool found = false;
    for (NS::UInteger i = 0, end = function_names->count(); i < end; ++i) {
        if (static_cast<NS::String*>(function_names->object(i))->isEqualToString(name)) {
            found = true;
            break;
        }
    }
    if (!found) {
        return nullptr;
    }
    MTL4::LibraryFunctionDescriptor* const descriptor = MTL4::LibraryFunctionDescriptor::alloc()->init();
    descriptor->setLibrary(library);
    descriptor->setName(name);
    return descriptor;
}

void Pipeline_compiler::note_pipeline(const Pipeline_source source, const double milliseconds)
{
    const std::lock_guard<std::mutex> lock{m_statistics_mutex};
    ++m_pipeline_count;
    if (source == Pipeline_source::archive) {
        ++m_archive_hit_count;
    }
    m_pipeline_time_ms += milliseconds;
}

auto Pipeline_compiler::new_render_pipeline(
    const MTL4::RenderPipelineDescriptor* const descriptor,
    std::string&                                out_error
) -> MTL::RenderPipelineState*
{
    Scoped_transient_object_pool object_pool{};
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    // The archives alone answer whether they hold the pipeline; the compiler
    // below serves it from them (lookupArchives) and so captures it.
    Pipeline_source source = Pipeline_source::compiled;
    for (MTL4::Archive* const archive : m_archives) {
        NS::Error* probe_error = nullptr;
        MTL::RenderPipelineState* const probed = archive->newRenderPipelineState(descriptor, &probe_error);
        if (probed != nullptr) {
            source = Pipeline_source::archive;
            probed->release();
            break;
        }
    }
    NS::Error* error = nullptr;
    MTL::RenderPipelineState* const pipeline = m_compiler->newRenderPipelineState(descriptor, m_options, &error);
    if (pipeline == nullptr) {
        out_error = error_string(error);
        return nullptr;
    }
    m_build_statistics.add(Build_kind::render_pipeline, 1, std::chrono::steady_clock::now() - begin);
    note_pipeline(source, elapsed_ms(begin));
    return pipeline;
}

auto Pipeline_compiler::new_compute_pipeline(
    const MTL4::ComputePipelineDescriptor* const descriptor,
    std::string&                                 out_error
) -> MTL::ComputePipelineState*
{
    Scoped_transient_object_pool object_pool{};
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    Pipeline_source source = Pipeline_source::compiled;
    for (MTL4::Archive* const archive : m_archives) {
        NS::Error* probe_error = nullptr;
        MTL::ComputePipelineState* const probed = archive->newComputePipelineState(descriptor, &probe_error);
        if (probed != nullptr) {
            source = Pipeline_source::archive;
            probed->release();
            break;
        }
    }
    NS::Error* error = nullptr;
    MTL::ComputePipelineState* const pipeline = m_compiler->newComputePipelineState(descriptor, m_options, &error);
    if (pipeline == nullptr) {
        out_error = error_string(error);
        return nullptr;
    }
    m_build_statistics.add(Build_kind::compute_pipeline, 1, std::chrono::steady_clock::now() - begin);
    note_pipeline(source, elapsed_ms(begin));
    return pipeline;
}

auto Pipeline_compiler::new_compute_pipeline_from_source(
    const std::string_view msl_source,
    const std::string_view function_name,
    const std::string_view label,
    std::string&           out_error
) -> MTL::ComputePipelineState*
{
    Scoped_transient_object_pool object_pool{};
    MTL::Library* const library = new_library(msl_source, label, out_error);
    if (library == nullptr) {
        return nullptr;
    }
    MTL4::LibraryFunctionDescriptor* const function = new_function_descriptor(library, function_name);
    library->release();
    if (function == nullptr) {
        out_error = fmt::format("function '{}' not found", function_name);
        return nullptr;
    }
    MTL4::ComputePipelineDescriptor* const descriptor = MTL4::ComputePipelineDescriptor::alloc()->init();
    descriptor->setComputeFunctionDescriptor(function);
    descriptor->setLabel(make_ns_string(label));
    MTL::ComputePipelineState* const pipeline = new_compute_pipeline(descriptor, out_error);
    descriptor->release();
    function->release();
    return pipeline;
}

void Pipeline_compiler::log_startup_summary()
{
    const std::lock_guard<std::mutex> lock{m_statistics_mutex};
    if (!m_startup_window) {
        return;
    }
    m_startup_window = false;
    log_startup->info(
        "Metal 4 pipelines at startup: {} created, {} from archive, {:.1f} ms pipeline compile; {} libraries, {:.1f} ms library compile",
        m_pipeline_count, m_archive_hit_count, m_pipeline_time_ms, m_library_count, m_library_time_ms
    );
}

void Pipeline_compiler::write_archive()
{
    if (m_serializer == nullptr) {
        return;
    }
    uint64_t pipeline_count = 0;
    uint64_t compiled_count = 0;
    {
        const std::lock_guard<std::mutex> lock{m_statistics_mutex};
        pipeline_count = m_pipeline_count;
        compiled_count = m_pipeline_count - m_archive_hit_count;
    }
    if (compiled_count == 0) {
        log_context->info("Metal 4 pipeline archives {}: hold all {} pipelines of this run, nothing written", m_archive_stem, pipeline_count);
        return;
    }
    Scoped_transient_object_pool object_pool{};
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    std::error_code ec;
    std::filesystem::create_directories(m_archive_directory, ec);
    if (ec) {
        log_context->warn("Metal 4 pipeline archive {} not written: {}", m_archive_stem, ec.message());
        return;
    }
    const std::size_t stale_count = remove_stale_metal4_pipeline_archive_temporaries(m_archive_directory, m_archive_stem);
    if (stale_count > 0) {
        log_context->info("Metal 4 pipeline archive: removed {} temporary files of interrupted writes", stale_count);
    }
    const std::filesystem::path temporary_path = m_archive_directory / fmt::format("{}.{}.tmp", m_archive_stem, static_cast<long>(getpid()));
    NS::URL* const url = NS::URL::fileURLWithPath(make_ns_string(temporary_path.string()));
    NS::Error* error = nullptr;
    if (!m_serializer->serializeAsArchiveAndFlushToURL(url, &error)) {
        log_context->warn("Metal 4 pipeline archive {} not written: {}", m_archive_stem, error_string(error));
        std::filesystem::remove(temporary_path, ec);
        return;
    }
    std::string install_error;
    const std::filesystem::path archive_path = install_metal4_pipeline_archive(temporary_path, m_archive_directory, m_archive_stem, install_error);
    if (archive_path.empty()) {
        log_context->warn("Metal 4 pipeline archive {} not written: {}", m_archive_stem, install_error);
        return;
    }
    const std::size_t    removed_count = remove_old_metal4_pipeline_archive_generations(m_archive_directory, m_archive_stem, c_max_archive_generations);
    const std::uintmax_t size          = std::filesystem::file_size(archive_path, ec);
    log_context->info(
        "Metal 4 pipeline archive {}: wrote {} bytes ({} pipeline creations this run, {} compiled; {} old generations removed) in {:.1f} ms",
        archive_path.string(), ec ? 0 : size, pipeline_count, compiled_count, removed_count, elapsed_ms(begin)
    );
}

} // namespace erhe::graphics
