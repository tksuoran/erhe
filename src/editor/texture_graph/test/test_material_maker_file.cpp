#include "material_maker_import_test_support.hpp"
#include "texture_graph/material_maker_file.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace editor {

namespace {

auto scan_fixture(const std::string& name) -> Material_maker_scan_summary
{
    return scan_material_maker_graph_text(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / (name + ".ptex")));
}

void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path, std::ios::binary};
    file << text;
}

// A scratch folder removed with the object.
class Scratch_folder
{
public:
    Scratch_folder()
        : path{std::filesystem::temp_directory_path() / ("erhe_mm_file_test_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)))}
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~Scratch_folder() { std::error_code error_code; std::filesystem::remove_all(path, error_code); }
    std::filesystem::path path;
};

const char* c_manifest = R"([
  {"id": 1, "name": "Verify Basic", "type": "material", "author": "Fixture Author", "license": "CC0",
   "description": "the basic fixture", "tags": "a,b", "file": "material/a.ptex", "url": "https://example.invalid/a"}
])";

} // namespace

TEST(Material_maker_file, extension)
{
    EXPECT_TRUE(is_material_maker_file_extension("a.ptex"));
    EXPECT_TRUE(is_material_maker_file_extension("dir/A.PTEX"));
    EXPECT_FALSE(is_material_maker_file_extension("a.ptex.txt"));
    EXPECT_FALSE(is_material_maker_file_extension("a.png"));
    EXPECT_FALSE(is_material_maker_file_extension("ptex"));
}

TEST(Material_maker_file, summary_basic)
{
    const Material_maker_scan_summary summary = scan_fixture("basic");
    EXPECT_TRUE(summary.error.empty());
    EXPECT_EQ(summary.material_type, "material");
    EXPECT_EQ(summary.node_count, 11u);
    EXPECT_EQ(summary.sdf_node_count, 0u);
    EXPECT_EQ(summary.website_node_count, 0u);
}

TEST(Material_maker_file, summary_nested)
{
    const Material_maker_scan_summary summary = scan_fixture("nested");
    EXPECT_TRUE(summary.error.empty());
    EXPECT_GT(summary.node_count, 3u); // the inline graphs' nodes are counted in
}

TEST(Material_maker_file, summary_sdf)
{
    const Material_maker_scan_summary summary = scan_fixture("sdf");
    EXPECT_TRUE(summary.error.empty());
    EXPECT_GE(summary.sdf_node_count, 7u);
}

TEST(Material_maker_file, summary_left_out)
{
    const Material_maker_scan_summary summary = scan_fixture("left_out");
    EXPECT_TRUE(summary.error.empty());
    EXPECT_EQ(summary.website_node_count, 1u);
}

TEST(Material_maker_file, summary_trailing_comma_is_lenient)
{
    const Material_maker_scan_summary summary = scan_material_maker_graph_text(R"({"label": "x", "nodes": [{"type": "material",},],})");
    EXPECT_TRUE(summary.error.empty());
    EXPECT_EQ(summary.label, "x");
    EXPECT_EQ(summary.node_count, 1u);
}

TEST(Material_maker_file, not_json)
{
    EXPECT_FALSE(scan_material_maker_graph_text("this is not JSON").error.empty());
    EXPECT_FALSE(scan_material_maker_graph_text("").error.empty());
}

TEST(Material_maker_file, not_a_graph)
{
    EXPECT_FALSE(scan_material_maker_graph_text("[1, 2]").error.empty());
    EXPECT_FALSE(scan_material_maker_graph_text(R"({"nodes": 3})").error.empty());
    EXPECT_FALSE(scan_material_maker_graph_text("{}").error.empty());
}

TEST(Material_maker_file, manifest_record_in_the_files_folder)
{
    Scratch_folder scratch;
    write_text(scratch.path / "material" / "manifest.json", std::string{c_manifest}.replace(std::string{c_manifest}.find("material/a.ptex"), 15, "a.ptex"));
    const std::optional<Material_maker_manifest_record> record = find_material_maker_manifest_record(scratch.path / "material" / "a.ptex");
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->attribution.name, "Verify Basic");
    EXPECT_EQ(record->attribution.author, "Fixture Author");
    EXPECT_EQ(record->attribution.license, "CC0");
    EXPECT_EQ(record->type, "material");
    EXPECT_EQ(record->description, "the basic fixture");
}

