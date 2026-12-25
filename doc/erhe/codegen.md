# erhe_codegen - Python C++ Struct Code Generator

Stability: stable

## Overview

A Python code generator that produces C++ structs with versioned JSON serialization, deserialization, and rich reflection from Python definitions.

## Features

- **Struct declarations** with typed fields, default values, and descriptions
- **Enum declarations** with per-value metadata and string conversion
- **JSON serialization** via direct string-building (pretty-printed with 4-space indentation)
- **JSON deserialization** via simdjson on-demand API
- **Schema versioning** - fields declare `added_in` / `removed_in`; deserialization handles all past versions
- **Migration callbacks** - run user code when deserializing older versions
- **Rich reflection** - field name, type enum, offset, size, version range, descriptions, numeric limits, path, visibility, enum info
- **Struct metadata** - struct name, version, short/long descriptions

## Generated Files

For each struct, three files are generated:

| File | Contents |
|------|----------|
| `foo.hpp` | Struct definition only (no simdjson dependency) |
| `foo_serialization.hpp` | `serialize()`, `deserialize()`, `get_fields()`, `get_struct_info()` declarations |
| `foo.cpp` | Implementations of all above functions, plus reflection tables |

For each enum, two files: `foo.hpp` (enum class + `to_string`/`from_string` declarations) and `foo.cpp` (implementations + `Enum_info` reflection).

Each output directory also gets `codegen_unity.cpp`, which `#include`s every generated `.cpp` of that directory ("Unity translation unit" below).

The header split allows libraries to use the struct type without depending on simdjson. This is important when libraries compile with different arch flags (e.g. Jolt compatibility) that cause simdjson to select different implementation namespaces (haswell vs fallback).

## Supported Types

| Python | C++ | JSON |
|--------|-----|------|
| `Bool` | `bool` | `true`/`false` |
| `Int`, `Int8`..`Int64` | `int`, `int8_t`..`int64_t` | number |
| `UInt`, `UInt8`..`UInt64` | `unsigned int`, `uint8_t`..`uint64_t` | number |
| `Float` | `float` | number |
| `Double` | `double` | number |
| `String` | `std::string` | string |
| `Vec2`, `Vec3`, `Vec4` | `glm::vec2/3/4` | array of floats |
| `IVec2` | `glm::ivec2` | array of ints |
| `Mat4` | `glm::mat4` | array of 16 floats |
| `Vector(T)` | `std::vector<T>` | array |
| `Array(T, N)` | `std::array<T, N>` | array |
| `Optional(T)` | `std::optional<T>` | value or `null` |
| `StructRef("Name")` | `Name` | nested object |
| `EnumRef("Name")` | `Name` | string (enumerator name) |

## Python Definition API

All `struct()` arguments are keyword-only. `version`, `short_desc`, and `long_desc` come before `fields` for readability.

```python
from erhe_codegen import *

struct("Material",
    version=3,
    short_desc="Material",
    long_desc="PBR material definition",
    fields=[
        field(
            "name",
            String,
            added_in=1,
            default='""',
            short_desc="Material name",
            long_desc="Human-readable display name",
            visible=True
        ),
        field(
            "metallic",
            Float,
            added_in=1,
            default="0.0f",
            short_desc="Metallic",
            long_desc="0 = dielectric, 1 = metal",
            visible=True,
            ui_min="0.0f",
            ui_max="1.0f",
            hard_min="0.0f",
            hard_max="1.0f"
        ),
        field(
            "color",
            StructRef("Color"),
            added_in=1,
            short_desc="Color",
            long_desc="",
            visible=True
        ),
        field(
            "mode",
            EnumRef("Blend_mode"),
            added_in=2,
            short_desc="Blend Mode",
            long_desc="",
            visible=True
        ),
        field(
            "opacity",
            Float,
            added_in=2,
            removed_in=3,
            short_desc="Opacity",
            long_desc="Deprecated, replaced by alpha",
            visible=False
        ),
    ],
)

enum("Blend_mode",
    value("opaque",       0, short_desc="Fully opaque"),
    value("translucent",  1),
    value("additive",     2),
    underlying_type=Int,
)
```

### Struct Options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `version` | `int` | required | Current schema version |
| `short_desc` | `str` | `None` | Brief name for UI display |
| `long_desc` | `str` | `None` | Detailed description |
| `fields` | `list` | required | List of `field()` definitions |

