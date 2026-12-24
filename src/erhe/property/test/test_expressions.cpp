#include "test_object.hpp"
#include "erhe_property/enum_info.hpp"
#include "erhe_property/expression.hpp"
#include "erhe_property/formula.hpp"
#include "erhe_property/property_set.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace erhe::property;
using namespace erhe::property::test;

namespace {

auto type_e() -> Owner_type { static const Owner_type id = allocate_owner_type(root_owner_type, "type_e"); return id; } // expression tests
auto type_f() -> Owner_type { static const Owner_type id = allocate_owner_type(root_owner_type, "type_f"); return id; } // expression tests, bridged target

// Test_object that resolves reference paths the way Item_base does: "" is
// the object, ".." its parent, anything else a name among the live objects.
class Named_object : public Test_object
{
public:
    explicit Named_object(std::string name, const Owner_type type = type_e())
        : Test_object{type}
        , m_name     {std::move(name)}
    {
        registry().push_back(this);
    }
    Named_object(const Named_object& other)
        : Test_object{other}
        , m_name     {other.m_name + "_copy"}
    {
        registry().push_back(this);
    }
    // Assignment copies the property state (expressions included) and keeps
    // this object's own name and registry entry.
    auto operator=(const Named_object& other) -> Named_object&
    {
        Test_object::operator=(other);
        return *this;
    }
    ~Named_object() noexcept override
    {
        std::erase(registry(), this);
    }

    auto resolve_expression_object(const std::string_view path) const -> Dependency_object* override
    {
        if (path.empty()) {
            return const_cast<Named_object*>(this);
        }
        if (path == "..") {
            return const_cast<Dependency_object*>(get_inheritance_parent());
        }
        for (Named_object* object : registry()) {
            if (object->m_name == path) {
                return object;
            }
        }
        return nullptr;
    }

    void rename(std::string name) { m_name = std::move(name); }

    static auto registry() -> std::vector<Named_object*>&
    {
        static std::vector<Named_object*> objects;
        return objects;
    }

private:
    std::string m_name;
};

enum class Mode : int { off = 0, low = 1, high = 4 };
constexpr Enum_entry c_mode_entries[] = {
    {"Off",  static_cast<int32_t>(Mode::off)},
    {"Low",  static_cast<int32_t>(Mode::low)},
    {"High", static_cast<int32_t>(Mode::high)},
};
const Enum_info c_mode_info{"Mode", c_mode_entries};

const Property<float>       ex_float  = Property<float>::register_property("ex_float", type_e());
const Property<float>       ex_source = Property<float>::register_property("ex_source", type_e(), Property_metadata{.default_value = 2.0f});
const Property<int>         ex_int    = Property<int>::register_property("ex_int", type_e());
const Property<bool>        ex_bool   = Property<bool>::register_property("ex_bool", type_e());
const Property<glm::vec2>   ex_vec2   = Property<glm::vec2>::register_property("ex_vec2", type_e());
const Property<glm::vec3>   ex_vec3   = Property<glm::vec3>::register_property("ex_vec3", type_e(), Property_metadata{.default_value = glm::vec3{1.0f, 2.0f, 3.0f}});
const Property<glm::vec3>   ex_other  = Property<glm::vec3>::register_property("ex_other", type_e());
const Property<glm::quat>   ex_quat   = Property<glm::quat>::register_property("ex_quat", type_e());
const Property<std::string> ex_string = Property<std::string>::register_property("ex_string", type_e());
const Property<glm::ivec3>  ex_ivec3  = Property<glm::ivec3>::register_property("ex_ivec3", type_e());
const Property<Mode>        ex_mode   = Property<Mode>::register_property("ex_mode", type_e(), c_mode_info);
const Property<double>      ex_double = Property<double>::register_property("ex_double", type_e());
const Property<glm::mat4>   ex_mat4   = Property<glm::mat4>::register_property("ex_mat4", type_e());
const Property<Asset_path>  ex_asset  = Property<Asset_path>::register_property("ex_asset", type_e());
const Property<std::vector<float>> ex_floats = Property<std::vector<float>>::register_property("ex_floats", type_e());
const Property<std::vector<int>>   ex_ints   = Property<std::vector<int>>::register_property("ex_ints", type_e());
const Property<float>       ex_clamped = Property<float>::register_property(
    "ex_clamped", type_e(),
    Property_metadata{
        .coerce = [](const Dependency_object&, const Property_value& v) -> Property_value {
            return std::clamp(std::get<float>(v), 0.0f, 1.0f);
        }
    }
);
const Property<float>       ex_positive = Property<float>::register_property(
    "ex_positive", type_e(), Property_metadata{},
    [](const Property_value& v) { return std::get<float>(v) >= 0.0f; }
);
const Property<float>       ex_inherited = Property<float>::register_property("ex_inherited", type_e(), Property_metadata{.default_value = 7.0f, .inherits = true});

class Bridged_target : public Named_object
{
public:
    explicit Bridged_target(std::string name) : Named_object{std::move(name), type_f()} {}
    glm::vec3 position{0.0f};
    int       set_calls{0};
};

const Property<glm::vec3> bridged_target_position = Property<glm::vec3>::register_property(
    "bridged_target_position", type_f(),
    Property_metadata{
        .bridge = Property_bridge{
            .get = [](const Dependency_object& o) -> Property_value { return static_cast<const Bridged_target&>(o).position; },
            .set = [](Dependency_object& o, const Property_value& v) {
                Bridged_target& b = static_cast<Bridged_target&>(o);
                b.position = std::get<glm::vec3>(v);
                ++b.set_calls;
            }
        }
    }
);
const Property<float> bridged_target_scalar = Property<float>::register_property("bridged_target_scalar", type_f());

} // anonymous namespace

