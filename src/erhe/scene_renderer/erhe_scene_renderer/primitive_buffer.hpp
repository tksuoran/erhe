#pragma once

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_item/item.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_scene_renderer/generated/primitive_color_source.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace erhe {
    class Item_filter;
}
namespace erhe::primitive {
    class Buffer_mesh;
}
namespace erhe::scene {
    class Mesh;
    class Mesh_layer;
    class Xformable; using Node = Xformable;
}

namespace erhe::scene_renderer {

class Draw_list;
class Material_set;
class Render_bucket;

class Primitive_struct
{
public:
    std::size_t world_from_node;    // mat4 16 * 4 bytes
    std::size_t normal_transform;   // mat4 16 * 4 bytes
    std::size_t color;              // vec4  4 * 4 bytes - id_offset / wire frame color
    std::size_t lightmap_scale_offset; // vec4 4 * 4 bytes - baked lightmap atlas region (uv2 * xy + zw); xy 0 = no lightmap
    std::size_t material_index;     // uint  1 * 4 bytes
    std::size_t size;               // float 1 * 4 bytes - point size / line width
    std::size_t skinning_factor;    // float 1 * 4 bytes
    std::size_t base_joint_index;   // uint  1 * 4 bytes
    std::size_t base_vertex;        // uint  1 * 4 bytes - first vertex of this primitive in the shared vertex pool;
                                    // the ID-render shader subtracts it from gl_VertexID so the packed triangle id
                                    // is the 0-based per-primitive facet index (not a pool-global vertex index).
    std::size_t variant_axes_0;     // uint  1 * 4 bytes - pack_primitive_axes() of the draw's key (doc/erhe/shader_variants.md "Primitive words")
    std::size_t variant_axes_1;     // uint  1 * 4 bytes
    std::size_t position_scale;     // vec4  4 * 4 bytes - xyz = object space AABB half extent, w unused
    std::size_t position_offset;    // vec4  4 * 4 bytes - xyz = object space AABB center,      w unused
                                    // Vertex position dequantization affine: decoded = a_position * scale + offset.
                                    // Always the primitive's real AABB - it is the *decode* that is a no-op while
                                    // positions are stored as float3, because a passthrough shader never reads these.
    std::size_t texcoord_scale;     // vec4  4 * 4 bytes - xy = channel 0 UV extent, zw = channel 1 UV extent
    std::size_t texcoord_offset;    // vec4  4 * 4 bytes - xy = channel 0 UV min,    zw = channel 1 UV min
                                    // Texcoord dequantization affine, same contract as the position one:
                                    // decoded = a_texcoord_N * scale + offset. Channel 2 (lightmap) is never
                                    // affine-encoded and does not appear here.
    std::size_t wind_response;      // vec4  4 * 4 bytes - get_wind_record(): x = level 0 length, y = level 0 flexibility,
                                    // z = level 0 c4 share, w = level 0 resonance (Hz); read under ERHE_USE_WIND only
    std::size_t wind_branch;        // vec4  4 * 4 bytes - get_wind_branch_record(): x = Buffer_mesh::wind_extent, y = level 1 flexibility,
                                    // z = level 1 c4 share, w = leaf amplitude; read under ERHE_USE_WIND only
};

// The primitive record's wind_response of a mesh (doc/erhe/scene_renderer.md "Wind response"); zero without one.
[[nodiscard]] auto get_wind_record(const erhe::scene::Mesh& mesh, const glm::mat4& world_from_node) -> glm::vec4;
// The primitive record's wind_branch of a mesh's primitive (doc/erhe/scene_renderer.md "Wind vertex stream"), x the
// primitive's Buffer_mesh::wind_extent; zero without a wind response.
[[nodiscard]] auto get_wind_branch_record(const erhe::scene::Mesh& mesh, float wind_extent) -> glm::vec4;

// The position dequantization affine (erhe::primitive::Position_quantization;
// each Buffer_mesh stores the one its build encoded with).
using Position_quantization = erhe::primitive::Position_quantization;

class Primitive_interface
{
public:
    Primitive_interface(erhe::graphics::Device& graphics_device, int max_primitive_count);

    erhe::graphics::Shader_resource primitive_block;
    erhe::graphics::Shader_resource primitive_struct;
    Primitive_struct                offsets;
    std::size_t                     max_primitive_count;
    // How the shaders name a draw's record (ERHE_PRIMITIVE_INDEX), the
    // device's Device_info::record_indexing.
    erhe::graphics::Record_indexing record_indexing;
};

using ::Primitive_color_source;

static constexpr std::array<std::string_view, 3> c_primitive_color_source_strings = {
    "ID Offset",
    "Mesh Wireframe color",
    "Constant Color"
};

static constexpr std::array<const char*, 3> c_primitive_color_source_strings_data{
    std::apply(
        [](auto&&... s) {
            return std::array{s.data()...};
        },
        c_primitive_color_source_strings
    )
};

enum class Primitive_size_source : unsigned int
{
    mesh_point_size = 0,
    mesh_line_width,
    constant_size
};

class Primitive_interface_settings
{
public:
    static constexpr std::array<std::string_view, 3> c_primitive_color_source_strings =
    {
        "ID Offset",
        "Mesh Wireframe color",
        "Constant Color"
    };

