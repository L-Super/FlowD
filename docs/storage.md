# Storage design

`src/core` is independent of CLI and Widgets. `DownloadService` selects the backend by URI scheme; `HttpDownloadBackend` owns HTTP scheduling, retries of missing blocks on resume, and final publication. `HttpTransferClient` owns the HTTP requests and response validation, `PartialDownloadFile` encapsulates the temporary payload and block writes, and `HttpResumeCheckpoint` owns the HTTP resume bitmap. The GUI SQLite `DownloadHistoryStore` lists task records; it does not decide which blocks can be reused.

 A range probe selects a representation with a strong entity tag. Each `std::jthread` worker reuses its own Qt Network connection pool and claims disjoint fixed-size ranges. Before any response bytes reach a writer, the engine checks the effective URL, status, `Content-Range`, encoding and ETag. It also checks the exact body length before marking a block complete. An ignored range, changed representation or truncated response cannot publish a mixed or incomplete file.

For a new resumable transfer, the automatic block size targets roughly two blocks per worker before rounding down to whole MiB and clamping to 1–16 MiB. Very large files can increase that size to fit the checkpoint bitmap (up to 256 MiB). An explicit CLI `--block-size` overrides automatic selection; resuming always reuses the size stored in the checkpoint. The requested worker count defaults to 8 and can exceed 32. The downloader starts at most one worker per block, and uses a single stream when ranges are unavailable.

## Writer trade-offs

| Writer | Mechanism | Trade-off |
| --- | --- | --- |
| `mmap` (default) | Preallocate once, map one bounded `mio::mmap_sink` view per active block, copy received fragments, sync the view | Fewer positional write calls, but page faults, dirty-page writeback and map/unmap overhead can dominate. A logical resize by itself is not enough; space exhaustion on sparse mmap can cause a process-level fault. |
| `positional` | Preallocate when possible; batched 1 MiB writes to explicit offsets (`pwrite`, or `WriteFile` with `OVERLAPPED`) | Predictable write sizes, bounded userspace buffers and ordinary I/O errors, at the cost of an extra staging copy. No dedicated I/O thread or direct-I/O alignment requirement. |

Both share a single `.flowd.part`; there is no post-download concatenation step. When physical preallocation isn't supported, the engine uses positional I/O. macOS resumed transfers use positional I/O since they cannot assume that existing space was reserved by the current process. Files without a known length use buffered OS file I/O without mappings or preallocation. Concurrent external modifications to `.flowd.part` or the checkpoint are not supported; keep both in a trusted local directory. Durability is bounded by filesystem and device guarantees. No committed state depends on map/unmap alone. Storage and checkpoint failures are returned via `std::expected`; if the final checkpoint cannot be committed, the transfer reports failure rather than a successful pause.

A completed mapped block calls `mio::mmap_sink::sync`. At the pinned mio revision on Windows this flushes both the view and its file handle, increasing the cost of each block flush. Batches of completed blocks flush the file before committing an atomic bitmap update serialized by nlohmann JSON (still compatible with version 1) (plus a parent-directory sync where supported). At normal stop/error, completed blocks are committed; upon abrupt termination, in-flight and not-yet-checkpointed blocks may be downloaded again. Publication in the same directory never replaces an existing destination.

## Compare on your real target disk

```sh
python scripts/benchmark.py /path/to/flowd-cli --directory /path/on/target/disk --size-mib 512 --trials 3
```

This drives the actual CLI against a multi-connection local Range server. It alternates run order, verifies the output SHA-256 **outside** the timed section, and reports end-to-end wall time and median MiB/s per backend. Time includes process launch, network loopback, allocation, all checkpoints and publication; it is not a raw filesystem benchmark. Try 1/4/8 workers and more than one file size, keep the same checkpoint settings, and record CPU use, peak memory and tail write latency if using the measurements to change the default. Run on the production filesystem/storage (SSD/HDD/network mounts differ). For Windows, make the target's Qt DLLs available before running.

**Recommendation:** keep mmap as a baseline and compare against positional writes. Prefer positional if its measured throughput is comparable and error handling or memory predictability matters more. Consider a dedicated queued writer or platform-specific asynchronous I/O only if profiling shows that write latency or disk concurrency, rather than network/TLS, is the bottleneck.

### Local reference result

After switching to mio, one Windows workspace Release run with 8 workers, 16 MiB blocks and three alternating 512 MiB trials measured **222.9 MiB/s for mmap** and **290.1 MiB/s for positional** (localhost, SHA-256 verified). These measurements are local end-to-end results, not an isolated comparison of syscall cost or a cross-platform throughput guarantee. mmap remains the default for now; positional is worth testing on the target workload before changing that default.
