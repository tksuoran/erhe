#include "texture_graph/nodes/texture_sdf_render_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_payload.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "scene/scene_root.hpp"

#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <cfloat>

namespace editor {

// The descriptor of one emitted function and the library function texts it includes.
class Sdf_render_program
{
public:
    erhe::texgen::Node_descriptor             descriptor;
    std::vector<erhe::texgen::Global_chunk>   chunks; // descriptor.includes points here
};

namespace {

constexpr const char* c_flip_v_parameter = "flip_v";

// The composer puts the node's name in, unique in a program and equal for equal graphs (doc/erhe/texgen.md).
constexpr const char* c_name_suffix       = "_$name";
constexpr const char* c_slot_uniform_name = "sdf_slots_$name";

[[nodiscard]] auto color_index_parameter_name(const std::size_t index) -> std::string
{
    return fmt::format("color_index_{}", index);
}

// flip_v, then the color index table (doc/plans/material_maker_import.md R8, R9).
[[nodiscard]] auto sdf_render_parameters() -> const std::vector<erhe::texgen::Parameter_descriptor>&
{
    static const std::vector<erhe::texgen::Parameter_descriptor> parameters = []() {
        std::vector<erhe::texgen::Parameter_descriptor> result;
        result.push_back(erhe::texgen::Parameter_descriptor{
            .name         = c_flip_v_parameter,
            .label        = "Flip V",
            .kind         = erhe::texgen::Parameter_kind::bool_parameter,
            .default_bool = true // a node from the palette; an import writes false
        });
        for (std::size_t i = 0; i < sdf_render_color_index_count; ++i) {
            result.push_back(erhe::texgen::Parameter_descriptor{
                .name          = color_index_parameter_name(i),
                .label         = fmt::format("Color index {}", i),
                .kind          = erhe::texgen::Parameter_kind::float_parameter,
                .default_float = static_cast<float>(i),
                .min_value     = 0.0f,
                .max_value     = static_cast<float>(sdf_render_color_index_count - 1),
                .step          = 0.01f
            });
        }
        return result;
    }();
    return parameters;
}

// The march and normal functions of raymarching.mmg with sdf_map<suffix> in the place of $sdf.
[[nodiscard]] auto make_instance(const std::string& sdf_map) -> std::string
{
    std::string table_values;
    for (std::size_t i = 0; i < sdf_render_color_index_count; ++i) {
        table_values += fmt::format("{}$color_index_{}", (i == 0) ? "" : ", ", i);
    }
    return fmt::format(
        "vec2 sdf_host_raymarch_$name(vec2 uv) {{\n"
        "\tvec3 ro = vec3(uv-vec2(0.5), 1.0);\n"
        "\tvec3 rd = vec3(0.0, 0.0, -1.0);\n"
        "\tfloat dO = 0.0;\n"
        "\tfloat c = 0.0;\n"
        "\tfor (int i=0; i < 100; i++) {{\n"
        "\t\tvec3 p = ro + rd*dO;\n"
        "\t\tvec2 dS = {0}(p);\n"
        "\t\tdO += dS.x;\n"
        "\t\tif (dO >= 1.0) {{\n"
        "\t\t\tbreak;\n"
        "\t\t}} else if (abs(dS.x) < 0.0001) {{\n"
        "\t\t\tc = dS.y;\n"
        "\t\t\tbreak;\n"
        "\t\t}}\n"
        "\t}}\n"
        "\treturn vec2(dO, c);\n"
        "}}\n"
        "\n"
        "vec3 sdf_host_normal_$name(vec3 p) {{\n"
        "\tif (p.z <= 0.0) {{\n"
        "\t\treturn vec3(0.0, 0.0, -1.0);\n"
        "\t}}\n"
        "\tfloat d = {0}(p).x;\n"
        "\tfloat e = .001;\n"
        "\tvec3 n = d - vec3(\n"
        "\t\t{0}(p-vec3(e, 0.0, 0.0)).x,\n"
        "\t\t{0}(p-vec3(0.0, e, 0.0)).x,\n"
        "\t\t{0}(p-vec3(0.0, 0.0, e)).x);\n"
        "\treturn vec3(-1.0, -1.0, -1.0)*normalize(n);\n"
        "}}\n"
        "\n"
        "float sdf_host_color_index_$name(float id) {{\n"
        "\tfloat table[{1}] = float[{1}]({2});\n"
        "\treturn table[clamp(int(floor(id + 0.5)), 0, {3})];\n"
        "}}\n",
        sdf_map, sdf_render_color_index_count, table_values, sdf_render_color_index_count - 1
    );
}

[[nodiscard]] auto make_program(const erhe::sdf::Sdf_glsl_program& emitted) -> std::shared_ptr<const Sdf_render_program>
{
    std::shared_ptr<Sdf_render_program> program = std::make_shared<Sdf_render_program>();
    program->chunks.reserve(emitted.library_functions.size());
    for (const erhe::sdf::Sdf_glsl_library_function& library_function : emitted.library_functions) {
        program->chunks.push_back(erhe::texgen::Global_chunk{.name = library_function.name, .code = library_function.source});
    }
    erhe::texgen::Node_descriptor& descriptor = program->descriptor;
    descriptor.name     = "sdf_render";
    descriptor.label    = "SDF Render";
    descriptor.category = "SDF";
    // Material Maker marches from uv as it is; flip_v marches from (u, 1 - v).
    const std::string uv = "($flip_v ? vec2(($uv).x, 1.0 - ($uv).y) : ($uv))";
    descriptor.code = fmt::format("vec2 $(name_uv)_d = sdf_host_raymarch_$name({});", uv);
    descriptor.outputs = {
        erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::grayscale, .expression = "clamp(1.0-$(name_uv)_d.x, 0.0, 1.0)"},
        erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::rgb,       .expression = fmt::format("vec3(0.5)+0.5*sdf_host_normal_$name(vec3({}-vec2(0.5), 1.0-$(name_uv)_d.x))", uv)},
        erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::grayscale, .expression = "sdf_host_color_index_$name($(name_uv)_d.y)"}
    };
    descriptor.parameters = sdf_render_parameters();
    for (const erhe::texgen::Global_chunk& chunk : program->chunks) {
        descriptor.includes.push_back(&chunk);
    }
    descriptor.node_global = emitted.function_source;
    descriptor.instance    = make_instance(std::string{"sdf_map"} + c_name_suffix);
    return program;
}

} // anonymous namespace

