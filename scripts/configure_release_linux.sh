#!/bin/bash

# The build that packages are made of (doc/building.md "Release packages"); scripts/package.py runs it.
# CC and CXX name the compiler; without them it is the default one, GCC 13 on Ubuntu 24.04.
# Options of the caller come last, so they win.

set -e
cd "$(dirname "$0")/.."

cmake \
    -G "Ninja" \
    -B build_release_linux \
    -S . \
    -Wno-dev \
    -DCMAKE_BUILD_TYPE=Release \
    -DERHE_BFXR_FOOTSTEPPR=OFF \
    -DERHE_BUILD_TESTS=OFF \
    -DERHE_FONT_RASTERIZATION_LIBRARY=freetype \
    -DERHE_GLTF_LIBRARY=fastgltf \
    -DERHE_GRAPHICS_API=vulkan \
    -DERHE_GUI_LIBRARY=imgui \
    -DERHE_PACKAGE_BUILD=ON \
    -DERHE_PHYSICS_LIBRARY=jolt \
    -DERHE_PROFILE_LIBRARY=none \
    -DERHE_RAYTRACE_LIBRARY=bvh \
    -DERHE_SVG_LIBRARY=plutosvg \
    -DERHE_TEXT_LAYOUT_LIBRARY=harfbuzz \
    -DERHE_USD_LIBRARY=lightusd \
    -DERHE_USE_ASAN=OFF \
    -DERHE_USE_TSAN=OFF \
    -DERHE_USE_UBSAN=OFF \
    -DERHE_WINDOW_LIBRARY=sdl \
    -DERHE_XR_LIBRARY=none \
    "$@"
