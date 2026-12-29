#!/usr/bin/env python3
"""Check that the committed configuration files are of the version that the program writes.

A program that reads an older file with load_and_repair_config() saves it in the current version, which changes a
file of the working tree at each first start. For every file below, each struct in it must have the version of its
definition (src/**/definitions/*.py); a struct without "_version" is of version 1, as the generated reader takes it.

Exit code 0 when clean, 1 when a file is behind. Run from anywhere; ctest runs it as `check_config_versions`:

    py -3 scripts/check_config_versions.py
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(REPO_ROOT / "src" / "erhe" / "codegen"))

from erhe_codegen.schema import get_struct_registry  # noqa: E402
from erhe_codegen.types import ArrayType, MapType, OptionalType, StructRefType, TypeBase, VectorType  # noqa: E402
from generate import load_definitions  # noqa: E402

DEFINITIONS = [
    "src/editor/config/definitions",
    "src/erhe/graphics/definitions",
    "src/erhe/imgui/definitions",
    "src/erhe/renderer/definitions",
    "src/erhe/scene_renderer/definitions",
    "src/erhe/xr/definitions",
]

# What load_and_repair_config() reads and the repository has, with the struct of the file.
FILES = {
    "config/editor/desktop_windows.json":        "Windows_visibility_config",
    "config/editor/editor_settings.json":        "Editor_settings_config",
    "config/editor/erhe_graphics.json":          "Graphics_config",
    "config/editor/graphics_presets.json":       "Graphics_presets_config",
    "config/editor/graphics_presets_openxr.json": "Graphics_presets_config",
    "config/editor/mesh_memory.json":            "Mesh_memory_config",
    "config/editor/openxr_editor_settings.json": "Editor_settings_config",
    "config/editor/openxr_windows.json":         "Windows_visibility_config",
    "config/editor/renderer.json":               "Renderer_config",
    "config/editor/text_renderer.json":          "Text_renderer_config",
    "config/editor/window.json":                 "Window_config",
    "config/power_deluxe/windows.json":              "Windows_visibility_config",
}

# Files that the program makes and the repository does not have.
NOT_COMMITTED = {"config/editor/fly_camera.json", "config/editor/input_bindings.json"}


def check_value(value: object, value_type: TypeBase, where: str, problems: list[str]) -> None:
    if isinstance(value_type, StructRefType) and isinstance(value, dict):
        struct = get_struct_registry()[value_type.name]
        version = value.get("_version", 1)
        if version != struct.version:
            problems.append(f"{where}: {struct.name} is of version {version}, the program writes {struct.version}")
        for field in struct.fields:
            if field.name in value:
                check_value(value[field.name], field.type, f"{where}.{field.name}", problems)
    elif isinstance(value_type, (VectorType, ArrayType)) and isinstance(value, list):
        for index, element in enumerate(value):
            check_value(element, value_type.element_type, f"{where}[{index}]", problems)
    elif isinstance(value_type, OptionalType) and (value is not None):
        check_value(value, value_type.element_type, where, problems)
    elif isinstance(value_type, MapType) and isinstance(value, dict):
        for key, element in value.items():
            check_value(element, value_type.value_type, f"{where}.{key}", problems)


def find_unlisted_files() -> list[str]:
    """Paths in the sources that load_and_repair_config() is called with and FILES does not have."""
    paths: set[str] = set()
    sources = subprocess.run(["git", "grep", "-l", "load_and_repair_config<"], cwd=REPO_ROOT, capture_output=True, text=True, check=True).stdout.split()
    for source in sources:
        if source.endswith((".cpp", ".hpp")) and "/test/" not in source:
            text = (REPO_ROOT / source).read_text(encoding="utf-8")
            paths.update(re.findall(r'load_and_repair_config<\w+> *\("([^"]+)"\)', text))
    return sorted(paths - FILES.keys() - NOT_COMMITTED)


def main() -> int:
    for directory in DEFINITIONS:
        load_definitions(REPO_ROOT / directory)
    problems = [f"{path}: read by the program and not listed in {Path(__file__).name}" for path in find_unlisted_files()]
    for path, struct_name in FILES.items():
        with open(REPO_ROOT / path, encoding="utf-8") as file:
            check_value(json.load(file), StructRefType(struct_name), path, problems)
    for problem in problems:
        print(problem)
    print(f"check_config_versions: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
