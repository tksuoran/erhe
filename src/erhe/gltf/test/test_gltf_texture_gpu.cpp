// Device-backed glTF texture export: a material texture slot needs an
// erhe::graphics::Texture, which only exists with a Device. The retained
// source streams (Gltf_image_source) are synthetic - the exporter embeds them
// verbatim and chooses the texture carrier from the media type, so the
// structure of the written file does not depend on decodable KTX2 content.

#include "gltf_test_util.hpp"

#include "gpu_test_fixture.hpp"

#include "erhe_file/file_log.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_gltf/gltf_log.hpp"
#include "erhe_gltf/image_transfer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_graphics/ktx2_container.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/item_log.hpp"
#include "erhe_math/math_log.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive_log.hpp"
#include "erhe_property/property_log.hpp"
#include "erhe_raytrace/raytrace_log.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_log.hpp"

#include <geogram/basic/command_line.h>
#include <geogram/basic/command_line_args.h>
#include <geogram/basic/common.h>
#include <gtest/gtest.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <simdjson.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

using erhe::graphics::test::Gpu_test;
using erhe_gltf_test::parse_file;
using erhe_gltf_test::write_temporary_file;

[[nodiscard]] auto glb_json(const std::string& glb) -> std::string
{
    EXPECT_GE(glb.size(), 20u);
    uint32_t json_length = 0;
    std::memcpy(&json_length, glb.data() + 12, sizeof(uint32_t));
    EXPECT_LE(20u + json_length, glb.size());
    return glb.substr(20, json_length);
}

[[nodiscard]] auto contains(simdjson::dom::array array, const std::string_view value) -> bool
{
    for (const simdjson::dom::element element : array) {
        if (element.get_string().value() == value) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto make_source(const std::vector<uint8_t>& bytes, const std::string_view mime_type) -> std::shared_ptr<erhe::gltf::Gltf_image_source>
{
    std::shared_ptr<erhe::gltf::Gltf_image_source> source = std::make_shared<erhe::gltf::Gltf_image_source>();
    for (const uint8_t byte : bytes) {
        source->encoded_bytes.push_back(static_cast<std::byte>(byte));
    }
    source->mime_type = std::string{mime_type};
    return source;
}

class Gltf_texture_gpu_test : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        // After Gpu_test_environment created the log sinks and the graphics
        // loggers; the rest as main.cpp of erhe_gltf_tests does.
        static std::once_flag s_once;
        std::call_once(
            s_once,
            []() {
                if (!erhe::file::log_file) {
                    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
                }
                erhe::property::initialize_logging();
                erhe::item::initialize_logging();
                erhe::math::initialize_logging();
                erhe::geometry::initialize_logging();
                erhe::raytrace::initialize_logging();
                erhe::primitive::initialize_logging();
                erhe::scene::initialize_logging();
                erhe::gltf::initialize_logging();
                GEO::initialize(GEO::GEOGRAM_INSTALL_NONE);
                GEO::CmdLine::import_arg_group("algo");
                erhe::geometry::register_geogram_attribute_types();
            }
        );
    }

    void drain(erhe::gltf::Gltf_data& data)
    {
        ASSERT_TRUE(device().wait_frame());
        {
            erhe::gltf::Image_transfer image_transfer{device(), erhe::gltf::Image_transfer_mode::blocking_drain, 16 * 1024 * 1024};
            data.image_residency.drain(data, device(), image_transfer);
            image_transfer.flush();
        }
        ASSERT_TRUE(device().end_frame());
        EXPECT_EQ(data.image_residency.get_pending_image_count(), 0u);
        EXPECT_EQ(data.image_residency.get_pending_byte_count(), 0u);
    }

    [[nodiscard]] auto make_texture(const char* name) -> std::shared_ptr<erhe::graphics::Texture>
    {
        return std::make_shared<erhe::graphics::Texture>(
            device(),
            erhe::graphics::Texture_create_info{
                .device      = device(),
                .usage_mask  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = erhe::dataformat::Format::format_8_vec4_unorm,
                .width       = 4,
                .height      = 4,
                .debug_label = erhe::utility::Debug_label{name}
            }
        );
    }
};

