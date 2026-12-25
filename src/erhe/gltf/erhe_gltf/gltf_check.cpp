#include "erhe_gltf/gltf_check.hpp"

#include <fastgltf/core.hpp>
#include <fastgltf/types.hpp>

#include <fmt/format.h>
#include <simdjson.h>

#include <algorithm>
#include <limits>
#include <string_view>
#include <variant>

namespace erhe::gltf {

namespace {

[[nodiscard]] auto is_unsigned_integer(const fastgltf::ComponentType component_type) -> bool
{
    return
        (component_type == fastgltf::ComponentType::UnsignedByte ) ||
        (component_type == fastgltf::ComponentType::UnsignedShort) ||
        (component_type == fastgltf::ComponentType::UnsignedInt  );
}

[[nodiscard]] auto describe(const std::string_view kind, const std::size_t index, const std::string_view name) -> std::string
{
    return name.empty() ? fmt::format("{} {}", kind, index) : fmt::format("{} {} '{}'", kind, index, name);
}

class Gltf_checker
{
public:
    Gltf_checker(fastgltf::Asset& asset, const Gltf_check_arguments& arguments, Gltf_check_result& result)
        : m_asset    {asset}
        , m_arguments{arguments}
        , m_result   {result}
    {
    }

    void check()
    {
        check_node_tree();
        if (!m_result.errors.empty()) {
            return;
        }
        check_buffer_views();
        check_accessors();
        check_textures();
        check_materials();
        check_meshes();
        check_skins();
        check_animations();
        check_nodes();
        if (m_arguments.geometry_extensions != nullptr) {
            for (const auto& [key, json] : *m_arguments.geometry_extensions) {
                check_geometry_extension(key, json);
            }
        }
        replace_damaged_buffer_views();
    }

private:
    template <typename... Args>
    void refuse(fmt::format_string<Args...> format, Args&&... args)
    {
        m_result.errors.push_back(fmt::format(format, std::forward<Args>(args)...));
    }

    template <typename... Args>
    void warn(fmt::format_string<Args...> format, Args&&... args)
    {
        m_result.warnings.push_back(fmt::format(format, std::forward<Args>(args)...));
    }

    [[nodiscard]] auto node_name(const std::size_t node_index) const -> std::string
    {
        return describe("node", node_index, m_asset.nodes[node_index].name);
    }

    // Leaves out an optional index that names no element.
    template <typename Optional_index>
    void check_reference(Optional_index& index, const std::size_t count, const std::string_view owner, const std::string_view kind)
    {
        if (index.has_value() && (index.value() >= count)) {
            warn("{} names {} {}, the file has {} - left out", owner, kind, index.value(), count);
            index.reset();
        }
    }

    // --- Node tree -------------------------------------------------------------

    // Every node is placed once and every further reference to it is left out, so what remains is a tree,
    // whatever loops or shared children the file has. The first scene, the one the importer reads, goes first.
    void check_node_tree()
    {
        const std::size_t node_count = m_asset.nodes.size();
        m_is_placed.resize(node_count, false);
        m_is_child .resize(node_count, false);
        std::vector<bool> is_named(node_count, false); // as a child, by any node
        for (std::size_t node_index = 0; node_index < node_count; ++node_index) {
            fastgltf::Node& node = m_asset.nodes[node_index];
            std::erase_if(node.children, [&](const std::size_t child_index) -> bool {
                if (child_index >= node_count) {
                    warn("{} names child node {}, the file has {} - left out", node_name(node_index), child_index, node_count);
                    return true;
                }
                is_named[child_index] = true;
                return false;
            });
        }
        for (std::size_t scene_index = 0; scene_index < m_asset.scenes.size(); ++scene_index) {
            fastgltf::Scene& scene = m_asset.scenes[scene_index];
            std::erase_if(scene.nodeIndices, [&](const std::size_t node_index) -> bool {
                if (node_index >= node_count) {
                    warn("{} names node {}, the file has {} - left out", describe("scene", scene_index, scene.name), node_index, node_count);
                    return true;
                }
                return false;
            });
            // A scene may list children beside their parents: those that are no child go first.
            for (const std::size_t node_index : scene.nodeIndices) {
                if (!is_named[node_index]) {
                    place_subtree(node_index);
                }
            }
            for (const std::size_t node_index : scene.nodeIndices) {
                place_subtree(node_index);
            }
        }
        // Nodes of no scene: a file without scenes shows the ones that are no child.
        for (std::size_t node_index = 0; node_index < node_count; ++node_index) {
            if (!is_named[node_index]) {
                place_subtree(node_index);
            }
        }
        // Loops that hang on no other node: the first node of each becomes its root.
        for (std::size_t node_index = 0; node_index < node_count; ++node_index) {
            place_subtree(node_index);
        }
        // Several scenes may have the same root node.
        for (std::size_t scene_index = 0; scene_index < m_asset.scenes.size(); ++scene_index) {
            fastgltf::Scene&      scene = m_asset.scenes[scene_index];
            std::set<std::size_t> roots;
            std::erase_if(scene.nodeIndices, [&](const std::size_t node_index) -> bool {
                if (m_is_child[node_index] || !roots.insert(node_index).second) {
                    warn("{} names {}, which is placed already - left out", describe("scene", scene_index, scene.name), node_name(node_index));
                    return true;
                }
                return false;
            });
        }
    }