TEST(Expressions, rejects_bad_text_without_changing_anything)
{
    Named_object o{"a"};
    o.set_value(ex_float, 1.5f);
    EXPECT_FALSE(o.set_expression(ex_float.get(), ""));            // empty
    EXPECT_FALSE(o.set_expression(ex_float.get(), "1 +"));         // syntax
    EXPECT_FALSE(o.set_expression(ex_float.get(), "{"));           // unterminated reference
    EXPECT_FALSE(o.set_expression(ex_float.get(), "{ex_float}"));  // its own target
    EXPECT_FALSE(o.set_expression(ex_float.get(), "{ex_source.q}")); // bad component
    EXPECT_FALSE(o.set_expression(ex_float.get(), "1, 2"));        // scalar target, two components
    EXPECT_FALSE(o.set_expression(ex_vec3.get(), "1, 2"));         // vec3 target, two components
    EXPECT_FALSE(o.set_expression(ex_string.get(), "1"));          // string target
    EXPECT_FALSE(o.get_expression(ex_float.get()).has_value());
    EXPECT_EQ(o.get_value(ex_float), 1.5f);
    EXPECT_EQ(o.get_value_source(ex_float.get()), Value_source::local);
    EXPECT_FALSE(o.get_expression(ex_string.get()).has_value());
}

TEST(Expressions, the_formula_language_tells_its_names_and_rounds_to_a_float)
{
    for (const char* const name : {"pi", "e", "min", "clamp", "sin", "atan2", "single", "step"}) {
        EXPECT_TRUE(Formula::has_name(name)) << name;
    }
    for (const char* const name : {"a", "p", "mi", "minimum", "height"}) {
        EXPECT_FALSE(Formula::has_name(name)) << name;
    }
    std::string                    error;
    const std::unique_ptr<Formula> formula = Formula::compile("single(1 / 3)", {}, error);
    ASSERT_TRUE(formula) << error;
    EXPECT_EQ(formula->evaluate({}), static_cast<double>(1.0f / 3.0f));
}

TEST(Expressions, single_functions_are_those_of_a_float)
{
    using Float_function = float (*)(float);
    for (const auto& [name, function] : {
        std::pair<const char*, Float_function>{"single_sin", [](const float x) { return std::sin(x); }},
        std::pair<const char*, Float_function>{"single_cos", [](const float x) { return std::cos(x); }},
        std::pair<const char*, Float_function>{"single_tan", [](const float x) { return std::tan(x); }}
    }) {
        std::string                    error;
        const std::unique_ptr<Formula> formula = Formula::compile(std::string{name} + "(x / 7)", std::array<std::string_view, 1>{"x"}, error);
        ASSERT_TRUE(formula) << name << ": " << error;
        for (int i = -1000; i <= 1000; ++i) {
            const double x = static_cast<double>(i);
            EXPECT_EQ(formula->evaluate(std::array{x}), static_cast<double>(function(static_cast<float>(x / 7.0)))) << name << " " << i;
        }
    }
}

TEST(Expressions, constant_and_self_reference_formulas)
{
    Named_object o{"a"};
    o.set_value(ex_source, 3.0f);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source} * 2 + 1"));
    EXPECT_EQ(o.get_value(ex_float), 7.0f);
    EXPECT_EQ(o.get_value_source(ex_float.get()), Value_source::expression);
    EXPECT_EQ(o.get_expression(ex_float.get()).value(), "{ex_source} * 2 + 1");
    EXPECT_TRUE(o.get_expression_error(ex_float.get()).empty());
    EXPECT_TRUE(o.has_local_value(ex_float.get()));
    EXPECT_EQ(o.read_local_value(ex_float).value(), 7.0f); // the cached result
    EXPECT_EQ(o.change_count("ex_float"), std::size_t{1});
    EXPECT_EQ(o.changes.back().new_source, Value_source::expression);

    // Push: a change of the source re-evaluates and notifies with old / new.
    o.set_value(ex_source, 5.0f);
    EXPECT_EQ(o.get_value(ex_float), 11.0f);
    EXPECT_EQ(o.change_count("ex_float"), std::size_t{2});
    EXPECT_EQ(std::get<float>(o.changes.back().old_value), 7.0f);
    EXPECT_EQ(std::get<float>(o.changes.back().new_value), 11.0f);

    // Same value: no notification.
    o.set_value(ex_source, 5.0f);
    EXPECT_EQ(o.change_count("ex_float"), std::size_t{2});

    // A constant formula has no references.
    ASSERT_TRUE(o.set_expression(ex_float.get(), "sqrt(16)"));
    EXPECT_EQ(o.get_value(ex_float), 4.0f);
    o.set_value(ex_source, 9.0f);
    EXPECT_EQ(o.get_value(ex_float), 4.0f);
}

