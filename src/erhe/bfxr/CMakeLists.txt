set(_target "erhe_bfxr")
add_library(${_target})
add_library(erhe::bfxr ALIAS ${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_bfxr/akwf.cpp
    erhe_bfxr/akwf.hpp
    erhe_bfxr/bfxr_log.cpp
    erhe_bfxr/bfxr_log.hpp
    erhe_bfxr/bfxr_waveforms.cpp
    erhe_bfxr/bfxr_waveforms.hpp
    erhe_bfxr/decoder.cpp
    erhe_bfxr/decoder.hpp
    erhe_bfxr/definitions.cpp
    erhe_bfxr/definitions.hpp
    erhe_bfxr/embedded_data.hpp
    erhe_bfxr/file_formats.cpp
    erhe_bfxr/file_formats.hpp
    erhe_bfxr/js_json.cpp
    erhe_bfxr/js_json.hpp
    erhe_bfxr/js_math.hpp
    erhe_bfxr/parameter_value.cpp
    erhe_bfxr/parameter_value.hpp
    erhe_bfxr/preset_family.cpp
    erhe_bfxr/preset_family.hpp
    erhe_bfxr/preset_synth.cpp
    erhe_bfxr/preset_synth.hpp
    erhe_bfxr/random.cpp
    erhe_bfxr/random.hpp
    erhe_bfxr/silhouette.cpp
    erhe_bfxr/silhouette.hpp
    erhe_bfxr/sound_dsp.cpp
    erhe_bfxr/sound_dsp.hpp
    erhe_bfxr/synth.cpp
    erhe_bfxr/synth.hpp
    erhe_bfxr/synth_interfaces.hpp
    erhe_bfxr/synth_registry.cpp
    erhe_bfxr/synth_registry.hpp
    erhe_bfxr/synths/bfxr.cpp
    erhe_bfxr/synths/bfxr.hpp
    erhe_bfxr/synths/birdr.cpp
    erhe_bfxr/synths/birdr.hpp
    erhe_bfxr/synths/boomr.cpp
    erhe_bfxr/synths/boomr.hpp
    erhe_bfxr/synths/bouncr.cpp
    erhe_bfxr/synths/bouncr.hpp
    erhe_bfxr/synths/breathr.cpp
    erhe_bfxr/synths/breathr.hpp
    erhe_bfxr/synths/choirr.cpp
    erhe_bfxr/synths/choirr.hpp
    erhe_bfxr/synths/clonkr.cpp
    erhe_bfxr/synths/clonkr.hpp
    erhe_bfxr/synths/crittr.cpp
    erhe_bfxr/synths/crittr.hpp
    erhe_bfxr/synths/fractr.cpp
    erhe_bfxr/synths/fractr.hpp
    erhe_bfxr/synths/glitchr.cpp
    erhe_bfxr/synths/glitchr.hpp
    erhe_bfxr/synths/jinglr.cpp
    erhe_bfxr/synths/jinglr.hpp
    erhe_bfxr/synths/machinr.cpp
    erhe_bfxr/synths/machinr.hpp
    erhe_bfxr/synths/mixr.cpp
    erhe_bfxr/synths/mixr.hpp
    erhe_bfxr/synths/pluckr.cpp
    erhe_bfxr/synths/pluckr.hpp
    erhe_bfxr/synths/riftr.cpp
    erhe_bfxr/synths/riftr.hpp
    erhe_bfxr/synths/rustlr.cpp
    erhe_bfxr/synths/rustlr.hpp
    erhe_bfxr/synths/signlr.cpp
    erhe_bfxr/synths/signlr.hpp
    erhe_bfxr/synths/squishr.cpp
    erhe_bfxr/synths/squishr.hpp
    erhe_bfxr/synths/swarmr.cpp
    erhe_bfxr/synths/swarmr.hpp
    erhe_bfxr/synths/transfxr.cpp
    erhe_bfxr/synths/transfxr.hpp
    erhe_bfxr/synths/whooshr.cpp
    erhe_bfxr/synths/whooshr.hpp
    erhe_bfxr/synths/zappr.cpp
    erhe_bfxr/synths/zappr.hpp
)

# The data files are compiled into the library, so a program that plays bfxr sounds ships none of them
set(_data_dir "${CMAKE_CURRENT_SOURCE_DIR}/data")
set(_data_files
    ../LICENSE
    definitions/Bfxr.json
    definitions/Birdr.json
    definitions/Boomr.json
    definitions/Bouncr.json
    definitions/Breathr.json
    definitions/Choirr.json
    definitions/Clonkr.json
    definitions/Crittr.json
    definitions/Fractr.json
    definitions/Glitchr.json
    definitions/Jinglr.json
    definitions/Machinr.json
    definitions/Mixr.json
    definitions/Pluckr.json
    definitions/Riftr.json
    definitions/Rustlr.json
    definitions/Signlr.json
    definitions/Squishr.json
    definitions/Swarmr.json
    definitions/Transfxr.json
    definitions/Whooshr.json
    definitions/Zappr.json
    definitions/index.json
    templates/Bfxr/pickup_coin.bcol
)

# Its patches have no licence (doc/bfxr.md "Footsteppr"). The target names the option in the link closure, for the
# rows of cmake/third_party_licenses.json.
if (ERHE_BFXR_FOOTSTEPPR)
    add_library(erhe_bfxr_footsteppr INTERFACE)
    target_compile_definitions(erhe_bfxr_footsteppr INTERFACE ERHE_BFXR_FOOTSTEPPR)
    target_link_libraries(${_target} PUBLIC erhe_bfxr_footsteppr)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_bfxr/puredata.cpp
        erhe_bfxr/puredata.hpp
        erhe_bfxr/puredata_parser.cpp
        erhe_bfxr/puredata_parser.hpp
        erhe_bfxr/synths/footsteppr.cpp
        erhe_bfxr/synths/footsteppr.hpp
    )
    list(APPEND _data_files
        ../LICENSE-Footsteppr
        definitions/Footsteppr.json
        puredata/dirt.pd
        puredata/grass.pd
        puredata/gravel.pd
        puredata/snow.pd
        puredata/wood.pd
    )
