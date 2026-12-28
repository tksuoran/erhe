#!/bin/bash

# macOS Ninja configure for the Vulkan backend (KosmicKrisp), a Debug build: what CI builds beside the Xcode Metal tree.
# Xcode variant: configure_xcode_vulkan.sh. Options of the caller come last, so they win.

set -e
cd "$(dirname "$0")/.."

cmake \
    -G "Ninja" \
    -B build_ninja_macos_vulkan \
    -S . \
    -Wno-dev \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=1 \
    -DERHE_BUILD_TESTS=ON \
    -DERHE_FONT_RASTERIZATION_LIBRARY=freetype \
    -DERHE_GLTF_LIBRARY=fastgltf \
    -DERHE_GRAPHICS_API=vulkan \
    -DERHE_GUI_LIBRARY=imgui \
    -DERHE_PHYSICS_LIBRARY=jolt \
    -DERHE_PROFILE_LIBRARY=none \
    -DERHE_RAYTRACE_LIBRARY=bvh \
    -DERHE_SVG_LIBRARY=plutosvg \
    -DERHE_TEXT_LAYOUT_LIBRARY=harfbuzz \
    -DERHE_USE_ASAN=OFF \
    -DERHE_VOXEL_LIBRARY=openvdb \
    -DERHE_WINDOW_LIBRARY=sdl \
    -DERHE_XR_LIBRARY=none \
    "$@"