// A KTX2 image is written through KHR_texture_basisu (no core `source`, the
// extension used and required); a PNG image keeps the core `source`. Parsing
// the file back binds each material slot to its image.
TEST_F(Gltf_texture_gpu_test, ktx2_texture_exports_through_khr_texture_basisu)
{
    const std::shared_ptr<erhe::graphics::Texture> ktx2_texture = make_texture("ktx2_texture");
    const std::shared_ptr<erhe::graphics::Texture> png_texture  = make_texture("png_texture");

    // The KTX2 stream is the file identifier plus filler bytes: the Basis
    // transcoder rejects it with a warning; the binding is recorded anyway.
    std::map<const erhe::graphics::Texture*, std::shared_ptr<erhe::gltf::Gltf_image_source>> sources;
    sources[ktx2_texture.get()] = make_source({0xABu, 'K', 'T', 'X', ' ', '2', '0', 0xBBu, '\r', '\n', 0x1Au, '\n', 1, 2, 3, 4}, "image/ktx2");
    // A complete 1x1 RGBA PNG: the PNG decoder treats a malformed stream as fatal.
    sources[png_texture.get()]  = make_source(
        {
            0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u,
            0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu, 0x15u, 0xC4u,
            0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u, 0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xDFu, 0xE0u, 0xF0u,
            0x1Fu, 0x00u, 0x07u, 0x00u, 0x02u, 0xBFu, 0x2Bu, 0xD7u, 0xC7u, 0xE2u, 0x00u, 0x00u, 0x00u, 0x00u, 0x49u, 0x45u,
            0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u
        },
        "image/png"
    );

    erhe::primitive::Material_create_info ktx2_info{.name = "ktx2_material"};
    ktx2_info.data.texture_samplers.base_color.texture_reference = ktx2_texture;
    erhe::primitive::Material_create_info png_info{.name = "png_material"};
    png_info.data.texture_samplers.base_color.texture_reference = png_texture;

    erhe::scene::Scene scene{"source", nullptr};
    const erhe::gltf::Gltf_export_arguments arguments{
        .root_node             = *scene.get_root_node(),
        .binary                = true,
        .image_source_provider = [&sources](const erhe::graphics::Texture* texture) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
            const auto i = sources.find(texture);
            return (i != sources.end()) ? i->second : std::shared_ptr<const erhe::gltf::Gltf_image_source>{};
        },
        .extra_materials = {
            std::make_shared<erhe::primitive::Material>(ktx2_info),
            std::make_shared<erhe::primitive::Material>(png_info)
        }
    };
    const std::string glb = erhe::gltf::export_gltf(arguments);
    ASSERT_FALSE(glb.empty());

    const std::string            json_text = glb_json(glb);
    simdjson::dom::parser        parser;
    const simdjson::dom::element root = parser.parse(json_text);
    EXPECT_TRUE(contains(root["extensionsUsed"].get_array(), "KHR_texture_basisu"));
    EXPECT_TRUE(contains(root["extensionsRequired"].get_array(), "KHR_texture_basisu"));

    const simdjson::dom::array images   = root["images"].get_array();
    const simdjson::dom::array textures = root["textures"].get_array();
    ASSERT_EQ(images.size(), 2u);
    ASSERT_EQ(textures.size(), 2u);
    std::size_t basisu_texture_count = 0;
    std::size_t core_texture_count   = 0;
    for (const simdjson::dom::element texture : textures) {
        simdjson::dom::element basisu;
        if (texture.at_pointer("/extensions/KHR_texture_basisu").get(basisu) == simdjson::SUCCESS) {
            ++basisu_texture_count;
            const uint64_t image_index = basisu["source"].get_uint64().value();
            EXPECT_EQ(images.at(image_index)["mimeType"].get_string().value(), "image/ktx2");
            simdjson::dom::element core_source;
            EXPECT_NE(texture["source"].get(core_source), simdjson::SUCCESS) << "KTX2 texture must not name a core source";
        } else {
            ++core_texture_count;
            const uint64_t image_index = texture["source"].get_uint64().value();
            EXPECT_EQ(images.at(image_index)["mimeType"].get_string().value(), "image/png");
        }
    }
    EXPECT_EQ(basisu_texture_count, 1u);
    EXPECT_EQ(core_texture_count, 1u);

    erhe::scene::Scene          loaded{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("ktx2_texture.glb", glb), loaded);
    ASSERT_EQ(data.materials.size(), 2u);
    const std::vector<erhe::gltf::Gltf_material_texture_binding>& bindings = data.image_residency.material_texture_bindings;
    ASSERT_EQ(bindings.size(), 2u);
    for (const erhe::gltf::Gltf_material_texture_binding& binding : bindings) {
        EXPECT_EQ(binding.slot, erhe::gltf::Gltf_material_texture_slot::base_color);
        ASSERT_LT(binding.image_index, images.size()) << "material " << binding.material_index << " lost its image";
        const std::string_view expected_mime = (data.materials.at(binding.material_index)->get_name() == "ktx2_material")
            ? "image/ktx2"
            : "image/png";
        EXPECT_EQ(images.at(binding.image_index)["mimeType"].get_string().value(), expected_mime);
    }
}