    void place_subtree(const std::size_t root_index)
    {
        class Entry
        {
        public:
            std::size_t node_index{0};
            std::size_t depth     {0};
        };
        if (m_is_placed[root_index]) {
            return;
        }
        m_is_placed[root_index] = true;
        std::vector<Entry> stack{Entry{.node_index = root_index, .depth = 1}};
        while (!stack.empty()) {
            const Entry entry = stack.back();
            stack.pop_back();
            if ((entry.depth > c_max_node_depth) && m_result.errors.empty()) {
                refuse("{} is nested more than {} nodes deep", node_name(entry.node_index), c_max_node_depth);
            }
            std::erase_if(m_asset.nodes[entry.node_index].children, [&](const std::size_t child_index) -> bool {
                if (m_is_placed[child_index]) {
                    warn("{} names {} as its child, which is placed already - left out", node_name(entry.node_index), node_name(child_index));
                    return true;
                }
                m_is_placed[child_index] = true;
                m_is_child [child_index] = true;
                stack.push_back(Entry{.node_index = child_index, .depth = entry.depth + 1});
                return false;
            });
        }
    }

    // --- Buffer views and accessors --------------------------------------------

    void check_buffer_views()
    {
        m_view_problems.resize(m_asset.bufferViews.size());
        for (std::size_t view_index = 0; view_index < m_asset.bufferViews.size(); ++view_index) {
            fastgltf::BufferView& view = m_asset.bufferViews[view_index];
            if (view.byteStride.has_value() && (view.byteStride.value() == 0)) {
                view.byteStride.reset(); // tightly packed, as without one
            }
            if (view.bufferIndex >= m_asset.buffers.size()) {
                m_view_problems[view_index] = fmt::format("bufferView {} names buffer {}, the file has {}", view_index, view.bufferIndex, m_asset.buffers.size());
                continue;
            }
            std::uint64_t buffer_size = m_asset.buffers[view.bufferIndex].byteLength;
            // A buffer without bytes keeps its views: load_eager_buffer_views() refuses the file when one is needed.
            if ((view.bufferIndex < m_arguments.buffer_sizes.size()) && m_arguments.buffer_sizes[view.bufferIndex].has_value()) {
                buffer_size = std::min(buffer_size, m_arguments.buffer_sizes[view.bufferIndex].value());
            }
            if ((view.byteOffset > buffer_size) || (view.byteLength > (buffer_size - view.byteOffset))) {
                m_view_problems[view_index] = fmt::format(
                    "bufferView {} has {} bytes at {}, buffer {} has {}",
                    view_index, view.byteLength, view.byteOffset, view.bufferIndex, buffer_size
                );
            }
        }
    }

