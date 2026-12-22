#include "level/kit_shape_fields.hpp"

#include "level/kit_enum_name.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace editor {

namespace {

using json = nlohmann::json;

// Reads the keys an object has; the first that does not fit gives the refusal.
class Field_reader
{
public:
    explicit Field_reader(const json& in)
        : m_in{in}
    {
    }

    void read_text(const char* const key, std::string& out)
    {
        if (const json* const value = find(key); value != nullptr) {
            if (value->is_string()) {
                out = value->get<std::string>();
            } else {
                refuse(key, "a string");
            }
        }
    }

    void read_texts(const char* const key, std::vector<std::string>& out)
    {
        read_list(key, "a list of strings", out, [](const json& entry, std::string& text) {
            if (!entry.is_string()) {
                return false;
            }
            text = entry.get<std::string>();
            return true;
        });
    }

    void read_float(const char* const key, float& out)
    {
        if (const json* const value = find(key); value != nullptr) {
            if (value->is_number() && std::isfinite(value->get<float>())) {
                out = value->get<float>();
            } else {
                refuse(key, "a number");
            }
        }
    }

    void read_int(const char* const key, int& out)
    {
        if (const json* const value = find(key); value != nullptr) {
            if (value->is_number_integer() && (std::abs(value->get<double>()) <= static_cast<double>(std::numeric_limits<int>::max()))) {
                out = value->get<int>();
            } else {
                refuse(key, "a whole number");
            }
        }
    }

    template <typename T>
    void read_name(const char* const key, const T last, T& out)
    {
        if (const json* const value = find(key); value != nullptr) {
            if (!read_name_value(*value, last, out)) {
                refuse(key, get_names(last));
            }
        }
    }

    template <typename T>
    void read_names(const char* const key, const T last, std::vector<T>& out)
    {
        read_list(key, "a list of " + get_names(last), out, [last](const json& entry, T& value) { return read_name_value(entry, last, value); });
    }

    template <typename T, typename Read>
    void read_list(const char* const key, const std::string& wanted, std::vector<T>& out, const Read& read)
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        std::vector<T> list;
        bool           is_read = value->is_array();
        for (std::size_t i = 0, end = is_read ? value->size() : 0; is_read && (i < end); ++i) {
            is_read = read((*value)[i], list.emplace_back());
        }
        if (is_read) {
            out = std::move(list);
        } else {
            refuse(key, wanted);
        }
    }

    // Null when the object lacks the key or the reader has refused.
    [[nodiscard]] auto find(const char* const key) const -> const json*
    {
        const json::const_iterator i = m_in.find(key);
        return (m_refusal.empty() && (i != m_in.end())) ? &*i : nullptr;
    }

    void refuse(const char* const key, const std::string& wanted)
    {
        m_refusal = fmt::format("'{}' must be {}, not {}", key, wanted, m_in[key].dump());
    }

    [[nodiscard]] auto get_refusal() const -> const std::string& { return m_refusal; }

private:
    template <typename T>
    [[nodiscard]] static auto read_name_value(const json& value, const T last, T& out) -> bool
    {
        const std::optional<T> parsed = value.is_string() ? parse_kit_enum_name<T>(value.get_ref<const std::string&>(), last) : std::nullopt;
        if (parsed.has_value()) {
            out = parsed.value();
        }
        return parsed.has_value();
    }

    template <typename T>
    [[nodiscard]] static auto get_names(const T last) -> std::string
    {
        std::string names = "one of";
        for (unsigned int i = 0; i <= static_cast<unsigned int>(last); ++i) {
            names += (i == 0) ? " " : ", ";
            names += c_str(static_cast<T>(i));
        }
        return names;
    }

    const json& m_in;
    std::string m_refusal;
};

[[nodiscard]] auto read_mapping(const json& entry, Kit_property_mapping& out) -> bool
{
    if (!entry.is_object() || !entry.contains("property") || !entry["property"].is_string() || !entry.contains("target") || !entry["target"].is_string()) {
        return false;
    }
    const std::optional<Kit_standard_property> property = parse_standard_property(entry["property"].get_ref<const std::string&>());
    if (property.has_value()) {
        out = Kit_property_mapping{.property = property.value(), .target = entry["target"].get<std::string>()};
    }
    return property.has_value();
}

[[nodiscard]] auto read_detail_count(const json& entry, Kit_detail_count& out) -> bool
{
    if (!entry.is_object() || !entry.contains("parameter")) {
        return false;
    }
    Field_reader reader{entry};
    reader.read_text("parameter",  out.parameter);
    reader.read_int ("dimensions", out.dimensions);
    reader.read_int ("step",       out.step);
    reader.read_int ("least",      out.least);
    return reader.get_refusal().empty() && (out.dimensions >= 1) && (out.step >= 1);
}

[[nodiscard]] auto read_wind(const json& entry, Kit_wind& out) -> bool
{
    if (!entry.is_object()) {
        return false;
    }
    Field_reader reader{entry};
    reader.read_float("flexibility",        out.flexibility);
    reader.read_float("c4_share",           out.c4_share);
    reader.read_float("level1_flexibility", out.level1_flexibility);
    reader.read_float("level1_c4_share",    out.level1_c4_share);
    reader.read_float("leaf_amplitude",     out.leaf_amplitude);
    reader.read_name ("data",               Kit_wind_data::branches, out.data);
    return reader.get_refusal().empty();
}

template <typename T>
[[nodiscard]] auto names_json(const std::vector<T>& values) -> json
{
    json names = json::array();
    for (const T value : values) {
        names.push_back(c_str(value));
    }
    return names;
}