auto c_str(const Sdf_render_state state) -> const char*
{
    switch (state) {
        case Sdf_render_state::rendering: return "rendering";
        case Sdf_render_state::missing:   return "missing";
        case Sdf_render_state::failed:    return "failed";
        default:                          return "?";
    }
}

Texture_sdf_render_node::Texture_sdf_render_node(App_context& context)
    : Texture_graph_node{"SDF Render"}
    , m_context         {context}
{
    make_output_pin(Texture_pin_key::grayscale, "height");
    make_output_pin(Texture_pin_key::rgb,       "normal");
    make_output_pin(Texture_pin_key::grayscale, "color index");

    const std::vector<erhe::texgen::Parameter_descriptor>& parameters = sdf_render_parameters();
    m_parameter_values.resize(parameters.size());
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        m_parameter_values[i].float_value = parameters[i].default_float;
        m_parameter_values[i].bool_value  = parameters[i].default_bool;
    }
    m_error = "no Graph Mesh";
}

Texture_sdf_render_node::~Texture_sdf_render_node() noexcept = default;

auto Texture_sdf_render_node::descriptor() const -> const erhe::texgen::Node_descriptor*
{
    return m_program ? &m_program->descriptor : nullptr;
}

void Texture_sdf_render_node::configure(erhe::texgen::Compose_node& compose_node) const
{
    const std::vector<erhe::texgen::Parameter_descriptor>& parameters = sdf_render_parameters();
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        const erhe::texgen::Parameter_descriptor& parameter = parameters[i];
        if (parameter.kind == erhe::texgen::Parameter_kind::bool_parameter) {
            compose_node.set_bool(parameter.name, m_parameter_values[i].bool_value);
        } else {
            compose_node.set_float(parameter.name, m_parameter_values[i].float_value);
        }
    }
    // The slots are uniform values: a float edit in the geometry graph compiles nothing.
    compose_node.set_vec4_array_uniform(c_slot_uniform_name, m_slots);
}

