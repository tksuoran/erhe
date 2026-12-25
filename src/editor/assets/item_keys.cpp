#include "assets/item_keys.hpp"
#include "json_read.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_asset_store/item_kind.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_gltf/gltf_fastgltf.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>
#include <simdjson.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <system_error>

namespace editor {

namespace {

[[nodiscard]] auto read_u32_le(std::span<const std::byte> bytes, const std::size_t offset) -> std::uint32_t
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value |= (static_cast<std::uint32_t>(bytes[offset + i]) << (8u * i));
    }
    return value;
}

// The JSON text of a GLB (its first chunk) or of a glTF JSON document.
[[nodiscard]] auto get_gltf_json_text(std::span<const std::byte> document) -> std::optional<std::string_view>
{
    constexpr std::uint32_t glb_magic      = 0x46546c67u; // "glTF"
    constexpr std::uint32_t json_chunk_tag = 0x4e4f534au; // "JSON"
    if ((document.size() >= 12) && (read_u32_le(document, 0) == glb_magic)) {
        if (document.size() < 20) {
            return std::nullopt;
        }
        const std::uint32_t chunk_length = read_u32_le(document, 12);
        const std::uint32_t chunk_type   = read_u32_le(document, 16);
        if ((chunk_type != json_chunk_tag) || ((static_cast<std::size_t>(chunk_length) + 20u) > document.size())) {
            return std::nullopt;
        }
        return std::string_view{reinterpret_cast<const char*>(document.data() + 20), chunk_length};
    }
    return std::string_view{reinterpret_cast<const char*>(document.data()), document.size()};
}

} // anonymous namespace

auto make_item_uri(const erhe::asset_store::Key& key) -> std::string
{
    return std::string{c_item_uri_prefix} + key.to_hex();
}

auto parse_item_uri(const std::string_view uri) -> std::optional<erhe::asset_store::Key>
{
    if (!uri.starts_with(c_item_uri_prefix)) {
        return std::nullopt;
    }
    const std::string_view hex = uri.substr(c_item_uri_prefix.size());
    if (hex.size() != (2 * erhe::asset_store::Key::byte_count)) {
        return std::nullopt;
    }
    return erhe::asset_store::Key::from_hex(hex);
}

auto to_key(const erhe::hash::Content_hash& content_hash) -> erhe::asset_store::Key
{
    static_assert(erhe::hash::Content_hash::byte_count == erhe::asset_store::Key::byte_count);
    erhe::asset_store::Key key{};
    key.bytes = content_hash.bytes;
    return key;
}

auto compute_soup_content_hash(const erhe::primitive::Triangle_soup& soup) -> erhe::asset_store::Key
{
    return to_key(erhe::primitive::compute_triangle_soup_content_hash(soup));
}

auto make_shape_local_mesh_key(
    const Local_mesh_source                             source,
    const erhe::hash::Content_hash&                     content_hash,
    const std::optional<erhe::primitive::Lod_settings>& lod_settings,
    const std::string_view                              stamp
) -> erhe::asset_store::Key
{
    return make_local_mesh_key(Local_mesh_key_inputs{
        .source           = source,
        .content_hash     = to_key(content_hash),
        .lod_settings     = lod_settings,
        .optimize_options = erhe::primitive::Mesh_optimize_options{},
        .stamp            = std::string{stamp}
    });
}

auto make_local_mesh_key(const Local_mesh_key_inputs& inputs) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::local_mesh};
    builder.add_code_version(c_local_mesh_code_version);
    builder.add_format_stamp(inputs.stamp);
    builder.add_content_hash(inputs.content_hash);
    // A soup key carries no source field.
    if (inputs.source == Local_mesh_source::derived_triangles) {
        builder.add_uint_setting("source.derived_triangles", 1u);
    }
    const erhe::primitive::Mesh_optimize_options& optimize = inputs.optimize_options;
    builder.add_uint_setting ("optimize.weld",               optimize.weld         ? 1u : 0u);
    builder.add_uint_setting ("optimize.vertex_cache",       optimize.vertex_cache ? 1u : 0u);
    builder.add_uint_setting ("optimize.overdraw",           optimize.overdraw     ? 1u : 0u);
    builder.add_uint_setting ("optimize.vertex_fetch",       optimize.vertex_fetch ? 1u : 0u);
    builder.add_float_setting("optimize.overdraw_threshold", optimize.overdraw_threshold);
    if (!inputs.lod_settings.has_value()) {
        builder.add_uint_setting("lod", 0u);
        return builder.finish();
    }
    const erhe::primitive::Lod_settings& lod = inputs.lod_settings.value();
    builder.add_uint_setting ("lod",                    1u);
    builder.add_uint_setting ("lod.level_count",        lod.level_count);
    builder.add_float_setting("lod.ratio",              lod.ratio);
    builder.add_uint_setting ("lod.attributes",         static_cast<std::uint64_t>(lod.attributes));
    builder.add_float_setting("lod.normal_weight",      lod.normal_weight);
    builder.add_float_setting("lod.color_weight",       lod.color_weight);
    builder.add_uint_setting ("lod.border",             static_cast<std::uint64_t>(lod.border));
    builder.add_uint_setting ("lod.seams",              static_cast<std::uint64_t>(lod.seams));
    builder.add_uint_setting ("lod.fallback",           static_cast<std::uint64_t>(lod.fallback));
    builder.add_float_setting("lod.normal_merge_angle", lod.normal_merge_angle);
    return builder.finish();
}