TEST(Expressions, references_other_objects_and_the_parent)
{
    Named_object parent{"parent"};
    Named_object child{"child"};
    Named_object driver{"driver"};
    child.set_parent(&parent);
    parent.set_value(ex_vec3, glm::vec3{1.0f, 2.0f, 3.0f});
    driver.set_value(ex_source, 10.0f);

    ASSERT_TRUE(child.set_expression(ex_float.get(), "{../ex_vec3.y} + {driver/ex_source}"));
    EXPECT_EQ(child.get_value(ex_float), 12.0f);

    driver.set_value(ex_source, 20.0f);
    EXPECT_EQ(child.get_value(ex_float), 22.0f);
    parent.set_value(ex_vec3, glm::vec3{1.0f, 5.0f, 3.0f});
    EXPECT_EQ(child.get_value(ex_float), 25.0f);
    EXPECT_EQ(child.change_count("ex_float"), std::size_t{3});

    // Sources are read through the effective value: an inherited source
    // changes when the ancestor does.
    ASSERT_TRUE(child.set_expression(ex_int.get(), "{ex_inherited}"));
    EXPECT_EQ(child.get_value(ex_int), 7);
    parent.set_value(ex_inherited, 9.0f);
    EXPECT_EQ(child.get_value(ex_int), 9);
}

TEST(Expressions, components_and_broadcast)
{
    Named_object o{"a"};
    o.set_value(ex_other, glm::vec3{1.0f, 2.0f, 3.0f});

    ASSERT_TRUE(o.set_expression(ex_vec3.get(), "{ex_other.z}, {ex_other.y}, {ex_other.x}"));
    EXPECT_EQ(o.get_value(ex_vec3), (glm::vec3{3.0f, 2.0f, 1.0f}));

    // One formula broadcasts; a reference without a component follows the
    // component being evaluated.
    ASSERT_TRUE(o.set_expression(ex_vec3.get(), "{ex_other} * 10"));
    EXPECT_EQ(o.get_value(ex_vec3), (glm::vec3{10.0f, 20.0f, 30.0f}));
    o.set_value(ex_other, glm::vec3{4.0f, 5.0f, 6.0f});
    EXPECT_EQ(o.get_value(ex_vec3), (glm::vec3{40.0f, 50.0f, 60.0f}));

    // A scalar source in a vector formula broadcasts its value.
    o.set_value(ex_source, 2.0f);
    ASSERT_TRUE(o.set_expression(ex_vec2.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_vec2), (glm::vec2{2.0f, 2.0f}));

    // Function arguments are separated by commas inside parentheses.
    ASSERT_TRUE(o.set_expression(ex_vec2.get(), "pow({ex_source}, 3), max({ex_other.x}, {ex_other.y})"));
    EXPECT_EQ(o.get_value(ex_vec2), (glm::vec2{8.0f, 5.0f}));

    // A component the source does not have is an evaluation error; the
    // previous value stays.
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_vec2.z}"));
    EXPECT_FALSE(o.get_expression_error(ex_float.get()).empty());
    EXPECT_EQ(o.get_value(ex_float), 0.0f);

    // Reading a string property is an evaluation error.
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_string}"));
    EXPECT_FALSE(o.get_expression_error(ex_float.get()).empty());
}

TEST(Expressions, target_type_conversions)
{
    Named_object o{"a"};
    o.set_value(ex_source, 3.6f);

    ASSERT_TRUE(o.set_expression(ex_int.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_int), 4);

    ASSERT_TRUE(o.set_expression(ex_bool.get(), "gt({ex_source}, 3)"));
    EXPECT_TRUE(o.get_value(ex_bool));
    o.set_value(ex_source, 1.0f);
    EXPECT_FALSE(o.get_value(ex_bool));
    EXPECT_EQ(o.get_value(ex_int), 1);

    // bool and enumeration sources read as numbers.
    o.set_value(ex_mode, Mode::high);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_bool} + {ex_mode}"));
    EXPECT_EQ(o.get_value(ex_float), 4.0f);

    // Enumeration target: rounded, and validated against the table.
    ASSERT_TRUE(o.set_expression(ex_mode.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_mode), Mode::low);
    o.set_value(ex_source, 2.0f);
    EXPECT_FALSE(o.get_expression_error(ex_mode.get()).empty());
    EXPECT_EQ(o.get_value(ex_mode), Mode::low); // 2 is not a Mode
    o.set_value(ex_source, 4.0f);
    EXPECT_TRUE(o.get_expression_error(ex_mode.get()).empty());
    EXPECT_EQ(o.get_value(ex_mode), Mode::high);

    // Quaternion target takes x y z w.
    ASSERT_TRUE(o.set_expression(ex_quat.get(), "0, 0, 0, 1"));
    EXPECT_EQ(o.get_value(ex_quat), (glm::quat{1.0f, 0.0f, 0.0f, 0.0f}));

    // Integer-vector target: per-component, rounded to nearest; a scalar
    // formula broadcasts, and an ivec3 source reads per component.
    o.set_value(ex_source, 2.6f);
    ASSERT_TRUE(o.set_expression(ex_ivec3.get(), "{ex_source}, 1.4, 0 - 1.6"));
    EXPECT_EQ(o.get_value(ex_ivec3), (glm::ivec3{3, 1, -2}));
    ASSERT_TRUE(o.set_expression(ex_ivec3.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_ivec3), (glm::ivec3{3, 3, 3}));
    o.clear_value(ex_ivec3);
    o.set_value(ex_ivec3, glm::ivec3{10, 20, 30});
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_ivec3.y}"));
    EXPECT_EQ(o.get_value(ex_float), 20.0f);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_bool} + {ex_mode}"));
    o.set_value(ex_source, 4.0f);

    // NaN is an error, the previous value stays (ex_bool is 1 now, so 5).
    EXPECT_EQ(o.get_value(ex_float), 5.0f);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "sqrt(0 - {ex_source})"));
    EXPECT_FALSE(o.get_expression_error(ex_float.get()).empty());
    EXPECT_EQ(o.get_value(ex_float), 5.0f);
}