### Field Options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `added_in` | `int` | required | Version when field was added |
| `removed_in` | `int` | `None` | Version when field was removed |
| `renamed_from` | `list[tuple[int, str]]` | `None` | Earlier key names, ascending: `(renamed_in, previous_name)` reads `previous_name` from a document whose `_version` is below `renamed_in`; serialization writes the current name |
| `default` | `str` | `None` | C++ default initializer value |
| `short_desc` | `str` | `None` | Brief label for UI |
| `long_desc` | `str` | `None` | Tooltip / detailed description |
| `path` | `str` | `""` | Grouping path for UI |
| `visible` | `bool` | `True` | Whether field appears in UI |
| `ui_min`, `ui_max` | `str` | `None` | UI slider/drag range (numeric only) |
| `hard_min`, `hard_max` | `str` | `None` | Hard clamp range (numeric only) |

### Enum Value Options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `short_desc` | `str` | `None` | Brief label for UI |
| `long_desc` | `str` | `None` | Tooltip / detailed description |
| `former_names` | `list[str]` | `None` | Earlier names of the value: the generated `from_string()` reads each as the value, `to_string()` writes the current name, so a document written before a rename loads the renamed value; a former name is no current name and names one value only |

## C++ Reflection API

### Field_type enum

`erhe::codegen::Field_type` provides a type-safe enum for dispatching on field types without string comparison:

```
bool_, int_, unsigned_int, int8..int64, uint8..uint64,
float_, double_, string, vec2, vec3, vec4, ivec2, mat4,
vector, array, optional, struct_ref, enum_ref
```

### Field_info struct

Each field has rich metadata accessible at runtime:

- `name`, `type_name` - field and C++ type names
- `field_type` - `Field_type` enum for type-safe dispatch
- `offset`, `size` - for pointer arithmetic from struct base
- `added_in`, `removed_in` - version range
- `short_desc`, `long_desc` - UI label and tooltip
- `path` - grouping path for UI organization
- `visible` - whether to show in UI
- `numeric_limits` - ui_min/max, hard_min/max with has_* flags
- `is_numeric`, `is_enum` - convenience booleans
- `enum_info` - pointer to `Enum_info` for enum fields

### Struct_info struct

- `name` - struct type name
- `version` - current schema version
- `short_desc`, `long_desc` - UI display name and description
- `fields` - `std::span<const Field_info>`

### Access functions

```cpp
auto get_struct_info(const T*) -> const erhe::codegen::Struct_info&;
auto get_fields     (const T*) -> std::span<const erhe::codegen::Field_info>;
```

Pass a null pointer of the struct type: `get_fields(static_cast<const MyStruct*>(nullptr))`

## CMake Integration

`erhe_codegen_generate()` runs the generator at configure time and adds a build-time custom command that reruns when any `.py` file changes.

```cmake
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/definitions"
    OUTPUT_DIR      "${CMAKE_CURRENT_BINARY_DIR}/generated"
    DEFINITIONS
        "${CMAKE_CURRENT_SOURCE_DIR}/definitions/material.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/definitions/color.py"
)
```

All definition files must be listed explicitly in `DEFINITIONS` (no globbing). They appear in the IDE under "codegen definitions" source group and trigger regeneration on change. Generator source files are also tracked as dependencies.

The custom command belongs to `TARGET`, so a target that links `TARGET` is built after the generated files exist. A target that compiles sources including the generated headers without linking `TARGET` (`editor_level_tests` compiles editor sources; the editor is an executable) needs an explicit order: `ORDER_TARGET <name>` creates a custom target that runs only the generator, and the consumer adds `add_dependencies(<consumer> <name>)`. Without it a clean build (`--clean-first` deletes the generated files) compiles the consumer before the headers are regenerated. The editor's config codegen provides `editor_config_codegen`.

### Unity translation unit

A target compiles a directory of generated sources through `erhe_codegen_unity()`:

```cmake
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_config_out}" SOURCES ${_config_sources})
```

