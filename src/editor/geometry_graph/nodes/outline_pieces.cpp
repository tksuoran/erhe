#include "geometry_graph/nodes/outline_pieces.hpp"

#include "geometry_graph/nodes/formula_inputs.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_profile.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace editor {

namespace {

constexpr const char* c_pieces_tooltip =
    "The convex pieces of a concave outline by the points of each, from 0: 0 1 2 7, 7 2 3 4.\n"
    "A point may be a formula without spaces over n, the points of the outline, and i, which counts the piece count: "
    "i i+1 n-2-i n-1-i";

} // anonymous namespace

auto Outline_pieces::parse_point(const std::string_view text, Point& out_point) -> std::string
{
    int depth = 0;
    for (const char c : text) {
        depth += (c == '(') ? 1 : ((c == ')') ? -1 : 0);
        if ((depth == 0) && ((c == ' ') || (c == ','))) {
            return fmt::format("'{}' is not one point: spaces and commas stand between points", text);
        }
    }
    if (text.size() > c_max_formula_row_length) {
        return fmt::format("a point has {} characters; it takes {}", text.size(), c_max_formula_row_length);
    }
    static const std::array<std::string_view, 2> s_names{"i", "n"};
    std::string error;
    out_point.text    = text;
    out_point.formula = erhe::property::Formula::compile(text, s_names, error);
    return out_point.formula ? std::string{} : fmt::format("{} in the point '{}'", error, text);
}

auto Outline_pieces::parse(const std::string_view text) -> std::string
{
    Pieces pieces;
    if (!trim_formula_text(text).empty()) {
        pieces.emplace_back();
    }
    int depth = 0;
    for (std::size_t begin = 0, i = 0; !pieces.empty() && (i <= text.size()); ++i) {
        const char c = (i < text.size()) ? text[i] : ' ';
        depth += (c == '(') ? 1 : ((c == ')') ? -1 : 0);
        if ((i < text.size()) && ((depth > 0) || ((c != ' ') && (c != ',')))) {
            continue;
        }
        if (i > begin) {
            if (std::string refusal = parse_point(text.substr(begin, i - begin), pieces.back().emplace_back()); !refusal.empty()) {
                return refusal;
            }
        }
        if (c == ',') {
            pieces.emplace_back();
        }
        begin = i + 1;
    }
    m_pieces = std::move(pieces);
    return {};
}

auto Outline_pieces::get_text() const -> std::string
{
    std::string text;
    for (const std::vector<Point>& piece : m_pieces) {
        text += text.empty() ? "" : ", ";
        for (std::size_t i = 0; i < piece.size(); ++i) {
            text += fmt::format("{}{}", (i == 0) ? "" : " ", piece[i].text);
        }
    }
    return text;
}

auto Outline_pieces::read(Kit_field_reader& reader) -> std::string
{
    std::string refused_point;
    Pieces      pieces;
    reader.read_list("pieces", "a list of lists of points, each a number or a formula", pieces, [&refused_point](const nlohmann::json& entry, std::vector<Point>& piece) {
        for (const nlohmann::json& point : entry) {
            if (!point.is_string() && (!point.is_number_integer() || (point.get<std::int64_t>() < 0))) {
                return false;
            }
            refused_point = parse_point(point.is_string() ? point.get<std::string>() : point.dump(), piece.emplace_back());
            if (!refused_point.empty()) {
                return false;
            }
        }
        return entry.is_array();
    });
    if (reader.find("pieces") != nullptr) {
        m_pieces = std::move(pieces);
    }
    return refused_point;
}

auto Outline_pieces::write() const -> nlohmann::json
{
    nlohmann::json pieces = nlohmann::json::array();
    for (const std::vector<Point>& piece : m_pieces) {
        nlohmann::json& points = pieces.emplace_back(nlohmann::json::array());
        for (const Point& point : piece) {
            const bool is_number = (point.text.size() < 6) && std::ranges::all_of(point.text, [](const char c) { return (c >= '0') && (c <= '9'); });
            points.push_back(is_number ? nlohmann::json(std::stoi(point.text)) : nlohmann::json(point.text));
        }
    }
    return pieces;
}

auto Outline_pieces::uses_repeat() const -> bool
{
    return std::ranges::any_of(m_pieces, [](const std::vector<Point>& piece) {
        return std::ranges::any_of(piece, [](const Point& point) { return point.formula->uses(0); });
    });
}

auto Outline_pieces::make(const std::size_t outline_point_count, const int repeat_count, std::vector<std::vector<uint32_t>>& out_pieces) const -> std::string
{
    const int used_count = uses_repeat() ? repeat_count : 1;
    if ((used_count < 0) || (used_count > static_cast<int>(c_max_kit_profile_points))) {
        return fmt::format("The piece count is {}; it is from 0 to {}", used_count, c_max_kit_profile_points);
    }
    for (int i = 0; i < used_count; ++i) {
        const std::array<double, 2> values{static_cast<double>(i), static_cast<double>(outline_point_count)};
        for (const std::vector<Point>& piece : m_pieces) {
            std::vector<uint32_t>& points = out_pieces.emplace_back();
            for (const Point& point : piece) {
                const double index = std::round(point.formula->evaluate(values));
                if (!(index >= 0.0) || !(index < values[1])) {
                    return fmt::format("The piece {} has the point {} of {}, counted from 0, by '{}'", out_pieces.size(), index, outline_point_count, point.text);
                }
                points.push_back(static_cast<uint32_t>(index));
            }
        }
    }
    return {};
}

void Outline_pieces_row::set_text(const Outline_pieces& pieces)
{
    m_edit = pieces.get_text();
    m_refusal.clear();
}

auto Outline_pieces_row::imgui(Outline_pieces& io_pieces) -> bool
{
    graph_parameter_row("Pieces");
    ImGui::InputText("##pieces", &m_edit);
    const bool is_edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetItemTooltip("%s", c_pieces_tooltip);
    if (!is_edited) {
        return false;
    }
    m_refusal = io_pieces.parse(m_edit);
    return m_refusal.empty();
}

void Outline_pieces_row::refusal_imgui() const
{
    if (!m_refusal.empty()) {
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), m_refusal.c_str());
    }
}

} // namespace editor
