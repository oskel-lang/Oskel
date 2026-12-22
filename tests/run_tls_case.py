#!/usr/bin/env python3
"""End-to-end TLS fixture: VM and hosted image against `openssl s_server`.

The standard library ships its own OpenSSL bridge, but the peer still has to be
a real TLS implementation. This harness generates a self-signed certificate for
`localhost`, starts `openssl s_server -www`, runs the same Oskel source on the
VM and as a hosted image, and compares their output byte for byte.
"""

from __future__ import annotations

import argparse
import os
import shutil
import socket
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
subjectAltName = DNS:localhost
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
    with server_log.open("w", encoding="utf-8") as log:
        server = subprocess.Popen(
            [
                openssl,
                "s_server",
                "-quiet",
                "-accept",
                f"127.0.0.1:{port}",
                "-cert",
                str(cert),
                "-key",
                str(key),
                "-www",
            ],
            stdout=log,
            stderr=subprocess.STDOUT,
        )
    env = os.environ.copy()
    bundle = Path(oskel).parent / "tls"
    if not bundle.is_dir():
        bundle = Path(oskel).parent.parent / "lib" / "oskel" / "tls"
    env.setdefault("OSKEL_TLS_LIBDIR", str(bundle))
    try:
        time.sleep(0.4)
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
            return 1

        binary = work / ("http_tls" + (".exe" if os.name == "nt" else ""))
        build = run(
            [oskel, "build", "--mode", "hosted", source, "-o", str(binary)], env=env
        )
        if build.returncode != 0:
            print("hosted build failed:", file=sys.stderr)
            print(build.stdout, file=sys.stderr)
            print(build.stderr, file=sys.stderr)
            return 1
        image = run([str(binary), str(port), str(cert)], env=env)
        if image.returncode != 0:
            print("hosted run failed:", file=sys.stderr)
            print(image.stdout, file=sys.stderr)
            print(image.stderr, file=sys.stderr)
            return 1
        if vm.stdout != image.stdout:
            print("VM and hosted output differ", file=sys.stderr)
            print("VM:", repr(vm.stdout), file=sys.stderr)
            print("AOT:", repr(image.stdout), file=sys.stderr)
            return 1
        print(vm.stdout, end="")
        return 0
    finally:
        server.terminate()
        try:
            server.wait(timeout=5)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
