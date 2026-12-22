#pragma once

#include <memory>
#include <unordered_map>

namespace erhe::geometry  { class Geometry; }
namespace erhe::primitive { class Primitive; }

namespace editor {

// A copy of a payload geometry with what rendering needs: normals, tangents, texture coordinates, edges.
[[nodiscard]] auto make_render_geometry(const erhe::geometry::Geometry& source) -> std::shared_ptr<erhe::geometry::Geometry>;

// The preview primitive of each payload geometry, found while a node has it (doc/editor/geometry_nodes.md "Render geometry").
// Used by the evaluation worker during a run and by the main thread between runs.
class Preview_primitives
{
public:
    [[nodiscard]] auto find(const std::shared_ptr<erhe::geometry::Geometry>& source) const -> std::shared_ptr<erhe::primitive::Primitive>;
    void set           (const std::shared_ptr<erhe::geometry::Geometry>& source, const std::shared_ptr<erhe::primitive::Primitive>& primitive);
    void remove_expired();

private:
    class Entry
    {
    public:
        std::weak_ptr<erhe::geometry::Geometry>   source;
        std::weak_ptr<erhe::primitive::Primitive> primitive;
    };

    std::unordered_map<const erhe::geometry::Geometry*, Entry> m_entries;
};

// The render geometries one evaluation run makes, one per payload geometry. Evaluation worker.
class Render_geometries
{
public:
    explicit Render_geometries(Preview_primitives& preview_primitives);

    [[nodiscard]] auto get                   (const std::shared_ptr<erhe::geometry::Geometry>& source) -> std::shared_ptr<erhe::geometry::Geometry>;
    [[nodiscard]] auto get_preview_primitives() -> Preview_primitives&;
    void clear();

private:
    Preview_primitives&                                                                                          m_preview_primitives;
    std::unordered_map<std::shared_ptr<erhe::geometry::Geometry>, std::shared_ptr<erhe::geometry::Geometry>> m_render_geometries;
};

} // namespace editor
