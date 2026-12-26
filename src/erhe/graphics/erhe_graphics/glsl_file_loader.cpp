#include "erhe_graphics/glsl_file_loader.hpp"
#include "erhe_graphics/shader_source_cache.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <sstream>

namespace erhe::graphics {

Glsl_file_loader::Glsl_file_loader(Device& device)
    : m_device{device}
{
}

auto Glsl_file_loader::process_includes(std::size_t source_string_index, const std::string& source) -> std::string
{
    static_cast<void>(source_string_index);
    ERHE_PROFILE_FUNCTION();

    const char* head = source.c_str();

    // Text between includes is appended as whole spans: [span_start, head)
    // is source text that is not in the result yet.
    std::string sb;
    sb.reserve(source.size());
    const char* span_start = head;

    bool line_start_white_space_only = true;
    int line{1};
    for (;;) {
        char c = *head;
        if (c == 0) {
            break;
        }

        if (c == '\r' || c == '\n') {
            line += (c == '\n') ? 1 : 0;
            line_start_white_space_only = true;
            ++head;
            continue;
        }

        if (line_start_white_space_only && (c == '#')) {
            const char* include_start = head;
            const char* include_token = "#include";
            const std::size_t include_token_length = strlen(include_token);
            const int diff = strncmp(head, include_token, include_token_length);
            if (diff == 0) {
                const char* p = head + include_token_length;
                if (isspace(*p)) {
                    while (isspace(*p)) {
                        ++p;
                    }
                    // Only quoted includes are erhe's; an angle-bracket include is left to the
                    // compiler's preprocessor, which sees it only in a skipped group (PNanoVDB.h).
                    const bool open_quotation = (*p == '"');
                    if (open_quotation) {
                        ++p;
                        const char* path_start = p;
                        std::size_t path_length = 0;
                        while (
                            (*p != '\0') && 
                            (*p != '\r') && 
                            (*p != '\n') &&
                            (*p != '"') &&
                            (*p != '>')
                        ) {
                            ++p;
                            ++path_length;
                        }
                        if (*p == '"') {
                            const std::string name{path_start, path_length};

                            // Log include operation
                            if (log_glsl->should_log(spdlog::level::trace)) {
                                std::stringstream lss;
                                for (std::size_t i = 1, end = m_include_stack.size(); i < end; ++i) {
                                    lss << "    ";
                                }
                                lss << fmt::format("{} includes {}", m_include_stack.empty() ? std::string{"source string"} : m_include_stack.back().string(), name);
                                log_glsl->trace(lss.str());
                            }

                            sb.append(span_start, include_start);

                            // Place the include directive in comments
                            sb += "//";
                            for (const char* q = include_start; (*q != '\0') && (*q != '\n'); ++q) {
                                if (*q != '\r') {
                                    sb += *q;
                                }
                            }
                            sb += '\n';

                            const std::string included_source = read_include_file(name);
                            sb += included_source;
                            if (included_source.empty() || included_source.back() != '\n') {
                                sb += '\n';
                            }
                            fmt::format_to(std::back_inserter(sb), "#line {} {}\n", line, source_string_index);

                            // Drop rest of the line
                            while ((*p != '\0') && (*p != '\n')) {
                                ++p;
                            }
                            if (*p == '\n') {
                                ++p;
                            }

                            // "start" a new line after include
                            ++line;
                            line_start_white_space_only = true;
                            head = p;
                            span_start = head;
                            continue;
                        }
                    }
                }
            }
        }

        if (line_start_white_space_only && !isspace(c)) {
            line_start_white_space_only = false;
        }

        ++head;
    }
    sb.append(span_start, head);
    return sb;
}

auto Glsl_file_loader::process_string_includes(
    const std::string&                        source,
    const std::vector<std::filesystem::path>& extra_include_paths
) -> std::string
{
    ERHE_VERIFY(m_include_stack.empty());
    m_extra_include_paths = extra_include_paths;
    m_primary_dir.clear();
    return process_includes(0, source);
}

auto Glsl_file_loader::read_shader_source_file(
    const std::filesystem::path&              path,
    const std::vector<std::filesystem::path>& extra_include_paths
) -> std::string
{
    ERHE_VERIFY(m_include_stack.empty());
    m_extra_include_paths = extra_include_paths;
    if (path.empty()) {
        return {};
    }

    // The top file: the path itself, then its file name under each extra include path (as
    // Glslang_shader_stages::compile_shader does). Through the Device's source cache: every
    // variant and stage of a program reads the same few dozen files.
    std::filesystem::path resolved_path = path;
    std::optional<Shader_source> source;
    {
        ERHE_PROFILE_SCOPE("Glsl_file_loader: find and read file");
        Shader_source_cache& source_cache = m_device.get_shader_source_cache();
        source = source_cache.find_or_read(path);
        if (!source.has_value()) {
            for (const std::filesystem::path& extra : m_extra_include_paths) {
                const std::filesystem::path candidate = extra / path.filename();
                source = source_cache.find_or_read(candidate);
                if (source.has_value()) {
                    resolved_path = candidate;
                    break;
                }
            }
        }
    }
    if (!source.has_value()) {
        report_missing_file(path);
        return std::string{};
    }
    m_primary_dir = resolved_path.parent_path();
    return process_file(resolved_path, source.value());
}

auto Glsl_file_loader::read_include_file(const std::string& name) -> std::string
{
    std::optional<Shader_source> source;
    std::filesystem::path resolved_path;
    {
        ERHE_PROFILE_SCOPE("Glsl_file_loader: find and read file");
        Shader_source_cache& source_cache = m_device.get_shader_source_cache();
        resolved_path = resolve_glsl_include(
            m_primary_dir,
            m_extra_include_paths,
            std::filesystem::path{name},
            [&source_cache, &source](const std::filesystem::path& candidate) -> bool {
                source = source_cache.find_or_read(candidate);
                return source.has_value();
            }
        );
    }
    if (resolved_path.empty()) {
        report_missing_file(std::filesystem::path{name});
        return std::string{};
    }
    if (std::find(m_include_stack.begin(), m_include_stack.end(), resolved_path) != m_include_stack.end()) {
        log_glsl->warn("#include cycle for {}", resolved_path.string());
        return std::string{};
    }
    return process_file(resolved_path, source.value());
}

auto Glsl_file_loader::process_file(const std::filesystem::path& resolved_path, const Shader_source& source) -> std::string
{
    m_include_stack.push_back(resolved_path);

    const std::size_t source_string_index = 1 + m_dependencies.size();
    m_dependencies.push_back(Shader_dependency{.path = resolved_path, .write_time = source.write_time});
    const std::string processed_source = process_includes(source_string_index, source.text);
    std::string result = fmt::format("#line 1 {} // {}\n", source_string_index, resolved_path.string());
    result += processed_source;

    m_include_stack.pop_back();

    return result;
}

void Glsl_file_loader::report_missing_file(const std::filesystem::path& requested_path)
{
    // Through the device message callback (the editor shows it), not a comment in the source
    // that would fail to compile far away; the empty result lets the caller short-circuit.
    std::stringstream extras;
    for (std::size_t i = 0; i < m_extra_include_paths.size(); ++i) {
        if (i != 0) {
            extras << ", ";
        }
        extras << m_extra_include_paths[i].string();
    }
    m_device.device_message(
        Message_severity::error,
        fmt::format(
            "Could not load shader source: requested '{}', primary directory '{}', extra include paths searched: [{}]",
            requested_path.string(),
            m_primary_dir.string(),
            extras.str()
        )
    );
}

auto Glsl_file_loader::get_dependencies() const -> const std::vector<Shader_dependency>&
{
    return m_dependencies;
}

} // namespace erhe::graphics