TEST(Expressions, result_goes_through_validate_and_coerce)
{
    Named_object o{"a"};
    o.set_value(ex_source, 5.0f);
    ASSERT_TRUE(o.set_expression(ex_clamped.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_clamped), 1.0f);
    EXPECT_TRUE(o.is_coerced(ex_clamped.get()));
    EXPECT_EQ(o.read_local_value(ex_clamped).value(), 5.0f);
    o.set_value(ex_source, 0.25f);
    EXPECT_EQ(o.get_value(ex_clamped), 0.25f);
    EXPECT_FALSE(o.is_coerced(ex_clamped.get()));

    ASSERT_TRUE(o.set_expression(ex_positive.get(), "{ex_source} - 1"));
    EXPECT_FALSE(o.get_expression_error(ex_positive.get()).empty()); // -0.75 rejected
    EXPECT_EQ(o.get_value(ex_positive), 0.0f);
    o.set_value(ex_source, 3.0f);
    EXPECT_EQ(o.get_value(ex_positive), 2.0f);
    EXPECT_TRUE(o.get_expression_error(ex_positive.get()).empty());
}

TEST(Expressions, set_value_replaces_set_current_value_keeps_clear_drops)
{
    Named_object o{"a"};
    o.set_value(ex_source, 1.0f);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source} * 2"));
    EXPECT_EQ(o.get_value(ex_float), 2.0f);

    o.set_current_value(ex_float.get(), 100.0f);
    EXPECT_EQ(o.get_value(ex_float), 100.0f);
    EXPECT_TRUE(o.get_expression(ex_float.get()).has_value());
    EXPECT_EQ(o.get_value_source(ex_float.get()), Value_source::expression);
    o.set_value(ex_source, 2.0f);
    EXPECT_EQ(o.get_value(ex_float), 4.0f); // the expression is still driving

    o.set_value(ex_float, 50.0f);
    EXPECT_FALSE(o.get_expression(ex_float.get()).has_value());
    EXPECT_EQ(o.get_value_source(ex_float.get()), Value_source::local);
    o.set_value(ex_source, 3.0f);
    EXPECT_EQ(o.get_value(ex_float), 50.0f); // detached: the source no longer reaches it

    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source}"));
    EXPECT_EQ(o.get_value(ex_float), 3.0f);
    o.clear_value(ex_float);
    EXPECT_FALSE(o.get_expression(ex_float.get()).has_value());
    EXPECT_FALSE(o.has_local_value(ex_float.get()));
    EXPECT_EQ(o.get_value_source(ex_float.get()), Value_source::default_value);
    o.set_value(ex_source, 4.0f);
    EXPECT_EQ(o.get_value(ex_float), 0.0f);

    // Replacing an expression drops the old dependents: only the new
    // source drives.
    Named_object other{"other"};
    other.set_value(ex_source, 10.0f);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source}"));
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{other/ex_source}"));
    EXPECT_EQ(o.get_value(ex_float), 10.0f);
    const std::size_t before = o.change_count("ex_float");
    o.set_value(ex_source, 5.0f);
    EXPECT_EQ(o.change_count("ex_float"), before);
    EXPECT_EQ(o.get_value(ex_float), 10.0f);
}

TEST(Expressions, local_state_round_trip)
{
    Named_object o{"a"};
    o.set_value(ex_source, 2.0f);

    EXPECT_FALSE(o.read_local_state(ex_float.get()).has_value());
    o.set_value(ex_float, 1.0f);
    const std::optional<Local_state> value_state = o.read_local_state(ex_float.get());
    ASSERT_TRUE(value_state.has_value());
    EXPECT_EQ(std::get<Property_value>(value_state.value()), Property_value{1.0f});

    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source} + 1"));
    const std::optional<Local_state> expression_state = o.read_local_state(ex_float.get());
    ASSERT_TRUE(expression_state.has_value());
    EXPECT_EQ(std::get<Expression_text>(expression_state.value()).text, "{ex_source} + 1");

    o.apply_local_state(ex_float.get(), value_state);
    EXPECT_EQ(o.get_value(ex_float), 1.0f);
    EXPECT_FALSE(o.get_expression(ex_float.get()).has_value());
    o.apply_local_state(ex_float.get(), expression_state);
    EXPECT_EQ(o.get_value(ex_float), 3.0f);
    EXPECT_EQ(o.get_expression(ex_float.get()).value(), "{ex_source} + 1");
    o.apply_local_state(ex_float.get(), std::nullopt);
    EXPECT_FALSE(o.has_local_value(ex_float.get()));

    // Property_set bakes the result.
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source} * 3"));
    const Property_set bag = Property_set::read_local_values(o);
    EXPECT_EQ(bag.find(ex_float.get()).value(), Property_value{6.0f});
}

