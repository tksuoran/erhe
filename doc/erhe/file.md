# erhe_file

Stability: stable

## Purpose
Filesystem utility library providing file read/write, path conversion, file existence
checks, directory creation, native file open/save dialogs, and the directories a program
reads from and writes to.

## Key Types
Free functions in `erhe::file`, and `Positional_file_reader`, `File_write` and `Program_directories`.

## Public API
- `read(description, path)` -- Read entire file to `optional<string>`; returns empty if file missing/empty.
- `write_file_via_temp(path, text)` / `write_file_via_temp(path, write)` -- Write
  through a temporary file in the target's directory (`<file name>.<pid>.<n>.tmp`;
  `write` is a `bool(FILE*)` callback that fills it), flushed and closed, then
  moved over `path` in one rename (`MoveFileExW` with `MOVEFILE_REPLACE_EXISTING |
  MOVEFILE_WRITE_THROUGH` on Windows, `std::filesystem::rename` elsewhere). The old
  file stays intact and readable until the rename, so a writer can read the file it
  replaces; on any failure (callback returns false, open / write / flush / close /
  rename fails) the temporary file is removed, the old file is unchanged and the
  call returns false with the failure logged, and its text in `out_error`. On Windows the rename fails when
  another handle holds the target open without `FILE_SHARE_DELETE` for longer than the retry waits. See "Writing a file".
- `replace_file_with_temp(temp_path, path)` -- The last step of the above, for a writer that fills and closes its
  temporary file itself.
- `list_directory(path, out_error)` -- The entries of a directory, without an exception when reading it fails.
- `report_damaged_file()`, `add_file_notice()`, `get_file_notice()`, `dismiss_file_notice()` (`damaged_file.hpp`) --
  see "Damaged files".
- `write_files_via_temp(files)` -- Several `File_write {path, bytes}`, all or none (see
  "Writing several files").
- `rename_file(from, to)` -- One rename replacing `to` (`MoveFileExW` as above on
  Windows, `std::filesystem::rename` elsewhere), logged on failure. `rename_file_with_wait(from, to, wait)` calls `wait`
  between the tries, so a test sees the waits without waiting.
- `Positional_file_reader` -- A read-only handle for positional reads: `read_at(offset, out)` keeps no shared file position, so any number of threads read through one handle at once without a lock (`ReadFile` with an `OVERLAPPED` offset on Windows, `pread` elsewhere). Owners close it as soon as their reads are done: an open handle can keep a save from renaming over the file on Windows. Tests: `test_positional_file_reader.cpp`.
- `to_string(path)` / `from_string(str)` -- Convert between `filesystem::path` and `string`.
- `check_is_existing_non_empty_regular_file(description, path)` -- Validate a file path.
- `ensure_directory_exists(path)` -- Create directory tree if needed.
- `enter_program_directories(program)`, `get_enter_failure()`, `get_resource_path(path)`, `get_configuration_path(path)`, `get_user_path(path)`, `get_command_line_path(text, use)`, `get_resource_root_kind()`, `log_program_directories(version_line)` -- see "Program directories".
- `select_file_for_read()` / `select_file_for_write()` -- Native file dialogs returning optional paths.

## Program directories

`program_directories.hpp`. A program has a resource root, which it only reads, and a user root, which is its
working directory and holds everything it writes. `enter_program_directories("<program>")` finds both once, at
the start of the program, before the log is opened and before there are threads. `power_deluxe`, `power_deluxe_agent`
(as `power_deluxe`), `bfxr`, `editor` (what it adds: `doc/editor/config.md` "Files"), `example` and `hello_swap` call it.

- A resource root is a directory with `res/fonts/` and `config/<program>/`. A user root gets `config/<program>/` and files
  below `res/<program>/` but never `res/fonts/`, so it is not taken for one; a scratch directory needs `res/fonts/`, as with
  a link to the whole `res/`. The resource root of a package also has the file `erhe_package.txt`; a clone never
  has it (`get_resource_root_kind()`).
- A package is found first: the nearest marked root from the directory of the executable upward, whatever the working
  directory is, so a packaged program never reads the resources of a clone or of another package. Without one it is the
  first resource root from the working directory upward, then from the executable upward. In the searches from the
  executable the `Contents` directory of a macOS bundle also stands for its `Contents/Resources`.
