#!/usr/bin/env python3
"""Bounded loopback integration test: real TLS 1.3, C++ SpMV, optional Rust coordinator."""
import argparse
import hashlib
import http.client
import json
import pathlib
import ssl
import struct
import subprocess
import tempfile
from contextlib import ExitStack


def openssl(directory, *args):
    return subprocess.check_output(
        ["openssl", *args], cwd=directory, stderr=subprocess.DEVNULL, timeout=15
    )


def certificates(directory):
    openssl(directory, "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", "ca.key", "-out", "ca.pem", "-days", "2",
            "-subj", "/CN=YSP1 ephemeral test CA",
            "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign",
            "-addext", "subjectKeyIdentifier=hash")
    for name, extensions in (
        ("server", "subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\n"),
        ("client", "extendedKeyUsage=clientAuth\n"),
        ("wrong", "extendedKeyUsage=clientAuth\n"),
    ):
        openssl(directory, "req", "-new", "-newkey", "rsa:2048", "-nodes",
                "-keyout", f"{name}.key", "-out", f"{name}.csr", "-subj", f"/CN={name}")
        (directory / f"{name}.ext").write_text(
            "basicConstraints=critical,CA:FALSE\n"
            "keyUsage=critical,digitalSignature\n"
            "subjectKeyIdentifier=hash\n"
            "authorityKeyIdentifier=keyid,issuer\n" + extensions
        )
        openssl(directory, "x509", "-req", "-in", f"{name}.csr", "-CA", "ca.pem",
                "-CAkey", "ca.key", "-CAcreateserial", "-days", "2",
                "-extfile", f"{name}.ext", "-out", f"{name}.pem")
    openssl(directory, "verify", "-x509_strict", "-purpose", "sslserver", "-CAfile", "ca.pem", "server.pem")
    for name in ("client", "wrong"):
        openssl(directory, "verify", "-x509_strict", "-purpose", "sslclient", "-CAfile", "ca.pem", f"{name}.pem")
    (directory / "client-identity.pem").write_bytes(
        (directory / "client.pem").read_bytes() + (directory / "client.key").read_bytes()
    )
    certificate = openssl(directory, "x509", "-in", "client.pem", "-outform", "DER")
    return hashlib.sha256(certificate).hexdigest()


def start_worker(stack, executable, directory, node, fingerprint, backend=None):
    proc = subprocess.Popen(
        [executable, "127.0.0.1", "0", node, "server.pem", "server.key", "ca.pem",
         fingerprint] + ([backend] if backend else []), cwd=directory, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True,
    )

    def cleanup():
        proc.terminate()
        try:
            proc.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.communicate(timeout=5)

    stack.callback(cleanup)
    # Linux-only worker: bounded wait for the listening port (no blocking readline
    # if initialization hangs).
    import select
    if not select.select([proc.stdout], [], [], 10)[0]:
        raise AssertionError("worker did not start")
    line = proc.stdout.readline().strip()
    assert line.startswith("LISTEN "), line
    return int(line.split()[1])


def request(directory, port, node, body, cert_name, backend=None, check_profile=False):
    context = ssl.create_default_context(cafile=str(directory / "ca.pem"))
    context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_3
    if cert_name:
        context.load_cert_chain(directory / f"{cert_name}.pem", directory / f"{cert_name}.key")
    conn = http.client.HTTPSConnection("localhost", port, context=context, timeout=5)
    try:
        headers = {
            "Content-Type": "application/octet-stream",
            "X-Yukki-Numerical-Node": node,
        }
        if backend is not None:
            headers["X-Yukki-Numerical-Backend"] = backend
        conn.request("POST", "/v1/numerical/spmv", body=body, headers=headers)
        response = conn.getresponse()
        if check_profile:
            assert response.headers.get_all("X-Yukki-Numerical-Backend") == [backend]
        return response.status, response.read(32 * 1024 + 113)
    finally:
        conn.close()


def fixture():
    header = (b"YSP1\x01\0\0\0" + b"\x11" * 16 + b"\x22" * 32
              + struct.pack(">IHHIIII", 3, 1, 0, 3, 1, 2, 3))
    body = header + struct.pack(">6I6d", 0, 2, 3, 0, 2, 1, 2., -1., 3., 4., 5., 6.)
    digest = hashlib.sha256(body).digest()
    assert digest.hex() == "f500e66fb893d2ab1ec94c5af5ff3bd6de119357b12e694fcf4276b107239124"
    result = header[:4] + b"\x02" + header[5:] + digest + struct.pack(">2d", 2., 15.)
    return body, result