auto Texture_sdf_render_node::is_waiting_for_source() const -> bool
{
    const std::shared_ptr<Graph_mesh> graph_mesh = m_graph_mesh.lock();
    if (!graph_mesh) {
        return false;
    }
    // Published, but its message has not marked this node dirty yet.
    if (graph_mesh->get_sdf_function_output(m_output_name) != m_function) {
        return true;
    }
    return (m_context.geometry_graph_window != nullptr) && m_context.geometry_graph_window->is_evaluation_pending(*graph_mesh);
}

void Texture_sdf_render_node::subscribe()
{
    if (m_subscribed || (m_context.app_message_bus == nullptr)) {
        return;
    }
    // Weak, so a message dispatched while the node is being released does not reach a dead node.
    const std::weak_ptr<erhe::graph::Node> weak_node = node_from_this();
    m_sdf_function_subscription = m_context.app_message_bus->graph_mesh_sdf_function.subscribe(
        [weak_node](Graph_mesh_sdf_function_message& message) {
            const std::shared_ptr<erhe::graph::Node> node = weak_node.lock();
            if (node) {
                static_cast<Texture_sdf_render_node*>(node.get())->on_sdf_function(message);
            }
        }
    );
    m_items_removed_subscription = m_context.app_message_bus->items_removed.subscribe(
        [weak_node](Items_removed_message& message) {
            const std::shared_ptr<erhe::graph::Node> node = weak_node.lock();
            if (node) {
                static_cast<Texture_sdf_render_node*>(node.get())->on_items_removed(message);
            }
        }
    );
    m_subscribed = true;
}

