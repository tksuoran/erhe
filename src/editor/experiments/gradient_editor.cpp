#include "experiments/gradient_editor.hpp"

#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <imgui_gradient/imgui_gradient.hpp>
#include <imgui/imgui.h>

namespace editor {

Gradient_editor::Gradient_editor(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Gradient Editor", "gradient_editor", true}
    , m_gradient_widget{std::make_unique<ImGG::GradientWidget>()}
{
    //m_gradient_widget->gradient().interpolation_mode
}

Gradient_editor::~Gradient_editor() noexcept
{
}

void Gradient_editor::imgui()
{
    ImGG::Settings settings{};

    m_gradient_widget->widget("Test", settings);
    ImGui::Dummy(ImVec2{0, 0});

}

}
