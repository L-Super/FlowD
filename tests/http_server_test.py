"""Loopback tests for the manual download fixture server."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from http.client import HTTPConnection
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from http_server import create_server


PAYLOAD = bytes(range(256)) * 512  # 128 KiB


@contextmanager
def serve(**options):
    with tempfile.TemporaryDirectory(prefix="flowd-http-") as directory:
        root = Path(directory)
        (root / "test file.bin").write_bytes(PAYLOAD)
        (root / "empty.bin").touch()
        with create_server(root, port=0, **options) as server:
            thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05})
            thread.start()
            try:
                yield server.server_port
            finally:
                server.shutdown()
                thread.join()


def request(port, method="GET", path="/test%20file.bin", **headers):
    conn = HTTPConnection("127.0.0.1", port, timeout=5)
    try:
        conn.request(method, path, headers=headers)
        with conn.getresponse() as response:
            return response.status, response.headers, response.read()
    finally:
        conn.close()


class DownloadServerTest(unittest.TestCase):
    def test_head_and_full_download(self):
        with serve() as port:
            status, headers, body = request(port, "HEAD", Range="bytes=0-0")
            self.assertEqual(status, 200)
            self.assertEqual(headers["Content-Length"], str(len(PAYLOAD)))
            self.assertEqual(headers["Accept-Ranges"], "bytes")
            self.assertEqual(body, b"")
            status, get_headers, body = request(port)
            self.assertEqual(status, 200)
            self.assertEqual(get_headers["ETag"], headers["ETag"])
            self.assertEqual(body, PAYLOAD)
            self.assertEqual(request(port, path="/missing.bin")[0], 404)

    def test_probe_resume_and_unsatisfiable_range(self):
        with serve() as port:
            status, headers, body = request(port, Range="bytes=0-0")
            tag = headers["ETag"]
            self.assertEqual((status, headers["Content-Range"], body), (206, f"bytes 0-0/{len(PAYLOAD)}", PAYLOAD[:1]))
            status, headers, body = request(port, Range="bytes=129-641", **{"If-Range": tag})
            self.assertEqual((status, headers["Content-Length"], body), (206, "513", PAYLOAD[129:642]))
            for range_header, expected in (("bytes=129-", PAYLOAD[129:]), ("bytes=-7", PAYLOAD[-7:])):
                status, _, body = request(port, Range=range_header)
                self.assertEqual((status, body), (206, expected))
            status, _, body = request(port, Range="bytes=129-", **{"If-Range": '"old"'})
            self.assertEqual((status, body), (200, PAYLOAD))
            status, headers, body = request(port, Range=f"bytes={len(PAYLOAD)}-")
            self.assertEqual((status, headers["Content-Range"], body), (416, f"bytes */{len(PAYLOAD)}", b""))
            status, headers, body = request(port, path="/empty.bin", Range="bytes=0-0")
            self.assertEqual((status, headers["Content-Range"], body), (416, "bytes */0", b""))

    def test_streaming_without_ranges_is_also_limited(self):
        with serve(ranges=False, limit_kib=128) as port:
            start = time.monotonic()
            status, headers, body = request(port, Range="bytes=0-0")
            self.assertGreaterEqual(time.monotonic() - start, 0.85)  # 128 KiB takes ~1 s.
            self.assertEqual((status, headers["Accept-Ranges"], body), (200, "none", PAYLOAD))

    def test_parallel_ranges_share_the_rate_limit(self):
        with serve(limit_kib=64) as port, ThreadPoolExecutor(max_workers=2) as pool:
            midpoint = len(PAYLOAD) // 2
            start = time.monotonic()
            left = pool.submit(request, port, Range=f"bytes=0-{midpoint - 1}")
            right = pool.submit(request, port, Range=f"bytes={midpoint}-")
            status1, _, body1 = left.result()
            status2, _, body2 = right.result()
            # A per-connection limiter would reach this point in ~1 s, not ~2 s.
            self.assertGreaterEqual(time.monotonic() - start, 1.8)
            self.assertEqual((status1, status2, body1 + body2), (206, 206, PAYLOAD))


if __name__ == "__main__":
    unittest.main()