`SOURCES` lists every generated file of `OUTPUT_DIR`; they are added to the target for IDEs and marked `HEADER_FILE_ONLY`, and the target compiles only `OUTPUT_DIR/codegen_unity.cpp`. Every compiler builds the directory as one translation unit, so `simdjson.h` (most of a generated unit's front-end time) is parsed once and the out-of-line `serialize_helpers.hpp` functions are compiled once. Measured with clang 18 on the 113 editor config units: 123 s of CPU as separate `-O0` units against 2.0 s as one unit, and 268 s against 20.7 s at `-O3` with ASan + UBSan. A target that compiles only some units of a directory (`editor_level_tests`) lists those `.cpp` files itself and applies `erhe_codegen_source_settings()` to them.

### Build settings

`erhe_codegen_source_settings()` marks generated files `GENERATED` and compiles their translation units unoptimized (`/Od` on MSVC, `-O0` elsewhere) and without the shared precompiled header; `erhe_codegen_unity()` applies it to `codegen_unity.cpp`. The generated code runs only when a config is loaded or saved, so optimizing it buys nothing measurable, while the optimizers' cost grows faster than the straight-line size of these units: at MSVC `/O2` one unit (`transform_tool_config.cpp`) took 4 minutes. The precompiled header is skipped because `erhe_pch` is built optimized, and a unit at another optimization level does not accept it (MSVC C4653, which `/WX` makes an error; clang rejects the `__OPTIMIZE__` mismatch). Source file properties are directory-scoped, so the settings are applied in the directory that compiles the files, which for several libraries is a consuming target's directory (the "compiles in the editor" notes at those call sites).

## Architecture Notes

- **Header split**: `foo.hpp` has no simdjson dependency (pure POD struct). `foo_serialization.hpp` adds simdjson-dependent declarations. This is critical for cross-library use where different targets may compile simdjson with different arch flags.
- **Serialization**: Direct string concatenation, no intermediate DOM. Pretty-printed with configurable indent level.
- **Deserialization**: simdjson on-demand API. Version field is read first, then fields are deserialized with version guards. Missing fields use struct defaults. The guard compares each field's `added_in` with the version stated by the object that holds it, so a key newer than that `_version` is ignored on load until the file is rewritten at the current version; a struct-valued key is a field of its parent, so a nested object stating a current `_version` is still skipped whole when its parent's (for `editor_settings.json`, the top-level) `_version` predates the key.
- **Generated deserialize code size**: each field of the generated `deserialize()` is one call to `erhe::codegen::find_field()` (the simdjson key lookup) and one call to the `deserialize_field()` overload for its type. These helpers are `ERHE_CODEGEN_NOINLINE` (`serialize_helpers.hpp`), so a translation unit holds one copy of the simdjson code per field type instead of one per field. Inlined per field, a struct with ~140 fields took clang 18 `-O3` with ASan + UBSan over 12 minutes to compile, in the optimizer passes whose cost grows with function size.
- **Migration**: `erhe::codegen::register_migration<T>(callback)` registers a callback invoked when deserializing an older version. The callback receives the struct, old version, and new version.
- **Reflection**: Static const arrays in the `.cpp` file, accessed via `get_fields()` / `get_struct_info()`. Zero heap allocation.
- **Config files** (a damaged one: "Damaged configuration files"): `load_config<T>(path)` / `save_config(config, path)` (`config_io.hpp`) read and write a struct as a JSON file; the file read is that of `erhe::file::get_configuration_path()` ([file.md](file.md) "Program directories"). `set_config_persistence(Config_persistence::read_only)` (`config_persistence.hpp`) makes the process write no config file: `save_config()` then writes nothing and returns false, while `load_config()` is unaffected. Other libraries' config writers honor the same policy (`erhe::imgui::Imgui_host` layout `.ini` files). The application sets it once at startup, before any thread loads or saves configuration; the editor sets `read_only` for AI-driven runs.

## Damaged configuration files

`load_config()` never replaces a damaged file without a word:

- Text that is not well formed JSON, or no object, is not read at all: every field has its default. The whole text is checked
  before the first field is read, since the on-demand parser would return the fields before the damage.
- A value of a wrong type, a number outside the range of its field and an unknown enum name leave the default in that field
  only; the other fields are read. `null` counts as a missing value, since the writer puts it for a number that is not finite.
- Both are reported through `erhe::file::report_damaged_file()` ([file.md](file.md) "Damaged files") with the names of
  the fields, so the old text is kept beside the file before `save_config()` replaces it. Under `Config_persistence::read_only` no copy is made.
- `load_config(path, &needs_save)` tells the owner to call `save_config()` once: an older schema version wrote a part of the file,
  or it is damaged and its text is kept, and would be reported again at each start. `load_and_repair_config(path)` does both; it is
  for every file that the program also writes. A file that comes with the program and is only read is read with `load_config(path)`.

- A file with a `_version` above the one of the program, in any struct of it, was written by a newer version and is not damaged: the
  values that can be read are used, `erhe::file::report_newer_file()` tells the user, and `save_config()` does not write the file until a
  `load_config()` finds a known version at that path.

`scripts/check_config_versions.py` (ctest `check_config_versions`) fails when a committed configuration file that the programs also
write is of an older version than its definition: the first start would change it. To bring one up to date, start the editor with it
and commit what it saves; a new such file is added to the list in the script.

The generated `deserialize()` reports a wrong value to the `Deserialize_problems` of the thread (`deserialize_problems.hpp`), if there is one.
`save_config()` returns false when the file was not written; the old file is then unchanged, and a notice tells it.

## Command Line Usage

```bash
py -3 src/erhe/codegen/generate.py <definitions_dir> <output_dir>
```
