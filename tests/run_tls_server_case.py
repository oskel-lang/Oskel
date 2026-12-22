#!/usr/bin/env python3
"""End-to-end TLS server fixture: VM and hosted image against a Python TLS client.

The harness generates a self-signed certificate, runs the Oskel server on the
VM and as a hosted image, and sends two HTTP requests over one TLS connection.
The second is a binary POST that asks for `Connection: close`, so keep-alive,
body framing and the pending buffer are exercised through the TLS connection
map.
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
subjectAltName = DNS:localhost,IP:127.0.0.1
basicConstraints = critical,CA:TRUE
keyUsage = critical,digitalSignature,keyEncipherment,keyCertSign
"""


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return int(probe.getsockname()[1])


def run(command: list[str], *, env: dict[str, str], timeout: int = 60):
    return subprocess.run(
        command, env=env, capture_output=True, text=True, timeout=timeout
    )


def read_response(sock: ssl.SSLSocket, buffer: bytes) -> tuple[bytes, bytes, bytes]:
    while b"\r\n\r\n" not in buffer:
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError("the server closed before the response head ended")
        buffer += chunk
    head, buffer = buffer.split(b"\r\n\r\n", 1)
    length = 0
    for line in head.split(b"\r\n")[1:]:
        if line.lower().startswith(b"content-length:"):
            length = int(line.split(b":", 1)[1].strip())
    while len(buffer) < length:
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError("the server closed before the response body ended")
        buffer += chunk
    return head, buffer[:length], buffer[length:]


def exercise(command: list[str], cert: str, key: str,
             env: dict[str, str]) -> str:
    port = free_port()
    process = subprocess.Popen(
        [*command, str(port), cert, key],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=env,
    )
    try:
        # A sanitizer build starts the VM ten to twenty times slower than a
        # release one; 10 s was enough on a developer machine and not on the
        # ASan shard. The deadline only bounds a real hang.
        deadline = time.time() + 60
        while True:
            try:
                raw = socket.create_connection(("127.0.0.1", port), timeout=2)
                break
            except OSError:
                if process.poll() is not None or time.time() >= deadline:
                    # Draining the pipes of a process that is still running
                    # waits for its EOF and hides the reason: stop it first.
                    if process.poll() is None:
                        process.kill()
                    stdout, stderr = process.communicate(timeout=10)
                    raise RuntimeError(
                        "the server did not start:\n" + stdout + stderr
                    ) from None
                time.sleep(0.05)

        context = ssl._create_unverified_context()
        with context.wrap_socket(raw, server_hostname="localhost") as conn:
            conn.sendall(
                b"GET /one HTTP/1.1\r\n"
                b"Host: localhost\r\n"
                b"Connection: keep-alive\r\n\r\n"
            )
            first_head, first_body, rest = read_response(conn, b"")
            if b"200" not in first_head.split(b"\r\n", 1)[0]:
                raise RuntimeError("the first response was not 200")
            if first_body != b"hello /one":
                raise RuntimeError("unexpected first body: " + repr(first_body))

            conn.sendall(
                b"POST /two HTTP/1.1\r\n"
                b"Host: localhost\r\n"
                b"Connection: close\r\n"
                b"Content-Length: 3\r\n\r\n"
                b"\x00\xffA"
            )
            second_head, second_body, _ = read_response(conn, rest)
            if b"200" not in second_head.split(b"\r\n", 1)[0]:
                raise RuntimeError("the second response was not 200")
            if second_body != b"\x00\xffA":
                raise RuntimeError("unexpected second body: " + repr(second_body))

        stdout, stderr = process.communicate(timeout=10)
        if process.returncode != 0:
            raise RuntimeError(
                "the server failed:\n" + stdout + stderr
            )
        return stdout
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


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
        message = "run_tls_server_case: openssl is not on PATH"
        if args.require:
            print(message, file=sys.stderr)
            return 1
        print("SKIP: " + message)
        return 0

    oskel = str(Path(args.oskel).resolve())
    source = str(Path(args.source).resolve())
    work = Path(tempfile.mkdtemp(prefix="oskel-tls-server-"))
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

    env = os.environ.copy()
    bundle = Path(oskel).parent / "tls"
    if not bundle.is_dir():
        bundle = Path(oskel).parent.parent / "lib" / "oskel" / "tls"
    env.setdefault("OSKEL_TLS_LIBDIR", str(bundle))

    try:
        vm = exercise([oskel, source], str(cert), str(key), env)
        binary = work / ("http_tls_server" + (".exe" if os.name == "nt" else ""))
        build = run(
            [oskel, "build", "--mode", "hosted", source, "-o", str(binary)],
            env=env,
        )
        if build.returncode != 0:
            print("hosted build failed:", file=sys.stderr)
            print(build.stdout, file=sys.stderr)
            print(build.stderr, file=sys.stderr)
            return 1
        image = exercise([str(binary)], str(cert), str(key), env)
        if vm != image:
            print("VM and hosted output differ", file=sys.stderr)
            print("VM:", repr(vm), file=sys.stderr)
            print("AOT:", repr(image), file=sys.stderr)
            return 1
        print(vm, end="")
        return 0
    except RuntimeError as error:
        print(error, file=sys.stderr)
        return 1
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