    // Empty when `count` elements at `byte_offset` of the view are in it.
    [[nodiscard]] auto find_range_problem(
        const std::size_t view_index,
        const std::size_t byte_offset,
        const std::size_t count,
        const std::size_t element_size,
        const std::size_t stride
    ) const -> std::string
    {
        if (view_index >= m_asset.bufferViews.size()) {
            return fmt::format("names bufferView {}, the file has {}", view_index, m_asset.bufferViews.size());
        }
        if (!m_view_problems[view_index].empty()) {
            return m_view_problems[view_index];
        }
        const std::size_t view_size = m_asset.bufferViews[view_index].byteLength;
        if (count == 0) {
            return (byte_offset > view_size) ? fmt::format("starts at {}, bufferView {} has {} bytes", byte_offset, view_index, view_size) : std::string{};
        }
        if (stride < element_size) {
            return fmt::format("has elements of {} bytes, bufferView {} has a stride of {}", element_size, view_index, stride);
        }
        if (
            (byte_offset > view_size) ||
            (element_size > (view_size - byte_offset)) ||
            ((count - 1) > ((view_size - byte_offset - element_size) / stride))
        ) {
            return fmt::format("has {} elements of {} bytes at {}, bufferView {} has {} bytes", count, element_size, byte_offset, view_index, view_size);
        }
        return {};
    }

    [[nodiscard]] auto find_accessor_problem(const fastgltf::Accessor& accessor) const -> std::string
    {
        const std::size_t element_size = fastgltf::getElementByteSize(accessor.type, accessor.componentType);
        if (element_size == 0) {
            return "has no valid type";
        }
        if (accessor.bufferViewIndex.has_value()) {
            const std::size_t view_index = accessor.bufferViewIndex.value();
            const std::size_t stride     = ((view_index < m_asset.bufferViews.size()) && m_asset.bufferViews[view_index].byteStride.has_value())
                ? m_asset.bufferViews[view_index].byteStride.value()
                : element_size;
            std::string problem = find_range_problem(view_index, accessor.byteOffset, accessor.count, element_size, stride);
            if (!problem.empty()) {
                return problem;
            }
        } else if (accessor.count > c_max_element_count_without_bytes) {
            return fmt::format("has {} elements and no bufferView, at most {} are read", accessor.count, c_max_element_count_without_bytes);
        }
        if (!accessor.sparse) {
            return {};
        }
        const fastgltf::SparseAccessor& sparse = *accessor.sparse;
        if (sparse.count > accessor.count) {
            return fmt::format("has {} elements and {} sparse ones", accessor.count, sparse.count);
        }
        if (!is_unsigned_integer(sparse.indexComponentType)) {
            return "has sparse indices that are no unsigned integers";
        }
        const std::size_t index_size = fastgltf::getComponentByteSize(sparse.indexComponentType);
        std::string problem = find_range_problem(sparse.indicesBufferView, sparse.indicesByteOffset, sparse.count, index_size, index_size);
        if (problem.empty()) {
            problem = find_range_problem(sparse.valuesBufferView, sparse.valuesByteOffset, sparse.count, element_size, element_size);
        }
        return problem.empty() ? problem : fmt::format("sparse data {}", problem);
    }

    void check_accessors()
    {
        m_accessor_problems.reserve(m_asset.accessors.size());
        for (const fastgltf::Accessor& accessor : m_asset.accessors) {
            m_accessor_problems.push_back(find_accessor_problem(accessor));
        }
    }

    // Empty when the accessor can be read.
    [[nodiscard]] auto get_accessor_problem(const std::size_t accessor_index) const -> std::string
    {
        if (accessor_index >= m_accessor_problems.size()) {
            return fmt::format("accessor {} is not in the file, which has {}", accessor_index, m_accessor_problems.size());
        }
        const std::string& problem = m_accessor_problems[accessor_index];
        return problem.empty() ? problem : fmt::format("accessor {} {}", accessor_index, problem);
    }

    [[nodiscard]] auto get_accessor_problem(const std::size_t accessor_index, const fastgltf::AccessorType type) const -> std::string
    {
        std::string problem = get_accessor_problem(accessor_index);
        if (problem.empty() && (m_asset.accessors[accessor_index].type != type)) {
            problem = fmt::format(
                "accessor {} is {}, not {}",
                accessor_index, fastgltf::internal::getAccessorTypeName(m_asset.accessors[accessor_index].type), fastgltf::internal::getAccessorTypeName(type)
            );
        }
        return problem;
    }

