#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Package Vela Ethos-U command-stream and memory-region outputs as YU85BND1."""
import argparse
import math
import struct
from pathlib import Path

MAX_COMMAND_BYTES = 64 * 1024 * 1024
MAX_REGION_BYTES = 256 * 1024 * 1024
MAX_REGIONS = 8


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--command-stream", required=True)
    p.add_argument("--region", action="append", required=True,
                   help="Vela memory-region image; repeat in command-stream BO order (1..8)")
    p.add_argument("--output", required=True)
    p.add_argument("--sram-size", required=True, type=int)
    p.add_argument("--input-region", required=True, type=int)
    p.add_argument("--output-region", required=True, type=int)
    p.add_argument("--input-offset", type=int, default=0)
    p.add_argument("--output-offset", type=int, default=0)
    p.add_argument("--input-elements", required=True, type=int)
    p.add_argument("--output-elements", required=True, type=int)
    p.add_argument("--input-scale", required=True, type=float)
    p.add_argument("--input-zero-point", required=True, type=int)
    p.add_argument("--output-scale", required=True, type=float)
    p.add_argument("--output-zero-point", required=True, type=int)
    p.add_argument("--max-bundle-bytes", type=int, default=32 * 1024 * 1024)
    a = p.parse_args()

    if a.max_bundle_bytes <= 0:
        raise ValueError("--max-bundle-bytes must be positive")
    if not 1 <= len(a.region) <= MAX_REGIONS:
        raise ValueError("bundle requires 1..8 memory regions")
    command_path = Path(a.command_stream)
    command_size = command_path.stat().st_size
    if command_size == 0 or command_size > MAX_COMMAND_BYTES:
        raise ValueError("command stream must be nonempty and at most 64 MiB")
    region_paths = [Path(path) for path in a.region]
    region_sizes = [path.stat().st_size for path in region_paths]
    if any(size == 0 or size > MAX_REGION_BYTES for size in region_sizes):
        raise ValueError("region files must be nonempty and at most 256 MiB")
    estimated_size = 64 + command_size + sum(4 + size for size in region_sizes)
    if estimated_size > a.max_bundle_bytes:
        raise ValueError(f"bundle is {estimated_size} bytes; configured cap is {a.max_bundle_bytes}")
    command = command_path.read_bytes()
    regions = [path.read_bytes() for path in region_paths]
    if not command or len(command) > MAX_COMMAND_BYTES:
        raise ValueError("command stream must be nonempty and at most 64 MiB")
    if not 1 <= len(regions) <= MAX_REGIONS or any(
            not region or len(region) > MAX_REGION_BYTES for region in regions):
        raise ValueError("bundle requires 1..8 nonempty regions, each at most 256 MiB")
    if not (0 < a.sram_size <= 0xffffffff and
            0 < a.input_elements <= 0xffffffff and
            0 < a.output_elements <= 0xffffffff and
            0 <= a.input_offset <= 0xffffffff and
            0 <= a.output_offset <= 0xffffffff):
        raise ValueError("tensor sizes, offsets and SRAM size must fit nonzero u32 bounds")
    if not (0 <= a.input_region < len(regions) and
            0 <= a.output_region < len(regions)):
        raise ValueError("input/output region index is out of range")
    if a.input_offset + a.input_elements > len(regions[a.input_region]) or (
            a.output_offset + a.output_elements > len(regions[a.output_region])):
        raise ValueError("tensor range exceeds selected Vela memory region")
    if not (math.isfinite(a.input_scale) and a.input_scale > 0 and
            math.isfinite(a.output_scale) and a.output_scale > 0):
        raise ValueError("quantization scales must be finite and positive")
    if not (-128 <= a.input_zero_point <= 127 and
            -128 <= a.output_zero_point <= 127):
        raise ValueError("int8 zero points must be in [-128, 127]")
    if a.max_bundle_bytes <= 0:
        raise ValueError("--max-bundle-bytes must be positive")

    header = struct.pack(
        "<8s10Ififi", b"YU85BND1", 1, a.sram_size, len(command), len(regions),
        a.input_region, a.output_region, a.input_offset, a.output_offset,
        a.input_elements, a.output_elements, a.input_scale, a.input_zero_point,
        a.output_scale, a.output_zero_point)
    total = len(header) + len(command) + sum(4 + len(region) for region in regions)
    if total > a.max_bundle_bytes:
        raise ValueError(f"bundle is {total} bytes; configured cap is {a.max_bundle_bytes}")
    with open(a.output, "wb") as out:
        out.write(header)
        out.write(command)
        for region in regions:
            out.write(struct.pack("<I", len(region)))
            out.write(region)
    print(f"wrote {a.output}: command={len(command)} bytes, regions={len(regions)}, total={total}")


if __name__ == "__main__":
    main()
