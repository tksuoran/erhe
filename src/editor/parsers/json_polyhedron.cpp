#include "parsers/json_polyhedron.hpp"
#include "editor_log.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"

#include <geogram/mesh/mesh_repair.h>

#include <exception>

namespace editor {

Json_library::Json_library()
{
}

Json_library::Json_library(const std::filesystem::path& path)
{
    const auto opt_text = erhe::file::read("Json_library", path);
    if (!opt_text.has_value()) {
        return;
    }

    const std::string& text = opt_text.value();

    m_json.Parse(text.c_str(), text.length());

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
                assert(json_vertex.IsArray());
                const double x = json_vertex[0].GetDouble();
                const double y = json_vertex[1].GetDouble();
                const double z = json_vertex[2].GetDouble();
                mesh.vertices.point(vertex++) = GEO::vec3{x, y, z};
            }
        }

        const auto& json_faces = (*json_mesh).value["face"];
        for (auto& json_face : json_faces.GetArray()) {
            assert(json_face.IsArray());
            const size_t corner_count = json_face.GetArray().Size();
            const GEO::index_t mesh_facet = mesh.facets.create_polygon(static_cast<GEO::index_t>(corner_count));
            GEO::index_t local_facet_corner = 0;
            for (auto& corner : json_face.GetArray()) {
                const int vertex = corner.GetInt();
                assert(vertex < (int)vertex_count);
                mesh.facets.set_vertex(mesh_facet, local_facet_corner, vertex);
                ++local_facet_corner;
            }
        }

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