// glibc's %a on every platform (MSVC's %a pads the mantissa): sign, "0x",
// shortest exact hex.
[[nodiscard]] auto format_hexfloat(const double value) -> std::string
{
    std::array<char, 32> buffer{};
    const std::to_chars_result result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::hex);
    ERHE_VERIFY(result.ec == std::errc{});
    std::string text;
    const char* digits = buffer.data();
    if (*digits == '-') {
        text.push_back('-');
        ++digits;
    }
    if ((*digits != 'i') && (*digits != 'n')) { // inf and nan as glibc writes them
        text.append("0x");
    }
    text.append(digits, static_cast<std::size_t>(result.ptr - digits));
    return text;
}

auto format_transform_hexfloat(const glm::mat4& transform) -> std::string
{
    std::string text;
    text.reserve(16 * 16);
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!text.empty()) {
                text.push_back(' ');
            }
            text += format_hexfloat(static_cast<double>(transform[column][row]));
        }
    }
    return text;
}

auto make_world_mesh_key(const World_mesh_key_inputs& inputs) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::world_mesh};
    builder.add_code_version(c_world_mesh_code_version);
    builder.add_format_stamp(inputs.stamp);
    builder.add_key(inputs.local_mesh_key);
    builder.add_text_setting("world_from_node", format_transform_hexfloat(inputs.world_from_node));
    if (inputs.piece_extent > 0.0f) {
        builder.add_text_setting("piece_extent", format_hexfloat(static_cast<double>(inputs.piece_extent)));
    }
    return builder.finish();
}

auto make_local_mesh_stamp(const std::string_view vertex_layout_signature) -> std::string
{
    const erhe::asset_store::Key layout_hash = erhe::asset_store::Content_hasher::hash(
        std::as_bytes(std::span<const char>{vertex_layout_signature.data(), vertex_layout_signature.size()})
    );
    return "layout=" + layout_hash.to_hex();
}

auto make_raytrace_bvh_stamp(const std::string_view bvh_backend, const std::string_view bvh_library) -> std::string
{
    return "bvh=" + std::string{bvh_backend} + "/" + std::string{bvh_library};
}

auto make_raytrace_bvh_key(const erhe::asset_store::Key& mesh_key, const std::string_view stamp) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::raytrace_bvh};
    builder.add_code_version(c_raytrace_bvh_code_version);
    builder.add_format_stamp(stamp);
    builder.add_key(mesh_key);
    return builder.finish();
}

auto make_texture_key(const Texture_key_inputs& inputs) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::texture};
    builder.add_code_version(c_texture_code_version);
    builder.add_format_stamp(inputs.stamp);
    if (inputs.source == Texture_item_source::basis_texture_item) {
        builder.add_key(inputs.content_hash);
    } else {
        builder.add_content_hash(inputs.content_hash);
    }
    // A Basis Universal source's key carries no texture_encoding field (the keys of D8 step 6b).
    if (inputs.source == Texture_item_source::source_bytes) {
        builder.add_text_setting("texture_encoding", "source");
        return builder.finish();
    }
    if (inputs.source == Texture_item_source::basis_texture_item) {
        builder.add_text_setting("texture_encoding", "target");
    }
    if (inputs.source == Texture_item_source::graph_bake) {
        builder.add_text_setting("source",       "graph_bake");
        builder.add_text_setting("block_format", erhe::dataformat::c_str(inputs.block_format));
        builder.add_uint_setting("width",        inputs.width);
        builder.add_uint_setting("height",       inputs.height);
        builder.add_uint_setting("level_count",  inputs.level_count);
        builder.add_uint_setting("recipe",       inputs.recipe);
        builder.add_uint_setting("encoder",      static_cast<std::uint64_t>(inputs.encoder));
        make_bake_mip_key(builder, inputs.mip_filter, inputs.mip_lobes, inputs.mip_kaiser_alpha);
    }
    builder.add_text_setting("transfer_function", erhe::graphics::c_str(inputs.transfer_function));
    builder.add_text_setting("normal_encoding",   erhe::graphics::c_str(inputs.normal_encoding));
    builder.add_uint_setting("supercompression",  static_cast<std::uint64_t>(inputs.supercompression));
    return builder.finish();
}