TEST(Expressions, lazy_resolution_and_source_lifetime)
{
    Named_object o{"a"};
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{late/ex_source} + 1"));
    EXPECT_FALSE(o.get_expression_error(ex_float.get()).empty()); // unresolved
    EXPECT_EQ(o.get_value(ex_float), 0.0f);

    {
        Named_object late{"late"};
        late.set_value(ex_source, 41.0f);
        // Pull: the next read resolves and evaluates.
        EXPECT_EQ(o.get_value(ex_float), 42.0f);
        EXPECT_TRUE(o.get_expression_error(ex_float.get()).empty());
        // Push works from then on.
        late.set_value(ex_source, 1.0f);
        EXPECT_EQ(o.get_value(ex_float), 2.0f);
    }
    // The source is gone: the reference is unresolved again, the last value
    // stays, and nothing dangles.
    EXPECT_FALSE(o.get_expression_error(ex_float.get()).empty());
    EXPECT_EQ(o.get_value(ex_float), 2.0f);

    // A new object with that name is picked up.
    Named_object again{"late"};
    again.set_value(ex_source, 9.0f);
    EXPECT_EQ(o.get_value(ex_float), 10.0f);

    // Target destroyed before the source: the source's dependent list is
    // cleaned, so a later source change touches nothing.
    {
        Named_object target{"target"};
        ASSERT_TRUE(target.set_expression(ex_float.get(), "{late/ex_source}"));
        EXPECT_EQ(target.get_value(ex_float), 9.0f);
    }
    again.set_value(ex_source, 11.0f);
    EXPECT_EQ(o.get_value(ex_float), 12.0f);
}

// check_property_value() of an object holds for a value, an expression and an animated value alike.
TEST(Expressions, an_object_refuses_a_value_of_any_property)
{
    class Picky_object : public Test_object
    {
    protected:
        auto check_property_value(const Dependency_property& property, const Property_value& value) const -> std::string override
        {
            const float* const number = std::get_if<float>(&value);
            return ((number != nullptr) && (*number > 10.0f)) ? std::string{property.get_name()} + " is too high" : std::string{};
        }
    };
    Picky_object o;
    std::string  error;
    EXPECT_FALSE(o.validate_value(ex_float.get(), 11.0f, error));
    EXPECT_EQ(error, std::string{ex_float.get().get_name()} + " is too high");
    EXPECT_FALSE(o.set_value(ex_float.get(), Property_value{11.0f}));
    EXPECT_TRUE (o.set_value(ex_float.get(), Property_value{9.0f}));
    EXPECT_FALSE(o.set_animated_value(ex_float.get(), Property_value{11.0f}));
    EXPECT_EQ(o.get_value(ex_float), 9.0f);
    o.set_expression(ex_float.get(), "5 + 6");
    EXPECT_EQ(o.get_expression_error(ex_float.get()), error);
}

TEST(Expressions, cycles_are_rejected_or_contained)
{
    Named_object a{"a"};
    Named_object b{"b"};
    ASSERT_TRUE(a.set_expression(ex_float.get(), "{b/ex_float} + 1"));
    // b.ex_float -> a.ex_float -> b.ex_float: rejected at attach, and the
    // previous state of b stays.
    b.set_value(ex_float, 5.0f);
    EXPECT_FALSE(b.set_expression(ex_float.get(), "{a/ex_float} * 2"));
    EXPECT_EQ(b.get_value(ex_float), 5.0f);
    EXPECT_EQ(b.get_value_source(ex_float.get()), Value_source::local);
    EXPECT_EQ(a.get_value(ex_float), 6.0f);

    // Same object, two properties: a.ex_int -> a.ex_float -> b.ex_float, then
    // b.ex_float -> a.ex_int would close the loop.
    ASSERT_TRUE(a.set_expression(ex_int.get(), "{ex_float}"));
    EXPECT_EQ(a.get_value(ex_int), 6);
    EXPECT_FALSE(b.set_expression(ex_float.get(), "{a/ex_int}"));

    // A cycle closed by lazy resolution is contained at evaluation: the
    // guard reports it and no value changes.
    Named_object c{"c"};
    ASSERT_TRUE(c.set_expression(ex_float.get(), "{d/ex_float} + 1")); // d does not exist yet
    Named_object d{"d"};
    ASSERT_TRUE(d.set_expression(ex_float.get(), "{c/ex_float} + 1")); // c/ex_float resolves, its own reference to d is still pending
    static_cast<void>(c.get_value(ex_float));
    static_cast<void>(d.get_value(ex_float));
    EXPECT_TRUE(!c.get_expression_error(ex_float.get()).empty() || !d.get_expression_error(ex_float.get()).empty());
    c.set_value(ex_source, 1.0f); // unrelated writes still terminate
    EXPECT_LT(c.get_value(ex_float), 100.0f);
}

TEST(Expressions, copies_carry_the_text_and_resolve_themselves)
{
    Named_object source{"src"};
    source.set_value(ex_source, 3.0f);
    Named_object original{"orig"};
    ASSERT_TRUE(original.set_expression(ex_float.get(), "{src/ex_source} * 2"));
    EXPECT_EQ(original.get_value(ex_float), 6.0f);

    Named_object copy{original};
    EXPECT_EQ(copy.get_expression(ex_float.get()).value(), "{src/ex_source} * 2");
    EXPECT_EQ(copy.get_value(ex_float), 6.0f); // resolved on read
    source.set_value(ex_source, 4.0f);
    EXPECT_EQ(original.get_value(ex_float), 8.0f);
    EXPECT_EQ(copy.get_value(ex_float), 8.0f);

    // Assignment replaces expressions and detaches the old ones.
    Named_object other{"other"};
    other.set_value(ex_float, 1.0f);
    copy = other;
    EXPECT_FALSE(copy.get_expression(ex_float.get()).has_value());
    source.set_value(ex_source, 5.0f);
    EXPECT_EQ(copy.get_value(ex_float), 1.0f);
    EXPECT_EQ(original.get_value(ex_float), 10.0f);
}

