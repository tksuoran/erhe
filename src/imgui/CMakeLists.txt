set(_target "imgui")
add_library(${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    imgui/imconfig.h
    imgui/imgui_demo.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/imgui.cpp
    imgui/imgui.h
    imgui/imgui_internal.h
    imgui/misc/cpp/imgui_stdlib.cpp
    imgui/misc/cpp/imgui_stdlib.h
)
if (${ERHE_FONT_RASTERIZATION_LIBRARY} STREQUAL "freetype")
    add_definitions(
        -DIMGUI_ENABLE_FREETYPE        
        -DIMGUI_DISABLE_STB_TRUETYPE_IMPLEMENTATION
    )
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        imgui/misc/freetype/imgui_freetype.cpp
        imgui/misc/freetype/imgui_freetype.h
    )
    if (${ERHE_SVG_LIBRARY} STREQUAL "plutosvg")
        add_definitions(-DIMGUI_ENABLE_FREETYPE_PLUTOSVG)
        target_link_libraries(${_target} PRIVATE plutosvg)
    endif ()

    target_link_libraries(${_target} PUBLIC freetype)
endif()
# Dear ImGui reports every submitted item to four extern hook functions when
# this is defined and ImGuiContext::TestEngineHookItems is true. erhe supplies
# those functions in erhe::imgui (erhe_imgui/imgui_item_recorder.cpp) and uses
# them to answer the get_imgui_* MCP queries; the imgui_test_engine library is
# not used. The definition is PUBLIC rather than a directory-scope
# add_definitions() because consumers need it too: it decides whether
# imgui_internal.h declares the hook functions and the
# ImGuiItemStatusFlags_Openable / Opened / Checkable / Checked / Inputable
# enumerators, so every translation unit must agree on it.
target_compile_definitions(${_target} PUBLIC IMGUI_ENABLE_TEST_ENGINE)
# The default of Windows is the system clipboard, also in a headless run; Imgui_renderer sets the one of the window system
target_compile_definitions(${_target} PRIVATE IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS)
target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/imgui)
target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${_target} PUBLIC glm::glm-header-only)
# ImGui calls erhe::imgui back: ImGui_ImplErhe_assert_user_error() and the item hooks. Linkers that read
# static libraries in order (GNU ld) need this direction too; nothing of it is needed to compile.
target_link_libraries(${_target} INTERFACE $<LINK_ONLY:erhe::imgui>)
