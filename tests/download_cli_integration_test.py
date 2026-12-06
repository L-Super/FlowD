"""Real HTTP subprocess tests; no public network, fixed ports or third-party modules."""
import base64
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest


# Allocate a private console on Windows to send a real control event without touching
# the CTest/IDE console. Only the CLI child is in the targeted process group.
if len(sys.argv) > 1 and sys.argv[1] == "--windows-console-helper":
    with subprocess.Popen(sys.argv[2:], creationflags=subprocess.CREATE_NEW_PROCESS_GROUP) as download:
        try:
            if sys.stdin.buffer.read(1) == b"!":
                download.send_signal(signal.CTRL_BREAK_EVENT)
                sys.exit(download.wait(timeout=10))
        finally:
            if download.poll() is None:
                download.kill()
    sys.exit(1)

EXE = Path(sys.argv.pop(1)).resolve()
MIB = 1024 * 1024
PAYLOAD = (bytes(range(251)) * (6 * MIB // 251 + 1))[:6 * MIB - 79]
PAYLOAD_2 = PAYLOAD[::-1]


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def handle(self):
        try:
            super().handle()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass

    def log_message(self, *_):
        pass

    def reply(self, status, data, **headers):
        self.send_response(status)
        self.send_header("Content-Length", str(len(data)))
        for key, value in headers.items():
            self.send_header(key.replace("_", "-"), value)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        try:
            self.serve()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass

    def serve(self):
        server = self.server
        if self.path == "/redirect":
            self.reply(302, b"redirect body", Location="/data")
            return
        if self.path == "/missing":
            self.reply(404, b"not the file")
            return
        if self.path == "/empty":
            if self.headers.get("Range"):
                self.reply(416, b"", Content_Range="bytes */0")
            else:
                self.reply(200, b"")
            return
        if self.path == "/chunked":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for index in range(0, len(PAYLOAD), 77_777):
                chunk = PAYLOAD[index:index + 77_777]
                self.wfile.write(f"{len(chunk):x}\r\n".encode() + chunk + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
            return
        data, etag = (PAYLOAD_2, '"v2"') if server.changed else (PAYLOAD, '"v1"')
        raw = self.headers.get("Range", "")
        match = re.fullmatch(r"bytes=(\d+)-(\d+)", raw)
        if match and self.path in ("/range-disconnect", "/short-stream-after-probe"):
            # Close without sending an HTTP response to the range probe.
            self.close_connection = True
            return
        if self.path == "/short-probe" and match:
            self.send_response(206)
            self.send_header("Content-Length", "1")
            self.send_header("Content-Range", f"bytes 0-0/{len(data)}")
            self.send_header("ETag", etag)
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            return
        if not match or self.path == "/no-range" or (self.headers.get("If-Range") not in (None, etag)):
            with server.mutex:
                server.streams += 1
            if self.path == "/short-stream-after-probe":
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(data[:MIB])
                self.close_connection = True
            else:
                self.reply(200, data, ETag=etag)
            return
        start, end = map(int, match.groups())
        if (start, end) == (0, 0):
            self.reply(206, data[:1], Content_Range=f"bytes 0-0/{len(data)}",
                       ETag=f"W/{etag}" if self.path == "/weak" else etag)
            return
        body = data[start:end + 1]
        with server.mutex:
            server.requests.append((start, end, self.headers.get("If-Range")))
            server.active += 1
            server.peak = max(server.peak, server.active)
        try:
            time.sleep(0.06)  # Make genuine simultaneous range requests observable.
            if self.path == "/bad-range":
                self.reply(206, body, ETag=etag, Content_Range=f"bytes {start+1}-{end+1}/{len(data)+1}")
            elif self.path == "/bad-etag":
                self.reply(206, body, ETag='"wrong"', Content_Range=f"bytes {start}-{end}/{len(data)}")
            elif self.path == "/ignored":
                self.reply(200, data, ETag=etag)
            elif self.path == "/short" or (server.fail and start == 3 * MIB):
                self.send_response(206)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
                self.send_header("ETag", etag)
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(body[:len(body) // 2])
                self.close_connection = True
            elif self.path == "/variable-speed":
                self.send_response(206)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
                self.send_header("ETag", etag)
                self.end_headers()
                sent = 0
                # First transfer 4 MiB in bursts, then throttle to roughly 64 KiB/s.
                for chunk_size in [MIB] * 4 + [16 * 1024] * 8:
                    self.wfile.write(body[sent:sent + chunk_size])
                    sent += chunk_size
                    time.sleep(0.26)
                self.wfile.write(body[sent:])
            else:
                if server.hold and start >= MIB:
                    server.hold.wait(12)
                self.reply(206, body, ETag=etag, Content_Range=f"bytes {start}-{end}/{len(data)}")
        finally:
            with server.mutex:
                server.active -= 1


@contextmanager
def server():
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as http:
        http.mutex = threading.Lock()
        http.requests = []
        http.active = http.peak = http.streams = 0
        http.fail = http.changed = False
        http.hold = None
        http.url = f"http://127.0.0.1:{http.server_port}"
        thread = threading.Thread(target=http.serve_forever, daemon=True)
        thread.start()
        try:
            yield http
        finally:
            if http.hold:
                http.hold.set()
            http.shutdown()
            thread.join()


class Integration(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix="flowd-tests-")
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name) / "下载 папка"
        self.folder.mkdir()
        self.output = self.folder / "测试 файл.bin"
        self.state = Path(str(self.output) + ".flowd.json")
        self.part = Path(str(self.output) + ".flowd.part")

    def command(self, url, *args):
        return [str(EXE), "--quiet", "--block-size", "1", "-o", str(self.output), *args, url]

    def run_cli(self, url, *args, expected=0):
        result = subprocess.run(self.command(url, *args), capture_output=True, timeout=25)
        self.assertEqual(result.returncode, expected, result.stderr.decode(errors="replace"))
        return result

    def assert_done(self, data=PAYLOAD):
        self.assertEqual(self.output.read_bytes(), data)
        self.assertFalse(self.part.exists())
        self.assertFalse(self.state.exists())

    def test_parallel_each_writer_and_redirect(self):
        for writer in ["mmap", "positional"]:
            with self.subTest(writer=writer), server() as http:
                result = self.run_cli(http.url + "/redirect", "-j", "4", "--writer", writer)
                self.assertEqual(result.stderr, b"")
                self.assert_done()
                self.assertGreaterEqual(http.peak, 2)
                self.assertEqual(sorted(start for start, _, _ in http.requests), list(range(0, len(PAYLOAD), MIB)))
                self.assertTrue(all(tag == '"v1"' for _, _, tag in http.requests))
                self.output.unlink()

    def test_automatic_blocks_use_file_size_and_workers(self):
        for workers, block_mib in [(1, 2), (5, 1), (64, 1), (2**31 - 1, 1)]:
            with self.subTest(workers=workers), server() as http:
                result = subprocess.run([str(EXE), "--quiet", "-j", str(workers), "-o", str(self.output),
                                         http.url + "/data"], capture_output=True, timeout=25)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_done()
                step = block_mib * MIB
                self.assertEqual(sorted(http.requests), [(start, min(start + step, len(PAYLOAD)) - 1, '"v1"')
                                                        for start in range(0, len(PAYLOAD), step)])
                if workers > 1:
                    self.assertGreaterEqual(http.peak, 2)
                self.output.unlink()

    def test_explicit_single_block_and_line_by_line_progress(self):
        with server() as http:
            result = subprocess.run([str(EXE), "--block-size", "16", "-o", str(self.output), http.url + "/data"],
                                    capture_output=True, timeout=25)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assert_done()
            self.assertEqual(http.requests, [(0, len(PAYLOAD) - 1, '"v1"')])
            progress = result.stderr.replace(b"\r\n", b"\n")
            self.assertNotIn(b"\r", progress)
            lines = progress.splitlines()
            self.assertGreaterEqual(len(lines), 2, result.stderr)
            self.assertEqual(lines[0], b"0.0 MiB / 6.0 MiB  speed --  [checkpoint 0.0 MiB]")
            self.assertRegex(lines[-1], rb"^6\.0 MiB / 6\.0 MiB  speed (?:--|[0-9.]+ (?:MiB|KiB|B)/s)  \[checkpoint 6\.0 MiB\]$")

    def test_speed_tracks_the_latest_data_interval(self):
        with server() as http:
            result = subprocess.run([str(EXE), "--block-size", "16", "--writer", "positional", "-o", str(self.output),
                                     http.url + "/variable-speed"], capture_output=True, timeout=25)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assert_done()
            measured = re.findall(rb"(?m)^([0-9.]+) MiB / 6\.0 MiB  speed ([0-9.]+) (MiB|KiB|B)/s", result.stderr)
            samples = [(float(progress), float(speed) * {b"MiB": MIB, b"KiB": 1024, b"B": 1}[unit])
                       for progress, speed, unit in measured]
            self.assertTrue(any(speed > MIB for progress, speed in samples if 1 <= progress <= 4), samples)
            self.assertTrue(any(0 < speed < 128 * 1024 for progress, speed in samples if 4 <= progress <= 4.2), samples)

    def test_magnet_is_reported_as_unsupported_without_creating_state(self):
        process = subprocess.run([str(EXE), "--quiet", "-o", str(self.output),
                                  "magnet:?xt=urn:btih:0000000000000000000000000000000000000000"],
                                 capture_output=True, timeout=10)
        self.assertEqual(process.returncode, 1, process.stderr)
        self.assertIn(b"Unsupported download protocol: magnet", process.stderr)
        self.assertFalse(self.output.exists())
        self.assertFalse(self.state.exists())

    def test_truncated_then_resume_only_missing_ranges_and_change_backend(self):
        with server() as http:
            http.fail = True
            url = http.url + "/data"
            self.run_cli(url, "-j", "1", expected=1)
            self.assertFalse(self.output.exists())
            self.assertEqual(self.part.stat().st_size, len(PAYLOAD))
            state = json.loads(self.state.read_text(encoding="utf-8"))
            self.assertEqual(base64.b64decode(state["done"]), b"\x07")
            http.fail = False
            http.requests.clear()
            self.run_cli(url, "-j", "3", "--writer", "positional", "--block-size", "2")
            self.assert_done()
            self.assertEqual(sorted(start for start, _, _ in http.requests), [3*MIB, 4*MIB, 5*MIB])

    def test_hard_kill_resume_and_live_lock(self):
        with server() as http:
            http.hold = threading.Event()
            url = http.url + "/data"
            with subprocess.Popen(self.command(url, "-j", "1"), stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                try:
                    deadline = time.monotonic() + 15
                    while not any(start == MIB for start, _, _ in http.requests):
                        self.assertIsNone(process.poll(), "Downloader exited before the held range")
                        self.assertLess(time.monotonic(), deadline, "First block did not checkpoint")
                        time.sleep(0.02)
                    self.assertIn(b"lock", self.run_cli(url, expected=1).stderr)
                    process.kill()
                    process.communicate(timeout=10)
                finally:
                    if process.poll() is None:
                        process.kill()
            http.hold.set()
            http.requests.clear()
            self.run_cli(url)
            self.assert_done()
            self.assertNotIn(0, [start for start, _, _ in http.requests])

    def test_graceful_interrupt_frees_lock_and_resumes(self):
        with server() as http:
            http.hold = threading.Event()
            url = http.url + "/data"
            command = self.command(url, "-j", "1")
            kwargs = {}
            if os.name == "nt":
                info = subprocess.STARTUPINFO()
                info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
                info.wShowWindow = subprocess.SW_HIDE
                kwargs.update(creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=info)
                command = [sys.executable, "-B", __file__, "--windows-console-helper", *command]
            with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, **kwargs) as process:
                try:
                    deadline = time.monotonic() + 15
                    while not any(start == MIB for start, _, _ in http.requests):
                        self.assertIsNone(process.poll(), "Downloader exited before the held range")
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.02)
                    if os.name == "nt":
                        _, error = process.communicate(input=b"!", timeout=12)
                    else:
                        process.send_signal(signal.SIGINT)
                        _, error = process.communicate(timeout=10)
                    self.assertEqual(process.returncode, 130, error)
                finally:
                    if process.poll() is None:
                        if os.name == "nt":
                            process.stdin.close()  # EOF asks the helper to terminate the downloader.
                            process.wait(timeout=12)
                        else:
                            process.kill()
            http.hold.set()
            http.requests.clear()
            self.run_cli(url)
            self.assertNotIn(0, [start for start, _, _ in http.requests])
            self.assert_done()

    def test_checkpoint_commit_failure_does_not_publish_and_old_bitmap_can_resume(self):
        with server() as http:
            http.hold = threading.Event()
            url = http.url + "/data"
            with subprocess.Popen(self.command(url, "-j", "1"), stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                try:
                    deadline = time.monotonic() + 15
                    while not any(start == MIB for start, _, _ in http.requests):
                        self.assertIsNone(process.poll(), "Downloader exited before the held range")
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.02)
                    # The first block is committed. Obstruct the next atomic checkpoint replacement.
                    saved = self.state.read_bytes()
                    self.assertEqual(base64.b64decode(json.loads(saved)["done"]), b"\x01")
                    self.state.unlink()
                    self.state.mkdir()
                    http.hold.set()
                    _, error = process.communicate(timeout=10)
                    self.assertEqual(process.returncode, 1, error)
                    self.assertIn(b"checkpoint", error.lower())
                finally:
                    if process.poll() is None:
                        process.kill()
            self.assertFalse(self.output.exists())
            self.assertTrue(self.part.exists())
            self.state.rmdir()
            self.state.write_bytes(saved)
            http.requests.clear()
            self.run_cli(url)
            self.assertEqual(sorted(start for start, _, _ in http.requests), list(range(MIB, len(PAYLOAD), MIB)))
            self.assert_done()

    def test_remote_changed_refuses_then_restart(self):
        with server() as http:
            http.fail = True
            url = http.url + "/data"
            self.run_cli(url, "-j", "1", expected=1)
            before = self.state.read_bytes()
            http.changed, http.fail = True, False
            self.assertIn(b"--restart", self.run_cli(url, expected=1).stderr)
            self.assertEqual(self.state.read_bytes(), before)
            self.run_cli(url, "--restart")
            self.assert_done(PAYLOAD_2)

    def test_corrupt_state_not_trusted(self):
        with server() as http:
            url = http.url + "/data"
            self.part.write_bytes(b"junk")
            self.state.write_text('{"version":1,"blockSize":"0"}', encoding="utf-8")
            self.assertIn(b"--restart", self.run_cli(url, expected=1).stderr)
            self.assertEqual(self.part.read_bytes(), b"junk")
            self.run_cli(url, "--restart")
            self.assert_done()

    def test_full_get_fallback_and_empty(self):
        for suffix, data in [("no-range", PAYLOAD), ("weak", PAYLOAD), ("chunked", PAYLOAD), ("empty", b"")]:
            with self.subTest(suffix=suffix), server() as http:
                self.run_cli(f"{http.url}/{suffix}", "--writer", "mmap")
                self.assert_done(data)
                self.assertEqual(http.requests, [])
                self.output.unlink()

    def test_range_probe_disconnect_falls_back_to_full_get(self):
        with server() as http:
            self.run_cli(http.url + "/range-disconnect")
            self.assert_done()
            self.assertEqual(http.streams, 1)
            self.assertEqual(http.requests, [])

    def test_range_probe_fallback_does_not_publish_a_truncated_file(self):
        with server() as http:
            self.run_cli(http.url + "/short-stream-after-probe", expected=1)
            self.assertEqual(http.streams, 1)
            self.assertFalse(self.output.exists())
            self.assertFalse(self.part.exists())
            self.assertFalse(self.state.exists())

    def test_range_probe_with_incomplete_response_is_not_ignored(self):
        with server() as http:
            self.run_cli(http.url + "/short-probe", expected=1)
            self.assertEqual(http.streams, 0)
            self.assertFalse(self.output.exists())

    def test_non_resumable_partial_is_restarted_cleanly(self):
        with server() as http:
            self.part.write_bytes(b"stale partial data")
            self.run_cli(f"{http.url}/no-range")
            self.assert_done()
            self.assertEqual(http.streams, 2)

    def test_bad_responses_do_not_publish(self):
        for route in ["missing", "bad-range", "bad-etag", "ignored", "short"]:
            with self.subTest(route=route), server() as http:
                self.run_cli(f"{http.url}/{route}", "--restart", expected=1)
                self.assertFalse(self.output.exists())
                if route != "missing":
                    checkpoint = json.loads(self.state.read_text(encoding="utf-8"))
                    self.assertEqual(base64.b64decode(checkpoint["done"]), b"\0")

    def test_reserved_sidecar_name_is_not_used_as_output(self):
        self.output = self.folder / "another-task.flowd.part"
        with server() as http:
            self.assertIn(b"sidecar", self.run_cli(http.url + "/data", expected=1).stderr)
            self.assertFalse(self.output.exists())
            self.assertEqual(http.requests, [])

    def test_hardlinked_partial_is_never_modified(self):
        with server() as http:
            url = http.url + "/data"
            http.fail = True
            self.run_cli(url, "-j", "1", expected=1)
            source = self.folder / "unrelated.bin"
            self.part.rename(source)
            os.link(source, self.part)
            original = source.read_bytes()
            http.fail = False
            self.assertIn(b"additional links", self.run_cli(url, expected=1).stderr)
            self.assertEqual(source.read_bytes(), original)

    def test_existing_output_is_never_overwritten(self):
        self.output.write_bytes(b"original")
        with server() as http:
            http.hold = threading.Event()
            url = http.url + "/data"
            self.run_cli(url, "--restart", expected=1)
            self.assertEqual(self.output.read_bytes(), b"original")
            self.output.unlink()
            with subprocess.Popen(self.command(url, "-j", "1"), stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                try:
                    deadline = time.monotonic() + 15
                    while not any(start == MIB for start, _, _ in http.requests):
                        self.assertIsNone(process.poll())
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.02)
                    self.output.write_bytes(b"created during download")
                    http.hold.set()
                    _, error = process.communicate(timeout=15)
                    self.assertEqual(process.returncode, 1, error)
                finally:
                    if process.poll() is None:
                        process.kill()
            self.assertEqual(self.output.read_bytes(), b"created during download")
            self.output.unlink()
            http.requests.clear()
            self.run_cli(url)
            self.assertEqual(http.requests, [])
            self.assert_done()


if __name__ == "__main__":
    unittest.main(verbosity=2)