TEST(Expressions, bridged_target_and_invalidate_dependents)
{
    Bridged_target t{"t"};
    Named_object   driver{"driver"};
    driver.set_value(ex_vec3, glm::vec3{1.0f, 2.0f, 3.0f});

    ASSERT_TRUE(t.set_expression(bridged_target_position.get(), "{driver/ex_vec3} + 1"));
    EXPECT_EQ(t.position, (glm::vec3{2.0f, 3.0f, 4.0f}));
    EXPECT_EQ(t.set_calls, 1);
    EXPECT_EQ(t.get_value(bridged_target_position), (glm::vec3{2.0f, 3.0f, 4.0f}));
    EXPECT_EQ(t.get_value_source(bridged_target_position.get()), Value_source::expression);
    EXPECT_EQ(t.read_local_value(bridged_target_position).value(), (glm::vec3{2.0f, 3.0f, 4.0f}));
    EXPECT_EQ(t.change_count("bridged_target_position"), std::size_t{1});

    driver.set_value(ex_vec3, glm::vec3{0.0f});
    EXPECT_EQ(t.position, (glm::vec3{1.0f}));

    // for_each_local_value lists the bridged property once.
    int listed = 0;
    t.for_each_local_value([&](const Dependency_property& p, const Property_value&) { if (&p == &bridged_target_position.get()) { ++listed; } });
    EXPECT_EQ(listed, 1);

    // A value write replaces the expression; the bridge keeps the storage.
    t.set_value(bridged_target_position, glm::vec3{9.0f});
    EXPECT_FALSE(t.get_expression(bridged_target_position.get()).has_value());
    EXPECT_EQ(t.get_value_source(bridged_target_position.get()), Value_source::local);
    driver.set_value(ex_vec3, glm::vec3{5.0f});
    EXPECT_EQ(t.position, (glm::vec3{9.0f}));

    // A bridged SOURCE written behind the bridge: the owner announces it
    // with invalidate_dependents.
    Bridged_target s{"s"};
    ASSERT_TRUE(t.set_expression(bridged_target_scalar.get(), "{s/bridged_target_position.y}"));
    EXPECT_EQ(t.get_value(bridged_target_scalar), 0.0f);
    s.position.y = 7.0f;
    EXPECT_EQ(t.get_value(bridged_target_scalar), 0.0f); // nobody told anyone
    s.invalidate_dependents(bridged_target_position.get());
    EXPECT_EQ(t.get_value(bridged_target_scalar), 7.0f);
    EXPECT_EQ(t.change_count("bridged_target_scalar"), std::size_t{2});

    // Clearing a bridged driven property writes the default and drops the
    // expression.
    t.clear_value(bridged_target_position);
    EXPECT_FALSE(t.get_expression(bridged_target_position.get()).has_value());
}

TEST(Expressions, batches_collapse_before_dependents_run)
{
    Named_object o{"a"};
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_source} + {ex_other.x}"));
    EXPECT_EQ(o.get_value(ex_float), 2.0f); // ex_source defaults to 2
    const std::size_t before = o.change_count("ex_float");
    {
        const Dependency_object::Change_batch batch{o};
        o.set_value(ex_source, 1.0f);
        o.set_value(ex_source, 3.0f);
        o.set_value(ex_other, glm::vec3{4.0f, 0.0f, 0.0f});
        EXPECT_EQ(o.change_count("ex_float"), before); // nothing delivered yet
        EXPECT_EQ(o.get_value(ex_float), 2.0f);
    }
    EXPECT_EQ(o.get_value(ex_float), 7.0f);
    // The batch stores values at once and defers notifications, so the
    // first delivered source change (ex_source, its two writes collapsed)
    // already evaluates to the final result and the second (ex_other)
    // re-evaluates to the same value: one notification, 2 -> 7.
    EXPECT_EQ(o.change_count("ex_float"), before + 1);
    const auto last = std::find_if(o.changes.rbegin(), o.changes.rend(), [](const Recorded_change& c) { return c.property_name == "ex_float"; });
    ASSERT_NE(last, o.changes.rend());
    EXPECT_EQ(std::get<float>(last->old_value), 2.0f);
    EXPECT_EQ(std::get<float>(last->new_value), 7.0f);
}

// M6 value types: a double is a one-component numeric target and source; a
// mat4 is not expressible at all.
TEST(Expressions, double_is_a_numeric_target_and_source)
{
    Named_object o{"double_host"};
    o.set_value(ex_source, 2.0f);

    ASSERT_TRUE(o.set_expression(ex_double.get(), "{ex_source} / 3"));
    EXPECT_DOUBLE_EQ(o.get_value(ex_double), 2.0 / 3.0);

    // The double result keeps precision a float target would lose.
    EXPECT_NE(static_cast<float>(o.get_value(ex_double)), o.get_value(ex_double));

    // A double property reads back as a number in another formula.
    o.clear_value(ex_double);
    o.set_value(ex_double, 0.5);
    ASSERT_TRUE(o.set_expression(ex_float.get(), "{ex_double} * 4"));
    EXPECT_EQ(o.get_value(ex_float), 2.0f);
}

TEST(Expressions, mat4_is_refused_as_an_expression_target)
{
    EXPECT_EQ(Expression::component_count(Property_type::mat4), 0);

    std::string error;
    EXPECT_EQ(Expression::compile("1", Property_type::mat4, error), nullptr);
    EXPECT_NE(error.find("mat4"), std::string::npos);
    EXPECT_NE(error.find("cannot be driven by an expression"), std::string::npos);

    Named_object o{"mat4_host"};
    EXPECT_FALSE(o.set_expression(ex_mat4.get(), "1"));
    EXPECT_FALSE(o.get_expression(ex_mat4.get()).has_value());
}

