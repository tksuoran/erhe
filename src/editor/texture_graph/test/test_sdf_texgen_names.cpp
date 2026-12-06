// The GLSL names erhe::sdf emits must not collide with the texture graph's (doc/erhe/sdf.md "GLSL emitter").

#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_texgen/common_library.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <cctype>
#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

namespace {

auto is_identifier_char(const char c) -> bool
{
    return (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_');
}

// Text with the comments replaced by spaces.
auto strip_comments(const std::string_view text) -> std::string
{
    std::string result{text};
    std::size_t i = 0;
    while (i < result.size()) {
        if ((result[i] == '/') && ((i + 1) < result.size()) && (result[i + 1] == '/')) {
            while ((i < result.size()) && (result[i] != '\n')) {
                result[i++] = ' ';
            }
        } else if ((result[i] == '/') && ((i + 1) < result.size()) && (result[i + 1] == '*')) {
            while ((i < result.size()) && !((result[i] == '*') && ((i + 1) < result.size()) && (result[i + 1] == '/'))) {
                if (result[i] != '\n') {
                    result[i] = ' ';
                }
                ++i;
            }
            for (std::size_t j = 0; (j < 2) && (i < result.size()); ++j) {
                result[i++] = ' ';
            }
        } else {
            ++i;
        }
    }
    return result;
}

// The names of the functions the text defines at file scope, and of its macros.
auto defined_names(const std::string_view glsl) -> std::set<std::string>
{
    std::set<std::string> names;
    const std::string     text  = strip_comments(glsl);
    int                   depth = 0;
    for (std::size_t i = 0, end = text.size(); i < end; ++i) {
        const char c = text[i];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
        } else if ((c == '#') && (depth == 0) && (text.compare(i, 7, "#define") == 0)) {
            std::size_t begin = i + 7;
            while ((begin < end) && ((text[begin] == ' ') || (text[begin] == '\t'))) {
                ++begin;
            }
            std::size_t name_end = begin;
            while ((name_end < end) && is_identifier_char(text[name_end])) {
                ++name_end;
            }
            if (name_end > begin) {
                names.insert(text.substr(begin, name_end - begin));
            }
        } else if ((c == '(') && (depth == 0)) {
            // A definition: `<type> <name>(...) {`
            std::size_t name_end = i;
            while ((name_end > 0) && std::isspace(static_cast<unsigned char>(text[name_end - 1]))) {
                --name_end;
            }
            std::size_t name_begin = name_end;
            while ((name_begin > 0) && is_identifier_char(text[name_begin - 1])) {
                --name_begin;
            }
            int         parenthesis_depth = 0;
            std::size_t close             = i;
            for (; close < end; ++close) {
                if (text[close] == '(') {
                    ++parenthesis_depth;
                } else if ((text[close] == ')') && (--parenthesis_depth == 0)) {
                    break;
                }
            }
            std::size_t next = close + 1;
            while ((next < end) && std::isspace(static_cast<unsigned char>(text[next]))) {
                ++next;
            }
            if ((name_end > name_begin) && (next < end) && (text[next] == '{')) {
                names.insert(text.substr(name_begin, name_end - name_begin));
            }
            i = (close < end) ? close : end - 1;
        }
    }
    return names;
}

class Texture_text
{
public:
    std::string label;
    std::string text;
};

// Every GLSL text the texture graph puts at file scope: the common library, the include chunks
// and every descriptor's global.
auto texture_graph_texts() -> std::vector<Texture_text>
{
    std::vector<Texture_text> texts;
    texts.push_back(Texture_text{.label = "common library", .text = std::string{erhe::texgen::common_library_glsl()}});
    for (const erhe::texgen::Global_chunk* chunk : all_mm_include_chunks()) {
        texts.push_back(Texture_text{.label = "include " + chunk->name, .text = chunk->code});
    }
    for (const erhe::texgen::Node_descriptor* descriptor : all_texture_node_descriptors()) {
        if (!descriptor->global.empty()) {
            texts.push_back(Texture_text{.label = "descriptor " + descriptor->name, .text = descriptor->global});
        }
    }
    return texts;
}

// Every library function an erhe::sdf descriptor emits, by name, with each enum value of each
// enum parameter, since an enum may select another library function.
auto sdf_library_functions() -> std::map<std::string, std::string>
{
    std::map<std::string, std::string> functions;
    erhe::sdf::Sdf_glsl_emitter        emitter;
    const auto emit = [&](const erhe::sdf::Sdf_function_descriptor& descriptor, const erhe::sdf::Sdf_parameter_values& values) {
        const std::vector<std::shared_ptr<const erhe::sdf::Sdf_function>> inputs = erhe::sdf::make_sdf_test_inputs(descriptor, nullptr);
        const std::shared_ptr<const erhe::sdf::Sdf_function> function = descriptor.make(inputs, values);
        const erhe::sdf::Sdf_glsl_program program = emitter.emit(*function);
        for (const erhe::sdf::Sdf_glsl_library_function& library_function : program.library_functions) {
            functions.emplace(library_function.name, library_function.source);
        }
    };
    for (const erhe::sdf::Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        emit(descriptor, erhe::sdf::Sdf_parameter_values{descriptor});
        for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor.parameters) {
            if (parameter.type != erhe::sdf::Sdf_parameter_type::enum_type) {
                continue;
            }
            for (std::size_t index = 0, end = parameter.enum_labels.size(); index < end; ++index) {
                erhe::sdf::Sdf_parameter_values values{descriptor};
                values.set_value(parameter.name, erhe::sdf::Sdf_parameter_value{.int_value = static_cast<int>(index)});
                emit(descriptor, values);
            }
        }
    }
    return functions;
}

} // anonymous namespace

// A name both sides define is a collision unless the texture graph defines it only in texts
// equal to the erhe::sdf library text, which the composition de-duplicates.
TEST(Sdf_texgen_names, no_collisions)
{
    const std::vector<Texture_text>          texture_texts = texture_graph_texts();
    const std::map<std::string, std::string> sdf_functions = sdf_library_functions();
    ASSERT_FALSE(sdf_functions.empty());

    std::vector<std::set<std::string>> texture_names;
    texture_names.reserve(texture_texts.size());
    for (const Texture_text& texture_text : texture_texts) {
        texture_names.push_back(defined_names(texture_text.text));
        for (const std::string& name : texture_names.back()) {
            EXPECT_FALSE(name.starts_with("sdf_node_") || name.starts_with("sdf_map")) << texture_text.label << " defines " << name;
        }
    }

    for (const auto& [library_name, library_source] : sdf_functions) {
        for (const std::string& name : defined_names(library_source)) {
            for (std::size_t i = 0, end = texture_texts.size(); i < end; ++i) {
                if (texture_names[i].contains(name)) {
                    EXPECT_EQ(texture_texts[i].text, library_source)
                        << "erhe::sdf library function " << library_name << " defines " << name
                        << ", which " << texture_texts[i].label << " defines with other text";
                }
            }
        }
    }
}

} // namespace editor
