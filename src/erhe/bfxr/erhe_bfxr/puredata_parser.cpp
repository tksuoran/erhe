#include "erhe_bfxr/puredata_parser.hpp"

#include "erhe_bfxr/embedded_data.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/puredata.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace erhe::bfxr {

namespace {

class Function_info
{
public:
    std::string_view           name;
    Pd_operator                operation;
    std::size_t                input_slots;
    std::array<std::size_t, 2> parameter_indices; // the slot of each constructor argument
    std::size_t                parameter_count;
};

constexpr std::array c_function_info{
    Function_info{"inlet~", Pd_operator::envelope, 0, {},     0},
    Function_info{"noise~", Pd_operator::noise,    0, {},     0},
    Function_info{"*~",     Pd_operator::mul,      2, {1},    1},
    Function_info{"/~",     Pd_operator::div,      2, {1},    1},
    Function_info{"+~",     Pd_operator::add,      2, {1},    1},
    Function_info{"clip~",  Pd_operator::clip,     3, {1, 2}, 2},
    Function_info{"sqrt~",  Pd_operator::sqrt,     1, {},     0},
    Function_info{"osc~",   Pd_operator::osc,      1, {0},    1},
    Function_info{"bp~",    Pd_operator::bp,       3, {1, 2}, 2},
    Function_info{"lop~",   Pd_operator::lop,      2, {1},    1},
    Function_info{"hip~",   Pd_operator::hip,      2, {1},    1},
    Function_info{"vcf~",   Pd_operator::vcf,      3, {1, 2}, 2}
};

constexpr std::string_view c_outlet = "outlet~";

[[nodiscard]] auto to_number(const std::string_view text) -> double
{
    std::string                                 error;
    const std::optional<nlohmann::ordered_json> json = js::parse(text, error);
    if (!json.has_value() || !json->is_number()) {
        ERHE_FATAL("PureData patch: %s is no number", std::string{text}.c_str());
    }
    return json->get<double>();
}

[[nodiscard]] auto to_index(const std::string_view text) -> std::size_t
{
    const double number = to_number(text);
    ERHE_VERIFY((number >= 0.0) && (number < 65536.0)); // more than the objects of any patch
    return static_cast<std::size_t>(number);
}

// The words of the next line of source, which is removed from it
[[nodiscard]] auto take_line(std::string_view& source) -> std::vector<std::string_view>
{
    const std::size_t      end  = std::min(source.find('\n'), source.size());
    const std::string_view line = source.substr(0, end);
    source.remove_prefix(std::min(end + 1, source.size()));

    constexpr std::string_view    separators = " ;\r";
    std::vector<std::string_view> words;
    std::size_t                   begin = line.find_first_not_of(separators);
    while (begin != std::string_view::npos) {
        const std::size_t word_end = std::min(line.find_first_of(separators, begin), line.size());
        words.push_back(line.substr(begin, word_end - begin));
        begin = line.find_first_not_of(separators, word_end);
    }
    return words;
}

class Connection
{
public:
    std::size_t from_ob;
    std::size_t to_ob;
    std::size_t to_slot;
};

class Compiler
{
public:
    explicit Compiler(std::string_view source)
    {
        while (!source.empty()) {
            const std::vector<std::string_view> words = take_line(source);
            if (words.empty() || (words[0] == "#N")) {
                continue;
            }
            ERHE_VERIFY(words.size() >= 5);
            if (words[1] == "obj") {
                m_function_calls.emplace_back(words.begin() + 4, words.end());
            } else if (words[1] == "connect") {
                ERHE_VERIFY(words.size() == 6);
                m_connections.push_back(Connection{.from_ob = to_index(words[2]), .to_ob = to_index(words[4]), .to_slot = to_index(words[5])});
            } else {
                ERHE_FATAL("PureData patch: %s is not supported", std::string{words[1]}.c_str());
            }
        }
    }