- The user root is `ERHE_USER_DIRECTORY` when that is set, in a clone too; a relative one starts where the program was
  started. Else it is the resource root itself in a clone, and for a package `erhe/<program>/` below `%LOCALAPPDATA%`,
  `~/Library/Application Support`, or `$XDG_DATA_HOME` or `~/.local/share`.
- The user root is made with its `config/<program>/`, and, when it is not the resource root, a small file is written there and removed as a test. When there
  is no resource root (`Enter_result::no_resource_root`), or no user root that can be made, entered and written
  (`no_user_root`), the reason goes to stderr and the program exits with 1. Nothing falls back to the package.
- On Android the APK of power_deluxe has program files, which the call copies to `program/` of the internal storage
  ([../android.md](../android.md) "Program files"). That is the resource root, and the internal storage is the user root. The APK of the editor has
  none: the call does nothing and paths stay as they are, `main()` sets the working directory and `res/` is in the APK.

A write takes a path relative to the working directory. A read takes one of the first two, with the same relative path:

| Function | For | Gives |
| --- | --- | --- |
| `get_resource_path()` | What the program only reads: `res/`, a directory to list | The path below the resource root |
| `get_configuration_path()` | What the program also writes: `config/<program>/`, the definition files of power_deluxe, scenes and assets of the editor | The path below the user root when it is there, else below the resource root |
| `get_user_path()` | An absolute path that is written to, or stored in a file | A path below the resource root becomes the one below the user root; another path stays |

They return the path unchanged when the roots are one directory or none was entered. A file has one name in both roots:
`get_configuration_path()` takes an absolute path below either root as the relative one, and any other absolute path stays.
So a saved file stores its reference to a shipped file relative to `get_user_path()` of it, and `get_configuration_path()` finds
the shipped file again, also after the package was moved or updated. Both roots are canonical paths, and so is
the working directory. The functions do not check that the file exists. `erhe::codegen::load_config()`, `Imgui_host` (the layout `.ini`),
`Imgui_renderer` (the fonts), `Text_renderer` and `Debug_renderer` call them; `read()` does not, since it takes the paths
of the user too.

`get_command_line_path(text, use)` reads a path of the command line, after `enter_program_directories()`. A relative path of an
`output` (`--screenshot`, `--shader-variant-browser`) names a place at the directory the program was started in. One of an
`input` (`--scene`, `--commands`, `--benchmark`, `--script`) names the file there when it exists. Otherwise it stays as it was
given, and the read finds it through `get_configuration_path()`: `editor --commands config/editor/commands_empty.json` works from
any directory. The programs hand it the text as they got it, and use the result everywhere else.