endif ()
list(TRANSFORM _data_files PREPEND "${_data_dir}/" OUTPUT_VARIABLE _data_paths)
set(_generator     "${CMAKE_CURRENT_SOURCE_DIR}/generate_embedded_data.py")
set(_embedded_data "${CMAKE_CURRENT_BINARY_DIR}/embedded_data.cpp")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(
    OUTPUT  "${_embedded_data}"
    COMMAND "${Python3_EXECUTABLE}" "${_generator}" "${_embedded_data}" "${_data_dir}" ${_data_files}
    DEPENDS "${_generator}" ${_data_paths}
    COMMENT "Embedding the data files of erhe::bfxr"
    VERBATIM
)
target_sources(${_target} PRIVATE "${_embedded_data}")

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Arithmetic gives the bits of JavaScript (doc/erhe/bfxr.md "Numbers"). /fp:precise replaces the /fp:fast of the
# toolchain file. A fused multiply-add gives other bits; clang and GCC fuse unless told not to, MSVC cl does not.
set(_bfxr_fp_options "")
if (MSVC)
    list(APPEND _bfxr_fp_options /fp:precise)
endif ()
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if (CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        list(APPEND _bfxr_fp_options /clang:-ffp-contract=off)
    else ()
        list(APPEND _bfxr_fp_options -ffp-contract=off)
    endif ()
endif ()
target_compile_options(${_target} PRIVATE ${_bfxr_fp_options})

target_link_libraries(${_target}
    PUBLIC
        nlohmann_json::nlohmann_json
    PRIVATE
        erhe::log
        erhe::verify
        fmt::fmt
)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
