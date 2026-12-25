#pragma once

#include "erhe_graphics/texture.hpp"
#include "erhe_ui/bitmap.hpp"
#include "erhe_ui/rectangle.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

struct FT_LibraryRec_;
struct FT_FaceRec_;
struct hb_font_t;
struct hb_buffer_t;

namespace erhe::graphics {
    class Command_buffer;
}

namespace erhe::ui {

class Font final
{
public:
    // init_command_buffer must be in recording state. Font records its
    // texture upload into it; the caller is responsible for ending and
    // submitting the cb (and waiting for completion) before sampling
    // the font texture.
    Font(
        erhe::graphics::Device&         graphics_device,
        erhe::graphics::Command_buffer& init_command_buffer,
        const std::filesystem::path&    path,
        unsigned int                    size,
        float                           outline_thickness = 0.0f
    );

    ~Font() noexcept;

    [[nodiscard]] auto line_height() const -> float
    {
        return m_line_height;
    }

    // Returns the number of quads written. out_bounds, as measure(), leaves the outline out.
    auto print(
        std::span<uint32_t> uint_data,
        std::string_view    text,
        glm::vec3           text_position,
        uint32_t            text_color,
        Rectangle&          out_bounds,
        float               y_scale = 1.0f
    ) const -> size_t;

    // The quads print() writes: one per visible glyph, two with an outline.
    [[nodiscard]] auto get_quad_count(std::string_view text) const -> size_t;

    [[nodiscard]] auto measure(std::string_view text) const -> Rectangle;

    [[nodiscard]] auto texture() const -> erhe::graphics::Texture*
    {
        ERHE_VERIFY(m_texture);

        return m_texture.get();
    }

    [[nodiscard]] auto hinting() const -> bool
    {
        return m_hinting;
    }

    [[nodiscard]] auto dpi() const -> unsigned int
    {
        return m_dpi;
    }

    [[nodiscard]] auto gamma() const -> float
    {
        return m_gamma;
    }

    [[nodiscard]] auto saturation() const -> float
    {
        return m_saturation;
    }

    [[nodiscard]] auto chars() const -> const std::string&
    {
        return m_chars;
    }

    [[nodiscard]] auto pixel_size() const -> unsigned int
    {
        return m_pixel_size;
    }

    [[nodiscard]] auto bolding() const -> float
    {
        return m_bolding;
    }

    [[nodiscard]] auto outline_thickness() const -> float
    {
        return m_outline_thickness;
    }

    void set_hinting(bool value)
    {
        m_hinting = value;
    }

    void set_dpi(unsigned int value)
    {
        m_dpi = value;
    }

    void set_gamma(float value)
    {
        m_gamma = value;
    }

    void set_saturation(float value)
    {
        m_saturation = value;
    }

    void set_chars(const std::string& value)
    {
        m_chars = value;
    }

    void set_pixel_size(unsigned int value)
    {
        m_pixel_size = value;
    }

    void set_bolding(float value)
    {
        m_bolding = value;
    }

    void set_outline_thickness(float value)
    {
        m_outline_thickness = value;
    }

    auto render(erhe::graphics::Command_buffer& init_command_buffer) -> bool;

    void post_process(erhe::graphics::Command_buffer& init_command_buffer);

    void trace_info() const;

private:

    struct Font_char
    {
        // The quad in the atlas, outline included.
        int width    {0};
        int height   {0};
        int b_left   {0};
        int b_bottom {0};
        // The glyph without its outline, which the layout is made of.
        int g_left   {0};
        int g_bottom {0};
        int g_width  {0};
        int g_height {0};
        bool rotated{false};
        std::array<float, 4> u{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> v{0.0f, 0.0f, 0.0f, 0.0f};
    };

    erhe::graphics::Device&    m_graphics_device;

    std::map<uint32_t, size_t> m_glyph_to_char;

    Font_char              m_chars_256[256];
    std::string           m_chars;
    std::filesystem::path m_path;

    bool         m_hinting          {true};
    unsigned int m_dpi              {96};
    float        m_gamma            {1.0f};
    float        m_saturation       {1.0f};
    unsigned int m_pixel_size       {0};
    float        m_bolding          {0.0f};
    float        m_outline_thickness{0.0f};
    int          m_spacing_delta    {0};
    int          m_hint_mode        {0};
    float        m_line_height      {0.0f};
    int          m_texture_width    {0};
    int          m_texture_height   {0};

    std::unique_ptr<erhe::graphics::Texture> m_texture;
    std::unique_ptr<Bitmap>                  m_bitmap;
#if defined(ERHE_FONT_RASTERIZATION_LIBRARY_FREETYPE)
    struct FT_LibraryRec_*                   m_freetype_library{nullptr};
    struct FT_FaceRec_*                      m_freetype_face{nullptr};
    // FT_New_Memory_Face does not copy the buffer; it must outlive the
    // face. Used so font assets can come from AAssetManager (Android) or
    // any other source that erhe::file::read can open.
    std::string                              m_font_data;
#endif
#if defined(ERHE_TEXT_LAYOUT_LIBRARY_HARFBUZZ)
    hb_font_t*                               m_harfbuzz_font{nullptr};
    hb_buffer_t*                             m_harfbuzz_buffer{nullptr};
#endif
};

} // namespace erhe::ui
