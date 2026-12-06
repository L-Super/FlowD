# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

FlowD is a cross-platform multi-threaded download manager built with C++23 and Qt 6. It supports Windows, macOS, and Linux.

## Build Commands

```bash
# Configure (Debug, default)
cmake -B build -DCMAKE_PREFIX_PATH="D:/Qt/6.11.0/msvc2022_64/"

# Configure (Release)
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="D:/Qt/6.11.0/msvc2022_64/"

# Configure with tests enabled
cmake -B build -DBUILD_TEST=ON

# Build
cmake --build build

# On Windows with MSVC multi-config generator, specify config:
cmake --build build --config Release
```

Dependencies are fetched automatically via CPM.cmake (downloaded at configure time). Qt must be installed separately. CLI builds require Core and Network; GUI builds additionally require Gui, Widgets, Sql, and Svg.

## Testing

Tests are standalone C++ and Python tests. They are only built and registered when `-DBUILD_TEST=ON` is passed to CMake.

```bash
# Run all tests
cd build && ctest

# On Windows MSVC:
cd build && ctest --build-config Release

# Run the core test directly
./build/tests/flowd-core-test
```

A local HTTP test server is available: `python scripts/http_server.py [directory] [port]` (defaults to cwd and port 8000).

## Architecture

### Layer Structure

The codebase separates **UI** (Qt widgets in `src/`) from **download logic** (`src/core/`) and **utilities** (`src/utils/`).

### Download Engine (`src/core/`)

- **DownloadService** - Public protocol-dispatching API shared by the CLI and GUI. It validates requests, selects the HTTP backend, and returns typed errors through `std::expected`.
- **HttpDownloadBackend** - Coordinates probing, parallel range transfers, cancellation, checkpoint commits, and no-overwrite publication.
- **HttpTransferClient** - Owns one Qt Network client per worker and validates redirects, ranges, ETags, content lengths, and content encodings.
- **PartialDownloadFile** - Owns the preallocated partial file and provides mapped or positional block writes.
- **HttpResumeCheckpoint** - Stores the HTTP resource identity and completed-block bitmap in the versioned `.flowd.json` sidecar.

### UI Layer (`src/`)

- **MainWindow** - Root widget with a collapsible sidebar (button group) switching between DownloadListWidget, SettingsWidget, and HelpWidget via a stacked layout.
- **DownloadListWidget** - Shows downloading and completed items.
- **DownloadItemWidget** - Per-download progress display with controls.
- **NewDownloadDialog** - Dialog to create new downloads.
- **SettingsWidget / SettingsBasicWidget / SettingsAdvancedWidget** - Settings UI.
- **FileInformationWidget** - Displays file metadata.

UI files use Qt Designer (`.ui` files) with `CMAKE_AUTOUIC` enabled.

### Utilities (`src/utils/`)

- **AppConfig** - Singleton JSON-based config (nlohmann/json). Stores settings under `"basic"` and `"advance"` keys.
- **AppPaths** - Singleton providing platform-specific data, log, settings, and SQLite paths.
- **Logger** - Wraps spdlog with rotating file sink + console sink. Custom `fmt::formatter` specializations for `QString` and `QByteArray`.
- **ThreadPool** - Header-only thread pool for parallel chunk downloads.
- **Other headers** - `Noncopyable.hpp`, `Defer.hpp`, `Timer.hpp`, `DiskSpaceHelper.hpp`, `LanguageCode.hpp`.

### Third-party Dependencies (via CPM)

| Library | Purpose |
|---------|---------|
| spdlog | Logging (header-only mode) |
| nlohmann/json | Config file serialization |
| SingleApplication | Ensure single GUI app instance |
| mio | Memory-mapped I/O |

### Internationalization

Translation files live in `src/resources/i18N/` (Chinese `zh-CN` and English `en-US` `.ts` files). Qt Linguist tools generate `.qm` files at build time.

### Styling

QSS stylesheets in `src/resources/style/` (`style_white.qss`, `style_black.qss`). Loaded at startup in `main.cpp`.

## Code Style

- Formatted with clang-format (config in `.clang-format`): LLVM-based, 4-space indent, 120-column limit, pointer/reference left-aligned, Allman-style function braces.
- Version is defined in `CMakeLists.txt` (`project(FLowD VERSION x.x.x.x)`) and generated into `src/version.h` from `src/version.h.in`. Do not edit `src/version.h` directly.
- Platform-specific code uses `WINDOWS_OS` / `MAC_OS` / `LINUX_OS` compile definitions and Qt's `Q_OS_WIN` / `Q_OS_MAC` macros.
- Singletons use the Meyer's singleton pattern (static local in `instance()`).

## Git Branch Conventions

CI runs on pushes/PRs to `main`, `feature/**`, and `bugfix/**` branches.
