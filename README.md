# FlowD

[中文](README-zh.md) | English

FlowD is a download manager for Windows, Linux and macOS. The `flowd-cli` CLI and the optional `FlowD` share an engine. The GUI reuses the original Qt Widgets interface. The CLI does not link the GUI modules. HTTP(S) is the only implemented protocol.

The core uses `std::expected` for operational errors and keeps cancellation distinct from failure.

In **Settings → Basic**, choose **System Language**, **简体中文** or **English**, and set **Appearance** to **System Settings**, **Light** or **Dark**. Changes take effect immediately and are remembered on restart.

## Build and run

Requirements: CMake 3.26+, a C++23 toolchain with `std::expected` support and Qt 6.10 or newer. A CLI-only build needs Qt Core and Network; the GUI additionally needs Widgets, Sql, Svg and LinguistTools, plus the QSQLITE plugin at runtime. For tests, also install Python 3.9+. If CMake cannot find Qt, pass `-DCMAKE_PREFIX_PATH=<Qt kit root>`. CPM fetches the pinned dependencies declared in `src/CMakeLists.txt` at configure time. For offline builds, point `FLOWD_CPM_FILE` to a local CPM script and set `CPM_<name>_SOURCE` to the corresponding local source directories.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_GUI=ON -DBUILD_TEST=ON
cmake --build build-release --config Release --parallel
ctest --test-dir build-release -C Release --output-on-failure
cmake --install build-release --config Release --prefix "$PWD/dist"
```

Omit `-DBUILD_GUI=ON` for a CLI-only build. To run directly from `build-release/src` (or `build-release/src/Release` with Visual Studio), use the Qt kit environment; on Windows add the kit's `bin` directory to `PATH`. The build no longer copies Qt DLLs to the build tree.

`cmake --install` deploys shared Qt libraries and plugins for native Windows and Linux builds and for the macOS `FlowD.app`. On Windows and Linux, Qt plugins are installed to `bin/plugins`. On macOS, the GUI keeps its plugins inside `FlowD.app/Contents/PlugIns`, and the CLI is installed to `bin` without bundling Qt. Distribute the complete install directory, not just the executables. For Windows/MSVC distribution, run the install step from a Visual Studio Developer shell so Qt can find the Visual C++ Redistributable.

```sh
flowd-cli -j 8 --block-size 16 -o video.mp4 https://example.com/video.mp4
flowd-cli --writer positional -o video.mp4 https://example.com/video.mp4
flowd-cli --restart -o video.mp4 https://example.com/video.mp4
flowd-cli --help
```

- CLI and GUI automatically choose HTTP blocks based on file size and worker count, typically 1–16 MiB. With the default eight workers, a 5 MiB file uses five 1 MiB blocks. The number of blocks caps the worker count. In the CLI, `--block-size` (1–256 MiB) overrides automatic selection for a new transfer.
- Progress is written to stderr one line per update, including when redirected to a log; `--quiet` suppresses progress. During transfer, speed updates are at least 500 ms apart. `speed` divides newly received payload bytes across all workers by the actual time between samples, not by the entire download time. `checkpoint` counts only complete blocks saved for resume.
- Press Ctrl+C to stop; rerun with the same URL and output to resume. The worker count and writer may change; the checkpoint's original block size is retained. In the GUI, click **Pause**, then **Continue** on the task row, including after reopening the app. Each active HTTP task can use multiple worker threads.
- Parallel/resumable transfers require a valid `206` range probe and a **strong ETag**. Without both, FlowD streams one full response (including unknown-length responses). A stopped stream is not resumable. After a hard kill, `--restart` can remove an orphaned partial file.
- FlowD never overwrites a final file. A resumable transfer uses `*.flowd.part`, `*.flowd.json` and a per-output `*.flowd.lock`. Completed blocks are synced before checkpoint publication; uncommitted blocks may be requested again. If the remote URL, ETag or size changed, explicitly use `--restart`, or choose a new output. Keep the sidecars private if the URL contains credentials or signed query parameters.
- `magnet:` and other unimplemented schemes are rejected before creating files. A scheme dispatcher selects the backend; history and results support directory destinations and multiple outputs.

## GUI history

The new-download dialog fills the URL field from the clipboard only if it contains a single valid URL for a supported protocol (currently HTTP/HTTPS). It does not contact the server until a download is started.

The Downloading and Completed tabs read from the `flowd_tasks` table in SQLite (`flowd_data.db` in the app-local data directory, overridable with `FLOWD_DATA_DIR`). A stable ID distinguishes downloads of the same URL to different destinations. On startup, interrupted entries are shown as paused; completed entries stay in the Completed tab. Removing a row only removes its history and never deletes downloaded files or checkpoints.

The history catalog does not authorize resume: HTTP still validates its own `.flowd.json` and `.flowd.part`. History and checkpoint files may contain the original URL, so keep them private.

## Writing performance

Both writers place blocks directly at their offsets in one preallocated partial file: no concatenation, shared seek pointer, or whole-file buffer. `mmap` (default) uses `vimpunk/mio` to map once per block and flush completed views. `positional` buffers up to 1 MiB per worker and uses `pwrite` or offset-based Windows `WriteFile`; it also serves as fallback where space cannot be reserved for safe mappings. Checkpoint commits batch file syncs. Actual throughput depends on the filesystem, storage, network and concurrency. See [design and benchmarking](docs/storage.md).

[MIT License](LICENSE)