// A raw block KTX2 image (ASTC 4x4, as a quest Scene item carries it) is
// written into a document of derived data through the asset-root
// ERHE_texture_ktx2 extension: the texture names no core source and no
// KHR_texture_basisu. Parsing the document back resolves the texture to its
// image through the extension, and the retained stream is the written KTX2
// file byte for byte. ktx2_astc_4x4 leaves a raw KTX2 and a PNG as they are
// (only Basis Universal payloads are transcoded). A file parse of the same
// document refuses the image as a source (raw GPU blocks are derived data).
TEST_F(Gltf_texture_gpu_test, raw_ktx2_texture_round_trips_through_erhe_texture_ktx2)
{
    const std::shared_ptr<erhe::graphics::Texture> astc_texture = make_texture("astc_texture");

    // 4x4 image, one level: one ASTC void-extent block (constant color).
    const std::vector<uint8_t> block{
        0xFCu, 0xFDu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
        0xFFu, 0xFFu, 0x80u, 0x80u, 0x00u, 0x00u, 0xFFu, 0xFFu
    };
    const std::vector<uint8_t> ktx2 = erhe::graphics::write_ktx2_raw_blocks(
        erhe::graphics::Ktx2_raw_blocks_image{
            .format               = erhe::dataformat::Format::format_astc_4x4_srgb,
            .width                = 4,
            .height               = 4,
            .levels               = {std::span<const uint8_t>{block.data(), block.size()}},
            .two_component_normal = false
        }
    );
    ASSERT_FALSE(ktx2.empty());
    std::map<const erhe::graphics::Texture*, std::shared_ptr<erhe::gltf::Gltf_image_source>> sources;
    sources[astc_texture.get()] = make_source(ktx2, "image/ktx2");

    erhe::primitive::Material_create_info astc_info{.name = "astc_material"};
    astc_info.data.texture_samplers.base_color.texture_reference = astc_texture;

    for (const erhe::gltf::Gltf_texture_export texture_export : {erhe::gltf::Gltf_texture_export::source, erhe::gltf::Gltf_texture_export::ktx2_astc_4x4}) {
        erhe::scene::Scene scene{"source", nullptr};
        erhe::gltf::Gltf_export_texture_statistics statistics;
        erhe::gltf::Gltf_export_arguments arguments{
            .root_node             = *scene.get_root_node(),
            .binary                = true,
            .image_source_provider = [&sources](const erhe::graphics::Texture* texture) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
                const auto i = sources.find(texture);
                return (i != sources.end()) ? i->second : std::shared_ptr<const erhe::gltf::Gltf_image_source>{};
            },
            .extra_materials = {std::make_shared<erhe::primitive::Material>(astc_info)}
        };
        arguments.texture_export     = texture_export;
        arguments.texture_statistics = &statistics;
        arguments.prepared_mesh_data = erhe::gltf::Prepared_mesh_data::write;
        const std::string glb = erhe::gltf::export_gltf(arguments);
        ASSERT_FALSE(glb.empty());
        EXPECT_EQ(statistics.transcoded_count, 0u);
        EXPECT_EQ(statistics.raw_ktx2_count, 1u);

        const std::string            json_text = glb_json(glb);
        simdjson::dom::parser        parser;
        const simdjson::dom::element root = parser.parse(json_text);
        EXPECT_TRUE(contains(root["extensionsUsed"].get_array(), "ERHE_texture_ktx2"));
        EXPECT_FALSE(contains(root["extensionsUsed"].get_array(), "KHR_texture_basisu"));
        simdjson::dom::array required;
        if (root["extensionsRequired"].get_array().get(required) == simdjson::SUCCESS) {
            EXPECT_FALSE(contains(required, "KHR_texture_basisu"));
        }
        const simdjson::dom::array textures = root["textures"].get_array();
        ASSERT_EQ(textures.size(), 1u);
        simdjson::dom::element unused;
        EXPECT_NE(textures.at(0)["source"].get(unused), simdjson::SUCCESS);
        EXPECT_NE(textures.at(0)["extensions"].get(unused), simdjson::SUCCESS);
        const simdjson::dom::element extension = root.at_pointer("/extensions/ERHE_texture_ktx2");
        EXPECT_EQ(extension["version"].get_uint64().value(), 1u);
        const simdjson::dom::array entries = extension["textures"].get_array();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries.at(0)["texture"].get_uint64().value(), 0u);
        const uint64_t image_index = entries.at(0)["source"].get_uint64().value();
        EXPECT_EQ(root["images"].get_array().at(image_index)["mimeType"].get_string().value(), "image/ktx2");

        erhe::scene::Scene          loaded{"loaded", nullptr};
        const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("raw_ktx2_texture.glb", glb), loaded, erhe::gltf::Gltf_document::item);
        const std::vector<erhe::gltf::Gltf_material_texture_binding>& bindings = data.image_residency.material_texture_bindings;
        ASSERT_EQ(bindings.size(), 1u);
        EXPECT_EQ(bindings[0].slot, erhe::gltf::Gltf_material_texture_slot::base_color);
        ASSERT_EQ(bindings[0].image_index, image_index);
        ASSERT_LT(image_index, data.image_sources.size());
        const std::shared_ptr<erhe::gltf::Gltf_image_source>& loaded_source = data.image_sources[image_index];
        ASSERT_TRUE(loaded_source);
        // The parse keeps no image bytes: the source is the file range.
        EXPECT_TRUE(loaded_source->is_file_backed());
        EXPECT_TRUE(loaded_source->encoded_bytes.empty());
        std::vector<std::byte> loaded_bytes;
        ASSERT_TRUE(loaded_source->read(loaded_bytes));
        ASSERT_EQ(loaded_bytes.size(), ktx2.size());
        EXPECT_EQ(std::memcmp(loaded_bytes.data(), ktx2.data(), ktx2.size()), 0);

        erhe::scene::Scene          file_scene{"file", nullptr};
        const erhe::gltf::Gltf_data file_data = parse_file(write_temporary_file("raw_ktx2_texture_file.glb", glb), file_scene);
        ASSERT_LT(image_index, file_data.image_sources.size());
        EXPECT_FALSE(file_data.image_sources[image_index]);
    }
}

