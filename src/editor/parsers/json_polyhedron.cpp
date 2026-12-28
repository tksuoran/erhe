#include "parsers/json_polyhedron.hpp"
#include "editor_log.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"

#include <geogram/mesh/mesh_repair.h>

#include <algorithm>
#include <exception>

namespace editor {

namespace {

[[nodiscard]] auto is_array_of(const rapidjson::Value& value, const rapidjson::SizeType min_size, const auto& is_element) -> bool
{
    return value.IsArray() && (value.Size() >= min_size) && std::all_of(value.Begin(), value.End(), is_element);
}

// The members the code below reads without a check.
[[nodiscard]] auto is_polyhedron(const rapidjson::Value& value) -> bool
{
    if (!value.IsObject()) {
        return false;
    }
    const auto end      = value.MemberEnd();
    const auto name     = value.FindMember("name");
    const auto category = value.FindMember("category");
    const auto vertex   = value.FindMember("vertex");
    const auto face     = value.FindMember("face");
    if ((name == end) || (category == end) || (vertex == end) || (face == end) || !name->value.IsString()) {
        return false;
    }
    const auto is_string   = [](const rapidjson::Value& element) { return element.IsString(); };
    const auto is_number   = [](const rapidjson::Value& element) { return element.IsNumber(); };
    const auto is_position = [&](const rapidjson::Value& element) { return is_array_of(element, 3, is_number); };
    if (!is_array_of(category->value, 0, is_string) || !is_array_of(vertex->value, 0, is_position)) {
        return false;
    }
    const rapidjson::SizeType vertex_count = vertex->value.Size();
    const auto is_vertex = [vertex_count](const rapidjson::Value& element) { return element.IsUint() && (element.GetUint() < vertex_count); };
    const auto is_facet  = [&](const rapidjson::Value& element) { return is_array_of(element, 3, is_vertex); };
    return is_array_of(face->value, 0, is_facet);
}

[[nodiscard]] auto is_library(const rapidjson::Document& document) -> bool
{
    return
        !document.HasParseError() && document.IsObject() &&
        std::all_of(document.MemberBegin(), document.MemberEnd(), [](const auto& member) { return is_polyhedron(member.value); });
}

} // anonymous namespace

Json_library::Json_library()
{
    m_json.SetObject();
}

Json_library::Json_library(const std::filesystem::path& path)
{
    m_json.SetObject();
    const auto opt_text = erhe::file::read("Json_library", path);
    if (!opt_text.has_value()) {
        return;
    }

    const std::string& text = opt_text.value();

    m_json.Parse(text.c_str(), text.length());
    if (!is_library(m_json)) {
        log_parsers->error("'{}' is not a polyhedron library", erhe::file::to_string(path));
        m_json.SetObject();
        return;
    }

    for (auto i = m_json.MemberBegin(), end = m_json.MemberEnd(); i != end; ++i) {
        const std::string key_name       = (*i).name.GetString();
        const auto&       category_names = (*i).value["category"].GetArray();

        for (auto& category_name_object : category_names) {
            std::string category_name = category_name_object.GetString();
            const auto j = std::find_if(
                categories.begin(),
                categories.end(),
                [category_name](const Category& category) {
                    return category.category_name == category_name;
                }
            );
            if (j != categories.end()) {
                j->key_names.emplace_back(key_name);
            } else {
                auto& category = categories.emplace_back(std::move(category_name));
                category.key_names.emplace_back(key_name);
            }
        }
        names.emplace_back(key_name);
    }
}

auto Json_library::get_display_name(const std::string& key_name) const -> std::string
{
    const auto json_mesh = m_json.FindMember(key_name.c_str());
    if (json_mesh == m_json.MemberEnd()) {
        return std::string{};
    }

    const auto json_name = (*json_mesh).value.FindMember("name");
    if ((json_name == (*json_mesh).value.MemberEnd()) || !(*json_name).value.IsString()) {
        return std::string{};
    }

    return std::string{(*json_name).value.GetString()};
}

auto Json_library::make_geometry(erhe::geometry::Geometry& geometry, const std::string& key_name) const -> bool
{
    ERHE_PROFILE_FUNCTION();

    const auto json_mesh = m_json.FindMember(key_name.c_str());
    if (json_mesh == m_json.MemberEnd()) {
        log_parsers->error("The library has no polyhedron '{}'", key_name);
        return false;
    }

    GEO::Mesh& mesh = geometry.get_mesh();

    try {
        geometry.set_name((*json_mesh).value["name"].GetString());

        const auto& json_vertices = (*json_mesh).value["vertex"];
        const size_t vertex_count = json_vertices.GetArray().Size();
        mesh.vertices.set_double_precision();
        mesh.vertices.create_vertices(static_cast<GEO::index_t>(vertex_count));
        {
            GEO::index_t vertex = 0;
            for (auto& json_vertex : json_vertices.GetArray()) {
                const double x = json_vertex[0].GetDouble();
                const double y = json_vertex[1].GetDouble();
                const double z = json_vertex[2].GetDouble();
                mesh.vertices.point(vertex++) = GEO::vec3{x, y, z};
            }
        }

        const auto& json_faces = (*json_mesh).value["face"];
        for (auto& json_face : json_faces.GetArray()) {
            const size_t corner_count = json_face.GetArray().Size();
            const GEO::index_t mesh_facet = mesh.facets.create_polygon(static_cast<GEO::index_t>(corner_count));
            GEO::index_t local_facet_corner = 0;
            for (auto& corner : json_face.GetArray()) {
                const int vertex = corner.GetInt();
                mesh.facets.set_vertex(mesh_facet, local_facet_corner, vertex);
                ++local_facet_corner;
            }
        }

        erhe::geometry::check_geogram_input(mesh);
        {
            // Geogram algorithm; callers include the parallel brush init
            // tasks - see erhe::geometry::geogram_lock().
            ERHE_PROFILE_SCOPE("geogram lock + mesh_repair");
            const std::lock_guard<std::recursive_mutex> geogram_guard{erhe::geometry::geogram_lock()};
            {
                ERHE_PROFILE_SCOPE("GEO::mesh_repair");
                GEO::mesh_repair(mesh, GEO::MESH_REPAIR_TOPOLOGY, 0.0);
            }
        }
        mesh.vertices.set_single_precision();
        return true;
    } catch (const std::exception& e) {
        log_parsers->error("Polyhedron '{}': {}", key_name, e.what());
        return false;
    }
}

}