    [[nodiscard]] auto get_index_accessor_problem(const std::size_t accessor_index) const -> std::string
    {
        std::string problem = get_accessor_problem(accessor_index, fastgltf::AccessorType::Scalar);
        if (problem.empty() && !is_unsigned_integer(m_asset.accessors[accessor_index].componentType)) {
            problem = fmt::format("accessor {} holds no unsigned integers", accessor_index);
        }
        return problem;
    }

    // Nothing reads a damaged view any more except by a raw index of an extension: that finds an empty one.
    void replace_damaged_buffer_views()
    {
        std::optional<std::size_t> empty_buffer;
        for (std::size_t view_index = 0; view_index < m_view_problems.size(); ++view_index) {
            if (m_view_problems[view_index].empty()) {
                continue;
            }
            if (!empty_buffer.has_value()) {
                empty_buffer = m_asset.buffers.size();
                fastgltf::Buffer buffer{};
                buffer.byteLength = 0;
                buffer.data       = fastgltf::sources::Vector{};
                m_asset.buffers.push_back(std::move(buffer));
            }
            fastgltf::BufferView& view = m_asset.bufferViews[view_index];
            view.bufferIndex = empty_buffer.value();
            view.byteOffset  = 0;
            view.byteLength  = 0;
        }
    }

    // --- Textures and materials ------------------------------------------------

    void check_textures()
    {
        for (std::size_t image_index = 0; image_index < m_asset.images.size(); ++image_index) {
            fastgltf::Image& image = m_asset.images[image_index];
            const fastgltf::sources::BufferView* const source = std::get_if<fastgltf::sources::BufferView>(&image.data);
            if (source == nullptr) {
                continue;
            }
            const std::size_t view_index = source->bufferViewIndex;
            const std::string problem    = find_range_problem(view_index, 0, 0, 1, 1);
            if (!problem.empty()) {
                warn("{}: {} - left out", describe("image", image_index, image.name), problem);
                image.data = std::monostate{};
            }
        }
        for (std::size_t texture_index = 0; texture_index < m_asset.textures.size(); ++texture_index) {
            fastgltf::Texture& texture     = m_asset.textures[texture_index];
            const std::string  owner       = describe("texture", texture_index, texture.name);
            const std::size_t  image_count = m_asset.images.size();
            check_reference(texture.samplerIndex,     m_asset.samplers.size(), owner, "sampler");
            check_reference(texture.imageIndex,       image_count,             owner, "image");
            check_reference(texture.basisuImageIndex, image_count,             owner, "image");
            check_reference(texture.ddsImageIndex,    image_count,             owner, "image");
            check_reference(texture.webpImageIndex,   image_count,             owner, "image");
        }
    }

    template <typename Optional_texture_info>
    void check_texture_info(Optional_texture_info& texture_info, const std::string_view owner)
    {
        if (texture_info.has_value() && (texture_info->textureIndex >= m_asset.textures.size())) {
            warn("{} names texture {}, the file has {} - left out", owner, texture_info->textureIndex, m_asset.textures.size());
            texture_info.reset();
        }
    }

    // The slots the importer reads.
    void check_materials()
    {
        for (std::size_t material_index = 0; material_index < m_asset.materials.size(); ++material_index) {
            fastgltf::Material& material = m_asset.materials[material_index];
            const std::string   owner    = describe("material", material_index, material.name);
            check_texture_info(material.normalTexture,                    owner);
            check_texture_info(material.occlusionTexture,                 owner);
            check_texture_info(material.emissiveTexture,                  owner);
            check_texture_info(material.pbrData.baseColorTexture,         owner);
            check_texture_info(material.pbrData.metallicRoughnessTexture, owner);
        }
    }

    // --- Meshes ----------------------------------------------------------------