void Texture_sdf_render_node::on_sdf_function(Graph_mesh_sdf_function_message& message)
{
    if (message.name != m_output_name) {
        return;
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = message.graph_mesh.lock();
    if (!graph_mesh) {
        return;
    }
    const std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock();
    if (held) {
        if (graph_mesh != held) {
            return;
        }
    } else {
        // A Graph Mesh that arrives after the node: the evaluation resolves it by name.
        erhe::Item_host* const host = get_item_host();
        if (
            (host == nullptr) ||
            (graph_mesh->get_item_host() != host) ||
            (graph_mesh->get_name() != m_graph_mesh_name) ||
            (m_context.app_scenes == nullptr) ||
            !m_context.app_scenes->is_host_registered(host)
        ) {
            return;
        }
    }
    mark_dirty();
}

void Texture_sdf_render_node::on_items_removed(Items_removed_message& message)
{
    const std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock();
    if (held && message.removed->lookup.contains(held.get())) {
        release();
        mark_dirty();
    }
}

void Texture_sdf_render_node::release()
{
    if (const std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock(); held) {
        m_graph_mesh_name = held->get_name(); // the current name (a rename follows), so it resolves again
    }
    m_graph_mesh.reset();
    m_function.reset();
    m_program.reset();
    m_slots.clear();
    m_source_hash = 0;
}

void Texture_sdf_render_node::on_removed_from_graph()
{
    // A removed node waits in the undo history: it holds no Graph Mesh and hears no message there.
    release();
    m_sdf_function_subscription  = {};
    m_items_removed_subscription = {};
    m_subscribed = false;
    m_preview_texture.reset();
}

auto Texture_sdf_render_node::resolve() -> std::shared_ptr<Graph_mesh>
{
    if (std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock(); held) {
        return held;
    }
    if (m_graph_mesh_name.empty() || (m_context.app_scenes == nullptr)) {
        return {};
    }
    // Only the hosting scene's library, and only while that scene is open (doc/editor/coding_rules.md).
    erhe::Item_host* const host = get_item_host();
    if ((host == nullptr) || !m_context.app_scenes->is_host_registered(host)) {
        return {};
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!library) {
        return {};
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
    for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
        if (graph_mesh->get_name() == m_graph_mesh_name) {
            m_graph_mesh = graph_mesh;
            return graph_mesh;
        }
    }
    return {};
}

void Texture_sdf_render_node::set_missing(std::string&& error)
{
    m_function.reset();
    m_program.reset();
    m_slots.clear();
    m_source_hash = 0;
    m_state       = Sdf_render_state::missing;
    m_error       = std::move(error);
}

void Texture_sdf_render_node::update_program()
{
    const std::string accessor_prefix = texture_graph_compose_options().uniform_accessor_prefix;
    erhe::sdf::Sdf_glsl_emitter      emitter;
    const erhe::sdf::Sdf_glsl_program emitted = emitter.emit(
        *m_function,
        erhe::sdf::Sdf_glsl_emit_options{.name_suffix = c_name_suffix, .slot_array = accessor_prefix + c_slot_uniform_name}
    );

    std::string failure;
    if (!emitted.unsupported.empty()) {
        failure = fmt::format("the function has no GLSL form: {}", emitted.unsupported);
    } else if (emitted.over_capacity) {
        failure = fmt::format("the function needs {} parameter slots, over {}", emitted.parameter_slots.size(), erhe::sdf::sdf_glsl_parameter_capacity);
    } else if (!emitted.buffer_entries.empty()) {
        failure = "the function reads a grid (sdf_buffer)";
    }
    if (!failure.empty()) {
        if (failure != m_error) {
            log_graph_editor->warn("SDF Render '{}': {}", get_name(), failure);
        }
        m_program.reset();
        m_slots.clear();
        m_source_hash = 0;
        m_state       = Sdf_render_state::failed;
        m_error       = std::move(failure);
        return;
    }

    // GLSL has no zero-length arrays.
    m_slots.resize(std::max<std::size_t>(emitted.parameter_slots.size(), 1));
    for (std::size_t i = 0, end = m_slots.size(); i < end; ++i) {
        const glm::vec4 slot = (i < emitted.parameter_slots.size()) ? emitted.parameter_slots[i] : glm::vec4{0.0f};
        m_slots[i] = std::array<float, 4>{slot.x, slot.y, slot.z, slot.w};
    }
    // The source depends on the topology only, so a float edit keeps the descriptor.
    if (!m_program || (emitted.source_hash != m_source_hash)) {
        m_program     = make_program(emitted);
        m_source_hash = emitted.source_hash;
    }
    m_state = Sdf_render_state::rendering;
    m_error.clear();
}

void Texture_sdf_render_node::evaluate(Texture_graph&)
{
    subscribe();
    const std::shared_ptr<Graph_mesh> graph_mesh = resolve();
    if (m_graph_mesh_name.empty() && !graph_mesh) {
        set_missing("no Graph Mesh");
    } else if (!graph_mesh) {
        set_missing(fmt::format("the scene's library has no Graph Mesh '{}'", m_graph_mesh_name));
    } else {
        const std::shared_ptr<const erhe::sdf::Sdf_function> function = graph_mesh->get_sdf_function_output(m_output_name);
        if (!function) {
            set_missing(fmt::format("Graph Mesh '{}' publishes no function '{}'", graph_mesh->get_name(), m_output_name));
        } else if (function != m_function) {
            m_function = function;
            update_program();
        }
    }

    // Without a program the outputs have no producer: links from them read as unconnected.
    static constexpr std::array<erhe::texgen::Value_type, 3> types{
        erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::grayscale
    };
    for (std::size_t i = 0, end = types.size(); i < end; ++i) {
        Texture_payload payload{};
        if (m_program) {
            payload.source_node  = this;
            payload.output_index = i;
            payload.value_type   = types[i];
        }
        set_output(i, payload);
    }
    if (!m_program) {
        m_preview_texture.reset();
    }
}

void Texture_sdf_render_node::imgui()
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!library) {
        graph_text_line();
        ImGui::TextUnformatted("(no scene)");
        return;
    }
    std::shared_ptr<Graph_mesh> selected = m_graph_mesh.lock();
    graph_parameter_row("Graph Mesh");
    if (library->combo<Graph_mesh>(m_context, "##graph_mesh", selected, true)) {
        m_graph_mesh_name = selected ? selected->get_name() : std::string{};
        m_graph_mesh      = selected;
        mark_dirty();
    }
    graph_parameter_row("Output");
    ImGui::InputText("##output", &m_output_name);
    // Committed when the input defocuses, not on every keystroke.
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        mark_dirty();
    }
    const std::vector<erhe::texgen::Parameter_descriptor>& parameters = sdf_render_parameters();
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (texture_parameter_widget(parameters[i], m_parameter_values[i], content_scale())) {
            mark_dirty();
        }
        ImGui::PopID();
    }
    if (!m_error.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_error.c_str());
    }
}