// A Gltf_export reads a texture's name and asks for its image source when it is made, not while it writes.
TEST_F(Gltf_texture_gpu_test, texture_is_written_as_it_was_when_the_export_was_made)
{
    const std::shared_ptr<erhe::graphics::Texture>       texture = make_texture("first_name");
    const std::shared_ptr<erhe::gltf::Gltf_image_source> source  = make_source({0xABu, 'K', 'T', 'X', ' ', '2', '0', 0xBBu, '\r', '\n', 0x1Au, '\n', 1, 2, 3, 4}, "image/ktx2");
    erhe::primitive::Material_create_info info{.name = "material"};
    info.data.texture_samplers.base_color.texture_reference = texture;
    erhe::scene::Scene scene{"source", nullptr};
    int                source_request_count = 0;
    const erhe::gltf::Gltf_export_arguments arguments{
        .root_node             = *scene.get_root_node(),
        .binary                = true,
        .image_source_provider = [&source, &source_request_count](const erhe::graphics::Texture*) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
            ++source_request_count;
            return source;
        },
        .extra_materials       = {std::make_shared<erhe::primitive::Material>(info)}
    };
    erhe::gltf::Gltf_export gltf_export{arguments, "texture_capture.glb"};
    EXPECT_EQ(source_request_count, 1);
    texture->set_name("second_name");
    const erhe::gltf::Gltf_export_document document = gltf_export.write_document();
    EXPECT_TRUE(document.error.empty()) << document.error;
    EXPECT_EQ(source_request_count, 1);
    EXPECT_NE(document.bytes.find("first_name"),  std::string::npos);
    EXPECT_EQ(document.bytes.find("second_name"), std::string::npos);
}

