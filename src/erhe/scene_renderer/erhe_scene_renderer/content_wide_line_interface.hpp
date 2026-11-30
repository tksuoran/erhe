#pragma once

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/shader_resource.hpp"

#include <cstddef>
#include <memory>

namespace erhe::graphics {
    class Device;
}

namespace erhe::scene_renderer {

// Field offsets inside the view UBO. The ViewCamera entries form the
// cameras[view_count] array prefix; the remaining fields follow.
class Content_wide_line_view_offsets
{
public:
    // ViewCamera entry layout (repeated view_count times at the start of the block).
    std::size_t clip_from_world       {0};
    std::size_t viewport              {0};
    std::size_t fov                   {0};
    std::size_t view_position_in_world{0};
    std::size_t pixel_scale           {0};
    std::size_t view_depth_near       {0};
    std::size_t camera_stride         {0};

    // Outer view block fields, after cameras[].
    std::size_t world_from_node       {0};
    std::size_t line_color            {0};
    std::size_t edge_count            {0};
    std::size_t view_count            {0};
    std::size_t vp_y_sign             {0};
    std::size_t clip_depth_direction  {0};
    std::size_t base_joint_index      {0};
    // Vertex position dequantization affine for the dispatched primitive, as
    // vec4s (xyz used); written per dispatch by write_view_block. The view
    // block has no primitive block in scope, so the affine travels here.
    std::size_t position_scale        {0};
    std::size_t position_offset       {0};
    // Read only by the wind variants: the first word and the word stride of the record's edge-line wind data in
    // the bound pool buffer, and the primitive record's wind_response / wind_branch (primitive_buffer.hpp).
    std::size_t wind_base_word        {0};
    std::size_t wind_stride_words     {0};
    std::size_t wind_response         {0};
    std::size_t wind_branch           {0};
    // Read only by the indexed variants: the record's first edge in the bound edge list, and the first word and the
    // word stride of the float3 positions in the bound position buffer.
    std::size_t first_edge            {0};
    std::size_t position_base_word    {0};
    std::size_t position_stride_words {0};
    // Per frame: the depth bias headroom in depth buffer ULPs, and the NDC depth units per window depth unit.
    std::size_t line_bias_margin      {0};
    std::size_t window_to_ndc_scale   {0};
    // Per dispatch: the record's depth pull in meters (Content_wide_line_record::depth_pull).
    std::size_t depth_pull            {0};
};

// Field offsets inside the wind UBO of the wind variants: the frame's Wind_parameters, the camera block's
// wind fields (camera_buffer.hpp).
class Content_wide_line_wind_offsets
{
public:
    std::size_t wind                 {0};
    std::size_t wind_time            {0};
    std::size_t wind_frequency_ratios{0};
    std::size_t wind_amplitudes      {0};
    std::size_t wind_gust_waves      {0};
    std::size_t wind_leaf_waves      {0};
    std::size_t wind_leaf_amplitudes {0};
};

// Shader interface of the content wide-line renderer: the edge-line
// vertex (and joint) storage blocks the ribbon vertex shader reads, the view
// UBO, the fragment outputs and the bind group layouts. Built once at app
// initialization (doc/erhe/scene_renderer.md "Content wide lines").
class Content_wide_line_interface
{
public:
    // joint_block: the global `joint` block (Joint_interface's); nullptr
    // disables the skinned path (skinned_bind_group_layout stays null).
    // view_count: size of the view UBO's cameras[] array; >= 2 for multiview.
    Content_wide_line_interface(
        erhe::graphics::Device&          graphics_device,
        erhe::graphics::Shader_resource* joint_block,
        int                              view_count
    );

    erhe::graphics::Fragment_outputs fragment_outputs;

    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_vertex_struct;
    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_vertex_buffer_block;
    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_joint_vertex_struct;
    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_joint_vertex_buffer_block;
    // The edge-line wind data as uint words (three 8-bit unorm vec4 per endpoint), bound from the pool buffer's start.
    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_wind_buffer_block;
    // Indexed edge lines (doc/erhe/scene_renderer.md "Indexed edge lines"): the edge list as uvec4 edges, and the
    // mesh's position stream as uint words, both bound from their pool buffer's start.
    std::unique_ptr<erhe::graphics::Shader_resource> indexed_edge_buffer_block;
    std::unique_ptr<erhe::graphics::Shader_resource> edge_line_position_buffer_block;
    erhe::graphics::Shader_resource  view_camera_struct;
    erhe::graphics::Shader_resource  view_block;
    // The frame's wind (`line_wind`), read by the wind variants (doc/erhe/scene_renderer.md "Wind edge lines").
    erhe::graphics::Shader_resource  wind_block;

    // Edge-line vertex SSBO + view UBO.
    std::unique_ptr<erhe::graphics::Bind_group_layout> bind_group_layout;
    // Adds the edge-line joint SSBO and the `joint` block; null without joint_block.
    std::unique_ptr<erhe::graphics::Bind_group_layout> skinned_bind_group_layout;
    // Adds the wind block (level 0 sway), and also the edge-line wind words (every wind level).
    std::unique_ptr<erhe::graphics::Bind_group_layout> wind_bind_group_layout;
    std::unique_ptr<erhe::graphics::Bind_group_layout> wind_stream_bind_group_layout;
    // The edge list, the position words and the view UBO.
    std::unique_ptr<erhe::graphics::Bind_group_layout> indexed_bind_group_layout;

    Content_wide_line_view_offsets   offsets;
    Content_wide_line_wind_offsets   wind_offsets;
    int                              view_count{1};
    erhe::graphics::Shader_resource* joint_block{nullptr}; // owned by Joint_interface
};

} // namespace erhe::scene_renderer