// M6 value types: an asset path and the array types are whole values, so
// none of them is an expression target or an expression source.
TEST(Expressions, asset_path_and_arrays_are_refused_as_expression_targets)
{
    EXPECT_EQ(Expression::component_count(Property_type::asset_path), 0);
    EXPECT_EQ(Expression::component_count(Property_type::float_array), 0);
    EXPECT_EQ(Expression::component_count(Property_type::int_array), 0);
    EXPECT_EQ(Expression::component_count(Property_type::string_array), 0);

    const Property_type types[4] = {Property_type::asset_path, Property_type::float_array, Property_type::int_array, Property_type::string_array};
    const char* const  names[4] = {"asset", "float[]", "int[]", "string[]"};
    for (int index = 0; index < 4; ++index) {
        std::string error;
        EXPECT_EQ(Expression::compile("1", types[index], error), nullptr);
        EXPECT_NE(error.find(names[index]), std::string::npos);
        EXPECT_NE(error.find("cannot be driven by an expression"), std::string::npos);
    }

    Named_object o{"array_host"};
    EXPECT_FALSE(o.set_expression(ex_asset.get(), "1"));
    EXPECT_FALSE(o.set_expression(ex_floats.get(), "1"));
    EXPECT_FALSE(o.set_expression(ex_ints.get(), "1"));
    EXPECT_FALSE(o.get_expression(ex_asset.get()).has_value());
    EXPECT_FALSE(o.get_expression(ex_floats.get()).has_value());
    EXPECT_FALSE(o.get_expression(ex_ints.get()).has_value());

    // Nor is one of them a source another formula can read a component of.
    o.set_value(ex_floats, std::vector<float>{1.0f, 2.0f});
    EXPECT_TRUE(o.set_expression(ex_float.get(), "{ex_floats}"));
    EXPECT_NE(o.get_expression_error(ex_float.get()).find("is an array property"), std::string_view::npos);
}

namespace {

auto type_g() -> Owner_type { static const Owner_type id = allocate_owner_type(root_owner_type, "type_g"); return id; } // expression tests, storage funnel

// Hands out the values named in `sources` from other objects (resolve_expression_source), as a
// texture graph group hands out its exposed parameters.
class Scope_object : public Named_object
{
public:
    explicit Scope_object(std::string name) : Named_object{std::move(name)} {}

    auto resolve_expression_source(const std::string_view property_name) const -> Expression_source override
    {
        for (const std::pair<std::string, Named_object*>& source : sources) {
            if (source.first == property_name) {
                return Expression_source{.object = source.second, .property = &ex_source.get()};
            }
        }
        return Named_object::resolve_expression_source(property_name);
    }

    std::vector<std::pair<std::string, Named_object*>> sources;
};

// Bridged storage whose every write announces itself through the broad funnel, as Graph_editor_node::mark_dirty does.
class Funnel_object : public Named_object
{
public:
    explicit Funnel_object(std::string name) : Named_object{std::move(name), type_g()} {}
    void funnel() const
    {
        if (has_dependents()) {
            invalidate_dependents();
        }
    }
    float value{0.0f};
    float input{0.0f};
};

const Property<float> funnel_value = Property<float>::register_property(
    "funnel_value", type_g(),
    Property_metadata{
        .bridge = Property_bridge{
            .get = [](const Dependency_object& o) -> Property_value { return static_cast<const Funnel_object&>(o).value; },
            .set = [](Dependency_object& o, const Property_value& v) {
                Funnel_object& f = static_cast<Funnel_object&>(o);
                f.value = std::get<float>(v);
                f.funnel();
            }
        }
    }
);
const Property<float> funnel_input = Property<float>::register_property(
    "funnel_input", type_g(),
    Property_metadata{
        .bridge = Property_bridge{
            .get = [](const Dependency_object& o) -> Property_value { return static_cast<const Funnel_object&>(o).input; },
            .set = [](Dependency_object& o, const Property_value& v) {
                Funnel_object& f = static_cast<Funnel_object&>(o);
                f.input = std::get<float>(v);
                f.funnel();
            }
        }
    }
);

} // anonymous namespace

TEST(Expressions, an_object_hands_out_another_objects_property)
{
    Scope_object scope{"scope"};
    Named_object width{"width_holder"};
    width.set_value(ex_source, 3.0f);
    scope.sources.emplace_back("width", &width);
    Named_object target{"target"};
    target.set_parent(&scope);

    ASSERT_TRUE(target.set_expression(ex_float.get(), "2 * {../width}"));
    EXPECT_EQ(target.get_value(ex_float), 6.0f);
    width.set_value(ex_source, 4.0f);
    EXPECT_EQ(target.get_value(ex_float), 8.0f);

    // A name the scope does not hand out is its own registered property.
    scope.set_value(ex_source, 5.0f);
    ASSERT_TRUE(target.set_expression(ex_int.get(), "{../ex_source}"));
    EXPECT_EQ(target.get_value(ex_int), 5);

    // A name neither hands out stays unresolved.
    ASSERT_TRUE(target.set_expression(ex_bool.get(), "{../missing}"));
    EXPECT_NE(target.get_expression_error(ex_bool.get()).find("unresolved"), std::string_view::npos) << target.get_expression_error(ex_bool.get());
}