    // Why the primitive cannot be built. One without indices is the importer's to skip: a valid file has them.
    [[nodiscard]] auto find_primitive_problem(const fastgltf::Primitive& primitive) const -> std::string
    {
        if (!primitive.indicesAccessor.has_value() && primitive.attributes.empty()) {
            return {};
        }
        if (primitive.indicesAccessor.has_value()) {
            std::string problem = get_index_accessor_problem(primitive.indicesAccessor.value());
            if (problem.empty() && (m_asset.accessors[primitive.indicesAccessor.value()].count == 0)) {
                problem = "it has no index";
            }
            if (!problem.empty()) {
                return problem;
            }
        }
        const std::vector<fastgltf::Attribute>::const_iterator position = primitive.findAttribute("POSITION");
        if (position == primitive.attributes.cend()) {
            return "it has no POSITION";
        }
        std::string position_problem = get_accessor_problem(position->accessorIndex, fastgltf::AccessorType::Vec3);
        if (!position_problem.empty()) {
            return fmt::format("POSITION: {}", position_problem);
        }
        for (const fastgltf::Attribute& attribute : primitive.attributes) {
            const std::string problem = get_accessor_problem(attribute.accessorIndex);
            if (!problem.empty()) {
                return fmt::format("{}: {}", std::string_view{attribute.name}, problem);
            }
        }
        return {};
    }

    void check_meshes()
    {
        for (std::size_t mesh_index = 0; mesh_index < m_asset.meshes.size(); ++mesh_index) {
            fastgltf::Mesh& mesh = m_asset.meshes[mesh_index];
            for (std::size_t primitive_index = 0; primitive_index < mesh.primitives.size(); ++primitive_index) {
                fastgltf::Primitive& primitive = mesh.primitives[primitive_index];
                const std::string    problem   = find_primitive_problem(primitive);
                if (!problem.empty()) {
                    warn("{} primitive {}: {} - left out", describe("mesh", mesh_index, mesh.name), primitive_index, problem);
                    primitive.attributes.clear();
                    primitive.indicesAccessor.reset();
                }
                if (primitive.materialIndex.has_value() || !primitive.mappings.empty()) {
                    const std::string owner = fmt::format("{} primitive {}", describe("mesh", mesh_index, mesh.name), primitive_index);
                    check_reference(primitive.materialIndex, m_asset.materials.size(), owner, "material");
                    std::erase_if(primitive.mappings, [this, &owner](const fastgltf::MaterialMapping& mapping) -> bool {
                        const bool is_damaged =
                            (mapping.materialIndex >= m_asset.materials.size()) ||
                            (mapping.variantIndex  >= m_asset.materialVariants.size());
                        if (is_damaged) {
                            warn(
                                "{} maps material {} of {} for variant {} of {} - left out",
                                owner, mapping.materialIndex, m_asset.materials.size(), mapping.variantIndex, m_asset.materialVariants.size()
                            );
                        }
                        return is_damaged;
                    });
                }
            }
        }
    }

    // ERHE_geometry: the accessors and views its JSON names (doc/gltf_extensions/ERHE_geometry.md).
    // Fields that are missing or no numbers are the reader's to report.
    void check_geometry_extension(const Gltf_primitive_key& key, const std::string& json)
    {
        simdjson::dom::element root;
        if (m_json_parser.parse(json).get(root) != simdjson::SUCCESS) {
            return;
        }
        std::string           problem;
        std::set<std::size_t> accessors;
        std::set<std::size_t> views;
        for (const char* const field : {"facet_vertex_counts", "facet_vertex_indices", "edge_vertices"}) {
            std::uint64_t accessor_index = 0;
            if (root[field].get_uint64().get(accessor_index) != simdjson::SUCCESS) {
                continue;
            }
            const std::string accessor_problem = get_index_accessor_problem(static_cast<std::size_t>(accessor_index));
            if (!accessor_problem.empty()) {
                problem = fmt::format("{}: {}", field, accessor_problem);
                break;
            }
            accessors.insert(static_cast<std::size_t>(accessor_index));
        }
        simdjson::dom::array attributes;
        if (problem.empty() && (root["attributes"].get_array().get(attributes) == simdjson::SUCCESS)) {
            for (const simdjson::dom::element attribute : attributes) {
                std::uint64_t view_index = 0;
                if (attribute["buffer_view"].get_uint64().get(view_index) != simdjson::SUCCESS) {
                    continue;
                }
                problem = find_range_problem(static_cast<std::size_t>(view_index), 0, 0, 1, 1);
                if (!problem.empty()) {
                    break;
                }
                views.insert(static_cast<std::size_t>(view_index));
            }
        }
        if (!problem.empty()) {
            warn("ERHE_geometry of mesh {} primitive {}: {} - its triangles are read instead", key.first, key.second, problem);
            m_result.refused_geometries.insert(key);
            return;
        }
        m_result.geometry_accessors.merge(accessors);
        m_result.geometry_views    .merge(views);
    }

