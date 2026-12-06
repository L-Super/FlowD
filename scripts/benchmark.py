"""Compare both FlowD writers using the same, verified loopback workload."""
import argparse
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import threading
import time

MIB = 1024 * 1024


def checksum(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for data in iter(lambda: stream.read(MIB), b""):
            digest.update(data)
    return digest.digest()


def run(args):
    total = args.size_mib * MIB
    chunk = os.urandom(MIB)
    digest = hashlib.sha256()
    for _ in range(args.size_mib):
        digest.update(chunk)
    expected = digest.digest()
    tag = '"flowd-local-benchmark"'

    class RangeServer(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *_):
            pass

        def do_GET(self):
            match = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
            if not match or self.headers.get("If-Range", tag) != tag:
                self.send_error(400)
                return
            start, end = map(int, match.groups())
            if not 0 <= start <= end < total:
                self.send_error(416)
                return
            self.send_response(206)
            self.send_header("ETag", tag)
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
            self.send_header("Content-Length", str(end - start + 1))
            self.end_headers()
            while start <= end:
                offset = start % MIB
                length = min(end - start + 1, MIB - offset)
                self.wfile.write(chunk if offset == 0 and length == MIB else chunk[offset:offset + length])
                start += length

    samples = {"mmap": [], "positional": []}
    with tempfile.TemporaryDirectory(prefix="flowd-bench-", dir=args.directory) as work, \
            ThreadingHTTPServer(("127.0.0.1", 0), RangeServer) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        output = Path(work) / "output.bin"
        url = f"http://127.0.0.1:{server.server_port}/fixture"
        try:
            for trial in range(args.trials):
                modes = list(samples)
                if trial % 2:
                    modes.reverse()
                for mode in modes:
                    command = [str(args.executable.resolve()), "--quiet", "--writer", mode, "-o", str(output),
                               "-j", str(args.workers), "--block-size", str(args.block_mib), url]
                    start = time.perf_counter()
                    result = subprocess.run(command, capture_output=True, timeout=args.timeout)
                    seconds = time.perf_counter() - start
                    if result.returncode:
                        raise RuntimeError(result.stderr.decode(errors="replace"))
                    if output.stat().st_size != total or checksum(output) != expected:
                        raise RuntimeError(f"{mode} produced incorrect output")
                    output.unlink()
                    speed = args.size_mib / seconds
                    samples[mode].append(speed)
                    print(f"trial {trial+1}: {mode:10} {seconds:.3f} s  {speed:8.1f} MiB/s", flush=True)
        finally:
            server.shutdown()
            thread.join()
    for mode, values in samples.items():
        print(f"median:  {mode:10}          {statistics.median(values):8.1f} MiB/s")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--directory", type=Path, default=Path.cwd(), help="existing directory on the disk to test")
    parser.add_argument("--size-mib", type=int, default=512)
    parser.add_argument("--workers", type=int, default=8)
    parser.add_argument("--block-mib", type=int, default=16)
    parser.add_argument("--trials", type=int, default=3)
    parser.add_argument("--timeout", type=int, default=300, help="timeout per run in seconds")
    args = parser.parse_args()
    if args.size_mib < 1 or args.trials < 1 or args.timeout < 1 or args.workers < 1 or not 1 <= args.block_mib <= 256:
        parser.error("invalid size, trial count, worker count, block size or timeout")
    run(args)


if __name__ == "__main__":
    main()