// A texture loaded from a file exports by re-reading its stream from that
// file (doc/erhe/gltf.md "Image source streams"): the re-export carries the
// same bytes. Once the file has changed, the source refuses to read and the
// export fails as a whole (empty result) instead of dropping the image.
TEST_F(Gltf_texture_gpu_test, file_backed_image_source_re_exports_and_refuses_a_changed_file)
{
    const std::shared_ptr<erhe::graphics::Texture> png_texture = make_texture("png_texture");
    const std::vector<uint8_t> png{
        0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u,
        0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu, 0x15u, 0xC4u,
        0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u, 0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xDFu, 0xE0u, 0xF0u,
        0x1Fu, 0x00u, 0x07u, 0x00u, 0x02u, 0xBFu, 0x2Bu, 0xD7u, 0xC7u, 0xE2u, 0x00u, 0x00u, 0x00u, 0x00u, 0x49u, 0x45u,
        0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u
    };
    erhe::primitive::Material_create_info png_info{.name = "png_material"};
    png_info.data.texture_samplers.base_color.texture_reference = png_texture;
    const std::shared_ptr<erhe::primitive::Material> material = std::make_shared<erhe::primitive::Material>(png_info);

    const auto export_with = [&](const std::shared_ptr<const erhe::gltf::Gltf_image_source>& source) -> std::string {
        erhe::scene::Scene scene{"source", nullptr};
        const erhe::gltf::Gltf_export_arguments arguments{
            .root_node             = *scene.get_root_node(),
            .binary                = true,
            .image_source_provider = [&](const erhe::graphics::Texture* texture) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
                return (texture == png_texture.get()) ? source : std::shared_ptr<const erhe::gltf::Gltf_image_source>{};
            },
            .extra_materials = {material}
        };
        return erhe::gltf::export_gltf(arguments);
    };
    const auto loaded_png_source = [](const erhe::gltf::Gltf_data& data) -> std::shared_ptr<erhe::gltf::Gltf_image_source> {
        EXPECT_EQ(data.image_sources.size(), 1u);
        return data.image_sources.empty() ? std::shared_ptr<erhe::gltf::Gltf_image_source>{} : data.image_sources.front();
    };

    const std::string first_glb = export_with(make_source(png, "image/png"));
    ASSERT_FALSE(first_glb.empty());
    const std::filesystem::path first_path = write_temporary_file("file_backed_first.glb", first_glb);
    erhe::scene::Scene          first_scene{"first", nullptr};
    const erhe::gltf::Gltf_data first_data = parse_file(first_path, first_scene);
    const std::shared_ptr<erhe::gltf::Gltf_image_source> first_source = loaded_png_source(first_data);
    ASSERT_TRUE(first_source);
    ASSERT_TRUE(first_source->is_file_backed());
    EXPECT_EQ(first_source->mime_type, "image/png");

    const std::string second_glb = export_with(first_source);
    ASSERT_FALSE(second_glb.empty());
    erhe::scene::Scene          second_scene{"second", nullptr};
    const erhe::gltf::Gltf_data second_data = parse_file(write_temporary_file("file_backed_second.glb", second_glb), second_scene);
    const std::shared_ptr<erhe::gltf::Gltf_image_source> second_source = loaded_png_source(second_data);
    ASSERT_TRUE(second_source);
    std::vector<std::byte> second_bytes;
    ASSERT_TRUE(second_source->read(second_bytes));
    ASSERT_EQ(second_bytes.size(), png.size());
    EXPECT_EQ(std::memcmp(second_bytes.data(), png.data(), png.size()), 0);

    // Same size, other bytes, later modification time: refused.
    const std::filesystem::file_time_type old_time = std::filesystem::last_write_time(first_path);
    std::string changed = first_glb;
    changed.back() = static_cast<char>(changed.back() ^ 0x55);
    static_cast<void>(write_temporary_file("file_backed_first.glb", changed));
    std::filesystem::last_write_time(first_path, old_time + std::chrono::seconds{2});
    std::vector<std::byte> refused_bytes;
    EXPECT_FALSE(first_source->read(refused_bytes));
    EXPECT_TRUE(export_with(first_source).empty());
}

