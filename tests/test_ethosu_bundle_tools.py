#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Integration test for the Vela bundle packer and CSR calibration sidecar."""
import hashlib
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run(*args, expect_ok=True):
    result = subprocess.run([sys.executable, *map(str, args)], cwd=ROOT,
                            text=True, capture_output=True)
    if expect_ok and result.returncode:
        raise AssertionError(result.stdout + result.stderr)
    if not expect_ok and result.returncode == 0:
        raise AssertionError("invalid bundle input unexpectedly succeeded")
    return result


def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        command = root / "command.bin"
        input_region = root / "input.bin"
        output_region = root / "output.bin"
        matrix = root / "matrix.mtx"
        bundle = root / "matrix.yu85bnd"
        manifest = root / "matrix.y85csr"
        command.write_bytes(b"vela-command-stream")
        input_region.write_bytes(bytes(2))
        output_region.write_bytes(bytes(2))
        matrix.write_text(
            "%%MatrixMarket matrix coordinate real general\n"
            "2 2 4\n1 1 2.0\n1 2 1.0\n2 1 1.0\n2 2 3.0\n",
            encoding="ascii")
        run(ROOT / "tools/package_ethosu_u85_bundle.py",
            "--command-stream", command, "--region", input_region,
            "--region", output_region, "--output", bundle, "--sram-size", "1024",
            "--input-region", "0", "--output-region", "1",
            "--input-elements", "2", "--output-elements", "2",
            "--input-scale", "0.25", "--input-zero-point", "0",
            "--output-scale", "0.5", "--output-zero-point", "0")
        run(ROOT / "tools/generate_ethosu_sparse_spmv_manifest.py",
            "--matrix", matrix, "--bundle", bundle, "--output", manifest,
            "--max-abs-input", "1.0",
            "--calibration-max-relative-error", "0.001")
        blob = bundle.read_bytes()
        assert blob[:8] == b"YU85BND1"
        header = struct.unpack_from("<10I", blob, 8)
        assert header[0] == 1 and header[8:] == (2, 2)
        sidecar = manifest.read_bytes()
        assert sidecar[:8] == b"Y85CSR1\0" and len(sidecar) == 56
        fields = struct.unpack_from("<IIIIQQdd", sidecar, 8)
        assert fields[:4] == (1, 2, 2, 4)
        assert fields[4] != 0 and fields[5] != 0
        assert fields[6:] == (1.0, 0.001)
        bad_bundle = root / "bad.yu85bnd"
        run(ROOT / "tools/package_ethosu_u85_bundle.py",
            "--command-stream", command, "--region", input_region,
            "--region", output_region, "--output", bad_bundle, "--sram-size", "1024",
            "--input-region", "0", "--output-region", "1",
            "--input-elements", "3", "--output-elements", "2",
            "--input-scale", "0.25", "--input-zero-point", "0",
            "--output-scale", "0.5", "--output-zero-point", "0", expect_ok=False)
    print("Ethos-U bundle tooling integration passed")


if __name__ == "__main__":
    main()
