#!/usr/bin/env python3
"""End-to-end TLS fixture: VM and hosted image against a real TLS peer.

The standard library ships its own OpenSSL bridge, but the peer still has to be
a real TLS implementation. This harness generates a self-signed certificate for
`localhost` with `openssl req`, serves the fixture's one response from a small
Python `ssl` peer, runs the same Oskel source on the VM and as a hosted image,
and compares their output byte for byte.
"""

from __future__ import annotations

import argparse
import os
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

CONFIG = """\
[req]
distinguished_name = dn
x509_extensions = v3
prompt = no
[dn]
CN = localhost
[v3]
subjectAltName = DNS:localhost
basicConstraints = critical,CA:TRUE
keyUsage = critical,digitalSignature,keyEncipherment,keyCertSign
"""


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return int(probe.getsockname()[1])


def start_tls_server(cert: Path, key: Path, port: int, log_path: Path):
    """A small TLS peer for the fixture.

    `openssl s_server -www` is not portable: macOS ships LibreSSL, whose server
    answers the handshake and closes without writing the page, so the client
    reads a premature end of stream. Python's `ssl` speaks the same protocol on
    every runner and serves the one response the fixture asserts on.
    """
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(str(cert), str(key))
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", port))
    listener.listen(16)
    listener.settimeout(0.5)
    stop = threading.Event()
    log = log_path.open("w", encoding="utf-8")

    def serve() -> None:
        while not stop.is_set():
            try:
                conn, _ = listener.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                conn.settimeout(5)
                tls = context.wrap_socket(conn, server_side=True)
                request = b""
                while b"\r\n\r\n" not in request and len(request) < 65536:
                    chunk = tls.recv(4096)
                    if not chunk:
                        break
                    request += chunk
                body = b"<html><body>ok</body></html>"
                response = (
                    b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                    b"Content-Length: " + str(len(body)).encode() + b"\r\n"
                    b"Connection: close\r\n\r\n" + body
                )
                try:
                    tls.sendall(response)
                except OSError:
                    pass
                try:
                    tls.close()
                except OSError:
                    pass
            except (ssl.SSLError, OSError) as exc:
                log.write(f"connection: {exc}\n")
                log.flush()
                try:
                    conn.close()
                except OSError:
                    pass

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    return listener, stop, thread, log


def run(command: list[str], *, env: dict[str, str], timeout: int = 60):
    return subprocess.run(
        command, env=env, capture_output=True, text=True, timeout=timeout
    )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--oskel", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--require", action="store_true")
    args = parser.parse_args()

    openssl = shutil.which("openssl") or os.environ.get("OSKEL_OPENSSL")
    if not openssl:
        root = os.environ.get("OPENSSL_ROOT_DIR")
        if root:
            candidate = Path(root) / "bin" / ("openssl.exe" if os.name == "nt" else "openssl")
            if candidate.is_file():
                openssl = str(candidate)
    if not openssl:
        message = "run_tls_case: openssl is not on PATH"
        if args.require:
            print(message, file=sys.stderr)
            return 1
        print("SKIP: " + message)
        return 0

    oskel = str(Path(args.oskel).resolve())
    source = str(Path(args.source).resolve())
    work = Path(tempfile.mkdtemp(prefix="oskel-tls-"))
    cert = work / "cert.pem"
    key = work / "key.pem"
    config = work / "openssl.cnf"
    config.write_text(CONFIG, encoding="utf-8")
    generated = subprocess.run(
        [
            openssl,
            "req",
            "-x509",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-keyout",
            str(key),
            "-out",
            str(cert),
            "-days",
            "1",
            "-config",
            str(config),
        ],
        capture_output=True,
        text=True,
    )
    if generated.returncode != 0:
        print(generated.stderr, file=sys.stderr)
        return 1

    port = free_port()
    server_log = work / "server.log"
    listener, stop, thread, server_log_file = start_tls_server(cert, key, port, server_log)
    env = os.environ.copy()
    bundle = Path(oskel).parent / "tls"
    if not bundle.is_dir():
        bundle = Path(oskel).parent.parent / "lib" / "oskel" / "tls"
    env.setdefault("OSKEL_TLS_LIBDIR", str(bundle))
    def dump_server_log() -> None:
        try:
            text = server_log.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return
        if text.strip():
            print("tls server log:", file=sys.stderr)
            print(text, file=sys.stderr)

    try:
        time.sleep(0.2)
        vm = run([oskel, source, str(port), str(cert)], env=env)
        # Retry once if the server had not finished binding yet; the fixture
        # itself then runs to completion and any real failure is reported.
        if vm.returncode != 0 and "cannot connect" in (vm.stderr + vm.stdout):
            time.sleep(0.6)
            vm = run([oskel, source, str(port), str(cert)], env=env)
        if vm.returncode != 0:
            print("VM run failed:", file=sys.stderr)
            print(vm.stdout, file=sys.stderr)
            print(vm.stderr, file=sys.stderr)
            dump_server_log()
            return 1

        binary = work / ("http_tls" + (".exe" if os.name == "nt" else ""))
        build = run(
            [oskel, "build", "--mode", "hosted", source, "-o", str(binary)], env=env
        )
        if build.returncode != 0:
            print("hosted build failed:", file=sys.stderr)
            print(build.stdout, file=sys.stderr)
            print(build.stderr, file=sys.stderr)
            dump_server_log()
            return 1
        image = run([str(binary), str(port), str(cert)], env=env)
        if image.returncode != 0:
            print("hosted run failed:", file=sys.stderr)
            print(image.stdout, file=sys.stderr)
            print(image.stderr, file=sys.stderr)
            dump_server_log()
            return 1
        if vm.stdout != image.stdout:
            print("VM and hosted output differ", file=sys.stderr)
            print("VM:", repr(vm.stdout), file=sys.stderr)
            print("AOT:", repr(image.stdout), file=sys.stderr)
            return 1
        print(vm.stdout, end="")
        return 0
    finally:
        stop.set()
        listener.close()
        thread.join(timeout=5)
        server_log_file.close()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