[[nodiscard]] auto make_png_source() -> std::shared_ptr<erhe::gltf::Gltf_image_source>
{
    return make_source(
        {
            0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u,
            0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu, 0x15u, 0xC4u,
            0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u, 0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xDFu, 0xE0u, 0xF0u,
            0x1Fu, 0x00u, 0x07u, 0x00u, 0x02u, 0xBFu, 0x2Bu, 0xD7u, 0xC7u, 0xE2u, 0x00u, 0x00u, 0x00u, 0x00u, 0x49u, 0x45u,
            0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u
        },
        "image/png"
    );
}

// A scene's library (doc/erhe/gltf.md "Texture properties"): a texture and a material nothing uses are written and
// parse back with their names and properties; a texture a written material uses and the library lists is written
// once, as the texture of the material's sampler.
TEST_F(Gltf_texture_gpu_test, unused_library_texture_and_material_round_trip)
{
    const std::shared_ptr<erhe::graphics::Texture> used_texture   = make_texture("used_texture");
    const std::shared_ptr<erhe::graphics::Texture> unused_texture = make_texture("unused_texture");
    const erhe::graphics::Texture_properties unused_properties{
        .transfer_function = erhe::graphics::Texture_transfer_function::linear,
        .normal_encoding   = erhe::graphics::Texture_normal_encoding::none,
        .generate_mipmaps  = false,
        .wrap_u            = erhe::graphics::Sampler_address_mode::mirrored_repeat,
        .wrap_v            = erhe::graphics::Sampler_address_mode::clamp_to_edge
    };
    unused_texture->set_texture_properties(unused_properties);
    std::map<const erhe::graphics::Texture*, std::shared_ptr<erhe::gltf::Gltf_image_source>> sources;
    sources[used_texture.get()]   = make_png_source();
    sources[unused_texture.get()] = make_png_source();

    erhe::primitive::Material_create_info used_info{.name = "used_material"};
    used_info.data.texture_samplers.base_color.texture_reference = used_texture;
    used_info.data.texture_samplers.base_color.sampler.wrap_u    = erhe::graphics::Sampler_address_mode::clamp_to_edge;
    erhe::primitive::Material_create_info unused_info{.name = "unused_material"};
    unused_info.values.base_color = glm::vec3{0.25f, 0.5f, 0.75f};

    erhe::scene::Scene scene{"source", nullptr};
    const erhe::gltf::Gltf_export_arguments arguments{
        .root_node             = *scene.get_root_node(),
        .binary                = true,
        .image_source_provider = [&sources](const erhe::graphics::Texture* texture) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
            const auto i = sources.find(texture);
            return (i != sources.end()) ? i->second : std::shared_ptr<const erhe::gltf::Gltf_image_source>{};
        },
        .extra_materials = {std::make_shared<erhe::primitive::Material>(used_info), std::make_shared<erhe::primitive::Material>(unused_info)},
        .extra_textures  = {used_texture, unused_texture}
    };
    const std::string glb = erhe::gltf::export_gltf(arguments);
    ASSERT_FALSE(glb.empty());

    const std::string            json_text = glb_json(glb);
    simdjson::dom::parser        parser;
    const simdjson::dom::element root = parser.parse(json_text);
    const simdjson::dom::array images   = root["images"].get_array();
    const simdjson::dom::array textures = root["textures"].get_array();
    ASSERT_EQ(images.size(), 2u);
    EXPECT_EQ(images.at(0)["name"].get_string().value(), "used_texture");
    EXPECT_EQ(images.at(1)["name"].get_string().value(), "unused_texture");
    EXPECT_EQ(textures.size(), 2u) << "the used texture is not written again with the default sampler";
    EXPECT_EQ(root.at_pointer("/extensions/ERHE_texture_properties/images").get_array().size(), 2u);

    erhe::scene::Scene          loaded{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = parse_file(write_temporary_file("unused_library_items.glb", glb), loaded);
    ASSERT_EQ(data.materials.size(), 2u);
    ASSERT_TRUE(data.materials[1]);
    EXPECT_EQ(data.materials[1]->get_name(), "unused_material");
    EXPECT_EQ(data.materials[1]->get_base_color(), (glm::vec3{0.25f, 0.5f, 0.75f}));
    ASSERT_EQ(data.image_sources.size(), 2u);
    EXPECT_TRUE(data.image_sources[0]);
    ASSERT_TRUE(data.image_sources[1]) << "an image no material uses is a texture of the file";
    const std::vector<erhe::gltf::Gltf_decoded_image>& decoded = data.image_residency.decoded_images;
    ASSERT_EQ(decoded.size(), 2u);
    EXPECT_TRUE(decoded[1].requested);
    EXPECT_TRUE(decoded[1].texture_properties_stored);
    EXPECT_TRUE(decoded[1].texture_properties == unused_properties);
    const std::vector<erhe::gltf::Gltf_material_texture_binding>& bindings = data.image_residency.material_texture_bindings;
    ASSERT_EQ(bindings.size(), 1u);
    EXPECT_EQ(bindings[0].material_index, 0u);
    EXPECT_EQ(bindings[0].image_index, 0u);
}