    [[nodiscard]] auto compile() -> std::vector<Patch_step>
    {
        const auto outlet = std::ranges::find_if(m_function_calls, [](const std::vector<std::string_view>& call) { return call[0] == c_outlet; });
        ERHE_VERIFY(outlet != m_function_calls.end());
        const std::size_t outlet_node = static_cast<std::size_t>(outlet - m_function_calls.begin());
        m_node_idx.resize(m_function_calls.size());
        assign_variable_names(outlet_node, 0);

        // The order decides which noise~ draws its random numbers first
        std::vector<std::size_t> nodes;
        for (std::size_t node = 0; node < m_function_calls.size(); ++node) {
            if (m_node_idx[node].has_value() && (node != outlet_node)) {
                nodes.push_back(node);
            }
        }
        std::ranges::sort(nodes, [this](const std::size_t a, const std::size_t b) { return m_node_idx[a].value() > m_node_idx[b].value(); });

        m_step_of_node.resize(m_function_calls.size());
        for (const std::size_t node : nodes) {
            add_step(node);
        }
        const Patch_input result = get_connected_input(outlet_node, 0);
        ERHE_VERIFY(result.step.has_value() && ((result.step.value() + 1) == m_steps.size()));
        return std::move(m_steps);
    }

private:
    [[nodiscard]] auto get_info(const std::size_t node) const -> const Function_info&
    {
        const std::string_view name = m_function_calls.at(node)[0];
        const auto             info = std::ranges::find(c_function_info, name, &Function_info::name);
        if (info == c_function_info.end()) {
            ERHE_FATAL("PureData patch: unknown function %s", std::string{name}.c_str());
        }
        return *info;
    }

    [[nodiscard]] auto get_input_slots(const std::size_t node) const -> std::size_t
    {
        return (m_function_calls.at(node)[0] == c_outlet) ? 1 : get_info(node).input_slots;
    }

    // Counts the nodes of the tree from the outlet up; a node reached more than once keeps its last, largest number
    void assign_variable_names(const std::size_t node, const std::size_t depth)
    {
        ERHE_VERIFY(depth < m_function_calls.size()); // else the connections have a cycle
        m_node_idx.at(node) = m_next_idx++;
        const std::size_t input_slots = get_input_slots(node);
        for (std::size_t slot = 0; slot < input_slots; ++slot) {
            for (const Connection& connection : m_connections) {
                if ((connection.to_ob == node) && (connection.to_slot == slot)) {
                    assign_variable_names(connection.from_ob, depth + 1);
                }
            }
        }
    }

    // Several connections to one slot become a polyadd step. No step: nothing is connected.
    [[nodiscard]] auto get_connected_input(const std::size_t node, const std::size_t slot) -> Patch_input
    {
        std::vector<Patch_input> inputs;
        for (const Connection& connection : m_connections) {
            if ((connection.to_ob == node) && (connection.to_slot == slot)) {
                inputs.push_back(Patch_input{.step = m_step_of_node.at(connection.from_ob).value()});
            }
        }
        if (inputs.empty()) {
            return Patch_input{};
        }
        if (inputs.size() == 1) {
            return inputs.front();
        }
        m_steps.push_back(Patch_step{.operation = Pd_operator::polyadd, .inputs = std::move(inputs)});
        return Patch_input{.step = m_steps.size() - 1};
    }

    void add_step(const std::size_t node)
    {
        const std::vector<std::string_view>& call = m_function_calls[node];
        const Function_info&                 info = get_info(node);
        ERHE_VERIFY((call.size() - 1) <= info.parameter_count);
        Patch_step step{.operation = info.operation, .inputs = {}};
        for (std::size_t slot = 0; slot < info.input_slots; ++slot) {
            Patch_input input = get_connected_input(node, slot);
            if (!input.step.has_value()) {
                ERHE_VERIFY(slot > 0); // run() needs a buffer there
                const auto begin     = info.parameter_indices.begin();
                const auto parameter = std::find(begin, begin + info.parameter_count, slot);
                // call[0] is the name; at() also refuses a slot that has neither a connection nor an argument
                input.constant = to_number(call.at(static_cast<std::size_t>(parameter - begin) + 1));
            }
            step.inputs.push_back(input);
        }
        m_steps.push_back(std::move(step));
        m_step_of_node[node] = m_steps.size() - 1;
    }

