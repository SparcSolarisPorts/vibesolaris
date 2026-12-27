#!/usr/bin/env python3
# SPDX-License-Identifier: Unlicense
"""Run a compiled http_bounded_test against loopback-only actual curl transport.

  cc -Iinclude tests/http_bounded_test.c src/http.c $(pkg-config --cflags --libs libcurl) -o /tmp/vs-http-bounded-test
  python3 tests/http_bounded_fixture.py /tmp/vs-http-bounded-test
"""
import collections
import http.server
import os
import socket
import subprocess
import sys
import threading
import time

counts = collections.Counter()
received = {}
stream_bytes = collections.Counter()
lock = threading.Lock()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        self.do_POST()

    def do_POST(self):
        path = self.path
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        with lock:
            counts[path] += 1
            received[path] = (self.headers.get("Authorization"), body)
        try:
            if path == "/drop":
                self.close_connection = True
                self.connection.shutdown(socket.SHUT_RDWR)
                return
            if path == "/timeout":
                time.sleep(3)
            if path in ("/redirect", "/redirect-same"):
                destination = self.server.sink_port if path == "/redirect" else self.server.server_port
                self.send_response(307)
                self.send_header("Location", "http://127.0.0.1:%d/leaked" % destination)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if path in ("/stream", "/cancel-stream"):
                self.send_response(200)
                self.send_header("Content-Length", str(1024 * 1024))
                self.end_headers()
                for _ in range(1024):
                    self.wfile.write(b"x" * 1024)
                    self.wfile.flush()
                    with lock:
                        stream_bytes[path] += 1024
                    time.sleep(0.05)
                return
            payload = b"unavailable" if path == "/status" else b"x" * (4097 if path == "/over" else 4096)
            self.send_response(503 if path == "/status" else 200)
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass


def server():
    obj = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    obj.daemon_threads = True
    thread = threading.Thread(target=obj.serve_forever, daemon=True)
    thread.start()
    return obj


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: http_bounded_fixture.py COMPILED_TEST_BINARY")
    sink, origin = server(), server()
    origin.sink_port = sink.server_port
    env = os.environ.copy()
    # The fixture must never use a developer's configured outbound proxy.
    for key in list(env):
        if key.lower() in ("http_proxy", "https_proxy", "all_proxy"):
            env.pop(key)
    env["NO_PROXY"] = env["no_proxy"] = "127.0.0.1,localhost"
    try:
        result = subprocess.run([sys.argv[1], "http://127.0.0.1:%d" % origin.server_port], env=env, timeout=20)
        # Allow the paced handlers to observe the client's early disconnect.
        time.sleep(0.2)
        errors = []
        expected = ("/exact", "/over", "/stream", "/timeout", "/status", "/redirect", "/redirect-same", "/drop", "/cancel-stream")
        with lock:
            for path in expected:
                if counts[path] != 1:
                    errors.append("%s: expected exactly one attempt, got %d" % (path, counts[path]))
            for path in ("/never", "/leaked"):
                if counts[path]:
                    errors.append("unexpected request to %s" % path)
            for path in ("/redirect", "/redirect-same"):
                if received.get(path) != ("Bearer fixture-secret", b'{"api_key":"fixture-body-secret"}'):
                    errors.append("redirect source did not receive the test credentials")
            if not 4096 <= stream_bytes["/stream"] < 65536:
                errors.append("oversize stream was not aborted during receipt: %d bytes" % stream_bytes["/stream"])
        for error in errors:
            print("http_bounded_fixture: " + error, file=sys.stderr)
        print("http_bounded_fixture: request counts=%s, paced bytes=%s" % (dict(counts), dict(stream_bytes)))
        return 1 if errors else result.returncode
    finally:
        origin.shutdown()
        sink.shutdown()
        origin.server_close()
        sink.server_close()


if __name__ == "__main__":
    sys.exit(main())
