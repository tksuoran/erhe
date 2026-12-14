#pragma once

#include <string>

// The size, format and filter choices of the buffer node and the iteration zone.
namespace editor::texture_target_tables {

inline constexpr const char* c_size_names [] = { "128", "256", "512", "1024", "2048" };
inline constexpr int         c_size_values[] = {  128,   256,   512,   1024,   2048  };
inline constexpr int         c_size_count   = 5;

// Indexed by Texture_target_format / Texture_target_filter; the keys are the saved values.
inline constexpr const char* c_format_labels[] = { "8-bit unorm", "16-bit float", "32-bit float" };
inline constexpr const char* c_format_keys  [] = { "unorm8", "float16", "float32" };
inline constexpr int         c_format_count    = 3;
inline constexpr const char* c_filter_labels[] = { "Nearest", "Linear" };
inline constexpr const char* c_filter_keys  [] = { "nearest", "linear" };
inline constexpr int         c_filter_count    = 2;

// Indexed by Buffer_evaluation.
inline constexpr const char* c_evaluation_labels[] = { "Buffer", "Scene Default", "Faster", "Exact" };
inline constexpr const char* c_evaluation_keys  [] = { "buffer", "scene_default", "faster", "exact" };
inline constexpr int         c_evaluation_count    = 4;

// Index of key in keys, or -1.
[[nodiscard]] auto find_key(const std::string& key, const char* const* keys, int count) -> int;

} // namespace editor::texture_target_tables