TEST(Material_maker_file, manifest_record_non_ascii_name)
{
    Scratch_folder scratch;
    const std::u8string name = u8"m\u00e4rkl\u00e4\u00df_\u30c6\u30b9\u30c8.ptex";
    std::string        name_utf8{reinterpret_cast<const char*>(name.data()), name.size()};
    write_text(
        scratch.path / "manifest.json",
        "[{\"name\": \"Non Ascii\", \"type\": \"material\", \"author\": \"A\", \"license\": \"CC0\", \"file\": \"" + name_utf8 + "\"}]"
    );
    const std::filesystem::path file = scratch.path / std::filesystem::path{name};
    write_text(file, "{}");
    const std::optional<Material_maker_manifest_record> record = find_material_maker_manifest_record(file);
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->attribution.name, "Non Ascii");
}

TEST(Material_maker_file, manifest_over_the_size_cap_gives_no_record)
{
    Scratch_folder scratch;
    std::string manifest = c_manifest;
    manifest.back() = ' ';
    manifest += std::string(static_cast<std::size_t>(c_max_material_maker_manifest_size), ' ');
    write_text(scratch.path / "manifest.json", manifest);
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "a.ptex").has_value());
}

TEST(Material_maker_file, manifest_record_one_level_above)
{
    Scratch_folder scratch;
    write_text(scratch.path / "manifest.json", c_manifest);
    const std::optional<Material_maker_manifest_record> record = find_material_maker_manifest_record(scratch.path / "material" / "a.ptex");
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->attribution.author, "Fixture Author");
}

TEST(Material_maker_file, manifest_record_two_levels_above)
{
    Scratch_folder scratch;
    std::string manifest = c_manifest;
    manifest.replace(manifest.find("material/a.ptex"), 15, "x/y/a.ptex");
    write_text(scratch.path / "manifest.json", manifest);
    EXPECT_TRUE(find_material_maker_manifest_record(scratch.path / "x" / "y" / "a.ptex").has_value());
}

TEST(Material_maker_file, manifest_without_a_record_for_the_file)
{
    Scratch_folder scratch;
    write_text(scratch.path / "manifest.json", c_manifest);
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "other.ptex").has_value());
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "elsewhere" / "a.ptex").has_value());
}

TEST(Material_maker_file, no_manifest)
{
    Scratch_folder scratch;
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "a.ptex").has_value());
}

TEST(Material_maker_file, manifest_that_is_not_an_array)
{
    Scratch_folder scratch;
    write_text(scratch.path / "manifest.json", R"({"file": "material/a.ptex"})");
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "a.ptex").has_value());
    write_text(scratch.path / "manifest.json", "not json");
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "a.ptex").has_value());
}

TEST(Material_maker_file, manifest_records_with_missing_fields)
{
    Scratch_folder scratch;
    write_text(scratch.path / "manifest.json", R"([3, null, {}, {"file": 5}, {"file": "material/a.ptex"}])");
    const std::optional<Material_maker_manifest_record> record = find_material_maker_manifest_record(scratch.path / "material" / "a.ptex");
    ASSERT_TRUE(record.has_value()); // the one record naming the file, its other fields empty
    EXPECT_TRUE(record->attribution.is_empty());
}

TEST(Material_maker_file, manifest_file_outside_the_folder)
{
    Scratch_folder scratch;
    write_text(scratch.path / "sub" / "manifest.json", R"([{"name": "n", "file": "../material/a.ptex"}, {"name": "m", "file": "/abs/a.ptex"}])");
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "material" / "a.ptex").has_value());
    EXPECT_FALSE(find_material_maker_manifest_record(scratch.path / "sub" / "a.ptex").has_value());
}

TEST(Material_maker_file, scan_file_refuses_a_missing_file_and_reads_a_real_one)
{
    Scratch_folder scratch;
    EXPECT_FALSE(scan_material_maker_file(scratch.path / "missing.ptex").error.empty());
    const std::filesystem::path path = std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "basic.ptex";
    const Material_maker_scan_summary summary = scan_material_maker_file(path);
    EXPECT_TRUE(summary.error.empty());
    EXPECT_EQ(summary.file_size, std::filesystem::file_size(path));
}

} // namespace editor