    std::vector<std::vector<std::string_view>> m_function_calls;
    std::vector<Connection>                    m_connections;
    std::vector<std::optional<std::size_t>>    m_node_idx; // none for an object that does not reach the outlet
    std::size_t                                m_next_idx{0};
    std::vector<std::optional<std::size_t>>    m_step_of_node;
    std::vector<Patch_step>                    m_steps;
};

class Named_patch
{
public:
    std::string_view name;
    Patch            patch;
};

[[nodiscard]] auto load_patches() -> std::vector<Named_patch>
{
    constexpr std::string_view prefix = "puredata/";
    constexpr std::string_view suffix = ".pd";
    std::vector<Named_patch>   patches;
    for (const Embedded_file& file : get_embedded_files()) {
        if (file.name.starts_with(prefix) && file.name.ends_with(suffix)) {
            const std::string_view name = file.name.substr(prefix.size(), file.name.size() - prefix.size() - suffix.size());
            patches.push_back(Named_patch{.name = name, .patch = Patch{file.data}});
        }
    }
    return patches;
}

} // anonymous namespace

Patch::Patch(const std::string_view source)
    : m_steps{Compiler{source}.compile()}
{
}

auto Patch::get_steps() const -> const std::vector<Patch_step>&
{
    return m_steps;
}

auto Patch::run(const std::span<const float> envelope, Random& math_random) const -> std::vector<float>
{
    std::vector<std::vector<float>> signals;
    signals.reserve(m_steps.size());
    for (const Patch_step& step : m_steps) {
        const auto buffer = [&signals, &step](const std::size_t slot) -> const std::vector<float>& {
            return signals[step.inputs[slot].step.value()];
        };
        const auto signal = [&buffer, &step](const std::size_t slot) -> Pd_signal {
            return step.inputs[slot].step.has_value() ? Pd_signal{buffer(slot)} : pd_c(step.inputs[slot].constant);
        };
        switch (step.operation) {
            case Pd_operator::envelope: signals.emplace_back(envelope.begin(), envelope.end());          break;
            case Pd_operator::noise:    signals.push_back(pd_noise(envelope.size(), math_random));       break;
            case Pd_operator::mul:      signals.push_back(pd_mul (buffer(0), signal(1)));                break;
            case Pd_operator::div:      signals.push_back(pd_div (buffer(0), signal(1)));                break;
            case Pd_operator::add:      signals.push_back(pd_add (buffer(0), signal(1)));                break;
            case Pd_operator::clip:     signals.push_back(pd_clip(buffer(0), signal(1), signal(2)));     break;
            case Pd_operator::sqrt:     signals.push_back(pd_sqrt(buffer(0)));                           break;
            case Pd_operator::osc:      signals.push_back(pd_osc (buffer(0)));                           break;
            case Pd_operator::bp:       signals.push_back(pd_bp  (buffer(0), signal(1), signal(2)));     break;
            case Pd_operator::lop:      signals.push_back(pd_lop (buffer(0), signal(1)));                break;
            case Pd_operator::hip:      signals.push_back(pd_hip (buffer(0), signal(1)));                break;
            case Pd_operator::vcf:      signals.push_back(pd_vcf (buffer(0), signal(1), signal(2)));     break;
            case Pd_operator::polyadd: {
                std::vector<const std::vector<float>*> buffers;
                for (std::size_t slot = 0; slot < step.inputs.size(); ++slot) {
                    buffers.push_back(&buffer(slot));
                }
                signals.push_back(pd_polyadd(buffers));
                break;
            }
        }
    }
    return std::move(signals.back());
}

auto get_patch(const std::string_view name) -> const Patch&
{
    static const std::vector<Named_patch> patches = load_patches();
    const auto                            patch   = std::ranges::find(patches, name, &Named_patch::name);
    ERHE_VERIFY(patch != patches.end());
    return patch->patch;
}

} // namespace erhe::bfxr
