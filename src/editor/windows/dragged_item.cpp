#include "windows/item_reference.hpp"

#include <imgui/imgui.h>

namespace editor {

auto get_dragged_item() -> erhe::Item_base*
{
    const ImGuiPayload* const payload = ImGui::GetDragDropPayload();
    if ((payload == nullptr) || (payload->Data == nullptr) || (payload->DataSize != sizeof(erhe::Item_base*))) {
        return nullptr;
    }
    for (uint64_t i = 1; i < erhe::Item_type::index_count; ++i) {
        const char* const type_label = erhe::Item_type::label(i);
        if ((type_label != nullptr) && payload->IsDataType(type_label)) {
            return *static_cast<erhe::Item_base* const*>(payload->Data);
        }
    }
    return nullptr;
}

} // namespace editor
