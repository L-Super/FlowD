# Tools

- `python benchmark.py <flowd-executable> --directory <target-disk-directory>`: compare mmap and positional writers on the same local HTTP workload.

## Local download speed test

From the repository root, with Python 3.9 or newer, create a 16 MiB fixture and serve it at **512 KiB/s**:

```powershell
python -c "from pathlib import Path; p = Path('build/download-fixtures'); p.mkdir(parents=True, exist_ok=True); (p / 'speed-test.bin').write_bytes(bytes(range(256)) * 65536)"
python scripts/http_server.py build/download-fixtures 8000 --limit-kib 512
```

You can also point the server at a directory of existing test files; use a dedicated fixture directory rather than serving private files. The server listens only on `127.0.0.1` unless `--bind` is supplied. Stop it with Ctrl+C.

- **CLI:** `flowd-cli -j 4 --block-size 1 -o cli-speed-test.bin http://127.0.0.1:8000/speed-test.bin`
- **GUI:** Paste `http://127.0.0.1:8000/speed-test.bin` into the new-download dialog and choose a destination outside the served directory.

Run the clients **one at a time**. Each download should take about **32 seconds** and show around **512 KiB/s** once it has settled, even with multiple connections. Individual updates can fluctuate, especially at the start and end. The limit is shared by all active file responses, so two simultaneous downloads share the same 512 KiB/s budget. The limit counts file bytes, not HTTP headers.

- Range requests are on by default for parallel downloads and pause/resume. Keep the served file unchanged to reuse its `ETag` on resume.
- Add `--no-range` to test the same rate on the non-resumable streaming path.
- Omit `--limit-kib` for unrestricted throughput, or use `--limit-kib 2048` to test around 2 MiB/s.
- The directory and port are optional (current directory and `8000` by default); port `0` selects a free port and prints it.

Run the server's loopback tests with `python -B tests/http_server_test.py`.