void Texture_sdf_render_node::write_parameters(nlohmann::json& out) const
{
    // The name is the Graph Mesh's key in the scene's library: its current name (a rename follows), or the missing one's.
    const std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock();
    out["graph_mesh"] = held ? held->get_name() : m_graph_mesh_name;
    out["output"]     = m_output_name;
    const std::vector<erhe::texgen::Parameter_descriptor>& parameters = sdf_render_parameters();
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        if (parameters[i].kind == erhe::texgen::Parameter_kind::bool_parameter) {
            out[parameters[i].name] = m_parameter_values[i].bool_value;
        } else {
            out[parameters[i].name] = m_parameter_values[i].float_value;
        }
    }
}

void Texture_sdf_render_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("graph_mesh") && in["graph_mesh"].is_string()) {
        const std::string name = in["graph_mesh"].get<std::string>();
        const std::shared_ptr<Graph_mesh> held = m_graph_mesh.lock();
        const std::string current = held ? held->get_name() : m_graph_mesh_name;
        if (name != current) {
            m_graph_mesh_name = name;
            m_graph_mesh.reset(); // resolved in the next evaluation, on the main thread
        }
    }
    if (in.contains("output") && in["output"].is_string()) {
        m_output_name = in["output"].get<std::string>();
    }
    const std::vector<erhe::texgen::Parameter_descriptor>& parameters = sdf_render_parameters();
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        const std::string& name = parameters[i].name;
        if (!in.contains(name)) {
            continue;
        }
        const nlohmann::json& value = in[name];
        if (parameters[i].kind == erhe::texgen::Parameter_kind::bool_parameter) {
            if (value.is_boolean()) {
                m_parameter_values[i].bool_value = value.get<bool>();
            }
        } else if (value.is_number()) {
            m_parameter_values[i].float_value = value.get<float>();
        }
    }
    mark_dirty();
}

auto Texture_sdf_render_node::get_state() const -> Sdf_render_state
{
    return m_state;
}

auto Texture_sdf_render_node::get_error() const -> const std::string&
{
    return m_error;
}

auto Texture_sdf_render_node::is_graph_mesh_resolved() const -> bool
{
    return !m_graph_mesh.expired();
}

auto Texture_sdf_render_node::get_source_hash() const -> std::uint64_t
{
    return m_source_hash;
}

auto Texture_sdf_render_node::get_slot_count() const -> std::size_t
{
    return m_slots.size();
}

} // namespace editor