TEST(Expressions, resolve_expressions_after_the_source_appears)
{
    Named_object target{"target"};
    ASSERT_TRUE(target.set_expression(ex_float.get(), "{appears_later/ex_source} + 1"));
    EXPECT_FALSE(target.get_expression_error(ex_float.get()).empty());

    Named_object later{"appears_later"};
    later.set_value(ex_source, 4.0f);
    target.resolve_expressions();
    EXPECT_TRUE(target.get_expression_error(ex_float.get()).empty());
    EXPECT_EQ(target.read_local_value(ex_float).value(), 5.0f);
    later.set_value(ex_source, 6.0f);
    EXPECT_EQ(target.read_local_value(ex_float).value(), 7.0f);
}

TEST(Expressions, a_funnel_reached_by_the_evaluating_expression_is_no_cycle)
{
    Funnel_object o{"funnel"};
    o.input = 1.5f;
    ASSERT_TRUE(o.set_expression(funnel_value.get(), "{funnel_input} * 2"));
    EXPECT_TRUE(o.get_expression_error(funnel_value.get()).empty());
    EXPECT_EQ(o.value, 3.0f);

    o.set_value(funnel_input, 3.0f);
    EXPECT_EQ(o.value, 6.0f);
    EXPECT_TRUE(o.get_expression_error(funnel_value.get()).empty());

    // Storage written outside set_value, announced through the funnel.
    o.input = 5.0f;
    o.funnel();
    EXPECT_EQ(o.value, 10.0f);
    EXPECT_TRUE(o.get_expression_error(funnel_value.get()).empty());
}

// Reference values computed by hand from Material Maker's GLSL (shader_functions.tres param_rnd, param_rndi and
// rand) in float32, each operation rounded to float32 and cos rounded from double. The seeds are Material Maker's
// "$seed+<offset>" with replace_rnd()'s offsets sin(position + rnd_offset) * 0.5 + 0.5 printed "%f" (0.500000 at
// position 0, offset 0; 0.019301 at position 0, offset 17; 0.084113 at position 9, offset 34) and replace_rndi()'s
// sin(position) + rnd_offset (17.000000, 34.412118), each written as the double of its float32 value.
TEST(Expressions, rnd_and_rndi_compute_material_makers_param_rnd)
{
    Named_object o{"rnd_host"};
    const auto evaluate = [&o](const std::string& seed, const std::string& text) -> float {
        o.set_value(ex_source, std::stof(seed));
        EXPECT_TRUE(o.set_expression(ex_float.get(), text)) << text;
        return o.get_value(ex_float);
    };
    EXPECT_EQ(evaluate("0.25",        "rnd(0, 1, {ex_source} + 0.5)"),                    0.80078125f);
    EXPECT_EQ(evaluate("0.25",        "rnd(-2, 3.5, {ex_source} + 0.5)"),                 2.404296875f);
    EXPECT_EQ(evaluate("0.25",        "rnd(0, 1, {ex_source} + 0.019300999119877815)"),   0.984375f);
    EXPECT_EQ(evaluate("0.5",         "rnd(0, 1, {ex_source} + 0.019300999119877815)"),   0.900390625f);
    EXPECT_EQ(evaluate("0.5",         "rnd(-2, 3.5, {ex_source} + 0.08411300182342529)"), -0.32421875f);
    EXPECT_EQ(evaluate("0.123456789", "rnd(0, 1, {ex_source} + 0.08411300182342529)"),    0.88720703125f);
    EXPECT_EQ(evaluate("0.123456789", "rnd(-2, 3.5, {ex_source} + 0.019300999119877815)"), -0.28125f);
    EXPECT_EQ(evaluate("0.25",        "rndi(0, 4, {ex_source} + 17)"),                    1.0f);
    EXPECT_EQ(evaluate("0.5",         "rndi(0, 4, {ex_source} + 17)"),                    4.0f);
    EXPECT_EQ(evaluate("0.5",         "rndi(1, 6, {ex_source} + 17)"),                    6.0f);
    EXPECT_EQ(evaluate("0.5",         "rndi(1, 6, {ex_source} + 34.41211700439453)"),     4.0f);
    EXPECT_EQ(evaluate("0.123456789", "rndi(1, 6, {ex_source} + 17)"),                    5.0f);
}

namespace {

auto type_limited() -> Owner_type { static const Owner_type id = allocate_owner_type(root_owner_type, "type_limited"); return id; }

class Limited_object : public Named_object
{
public:
    explicit Limited_object(std::string name) : Named_object{std::move(name), type_limited()} {}
    float value{1.0f};
    float limit{10.0f};
};

const Property<float> limited_value = Property<float>::register_member(
    "limited_value", type_limited(), &Limited_object::value,
    Property_metadata{
        .bridge = Property_bridge{
            .validate = [](const Dependency_object& object, const Property_value& value, std::string& out_error) -> bool {
                if (std::get<float>(value) <= static_cast<const Limited_object&>(object).limit) {
                    return true;
                }
                out_error = "above the limit";
                return false;
            }
        }
    }
);

} // anonymous namespace

// Catches: register_member() dropping an object-level validate, and an expression result written past one.
TEST(Expressions, an_object_level_validate_of_a_member_holds_for_values_and_results)
{
    Limited_object o{"a"};
    EXPECT_FALSE(o.set_value(limited_value.get(), 11.0f));
    EXPECT_EQ(o.value, 1.0f);
    ASSERT_TRUE(o.set_expression(limited_value.get(), "5 + 6"));
    EXPECT_EQ(o.get_expression_error(limited_value.get()), "above the limit");
    EXPECT_EQ(o.value, 1.0f);
    ASSERT_TRUE(o.set_expression(limited_value.get(), "5 + 4"));
    EXPECT_EQ(o.value, 9.0f);
}