`log_program_directories(version_line)` writes the version line of the program ([version.md](version.md) "Version
line"), both roots and the executable; a program calls it right after `erhe::file::initialize_logging()`, so that it
is the first line of the log. `erhe::file` takes the text from the program and does not depend on `erhe::version`.

### Paths on Windows

A path in a `std::string` is UTF-8 in this repository, and code converts with `to_string()` and `from_string()`, or with
`path.string()` and `path{text}`. On Windows the second pair uses the code page of the process, and throws for a name outside it.
So the programs `editor`, `power_deluxe`, `power_deluxe_agent` and `bfxr` have the application manifest
`cmake/windows_executable.manifest`, which makes that code page UTF-8; it takes effect on Windows 10 version 1903 and later. A new
program calls `erhe_target_windows_manifest(<target>)` (`cmake/functions.cmake`), and CMake merges the file with the manifest of the
linker. The manifest says nothing about DPI awareness, which SDL sets at run time. The arguments of `main()` are UTF-8 too:
from SDL in the editor, whose `main()` `SDL_main.h` wraps, and from the code page in the other programs.

## Writing a file

`write_file_via_temp()` is the one way to write a file of the user: the target is never truncated, so a full disk or a crash
leaves the old content. What it keeps and refuses:

- A symbolic link stays, and the file it names is replaced. A link to a file that is not there yet makes that file.
- The new file has the permissions of the old one (macOS, Linux). On Windows it has those a new file gets in the directory.
- A target that is write protected, or is no regular file, is refused.
- The directory of the target has to be writable, also when the target itself is.
- Another hard link to the target keeps the old content.
- On Windows a virus scanner or the search indexer can hold the target open for a moment, so a rename that ends in
  `ERROR_ACCESS_DENIED` or `ERROR_SHARING_VIOLATION` is tried up to six times, with waits of 10 to 160 ms between (310 ms in all).
  Any other error, and a target that is held for longer, is the failure. `rename_file()` and the writers below do the same.

The new file is on the disk before the rename (`fsync()`; `F_BARRIERFSYNC` on macOS, where `fsync()` leaves the bytes in the cache of the
drive; `_commit()` on Windows), so a power cut leaves the old file or the new one, never an empty or a torn one. It can be the old one also
some seconds after the call returned. On the SSD of an Apple M4 Pro this takes 0.2 ms for a file of 4 KiB, 0.4 ms for 1 MiB and 1.6 ms for 8 MiB, little beside what
the entries of the caches and the tiles of a lightmap take to compute, so every writer has it. `replace_file_with_temp()` and
`write_files_via_temp()` do the same.

A caller tells the user about a failure: `out_error` is one sentence with the path and the reason.

`write_private_file()` is for a secret, such as a private key: the file, and the temporary before it, can be read by the user only. On
Windows it has the access rights of the directory.

## Damaged files

A program that cannot read a file of the user, or only a part of it, goes on with defaults and later writes the file anew.
`report_damaged_file(path, problem, copy)` keeps the content first, as `<file name>.damaged` beside the file (`.damaged.2` and
so on when there is another one; the same content is kept once). It logs an error and adds a notice with
the name of the copy. It returns true when `path` can be written anew without a loss, since a copy has the content or the file was
empty: the owner of the file then writes it once with the values in use, so that the next start does not report it again. It does
that at the load, and a run that keeps its files as they are (an automated one) does not. No copy is made of an empty file, of a shipped file that was read in place of the user's, or with
`Damaged_file_copy::none`, which is for a process that does not write the file.

`report_newer_file(path)` is for a file that a newer version of the program wrote: that is no damage, so no copy is made and
the caller does not write the file. The user is told, since a change made in this program is then not kept.

A notice is a text for the user about a file, also from `add_file_notice()` for a file that was not written. Notices wait in a
queue, guarded by a mutex, until the program shows them: the editor in its status bar, power_deluxe in its menu window, each with
a "Dismiss" button. `initialize_logging(configuration_path)` reads the log levels of a program and reports that file too.

## Writing several files

`write_files_via_temp(files)` replaces a set of files (a .gltf and its .bin)
all or none. A target that exists and is not a regular file (a directory)
refuses the call up front, logged, with nothing written. A single file is one
rename over its target, as `write_file_via_temp()` does, so the target is never
absent. Two or more go in four stages:

1. Each new file is written to a temporary next to its target, flushed and
   closed. A failure removes every temporary; no target is touched.
2. Each existing target is renamed aside to a temporary name next to it. A
   failure (on Windows, a target another handle holds open without
   `FILE_SHARE_DELETE`) renames the moved-aside targets back and removes the
   temporaries; nothing is replaced.
3. Each new file is renamed onto its target, in the order given (a document
   last, after the files it references). A failure removes the new files
   already in place and the remaining temporaries and renames every old file
   back.
4. The moved-aside old files are removed.

The one window left: a rename back in stage 2 or 3 failing, or the process ending between them. The target is then
missing, and its old content stays in the moved-aside file, whose name the
error log line gives. `write_files_via_temp(files, rename)` runs every rename
through `rename` (a `Rename_function`), the seam the tests use to fail each
rename in turn.

## Dependencies
- **erhe libraries:** `erhe::defer` (private), `erhe::log` (private), `erhe::verify` (private)
- **External:** Standard library (`<filesystem>`)

## Tests
`erhe_file_tests` (`src/erhe/file/test`): `write_file_via_temp` writes, replaces
a file its writer reads, and keeps the old file byte-identical when the write, the
open or (Windows) the rename fails; `write_private_file` makes a file for the user only; `write_files_via_temp` replaces no file when one
of the set cannot be written, and restores every old file when any of its renames
fails (`a_failed_rename_restores_every_old_file`, `a_failed_rename_removes_a_new_target`).
`test_damaged_file.cpp` has the copies and the notices.
`test_program_directories.cpp` runs the search (`find_program_directories()`) and the lookups in directory trees of its own.

## Notes
- The file dialogs may be platform-specific (uses native OS dialogs).
- All path operations use `std::filesystem::path` for cross-platform compatibility.
