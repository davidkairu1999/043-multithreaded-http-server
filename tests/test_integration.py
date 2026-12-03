"""Only owned IPv4 loopback listeners and synthetic requests are exercised."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get("HTTP_BIN", ROOT / "build/http-server")).resolve()


class Server:
    def __init__(self, *, workers: int = 2, queue: int = 4, timeout_ms: int = 1000):
        self.scratch = tempfile.TemporaryDirectory(prefix="p100-http-")
        self.process = subprocess.Popen(
            [str(BINARY), "--port", "0", "--workers", str(workers), "--queue", str(queue),
             "--timeout-ms", str(timeout_ms)], cwd=self.scratch.name,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        try:
            assert self.process.stdout is not None
            deadline = time.monotonic() + 5
            line = b""
            while not line.endswith(b"\n"):
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not select.select([self.process.stdout], [], [], remaining)[0]:
                    raise AssertionError("Server did not report readiness before deadline")
                part = os.read(self.process.stdout.fileno(), 1)
                if not part:
                    raise AssertionError("Server exited before readiness")
                line += part
                if len(line) > 128:
                    raise AssertionError("Unexpected readiness output")
            fields = line.decode("ascii").strip().split()
            if len(fields) != 3 or fields[:2] != ["LISTENING", "127.0.0.1"]:
                raise AssertionError(f"Unexpected readiness: {line!r}")
            self.port = int(fields[2])
            if not 0 < self.port < 65536:
                raise AssertionError("Invalid ephemeral port")
        except BaseException:
            self.close()
            raise

    def connect(self) -> socket.socket:
        connection = socket.create_connection(("127.0.0.1", self.port), timeout=3)
        connection.settimeout(4)
        return connection

    @staticmethod
    def receive(connection: socket.socket) -> bytes:
        response = bytearray()
        while True:
            try:
                part = connection.recv(4096)
            except ConnectionResetError:
                break
            if not part:
                break
            response.extend(part)
            if len(response) > 16384:
                raise AssertionError("Unexpected excessive server response")
        return bytes(response)

    def request(self, payload: bytes, *, fragmented: bool = False) -> bytes:
        with self.connect() as connection:
            if fragmented:
                for byte in payload:
                    connection.sendall(bytes([byte]))
            else:
                connection.sendall(payload)
            try:
                connection.shutdown(socket.SHUT_WR)
            except OSError:
                pass
            return self.receive(connection)

    def close(self) -> tuple[int, bytes]:
        if self.process.poll() is None:
            self.process.terminate()
        try:
            _, errors = self.process.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            _, errors = self.process.communicate(timeout=5)
            raise AssertionError("Server did not shut down within the test deadline")
        finally:
            self.scratch.cleanup()
        return self.process.returncode, errors


def decode_response(raw: bytes) -> tuple[int, dict[str, str], bytes]:
    head, separator, body = raw.partition(b"\r\n\r\n")
    if not separator:
        raise AssertionError(f"Missing HTTP framing: {raw!r}")
    lines = head.decode("ascii").split("\r\n")
    version, status, _reason = lines[0].split(" ", 2)
    if version != "HTTP/1.1":
        raise AssertionError(f"Unexpected protocol version: {version}")
    headers = {}
    for line in lines[1:]:
        name, value = line.split(":", 1)
        name = name.lower()
        if name in headers:
            raise AssertionError(f"Duplicate response header: {name}")
        headers[name] = value.strip()
    if headers.get("connection", "").lower() != "close":
        raise AssertionError("Expected explicit connection-close semantics")
    return int(status), headers, body


class HttpIntegration(unittest.TestCase):
    def setUp(self) -> None:
        self.server = Server()

    def tearDown(self) -> None:
        status, errors = self.server.close()
        self.assertEqual(status, 0, errors.decode(errors="replace"))

    def get(self, route: str = "/", method: str = "GET") -> tuple[int, dict[str, str], bytes]:
        return decode_response(self.server.request(f"{method} {route} HTTP/1.1\r\nHost: synthetic.test\r\n\r\n".encode()))

    def test_root_content_length_and_close(self) -> None:
        status, headers, body = self.get()
        self.assertEqual(status, 200)
        self.assertEqual(int(headers["content-length"]), len(body))
        self.assertTrue(body)

    def test_health_route(self) -> None:
        status, headers, body = self.get("/health")
        self.assertEqual((status, body), (200, b"ok\n"))
        self.assertEqual(int(headers["content-length"]), len(body))

    def test_synthetic_json_route(self) -> None:
        status, headers, body = self.get("/data")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body), {"project": 43, "sample": [2, 3, 5]})
        self.assertIn("application/json", headers["content-type"])

    def test_head_has_get_length_without_body(self) -> None:
        for route in ["/", "/health", "/data", "/absent"]:
            with self.subTest(route=route):
                get_status, get_headers, get_body = self.get(route)
                head_status, head_headers, head_body = self.get(route, "HEAD")
                self.assertEqual(head_status, get_status)
                self.assertEqual(head_headers["content-length"], get_headers["content-length"])
                self.assertEqual(int(head_headers["content-length"]), len(get_body))
                self.assertEqual(head_body, b"")

    def test_unknown_route(self) -> None:
        status, headers, body = self.get("/not-a-filesystem-path")
        self.assertEqual(status, 404)
        self.assertEqual(int(headers["content-length"]), len(body))

    def test_fragmented_header_writes(self) -> None:
        raw = self.server.request(b"GET /health HTTP/1.1\r\nHost: synthetic.test\r\n\r\n", fragmented=True)
        status, _, body = decode_response(raw)
        self.assertEqual((status, body), (200, b"ok\n"))

    def test_malformed_framing(self) -> None:
        requests = [
            b"GET / HTTP/1.1\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\n\r\nx",
            b"GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: a\r\n bad: folded\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost : a\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: a\x00b\r\n\r\n",
        ]
        for payload in requests:
            with self.subTest(payload=payload):
                status, _, _ = decode_response(self.server.request(payload))
                self.assertEqual(status, 400)

    def test_unsupported_method(self) -> None:
        status, headers, _ = decode_response(self.server.request(b"POST / HTTP/1.1\r\nHost: a\r\n\r\n"))
        self.assertEqual(status, 405)
        self.assertIn("GET", headers.get("allow", ""))
        self.assertIn("HEAD", headers.get("allow", ""))

    def test_unsupported_http_version(self) -> None:
        status, _, _ = decode_response(self.server.request(b"GET / HTTP/1.0\r\nHost: a\r\n\r\n"))
        self.assertEqual(status, 505)

    def test_oversized_headers(self) -> None:
        payload = b"GET / HTTP/1.1\r\nHost: a\r\nX-Fill: " + b"x" * 5000 + b"\r\n\r\n"
        status, _, _ = decode_response(self.server.request(payload))
        self.assertEqual(status, 431)

    def test_incomplete_eof_is_bad_request(self) -> None:
        status, _, _ = decode_response(self.server.request(b"GET / HTTP/1.1\r\nHost:"))
        self.assertEqual(status, 400)

    def test_empty_disconnect_and_reset_do_not_stop_server(self) -> None:
        self.server.connect().close()
        with self.server.connect() as connection:
            connection.sendall(b"GET /data HTTP/1.1\r\nHost: a\r\n\r\n")
        self.assertEqual(self.get("/health")[0], 200)

    def test_slow_incomplete_client_expires(self) -> None:
        with self.server.connect() as connection:
            connection.sendall(b"GET / HTTP/1.1\r\nHost:")
            self.assertEqual(self.server.receive(connection), b"")
        self.assertEqual(self.get("/health")[0], 200)

    def test_simultaneous_connections(self) -> None:
        def request(_: int) -> int:
            status, headers, body = self.get("/data")
            self.assertEqual(int(headers["content-length"]), len(body))
            return status
        with ThreadPoolExecutor(max_workers=4) as executor:
            self.assertEqual(list(executor.map(request, range(24))), [200] * 24)

    def test_queue_saturation_has_explicit_503(self) -> None:
        saturated = Server(workers=1, queue=1, timeout_ms=1000)
        clients = []
        try:
            for _ in range(12):
                connection = saturated.connect()
                clients.append(connection)
                try:
                    connection.sendall(b"GET / HTTP/1.1\r\nHost:")
                except (BrokenPipeError, ConnectionResetError):
                    pass
            statuses = []
            for connection in clients:
                raw = saturated.receive(connection)
                if raw:
                    statuses.append(decode_response(raw)[0])
            self.assertIn(503, statuses)
        finally:
            for connection in clients:
                connection.close()
            status, errors = saturated.close()
            self.assertEqual(status, 0, errors)

    def test_shutdown_drains_owned_incomplete_clients(self) -> None:
        connection = self.server.connect()
        try:
            connection.sendall(b"GET / HTTP/1.1\r\nHost:")
            self.server.process.send_signal(signal.SIGTERM)
            self.assertEqual(self.server.process.wait(timeout=5), 0)
        finally:
            connection.close()


class CommandLineIntegration(unittest.TestCase):
    def test_invalid_configuration_and_public_host_flag(self) -> None:
        invalid = [[], ["--port"], ["--port", "65536"], ["--port", "-1"],
                   ["--port", "0", "--workers", "0"], ["--port", "0", "--queue", "33"],
                   ["--port", "0", "--timeout-ms", "99"], ["--port", "0", "--host", "0.0.0.0"]]
        for arguments in invalid:
            with self.subTest(arguments=arguments):
                result = subprocess.run([str(BINARY), *arguments], capture_output=True, timeout=5)
                self.assertNotEqual(result.returncode, 0)
                self.assertTrue(result.stderr)


if __name__ == "__main__":
    unittest.main()