    static constexpr std::array<const char*, 3> c_primitive_color_source_strings_data{
        std::apply(
            [](auto&&... s) {
                return std::array{s.data()...};
            },
            c_primitive_color_source_strings
        )
    };

    Primitive_color_source color_source   {Primitive_color_source::constant_color};
    // Constant color choice, in the order the writers test it:
    // constant_color_active for a selected entry that is also the active item
    // (doc/editor/active_item.md D5), constant_color1 for an entry that is
    // hovered but not selected, constant_color0 otherwise. Only the selection
    // outline pass distinguishes the active item; every other pass leaves
    // constant_color_active unset and the writers substitute constant_color0,
    // so the active item renders exactly like any other selected entry there.
    glm::vec4                constant_color0       {1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4                constant_color1       {1.0f, 0.0f, 0.0f, 1.0f};
    std::optional<glm::vec4> constant_color_active {};
    Primitive_size_source    size_source           {Primitive_size_source::constant_size};
    float                    constant_size         {1.0f};
    // The application's item flag bits the writers read the presentation
    // state from: an entry with any of hovered_flag_bits is hovered, and a
    // selected entry with all of active_item_flag_bits (when non-zero) is
    // the active item. The library names neither; the editor passes its own
    // (Editor_item_flags::hovered / active_item).
    uint64_t                 hovered_flag_bits     {0};
    uint64_t                 active_item_flag_bits {0};

    // The color an entry with these item flag bits draws in when it is drawn
    // as selected: the active item's own color when this pass supplies one,
    // the plain selected color otherwise. Every writer of a selected color
    // goes through this, so the active item looks the same in the forward
    // renderer, in the draw lists and in the wide-line renderer.
    [[nodiscard]] auto get_selected_color(const uint64_t item_flag_bits) const -> const glm::vec4&
    {
        const uint64_t both = erhe::Item_flags::selected | active_item_flag_bits;
        return ((active_item_flag_bits != 0u) && ((item_flag_bits & both) == both) && constant_color_active.has_value())
            ? constant_color_active.value()
            : constant_color0;
    }

    // The color of an object with these item flag bits in a pass whose color
    // source is not id_offset, the one rule of every record writer (the
    // bucket and draw-list primitive records, the wide-line edge records):
    // white for mesh_wireframe_color; else the selected color
    // (get_selected_color()) for a selected or not hovered object, and
    // constant_color1 for a hovered one that is not selected.
    [[nodiscard]] auto get_pass_color(const uint64_t item_flag_bits) const -> glm::vec4
    {
        if (color_source == Primitive_color_source::mesh_wireframe_color) {
            return glm::vec4{1.0f, 1.0f, 1.0f, 1.0f};
        }
        const bool selected = (item_flag_bits & erhe::Item_flags::selected) != 0u;
        const bool hovered  = (item_flag_bits & hovered_flag_bits) != 0u;
        return (selected || !hovered)
            ? get_selected_color(item_flag_bits)
            : constant_color1;
    }
};

class Primitive_buffer : public erhe::graphics::Ring_buffer_client
{
public:
    Primitive_buffer(erhe::graphics::Device& graphics_device, Primitive_interface& primitive_interface);

    using Mesh_layer_collection = std::vector<const erhe::scene::Mesh_layer*>;

    // material_source is the set this pass binds - the owning Scene_root's
    // FORWARD set for the bucket path (doc/erhe/draw_list_material_set.md D5),
    // so a record's material_index and the buffer bound when it is drawn agree.
    // Null writes slot 0 for every primitive, which is what Id_renderer wants:
    // its shader reads only the id and it binds no material set at all.
    auto update(
        const Render_bucket&                bucket,
        const Material_set*                 material_source,
        erhe::primitive::Primitive_mode     primitive_mode,
        const Primitive_interface_settings& settings
    ) -> erhe::graphics::Ring_buffer_range;

    // Draw-list overload (doc/erhe/draw_list_renderer.md R8/R8a; the
    // material slot it resolves comes from the draw list's own Material_set):
    // writes one primitive record per entry in [begin, end) of draw_list whose
    // entry_passes value (indexed like draw_list.entries) is non-zero, in
    // entry order. Draw_indirect_buffer::update(Draw_list, ...) with the same
    // arguments emits exactly the matching draw commands. Records are copied
    // from draw_list.primitive_records (doc/erhe/draw_list_performance_improvements.md)
    // with only the pass-dependent color / size patched; settings that need
    // per-mesh evaluation (Primitive_color_source::id_offset, a size source
    // other than constant_size) are not supported (verified). No id ranges.
    // Reads no Mesh: draw_list is a published copy the render phase owns.
    auto update(
        const Draw_list&                    draw_list,
        std::size_t                         begin,
        std::size_t                         end,
        std::span<const std::uint8_t>       entry_passes,
        const Primitive_interface_settings& settings,
        std::size_t&                        out_primitive_count
    ) -> erhe::graphics::Ring_buffer_range;

