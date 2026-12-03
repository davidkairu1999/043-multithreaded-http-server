"""A real request/response transcript against an owned ephemeral loopback listener."""
from test_integration import Server, decode_response

server = Server()
try:
    print(f"Owned server: 127.0.0.1:{server.port}")
    for method, route in [("GET", "/health"), ("GET", "/data"), ("HEAD", "/data"), ("GET", "/absent")]:
        payload = f"{method} {route} HTTP/1.1\r\nHost: synthetic.test\r\n\r\n".encode()
        status, headers, body = decode_response(server.request(payload))
        print(f"{method} {route} -> {status}; Content-Length={headers['content-length']}; body={body.decode()!r}")
finally:
    status, errors = server.close()
    print(f"graceful shutdown: {status}")
    if status:
        raise RuntimeError(errors.decode(errors="replace"))