auto make_graph_bake_key(const erhe::hash::Content_hash& bake_key) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::graph_bake};
    builder.add_code_version(c_graph_bake_code_version);
    builder.add_content_hash(to_key(bake_key));
    return builder.finish();
}

void make_bake_mip_key(erhe::asset_store::Key_builder& builder, const erhe::graphics::Mip_filter filter, const float lobes, const float kaiser_alpha)
{
    const bool reads_lobes = (filter == erhe::graphics::Mip_filter::lanczos) || (filter == erhe::graphics::Mip_filter::kaiser);
    const bool reads_alpha = (filter == erhe::graphics::Mip_filter::kaiser);
    builder.add_uint_setting ("mip_filter",       static_cast<std::uint64_t>(filter));
    builder.add_float_setting("mip_lobes",        reads_lobes ? static_cast<double>(lobes) : 0.0);
    builder.add_float_setting("mip_kaiser_alpha", reads_alpha ? static_cast<double>(kaiser_alpha) : 0.0);
}

auto make_graph_bake_block_key(const Graph_bake_block_key_inputs& inputs) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::graph_bake};
    builder.add_code_version(c_graph_bake_code_version);
    builder.add_content_hash(to_key(inputs.bake_key));
    builder.add_text_setting("block_format",   erhe::dataformat::c_str(inputs.block_format));
    builder.add_text_setting("slot",           inputs.slot);
    builder.add_uint_setting("first_channel",  inputs.first_channel);
    builder.add_uint_setting("second_channel", inputs.second_channel);
    builder.add_uint_setting("recipe",         inputs.recipe);
    builder.add_uint_setting("encoder",        static_cast<std::uint64_t>(inputs.encoder));
    make_bake_mip_key(builder, inputs.mip_filter, inputs.mip_lobes, inputs.mip_kaiser_alpha);
    if (inputs.variance.has_value()) {
        builder.add_text_setting ("variance_normal",       inputs.variance->normal_key.to_hex());
        builder.add_float_setting("variance_normal_scale", static_cast<double>(inputs.variance->normal_scale));
        builder.add_float_setting("variance_strength",     static_cast<double>(inputs.variance->strength));
    }
    return builder.finish();
}

auto make_texture_stamp(const erhe::graphics::Ktx2_block_target block_target) -> std::string
{
    return (block_target == erhe::graphics::Ktx2_block_target::bc) ? "ktx2;blocks=bc" : "ktx2;blocks=astc_4x4";
}

auto make_source_texture_stamp() -> std::string
{
    return "source";
}

auto make_basis_texture_key(const Basis_texture_key_inputs& inputs) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::basis_texture};
    builder.add_code_version(c_basis_texture_code_version);
    builder.add_format_stamp(inputs.stamp);
    builder.add_content_hash(inputs.content_hash);
    const erhe::graphics::Texture_properties& properties = inputs.properties;
    builder.add_text_setting("transfer_function", erhe::graphics::c_str(properties.transfer_function));
    builder.add_text_setting("normal_encoding",   erhe::graphics::c_str(properties.normal_encoding));
    builder.add_uint_setting("generate_mipmaps",  properties.generate_mipmaps ? 1u : 0u);
    builder.add_text_setting("wrap_u",            erhe::graphics::c_str_wrap(properties.wrap_u));
    builder.add_text_setting("wrap_v",            erhe::graphics::c_str_wrap(properties.wrap_v));
    // What encode_image_to_basis_ktx2() fixes beside the settings: UASTC LDR 4x4,
    // premultiplied alpha, basisu's default mip filter.
    builder.add_text_setting("format",            "uastc_ldr_4x4");
    builder.add_text_setting("alpha",             "premultiplied");
    builder.add_text_setting("mip_filter",        "kaiser");
    builder.add_uint_setting("uastc_level",       inputs.settings.uastc_level);
    builder.add_int_setting ("zstd_level",        inputs.settings.zstd_level);
    return builder.finish();
}

auto make_basis_texture_stamp(const std::string_view encoder_version) -> std::string
{
    return "ktx2;basis=uastc_ldr_4x4;basisu=" + std::string{encoder_version};
}

