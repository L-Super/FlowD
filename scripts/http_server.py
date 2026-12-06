"""Serve local files for FlowD download and speed-display tests (standard library only)."""

import argparse
from functools import partial
import http.server
import os
from pathlib import Path
import re
import threading
import time
from urllib.parse import urlsplit, urlunsplit


KIB = 1024
CHUNK_SIZE = 64 * KIB
RANGE_PATTERN = re.compile(r"bytes=([0-9]*)-([0-9]*)", re.IGNORECASE)


class RateLimiter:
    """Pace response bodies on one shared clock, regardless of connection count."""

    def __init__(self, bytes_per_second):
        self.rate = bytes_per_second
        self.chunk_size = max(1, min(CHUNK_SIZE, self.rate // 20))
        self.next_send = 0.0
        self.lock = threading.Lock()

    def wait(self, count):
        # Allow one chunk immediately after idle time, but never bank idle credit.
        # Each worker reserves only its next chunk and waits outside the lock.
        with self.lock:
            send_at = max(time.monotonic(), self.next_send + count / self.rate)
            self.next_send = send_at
        delay = send_at - time.monotonic()
        if delay > 0:
            time.sleep(delay)


def byte_range(header, size):
    """Return inclusive bounds, () for unsatisfiable, or None to ignore the header."""
    match = RANGE_PATTERN.fullmatch(header.strip())
    if not match or not any(match.groups()):
        return None
    first, last = match.groups()
    try:
        if not first:
            suffix = int(last)
            return (max(0, size - suffix), size - 1) if suffix and size else ()
        start = int(first)
        end = int(last) if last else None
    except ValueError:
        return None
    if end is not None and end < start:
        return None
    if start >= size:
        return ()
    return start, size - 1 if end is None else min(end, size - 1)


class DownloadHandler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 10

    def __init__(self, *args, limiter, ranges, **kwargs):
        self.limiter = limiter
        self.ranges = ranges
        super().__init__(*args, **kwargs)

    def handle(self):
        try:
            super().handle()
        except ConnectionError:
            pass  # Pausing/cancelling a download can close an active socket.

    def send_head(self):
        self.remaining = None
        try:
            target = urlsplit(self.path)
            path = Path(self.translate_path(self.path)).resolve()
            if not path.is_relative_to(self.directory):
                self.send_error(403, "Path outside the served directory")
                return None
        except (OSError, ValueError, RuntimeError):
            self.send_error(404, "File not found")
            return None

        if path.is_dir():
            if not target.path.endswith("/"):
                redirect_path = "/" + target.path.lstrip("/").replace("\\", "%5C") + "/"
                self.send_response(301)
                self.send_header("Location", urlunsplit(("", "", redirect_path, target.query, "")))
                self.send_header("Content-Length", "0")
                self.end_headers()
                return None
            return self.list_directory(path)

        try:
            if not path.is_file() or target.path.endswith("/"):
                raise FileNotFoundError
            stream = path.open("rb")
        except OSError:
            self.send_error(404, "File not found")
            return None

        keep_open = False
        try:
            stat = os.fstat(stream.fileno())
            size = stat.st_size
            # A stable validator for unchanged local fixtures and If-Range requests.
            etag = f'"{stat.st_dev:x}-{stat.st_ino:x}-{size:x}-{stat.st_mtime_ns:x}-{stat.st_ctime_ns:x}"'
            bounds = None
            if self.ranges and self.command == "GET" and self.headers.get("If-Range", etag) == etag:
                bounds = byte_range(self.headers.get("Range", ""), size)
            if bounds == ():
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return None

            self.remaining = size
            if bounds is None:
                self.send_response(200)
            else:
                start, end = bounds
                stream.seek(start)
                self.remaining = end - start + 1
                self.send_response(206)
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            self.send_header("Content-Type", self.guess_type(path))
            self.send_header("Content-Length", str(self.remaining))
            self.send_header("Accept-Ranges", "bytes" if self.ranges else "none")
            self.send_header("ETag", etag)
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            keep_open = True
            return stream
        finally:
            if not keep_open:
                stream.close()

    def copyfile(self, source, outputfile):
        if self.remaining is None:
            return super().copyfile(source, outputfile)  # Directory listing, not a test file.
        chunk_size = self.limiter.chunk_size if self.limiter else CHUNK_SIZE
        while self.remaining:
            chunk = source.read(min(self.remaining, chunk_size))
            if not chunk:
                self.close_connection = True  # The fixture was truncated during the response.
                return
            if self.limiter:
                self.limiter.wait(len(chunk))
            outputfile.write(chunk)
            self.remaining -= len(chunk)


def create_server(directory, port=8000, bind="127.0.0.1", limit_kib=None, ranges=True):
    directory = Path(directory).resolve()
    if not directory.is_dir():
        raise NotADirectoryError(str(directory))
    if limit_kib is not None and limit_kib < 1:
        raise ValueError("limit_kib must be at least 1")
    limiter = None if limit_kib is None else RateLimiter(limit_kib * KIB)
    handler = partial(DownloadHandler, directory=directory, limiter=limiter, ranges=ranges)
    return http.server.ThreadingHTTPServer((bind, port), handler)


def run(port, directory, bind="127.0.0.1", limit_kib=None, ranges=True):
    with create_server(directory, port, bind, limit_kib, ranges) as server:
        print(f"Serving {Path(directory).resolve()} at http://{bind}:{server.server_port}/", flush=True)
        rate = "unlimited" if limit_kib is None else f"{limit_kib} KiB/s total"
        print(f"File throughput: {rate}; HTTP Range: {'on' if ranges else 'off'}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            print("\nServer stopped.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=Path.cwd(), help="directory to serve")
    parser.add_argument("port", type=int, nargs="?", default=8000, help="listen port (0 selects a free port)")
    parser.add_argument("--bind", default="127.0.0.1", help="listen address (default: %(default)s)")
    parser.add_argument("--limit-kib", type=int, metavar="KIB_PER_SEC", help="total file-body rate in KiB/s (default: unlimited)")
    parser.add_argument("--no-range", action="store_true", help="disable byte ranges to test streaming downloads")
    args = parser.parse_args()
    if not 0 <= args.port <= 65535:
        parser.error("port must be between 0 and 65535")
    if args.limit_kib is not None and args.limit_kib < 1:
        parser.error("--limit-kib must be at least 1 KiB/s")
    try:
        run(args.port, args.directory, args.bind, args.limit_kib, not args.no_range)
    except OSError as error:
        parser.exit(1, f"Could not start the file server: {error}\n")


if __name__ == "__main__":
    main()