def coordinator_test(coordinator, directory, ports):
    # Exact existing YCSR1 format for [[3,1,0],[1,3,0],[0,0,1]].
    matrix = (b"YCSR1\0\0\0" + struct.pack("<2Q4Q5I5d", 3, 5, 0, 2, 4, 5,
                                             0, 1, 0, 1, 2, 3., 1., 1., 3., 1.))
    (directory / "matrix.ycsr1").write_bytes(matrix)
    config = {
        "job_id": "live-test", "max_iterations": 3, "tolerance": 1e-10, "seed": 7,
        "timeout_seconds": 30, "max_workspace_bytes_per_node": 2 * 1024 * 1024,
        "max_total_workspace_bytes": 8 * 1024 * 1024,
        "max_coordinator_workspace_bytes": 1024 * 1024,
        "workers": [
            {"node_id": node, "origin": f"https://localhost:{port}",
             "identity_path": str(directory / "client-identity.pem"),
             "ca_path": str(directory / "ca.pem"), "max_rows": 3, "max_nonzeros": 5,
             "max_workspace_bytes": 2 * 1024 * 1024, "compute_weight": 1}
            for node, port in ports
        ],
    }
    (directory / "config.json").write_text(json.dumps(config))
    args = [coordinator, str(directory / "matrix.ycsr1"), str(directory / "config.json")]
    result = json.loads(subprocess.check_output(args, timeout=40))
    assert abs(result["eigenvalue"] - 4.0) < 1e-10, result
    assert result["residual_norm"] < 1e-10, result
    assert result["matrix_digest_sha256"] == hashlib.sha256(matrix).hexdigest(), result
    # A whole-attempt restart receives a fresh fence, not a replayed result.
    another = json.loads(subprocess.check_output(args, timeout=40))
    assert another["attempt"] != result["attempt"], another
    assert abs(another["eigenvalue"] - result["eigenvalue"]) < 1e-12
    # An incorrect node binding cannot be satisfied by another valid TLS endpoint.
    config["workers"][0]["node_id"] = "wrong-node"
    (directory / "config.json").write_text(json.dumps(config))
    rejected = subprocess.run(args, capture_output=True, timeout=40, check=False)
    assert rejected.returncode != 0 and not rejected.stdout.strip()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("worker")
    parser.add_argument("--coordinator")
    args = parser.parse_args()
    worker = str(pathlib.Path(args.worker).resolve())
    coordinator = str(pathlib.Path(args.coordinator).resolve()) if args.coordinator else None
    with tempfile.TemporaryDirectory() as temp, ExitStack() as stack:
        directory = pathlib.Path(temp)
        fingerprint = certificates(directory)
        ports = [(node, start_worker(stack, worker, directory, node, fingerprint))
                 for node in ("node-a", "node-b")]
        body, expected = fixture()
        node, port = ports[0]
        assert request(directory, port, node, body, "client") == (200, expected)
        assert request(directory, port, node, body, "client", "cpu-fp64", True) == (200, expected)
        for profile in ("cuda-fp64", "npu-fp64", "unknown"):
            try:
                status, _ = request(directory, port, node, body, "client", profile)
                assert status != 200
            except (ssl.SSLError, OSError, http.client.HTTPException):
                pass
        denied = subprocess.run(
            [worker, "127.0.0.1", "0", node, "server.pem", "server.key", "ca.pem",
             fingerprint, "npu-fp64"], cwd=directory, capture_output=True, timeout=5)
        assert denied.returncode != 0 and b"LISTEN" not in denied.stdout
        assert request(directory, port, node, body + b"\0", "client") == (400, b"")
        for wrong_node, cert in ((node, None), (node, "wrong"), ("wrong-node", "client")):
            try:
                status, _ = request(directory, port, wrong_node, body, cert)
                assert status != 200
            except (ssl.SSLError, OSError, http.client.HTTPException):
                pass
        # Rejection must not poison the next stateless request.
        assert request(directory, port, node, body, "client") == (200, expected)
        if coordinator:
            coordinator_test(coordinator, directory, ports)
    print("YSP1 mTLS worker and authentication rejection checks passed")


if __name__ == "__main__":
    main()
