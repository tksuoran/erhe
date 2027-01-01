#include "geometry_graph/graph_mesh_bake_item.hpp"
#include "json_read.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"

#include <geogram/basic/attributes.h>
#include <geogram/mesh/mesh.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <set>
#include <utility>

namespace editor {

namespace {

using erhe::asset_store::Content_hasher;
using erhe::asset_store::Item_kind;
using erhe::asset_store::Key;
using erhe::geometry::Geometry;
using erhe::geometry::Geometry_attribute_record;
using erhe::geometry::Geometry_flat_data;

constexpr unsigned int mesh_bake_version = 2;

template <typename T>
void append_buffer(std::vector<std::byte>& payload, const std::vector<T>& buffer)
{
    const std::span<const std::byte> bytes = std::as_bytes(std::span{buffer});
    payload.insert(payload.end(), bytes.begin(), bytes.end());
}

[[nodiscard]] auto count_attributes(const GEO::Mesh& mesh) -> std::size_t
{
    GEO::vector<std::string> names;
    mesh.vertices.attributes().list_attribute_names(names);
    std::size_t count = 0;
    for (const std::string& name : names) {
        if ((name != "point") && (name != "point_fp32")) {
            ++count;
        }
    }
    for (const GEO::AttributesManager* attributes : {&mesh.facets.attributes(), &mesh.facet_corners.attributes(), &mesh.edges.attributes()}) {
        attributes->list_attribute_names(names);
        count += names.size();
    }
    return count;
}

[[nodiscard]] auto encode_geometry(
    const std::shared_ptr<Geometry>& geometry,
    std::vector<std::byte>&          payload
) -> std::optional<nlohmann::json>
{
    if (!geometry) {
        return nlohmann::json(nullptr);
    }
    const GEO::Mesh& mesh = geometry->get_mesh();
    if (!mesh.vertices.single_precision() || (mesh.vertices.dimension() != 3) || (mesh.cells.nb() != 0)) {
        return {};
    }
    const Geometry_flat_data data = erhe::geometry::geometry_to_flat_data(*geometry);
    if (data.attributes.size() != count_attributes(mesh)) {
        return {};
    }
    append_buffer(payload, data.positions);
    append_buffer(payload, data.facet_vertex_counts);
    append_buffer(payload, data.facet_vertex_indices);
    append_buffer(payload, data.edge_vertex_indices);
    nlohmann::json attributes = nlohmann::json::array();
    for (const Geometry_attribute_record& record : data.attributes) {
        attributes.push_back({
            {"name", record.name},
            {"element", record.element},
            {"type", record.element_type},
            {"size", record.element_size},
            {"dimension", record.dimension}
        });
        append_buffer(payload, record.bytes);
    }
    nlohmann::json description{
        {"name", geometry->get_name()}, {"vertices", data.vertex_count}, {"facets", data.facet_count},
        {"corners", data.corner_count}, {"edges", data.edge_count}, {"attributes", std::move(attributes)}
    };
    if (!data.facet_tag_names.empty()) {
        description["facet_tags"] = data.facet_tag_names;
    }
    return description;
}

[[nodiscard]] auto read_count(const nlohmann::json& object, const char* field, std::size_t& count) -> bool
{
    const nlohmann::json::const_iterator value = object.find(field);
    if ((value == object.end()) || !value->is_number_unsigned()) {
        return false;
    }
    const std::uint64_t number = value->get<std::uint64_t>();
    if (number >= std::numeric_limits<GEO::index_t>::max()) {
        return false;
    }
    count = static_cast<std::size_t>(number);
    return true;
}

template <typename T>
[[nodiscard]] auto read_buffer(
    std::span<const std::byte>& remaining,
    const std::size_t           count,
    const std::size_t           width,
    std::vector<T>&             out
) -> bool
{
    if ((width == 0) || (count > ((remaining.size() / sizeof(T)) / width))) {
        return false;
    }
    out.resize(count * width);
    const std::size_t byte_count = out.size() * sizeof(T);
    if (byte_count > 0) {
        std::memcpy(out.data(), remaining.data(), byte_count);
    }
    remaining = remaining.subspan(byte_count);
    return true;
}

[[nodiscard]] auto get_element_count(const Geometry_flat_data& data, const std::string_view element) -> std::optional<std::size_t>
{
    if (element == "vertex") { return data.vertex_count; }
    if (element == "facet")  { return data.facet_count; }
    if (element == "corner") { return data.corner_count; }
    if (element == "edge")   { return data.edge_count; }
    return {};
}

[[nodiscard]] auto decode_attributes(
    const nlohmann::json&       attributes,
    std::span<const std::byte>& remaining,
    Geometry_flat_data&         out
) -> bool
{
    std::set<std::pair<std::string, std::string>> names;
    for (const nlohmann::json& attribute : attributes) {
        if (
            !attribute.is_object() ||
            !attribute.contains("name")    || !attribute["name"].is_string() ||
            !attribute.contains("element") || !attribute["element"].is_string() ||
            !attribute.contains("type")    || !attribute["type"].is_string()
        ) {
            return false;
        }
        Geometry_attribute_record record{
            .name         = attribute["name"].get<std::string>(),
            .element      = attribute["element"].get<std::string>(),
            .element_type = attribute["type"].get<std::string>(),
            .bytes        = {}
        };
        const std::optional<std::size_t> count = get_element_count(out, record.element);
        if (
            !count.has_value() ||
            ((record.element == "vertex") && ((record.name == "point") || (record.name == "point_fp32"))) ||
            !names.emplace(record.element, record.name).second ||
            !GEO::AttributeStore::element_type_name_is_known(record.element_type) ||
            !read_count(attribute, "size", record.element_size) ||
            !read_count(attribute, "dimension", record.dimension) ||
            (record.dimension == 0) ||
            (record.element_size == 0) ||
            (record.dimension > (std::numeric_limits<std::size_t>::max() / record.element_size))
        ) {
            return false;
        }
        const std::unique_ptr<GEO::AttributeStore> store{
            GEO::AttributeStore::create_attribute_store_by_element_type_name(record.element_type, 1)
        };
        if (
            !store ||
            (record.element_size != store->element_size()) ||
            !GEO::AttributeStore::element_by_typeid_name_is_trivially_copyable(store->element_typeid_name()) ||
            !read_buffer(remaining, *count, record.element_size * record.dimension, record.bytes)
        ) {
            return false;
        }
        record.item_count = *count;
        out.attributes.push_back(std::move(record));
    }
    return true;
}

[[nodiscard]] auto decode_geometry(
    const nlohmann::json&       description,
    std::span<const std::byte>& remaining,
    std::shared_ptr<Geometry>&  out
) -> bool
{
    if (description.is_null()) {
        return true;
    }
    Geometry_flat_data data;
    if (
        !description.is_object() ||
        !description.contains("name") || !description["name"].is_string() ||
        !description.contains("attributes") || !description["attributes"].is_array() ||
        !read_count(description, "vertices", data.vertex_count) ||
        !read_count(description, "facets", data.facet_count) ||
        !read_count(description, "corners", data.corner_count) ||
        !read_count(description, "edges", data.edge_count) ||
        !read_buffer(remaining, data.vertex_count, 3, data.positions) ||
        !read_buffer(remaining, data.facet_count, 1, data.facet_vertex_counts) ||
        !read_buffer(remaining, data.corner_count, 1, data.facet_vertex_indices) ||
        !read_buffer(remaining, data.edge_count, 2, data.edge_vertex_indices) ||
        !decode_attributes(description["attributes"], remaining, data)
    ) {
        return false;
    }
    if (const nlohmann::json::const_iterator facet_tags = description.find("facet_tags"); facet_tags != description.end()) {
        if (!facet_tags->is_array() || !std::ranges::all_of(*facet_tags, [](const nlohmann::json& name) -> bool { return name.is_string(); })) {
            return false;
        }
        data.facet_tag_names = facet_tags->get<std::vector<std::string>>();
    }
    const std::shared_ptr<Geometry> geometry = std::make_shared<Geometry>(description["name"].get<std::string>());
    if (!erhe::geometry::geometry_from_flat_data(data, *geometry) || !geometry->restore_edge_connectivity()) {
        return false;
    }
    geometry->update_connectivity();
    out = geometry;
    return true;
}

[[nodiscard]] auto read_normal_style(const nlohmann::json& description, const char* const key, erhe::primitive::Normal_style& out) -> bool
{
    if (!description.contains(key) || !description[key].is_number_unsigned() || (description[key] > static_cast<unsigned int>(erhe::primitive::Normal_style::point_normals))) {
        return false;
    }
    out = static_cast<erhe::primitive::Normal_style>(description[key].get<unsigned int>());
    return true;
}

} // namespace

auto encode_graph_mesh_bake(const Graph_mesh_bake_geometry& bake) -> std::optional<Graph_mesh_bake_item>
{
    if (std::endian::native != std::endian::little) {
        return {};
    }
    Graph_mesh_bake_item item;
    const std::optional<nlohmann::json> geometry = encode_geometry(bake.geometry, item.payload);
    const std::optional<nlohmann::json> ghost = encode_geometry(bake.ghost_geometry, item.payload);
    if (!geometry.has_value() || !ghost.has_value()) {
        return {};
    }
    item.meta = nlohmann::json{
        {"version", mesh_bake_version}, {"geometry", *geometry}, {"ghost", *ghost},
        {"normal_style", static_cast<unsigned int>(bake.normal_style)}, {"ghost_normal_style", static_cast<unsigned int>(bake.ghost_normal_style)},
        {"payload_hash", Content_hasher::hash(item.payload).to_hex()}
    }.dump();
    return item;
}

auto decode_graph_mesh_bake(const std::string_view meta, const std::span<const std::byte> payload)
    -> std::optional<Graph_mesh_bake_geometry>
{
    if (std::endian::native != std::endian::little) {
        return {};
    }
    const nlohmann::json     description = parse_json(meta);
    Graph_mesh_bake_geometry bake;
    if (
        !description.is_object() ||
        !description.contains("version") || (description["version"] != mesh_bake_version) ||
        !description.contains("geometry") || !description.contains("ghost") ||
        !description.contains("payload_hash") ||
        !read_normal_style(description, "normal_style", bake.normal_style) ||
        !read_normal_style(description, "ghost_normal_style", bake.ghost_normal_style) ||
        (description["payload_hash"] != Content_hasher::hash(payload).to_hex())
    ) {
        return {};
    }
    std::span<const std::byte> remaining = payload;
    if (
        !decode_geometry(description["geometry"], remaining, bake.geometry) ||
        !decode_geometry(description["ghost"], remaining, bake.ghost_geometry) ||
        !remaining.empty()
    ) {
        return {};
    }
    return bake;
}

auto put_graph_mesh_bake(
    erhe::asset_store::Asset_store& store,
    const Key&                     key,
    const Graph_mesh_bake_item&    item
) -> bool
{
    return store.put(erhe::asset_store::Item_data{
        .key     = key,
        .kind    = Item_kind::graph_mesh_bake,
        .meta    = item.meta,
        .payload = item.payload
    });
}

auto read_graph_mesh_bake(const erhe::asset_store::Asset_store& store, const Key& key) -> std::optional<Graph_mesh_bake_geometry>
{
    const std::optional<erhe::asset_store::Item_info> info = store.get_info(key);
    if (!info.has_value() || (info->kind != Item_kind::graph_mesh_bake) || (info->payload_size > std::numeric_limits<int>::max())) {
        return {};
    }
    std::vector<std::byte> payload(static_cast<std::size_t>(info->payload_size));
    if (!payload.empty() && !store.read_payload(key, 0, payload)) {
        return {};
    }
    return decode_graph_mesh_bake(info->meta, payload);
}

} // namespace editor