    // --- Skins and animations --------------------------------------------------

    [[nodiscard]] auto find_skin_problem(const fastgltf::Skin& skin) const -> std::string
    {
        for (const std::size_t joint_index : skin.joints) {
            if (joint_index >= m_asset.nodes.size()) {
                return fmt::format("joint node {} is not in the file, which has {}", joint_index, m_asset.nodes.size());
            }
        }
        if (skin.inverseBindMatrices.has_value()) {
            const std::size_t accessor_index = skin.inverseBindMatrices.value();
            std::string       problem        = get_accessor_problem(accessor_index, fastgltf::AccessorType::Mat4);
            if (problem.empty() && (m_asset.accessors[accessor_index].count < skin.joints.size())) {
                problem = fmt::format("it has {} joints and {} matrices", skin.joints.size(), m_asset.accessors[accessor_index].count);
            }
            return problem;
        }
        return {};
    }

    // A skin that is left out keeps its place in the file, without joints.
    void check_skins()
    {
        for (std::size_t skin_index = 0; skin_index < m_asset.skins.size(); ++skin_index) {
            fastgltf::Skin&   skin    = m_asset.skins[skin_index];
            const std::string owner   = describe("skin", skin_index, skin.name);
            const std::string problem = find_skin_problem(skin);
            if (!problem.empty()) {
                warn("{}: {} - left out, its meshes are not skinned", owner, problem);
                skin.joints.clear();
                skin.inverseBindMatrices.reset();
            }
            check_reference(skin.skeleton, m_asset.nodes.size(), owner, "node");
        }
    }

    // An accessor without elements: what a damaged animation sampler reads.
    [[nodiscard]] auto get_empty_accessor() -> std::size_t
    {
        if (!m_empty_accessor.has_value()) {
            fastgltf::Accessor accessor{};
            accessor.count         = 0;
            accessor.type          = fastgltf::AccessorType::Scalar;
            accessor.componentType = fastgltf::ComponentType::Float;
            m_empty_accessor = m_asset.accessors.size();
            m_asset.accessors.push_back(std::move(accessor));
            m_accessor_problems.emplace_back();
        }
        return m_empty_accessor.value();
    }

    void check_animations()
    {
        for (std::size_t animation_index = 0; animation_index < m_asset.animations.size(); ++animation_index) {
            fastgltf::Animation& animation = m_asset.animations[animation_index];
            const std::string    owner     = describe("animation", animation_index, animation.name);
            for (std::size_t sampler_index = 0; sampler_index < animation.samplers.size(); ++sampler_index) {
                fastgltf::AnimationSampler& sampler = animation.samplers[sampler_index];
                std::string                 problem = get_accessor_problem(sampler.inputAccessor, fastgltf::AccessorType::Scalar);
                if (problem.empty()) {
                    problem = get_accessor_problem(sampler.outputAccessor);
                }
                if (!problem.empty()) {
                    warn("{} sampler {}: {} - its channels are left out", owner, sampler_index, problem);
                    sampler.inputAccessor  = get_empty_accessor();
                    sampler.outputAccessor = get_empty_accessor();
                }
            }
            std::erase_if(animation.channels, [this, &animation, &owner](const fastgltf::AnimationChannel& channel) -> bool {
                if (channel.samplerIndex >= animation.samplers.size()) {
                    warn("{} has a channel of sampler {}, it has {} - left out", owner, channel.samplerIndex, animation.samplers.size());
                    return true;
                }
                if (channel.nodeIndex.has_value() && (channel.nodeIndex.value() >= m_asset.nodes.size())) {
                    warn("{} has a channel of node {}, the file has {} - left out", owner, channel.nodeIndex.value(), m_asset.nodes.size());
                    return true;
                }
                return false;
            });
        }
    }