auto make_vertex_layout_signature(const erhe::gltf::Gltf_gpu_vertex_formats* const formats) -> std::string
{
    if (formats == nullptr) {
        return "none";
    }
    const auto signature = [](const erhe::dataformat::Vertex_format* format) -> std::string {
        return (format != nullptr) ? erhe::dataformat::get_vertex_format_signature(*format) : std::string{"-"};
    };
    return
        "base=" + signature(formats->base) +
        ";base_skinned=" + signature(formats->base_skinned) +
        ";optimized=" + signature(formats->optimized) +
        ";optimized_skinned=" + signature(formats->optimized_skinned) +
        ";index=" + std::string{erhe::dataformat::c_str(formats->index_type)} +
        ";encoding=" + std::to_string(formats->encoding_version);
}

auto c_str(const Scene_item_textures textures) -> const char*
{
    switch (textures) {
        case Scene_item_textures::source:   return "source";
        case Scene_item_textures::astc_4x4: return "astc_4x4";
        case Scene_item_textures::bc:       return "bc";
        default:                            return "?";
    }
}

auto make_scene_item_stamp(const Scene_item_textures textures) -> std::string
{
    return std::string{"glb;textures="} + c_str(textures);
}

auto make_scene_item_key(const std::string_view target, const std::string_view stamp, const std::span<const std::byte> scene_item) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::scene};
    builder.add_code_version(c_scene_item_code_version);
    builder.add_format_stamp(stamp);
    builder.add_text_setting("target", target);
    builder.add_content_hash(erhe::asset_store::Content_hasher::hash(scene_item));
    return builder.finish();
}

auto make_pvs_stamp() -> std::string
{
    return "erhe_pvs=" + std::to_string(erhe::scene::Pvs_header::current_version);
}

auto make_pvs_key(const std::string_view stamp, const std::string_view meta, const std::span<const std::byte> payload) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::pvs};
    builder.add_code_version(c_pvs_code_version);
    builder.add_format_stamp(stamp);
    // The bake's wall-clock time is no key input: an equal bake finds its item.
    nlohmann::json meta_json = parse_json(meta);
    if (meta_json.is_object() && meta_json.contains("extension") && meta_json["extension"].contains("bake") && meta_json["extension"]["bake"].is_object()) {
        meta_json["extension"]["bake"].erase("duration_seconds");
    }
    const std::string key_meta = meta_json.is_discarded() ? std::string{meta} : meta_json.dump();
    builder.add_content_hash(erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span<const char>{key_meta.data(), key_meta.size()})));
    builder.add_content_hash(erhe::asset_store::Content_hasher::hash(payload));
    return builder.finish();
}

auto make_navigation_mesh_key(const std::string_view stamp, const std::span<const std::byte> payload) -> erhe::asset_store::Key
{
    erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::navigation_mesh};
    builder.add_code_version(c_navigation_mesh_code_version);
    builder.add_format_stamp(stamp);
    builder.add_content_hash(erhe::asset_store::Content_hasher::hash(payload));
    return builder.finish();
}

auto get_recorded_key(const erhe::asset_store::Asset_store& store, const std::string_view record) -> std::optional<erhe::asset_store::Key>
{
    const std::optional<std::string> value = store.get_record(record);
    if (!value.has_value() || value->empty()) {
        return std::nullopt;
    }
    return erhe::asset_store::Key::from_hex(value.value());
}

auto collect_scene_item_keys(const std::span<const std::byte> scene_item) -> std::optional<std::vector<erhe::asset_store::Key>>
{
    const std::optional<std::string_view> json_text = get_gltf_json_text(scene_item);
    if (!json_text.has_value()) {
        return std::nullopt;
    }
    // simdjson: the Scene item JSON is many MB, read before every prepared run.
    simdjson::dom::parser  parser;
    simdjson::dom::element document;
    if (parser.parse(json_text->data(), json_text->size()).get(document) != simdjson::SUCCESS) {
        return std::nullopt;
    }
    simdjson::dom::object root;
    if (document.get_object().get(root) != simdjson::SUCCESS) {
        return std::nullopt;
    }
    std::vector<erhe::asset_store::Key> keys;
    simdjson::dom::array buffers;
    if (root.at_key("buffers").get_array().get(buffers) == simdjson::SUCCESS) {
        for (const simdjson::dom::element buffer : buffers) {
            std::string_view uri;
            if (buffer.at_key("uri").get_string().get(uri) != simdjson::SUCCESS) {
                continue;
            }
            const std::optional<erhe::asset_store::Key> key = parse_item_uri(uri);
            if (key.has_value()) {
                keys.push_back(key.value());
            }
        }
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    return keys;
}

}
