# erhe_log

Stability: stable

## Purpose
Logging infrastructure built on spdlog. Provides logger creation with
configurable levels (via `logging.json`), an in-memory log store sink for
displaying log entries in the editor UI, and fmt formatters for glm and
Geogram vector types.

## Key Types
- `Entry` -- a stored log entry with serial number, timestamp, message, logger name, level, repeat count
- `Store_log_sink` -- spdlog sink that accumulates entries in a `std::deque<Entry>` for UI display
- `make_logger()` / `make_frame_logger()` -- factory functions that create configured spdlog loggers

## Public API
```cpp
auto log = erhe::log::make_logger("my_subsystem");
log->info("message {}", value);

// Access stored entries for UI:
erhe::log::get_tail_store_log().access_entries([](auto& entries){ ... });
```
- The main log is `logs/log.txt`, relative to the working directory; the environment variable `ERHE_LOG_FILE` names another file. On Android the log goes to logcat, and to this file only with `initialize_log_sinks(Log_file::always)`.
- `console_init()` / `initialize_log_sinks()` / `log_to_console()` -- initialization. `initialize_log_sinks()` also installs the `erhe::verify` fatal handler (where there is a log file), so a failing `ERHE_FATAL` / `ERHE_VERIFY` writes its message and callstack to `logs/log.txt` (logger name `erhe.verify`, level critical) and flushes it before the abort.
- `timestamp()` / `timestamp_short()` -- formatted timestamp strings
- `get_groupname()` / `get_basename()` / `get_levelname()` -- string utilities

### The console on Windows

`editor`, `power_deluxe` and `bfxr` are console programs, so in a terminal their output, their exit code and the wait for their end are
as on the other platforms. A double click opens no console window: the manifest of the programs (`cmake/windows_executable.manifest`)
asks for it with `consoleAllocationPolicy` `detached`, which Windows 11 24H2 and later follow. On an older Windows the console
opens, and `release_own_console()`, which the programs call at the start of a windowed run, closes it when no other process has it.
The log is in `logs/log.txt` and what goes to stderr in `logs/stderr.txt`, with a console and without.

## Dependencies
- External: spdlog, fmt, glm, simdjson (private)
- erhe::hash, erhe::verify (private)

## Notes
- `erhe::file::initialize_logging(configuration_path)` reads the log levels from `logging.json` at startup. A logger the file does not name logs errors alone; when the file is missing or damaged, `set_default_log_level()` gives the loggers it names no level for `info`.
- `log_glm.hpp` provides `fmt::formatter` specializations for all glm vec/dvec/ivec types (2/3/4).
- Two store sinks exist: a "tail" store (persistent) and a "frame" store (per-frame).
- The `Store_log_sink` deduplicates consecutive identical messages via `repeat_count`.