    // Shared-record overload (doc/erhe/draw_list_renderer.md "Record
    // upload"): writes the record of EVERY entry in [begin, end) of
    // draw_list, entry i at record i - begin, the same bytes the overload
    // above writes for a passing entry (one block copy, then the same color /
    // size patch). The draw commands name their records through
    // Draw_record_layout::chunk_entries. Reads no Mesh.
    auto update_records(
        const Draw_list&                    draw_list,
        std::size_t                         begin,
        std::size_t                         end,
        const Primitive_interface_settings& settings
    ) -> erhe::graphics::Ring_buffer_range;

    // Prepare-phase half of the bucket path (render_bucket_snapshot.hpp):
    // appends one complete record per entry of bucket to out, exactly the
    // bytes update(bucket, ...) writes into the ring buffer, pass color and
    // size included. Reads the meshes; main thread. No id ranges: the id
    // offset starts at 0 for every call, as for update(bucket, ...).
    void append_records(
        const Render_bucket&                bucket,
        const Material_set*                 material_source,
        erhe::primitive::Primitive_mode     primitive_mode,
        const Primitive_interface_settings& settings,
        std::vector<std::byte>&             out
    ) const;


    // Render-phase half: copies prepared records (append_records()) into a
    // ring buffer range. Reads no Mesh.
    auto update(std::span<const std::byte> records) -> erhe::graphics::Ring_buffer_range;

    auto update(
        const std::span<const std::shared_ptr<erhe::scene::Node>>& nodes,
        const Primitive_interface_settings&                        primitive_settings
    ) -> erhe::graphics::Ring_buffer_range;

    // One drawn primitive's id interval. The table outlives the frame that
    // built it (a readback resolves it frames later), and a mesh can be
    // destroyed in between (its scene closed, its undo history dropped), so
    // the mesh is held weakly: lock_mesh() is null once the mesh is gone.
    // A range the application appends for its own draws (Kind::item; the
    // editor's raymarched SDF names its node) has no mesh primitive.
    class Id_range
    {
    public:
        enum class Kind : unsigned int
        {
            mesh_primitive = 0, // mesh is the Mesh, written by append_records()
            item                // mesh is the item an application's draw names
        };

        // Null for Kind::item.
        [[nodiscard]] auto lock_mesh() const -> std::shared_ptr<erhe::scene::Mesh>;
        [[nodiscard]] auto lock_item() const -> std::shared_ptr<erhe::Item_base>;

        uint32_t                      offset                         {0};
        uint32_t                      length                         {0};
        std::weak_ptr<erhe::Item_base> mesh                          {};
        std::size_t                   index_of_gltf_primitive_in_mesh{0};
        Kind                          kind                           {Kind::mesh_primitive};
    };

    // append_records() for the id pass: io_id_offset carries the id offset across
    // calls (start it at first_id_offset), and every record's id range is
    // appended to id_ranges - the offset -> (mesh, primitive) table a
    // readback of the pass's ids resolves against.
    void append_records(
        const Render_bucket&                bucket,
        const Material_set*                 material_source,
        erhe::primitive::Primitive_mode     primitive_mode,
        const Primitive_interface_settings& settings,
        uint32_t&                           io_id_offset,
        std::vector<Id_range>&              id_ranges,
        std::vector<std::byte>&             out
    ) const;

    // The first id an id pass assigns: the Id_renderer clears its color
    // attachment to 0, so id 0 is the "background / no hit" sentinel. Range
    // offsets only increase from here (the per-primitive alignment only
    // adds), so no range includes 0.
    static constexpr uint32_t first_id_offset = 1;

    // Size in bytes of one primitive record (Primitive_interface layout).
    [[nodiscard]] auto get_record_size() const -> std::size_t { return m_primitive_interface.primitive_struct.get_size_bytes(); }
    // Capacity of one primitive block (P3a chunking bound for draw lists).
    [[nodiscard]] auto get_max_primitive_count() const -> std::size_t { return m_primitive_interface.max_primitive_count; }

private:
    Primitive_interface&  m_primitive_interface;
    // Shared per-primitive record writer of the Render_bucket paths (the ring
    // buffer update and the prepared append_records(); single implementation,
    // no drift). Advances write_offset by one record and id_offset by the
    // id alignment, and with id_ranges non-null appends the primitive's id
    // range and advances id_offset past it.
    void write_primitive(
        erhe::scene::Mesh&                  mesh,
        const Material_set*                 material_source,
        uint16_t                            mesh_primitive_index,
        // The variant the bucket chose. base_vertex, the index ranges and the
        // quantization AABB all have to come from the mesh that is drawn.
        const erhe::primitive::Buffer_mesh& buffer_mesh,
        erhe::primitive::Primitive_mode     primitive_mode,
        const Primitive_interface_settings& settings,
        const Shader_axis_words&            primitive_axes,
        uint32_t&                           io_id_offset,
        std::vector<Id_range>*              id_ranges,
        std::span<std::byte>                primitive_gpu_data,
        std::size_t&                        write_offset
    ) const;
};

} // namespace erhe::scene_renderer