    // --- What a node names -----------------------------------------------------

    [[nodiscard]] auto find_instancing_problem(const fastgltf::Node& node) const -> std::string
    {
        for (const fastgltf::Attribute& attribute : node.instancingAttributes) {
            const std::string_view name{attribute.name};
            const std::string problem =
                ((name == "TRANSLATION") || (name == "SCALE")) ? get_accessor_problem(attribute.accessorIndex, fastgltf::AccessorType::Vec3) :
                (name == "ROTATION")                           ? get_accessor_problem(attribute.accessorIndex, fastgltf::AccessorType::Vec4) :
                                                                 get_accessor_problem(attribute.accessorIndex);
            if (!problem.empty()) {
                return fmt::format("{}: {}", name, problem);
            }
        }
        return {};
    }

    void check_physics_geometry(fastgltf::Geometry& geometry, const std::string_view owner)
    {
        check_reference(geometry.shape, m_asset.shapes.size(), owner, "physics shape");
        check_reference(geometry.mesh,  m_asset.meshes.size(), owner, "mesh");
    }

    void check_rigid_body(fastgltf::PhysicsRigidBody& rigid_body, const std::string_view owner)
    {
        if (rigid_body.collider.has_value()) {
            fastgltf::Collider& collider = rigid_body.collider.value();
            check_physics_geometry(collider.geometry, owner);
            check_reference(collider.physicsMaterial, m_asset.physicsMaterials.size(), owner, "physics material");
            check_reference(collider.collisionFilter, m_asset.collisionFilters.size(), owner, "collision filter");
        }
        if (rigid_body.trigger.has_value()) {
            if (fastgltf::GeometryTrigger* const trigger = std::get_if<fastgltf::GeometryTrigger>(&rigid_body.trigger.value()); trigger != nullptr) {
                check_physics_geometry(trigger->geometry, owner);
                check_reference(trigger->collisionFilter, m_asset.collisionFilters.size(), owner, "collision filter");
            }
        }
        if (rigid_body.joint.has_value() && (rigid_body.joint->joint >= m_asset.physicsJoints.size())) {
            warn("{} names physics joint {}, the file has {} - left out", owner, rigid_body.joint->joint, m_asset.physicsJoints.size());
            rigid_body.joint.reset();
        }
    }

    void check_nodes()
    {
        for (std::size_t node_index = 0; node_index < m_asset.nodes.size(); ++node_index) {
            fastgltf::Node&   node  = m_asset.nodes[node_index];
            const std::string owner = node_name(node_index);
            check_reference(node.meshIndex,          m_asset.meshes.size(),         owner, "mesh");
            check_reference(node.skinIndex,          m_asset.skins.size(),          owner, "skin");
            check_reference(node.cameraIndex,        m_asset.cameras.size(),        owner, "camera");
            check_reference(node.lightIndex,         m_asset.lights.size(),         owner, "light");
            check_reference(node.externalAssetIndex, m_asset.externalAssets.size(), owner, "external asset");
            const std::string instancing_problem = find_instancing_problem(node);
            if (!instancing_problem.empty()) {
                warn("{}: instancing {} - left out, the mesh is placed once", owner, instancing_problem);
                node.instancingAttributes.clear();
            }
            if (node.physicsRigidBody) {
                check_rigid_body(*node.physicsRigidBody, owner);
            }
        }
    }

    fastgltf::Asset&            m_asset;
    const Gltf_check_arguments& m_arguments;
    Gltf_check_result&          m_result;
    std::vector<bool>           m_is_placed;
    std::vector<bool>           m_is_child;
    std::vector<std::string>    m_view_problems;     // per bufferView, empty: can be read
    std::vector<std::string>    m_accessor_problems; // per accessor, empty: can be read
    std::optional<std::size_t>  m_empty_accessor;
    simdjson::dom::parser       m_json_parser;
};

} // anonymous namespace

auto check_gltf(fastgltf::Asset& asset, const Gltf_check_arguments& arguments) -> Gltf_check_result
{
    Gltf_check_result result;
    Gltf_checker{asset, arguments, result}.check();
    return result;
}

} // namespace erhe::gltf
