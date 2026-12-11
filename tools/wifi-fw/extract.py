#!/usr/bin/env python3
"""Extracts the AR6014 WiFi firmware from a dump of the NWM system module.

The firmware can't be distributed so everyone has to dump their own copy.
In GodMode9: [1:] SYSNAND CTRNAND/title/00040130/00002d02/content/*.app ->
NCCH image options... -> Extract .code. Then run this script and copy
wifi_fw.bin to /3ds/open_agb_firm/ on the SD card.

Output format (little endian): Magic "A6FW", 4 times {chip address, size} for
the main firmware (compressed), data, boot stub and stub arguments, followed
by their data in the same order.
"""

import argparse
import struct
import sys

CODE_BASE = 0x100000
MAIN_ADDR = 0x524C00
DATA_ADDR = 0x53FE18
STUB_ADDR = 0x527000
RAM_END   = 0x540000


def lz_size(src):
    """Returns the decompressed size. Raises ValueError on corrupted data."""
    pos = 1
    out = 0

    def varint():
        nonlocal pos
        val = 0
        while True:
            byte = src[pos]
            pos += 1
            val = val << 7 | byte & 0x7F
            if not byte & 0x80:
                return val

    try:
        while pos < len(src):
            pos += 1
            if src[pos - 1] != src[0]:
                out += 1
            elif src[pos] == 0:
                pos += 1
                out += 1
            else:
                length, offset = varint(), varint()
                if not 0 < offset <= out:
                    raise ValueError("bad offset")
                out += length
    except IndexError:
        raise ValueError("truncated data") from None
    return out


def find_parts(code, mode):
    # The upload function has all addresses in one literal pool:
    # Main address, unused, {end, start} of mode 1, 4 and 5, {end, start} of data,
    # data address, {end, start} of stub, stub address, {end, start} of arguments.
    for off in range(0, len(code) - 64 + 1, 4):
        w = struct.unpack_from("<16I", code, off)
        if (w[0], w[10], w[13]) == (MAIN_ADDR, DATA_ADDR, STUB_ADDR):
            break
    else:
        sys.exit("Error: Upload function not found. Is this the decrypted .code of NWM?")

    main = {1: 2, 4: 4, 5: 6}[mode]
    parts = []
    for addr, idx in ((MAIN_ADDR, main), (DATA_ADDR, 8), (STUB_ADDR, 11), (MAIN_ADDR, 14)):
        end, start = w[idx] - CODE_BASE, w[idx + 1] - CODE_BASE
        if not 0 <= start < end <= len(code):
            sys.exit("Error: Invalid firmware location.")
        parts.append((addr, code[start:end]))
    return parts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("code", help="decrypted .code of the NWM module")
    parser.add_argument("out", nargs="?", default="wifi_fw.bin")
    parser.add_argument("--mode", type=int, choices=(1, 4, 5), default=1,
                        help="firmware variant. 1 = client (default), 5 = local play")
    args = parser.parse_args()

    with open(args.code, "rb") as f:
        parts = find_parts(f.read(), args.mode)

    try:
        size = lz_size(parts[0][1])
    except ValueError as e:
        sys.exit(f"Error: Main firmware is corrupted: {e}.")
    if MAIN_ADDR + size > DATA_ADDR or DATA_ADDR + len(parts[1][1]) != RAM_END:
        sys.exit("Error: The firmware doesn't fit the memory layout.")

    with open(args.out, "wb") as f:
        f.write(b"A6FW")
        for addr, data in parts:
            f.write(struct.pack("<2I", addr, len(data)))
        for _, data in parts:
            f.write(data)

    for name, (addr, data) in zip(("main", "data", "stub", "args"), parts):
        print(f"{name}: {len(data):6} bytes -> {addr:06X}")


if __name__ == "__main__":
    main()