[[nodiscard]] auto has_repeated(const std::vector<std::string>& names) -> bool
{
    for (std::size_t i = 0, end = names.size(); i < end; ++i) {
        if (std::find(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(i), names[i]) != (names.begin() + static_cast<std::ptrdiff_t>(i))) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto read_kit_shape_fields(const json& in, Kit_shape_fields& out_fields) -> std::string
{
    Kit_shape_fields fields = out_fields;
    Field_reader     reader{in};
    reader.read_text ("id",              fields.id);
    reader.read_text ("kit",             fields.kit);
    reader.read_text ("display_name",    fields.display_name);
    reader.read_text ("description",     fields.description);
    reader.read_texts("tags",            fields.tags);
    reader.read_texts("material_slots",  fields.material_slots);
    reader.read_name ("normal_style",    Kit_normal_style::smooth_with_hard_edges, fields.normal_style);
    reader.read_float("hard_edge_angle", fields.hard_edge_angle_degrees);
    reader.read_name ("default_shading", Kit_shading::smooth, fields.default_shading);
    reader.read_name ("mesh_kind",       Kit_mesh_kind::surface, fields.mesh_kind);
    reader.read_name ("origin_rule",     Kit_origin_rule::bounds_contain_origin, fields.origin_rule);
    reader.read_names("mirror_planes",   Kit_mirror_plane::z, fields.mirror_planes);
    reader.read_list ("property_mappings", "a list of property and target", fields.property_mappings, read_mapping);
    reader.read_list ("detail_counts",     "a list of parameter, dimensions, step and least", fields.detail_counts, read_detail_count);
    reader.read_name ("collision",       Kit_collision::box, fields.collision);
    reader.read_float("ceiling_scale",   fields.ceiling_scale);
    if (reader.find("seam_sides") != nullptr) {
        std::vector<Kit_side> sides;
        reader.read_names("seam_sides", Kit_side::z_pos, sides);
        fields.seam_sides.fill(false);
        for (const Kit_side side : sides) {
            fields.seam_sides[static_cast<std::size_t>(side)] = true;
        }
    }
    if (const json* const radius = reader.find("foliage_radius"); radius != nullptr) {
        fields.foliage_radius.reset();
        if (!radius->is_null()) {
            reader.read_float("foliage_radius", fields.foliage_radius.emplace(0.0f));
        }
    }
    if (const json* const wind = reader.find("wind"); wind != nullptr) {
        fields.wind.reset();
        if (!wind->is_null() && !read_wind(*wind, fields.wind.emplace())) {
            reader.refuse("wind", "an object of the numbers and the data of a wind");
        }
    }
    if (!reader.get_refusal().empty()) {
        return reader.get_refusal();
    }
    out_fields = std::move(fields);
    return {};
}

void write_kit_shape_fields(const Kit_shape_fields& fields, json& out)
{
    out["id"]                = fields.id;
    out["kit"]               = fields.kit;
    out["display_name"]      = fields.display_name;
    out["description"]       = fields.description;
    out["tags"]              = fields.tags;
    out["material_slots"]    = fields.material_slots;
    out["normal_style"]      = c_str(fields.normal_style);
    out["hard_edge_angle"]   = fields.hard_edge_angle_degrees;
    out["default_shading"]   = c_str(fields.default_shading);
    out["mesh_kind"]         = c_str(fields.mesh_kind);
    out["origin_rule"]       = c_str(fields.origin_rule);
    out["mirror_planes"]     = names_json(fields.mirror_planes);
    out["collision"]         = c_str(fields.collision);
    out["ceiling_scale"]     = fields.ceiling_scale;
    json& seam_sides         = out["seam_sides"];
    seam_sides               = json::array();
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        if (fields.seam_sides[i]) {
            seam_sides.push_back(c_str(static_cast<Kit_side>(i)));
        }
    }
    json& mappings = out["property_mappings"];
    mappings       = json::array();
    for (const Kit_property_mapping& mapping : fields.property_mappings) {
        mappings.push_back(json{{"property", c_str(mapping.property)}, {"target", mapping.target}});
    }
    json& counts = out["detail_counts"];
    counts       = json::array();
    for (const Kit_detail_count& count : fields.detail_counts) {
        counts.push_back(json{{"parameter", count.parameter}, {"dimensions", count.dimensions}, {"step", count.step}, {"least", count.least}});
    }
    out["foliage_radius"] = fields.foliage_radius.has_value() ? json(fields.foliage_radius.value()) : json{};
    out["wind"]           = json{};
    if (fields.wind.has_value()) {
        const Kit_wind& wind = fields.wind.value();
        out["wind"] = json{
            {"flexibility",        wind.flexibility},
            {"c4_share",           wind.c4_share},
            {"level1_flexibility", wind.level1_flexibility},
            {"level1_c4_share",    wind.level1_c4_share},
            {"leaf_amplitude",     wind.leaf_amplitude},
            {"data",               c_str(wind.data)}
        };
    }
}

auto check_kit_shape_fields(const Kit_shape_fields& fields) -> std::string
{
    if (fields.kit.empty() || !fields.id.starts_with(fields.kit + ".") || (fields.id.size() == (fields.kit.size() + 1))) {
        return fmt::format("the id '{}' is not '<kit>.<shape>' of the kit '{}'", fields.id, fields.kit);
    }
    if (fields.display_name.empty()) {
        return "it has no display name";
    }
    if (fields.material_slots.empty()) {
        return "it has no material slot";
    }
    if (has_repeated(fields.material_slots) || (std::ranges::find(fields.material_slots, std::string{}) != fields.material_slots.end())) {
        return "a material slot has no name, or that of another";
    }
    if (fields.normal_style == Kit_normal_style::faceted) {
        return "the normal style is the smooth one; faceted is a choice of the shading";
    }
    return {};
}

} // namespace editor
