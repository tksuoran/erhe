#pragma once

#include "erhe_scene/mesh.hpp"
#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_chunk.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <cstddef>
#include <span>
#include <vector>

namespace erhe::primitive { class Primitive; }

namespace editor {

class App_context;
class Scene_root;
class Terrain;

// The per-scene list of terrains and the chunk build (doc/plans/terrain_design.md D6, D7).
class Terrain_system
{
public:
    explicit Terrain_system(Scene_root& scene_root);
    ~Terrain_system() noexcept;

    // Scene_root::register_node / unregister_node report every terrain entering and leaving the scene.
    void register_terrain  (Terrain& terrain);
    void unregister_terrain(Terrain& terrain);

    // Registration order; entries are valid while registered.
    [[nodiscard]] auto get_terrains() const -> std::span<Terrain* const>;

    // Builds, rebuilds and removes the chunks the changed sample rectangles dirty, each dirty chunk once; main thread.
    // Returns the number of chunks built.
    auto update_chunks(App_context& context, Terrain& terrain, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;

private:
    [[nodiscard]] auto make_chunk_primitive(App_context& context, const Terrain& terrain) -> std::shared_ptr<erhe::primitive::Primitive>;

    Scene_root&                              m_scene_root;
    std::vector<Terrain*>                    m_terrains;
    // Scratch of update_chunks(), cleared and reused.
    erhe::terrain::Chunk_mesh_buffers        m_chunk_buffers;
    std::vector<glm::ivec2>                  m_dirty_chunks;
    std::vector<erhe::scene::Mesh_primitive> m_mesh_primitives;
};

} // namespace editor