// A black RGBA8 PNG file in the temporary directory; false when this build writes no PNG
[[nodiscard]] auto write_black_png(const char* const name, const int width, const int height) -> bool
{
    const std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
    if (!writer->is_supported()) {
        return false;
    }
    const std::vector<std::byte> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, std::byte{0});
    return writer->write_png(write_temporary_file(name, ""), width, height, width * 4, erhe::dataformat::Format::format_8_vec4_unorm, pixels);
}

// An image larger than the textures of the device has no texture; the import goes on with the next image.
TEST_F(Gltf_texture_gpu_test, image_larger_than_the_device_takes_settles_without_a_texture)
{
    const int max_texture_size = device().get_info().max_texture_size;
    if ((max_texture_size >= 65535) || !write_black_png("limits_wide.png", max_texture_size + 1, 1) || !write_black_png("limits_good.png", 4, 4)) {
        GTEST_SKIP() << "needs a PNG writer, and a PNG file larger than " << max_texture_size;
    }

    erhe::scene::Scene    scene{"limits", nullptr};
    erhe::gltf::Gltf_data data = parse_file(
        write_temporary_file(
            "limits.gltf",
            R"({"asset":{"version":"2.0"},"images":[{"uri":"limits_wide.png"},{"uri":"limits_good.png"}],"textures":[{"source":0},{"source":1}],
"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}},"emissiveTexture":{"index":1}}]})"
        ),
        scene
    );
    ASSERT_NO_FATAL_FAILURE(drain(data));
    ASSERT_EQ(data.images.size(), 2u);
    EXPECT_FALSE(data.images[0]);
    EXPECT_TRUE (data.images[1]);
}

// The texture plan halves an image that does not fit the budget: a file larger than the device's textures can be one that fits.
TEST_F(Gltf_texture_gpu_test, image_larger_than_the_device_takes_loads_when_it_is_halved)
{
    const int max_texture_size = device().get_info().max_texture_size;
    const int width            = max_texture_size + 64;
    if ((width > 65535) || !write_black_png("halved.png", width, 512)) {
        GTEST_SKIP() << "needs a PNG writer, and a PNG file larger than " << max_texture_size;
    }

    erhe::scene::Scene    scene{"halved", nullptr};
    erhe::gltf::Gltf_data data = parse_file(
        write_temporary_file(
            "halved.gltf",
            R"({"asset":{"version":"2.0"},"images":[{"uri":"halved.png"}],"textures":[{"source":0}],
"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}]})"
        ),
        scene
    );
    data.image_residency.block_encode_format = erhe::graphics::Block_encode_format::none;
    data.image_residency.texture_byte_budget = 16 * 1024 * 1024; // the image takes three times as much
    ASSERT_NO_FATAL_FAILURE(drain(data));
    ASSERT_EQ(data.images.size(), 1u);
    ASSERT_TRUE(data.images[0]);
    EXPECT_EQ(data.images[0]->get_width(),  width / 2);
    EXPECT_EQ(data.images[0]->get_height(), 256);
}

} // anonymous namespace
