#!/usr/bin/env python3
"""Remove one check from collected.bin, so it shows in the list again.

    python3 dev/forget_check.py collected.bin "Southern Fairy Island - Sunken Treasure"

collected.bin is the file the mod writes: a u32 count, then per check a u32 FNV-1a hash of its name and a u8 item id
(all big endian). Close the game first. A backup is written next to it as collected.bin.bak.
"""
import shutil
import struct
import sys


def fnv1a(text):
    h = 0x811C9DC5
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def forget(data, name):
    """(new bytes, number of entries removed)."""
    count = struct.unpack_from(">I", data, 0)[0]
    if len(data) != 4 + 5 * count:
        raise ValueError("collected.bin has an unexpected size")
    want = fnv1a(name)
    kept = [data[4 + 5 * i:9 + 5 * i] for i in range(count) if struct.unpack_from(">I", data, 4 + 5 * i)[0] != want]
    return struct.pack(">I", len(kept)) + b"".join(kept), count - len(kept)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    path, name = sys.argv[1:]
    data = open(path, "rb").read()
    new, removed = forget(data, name)
    if not removed:
        sys.exit("%r is not in %s" % (name, path))
    shutil.copyfile(path, path + ".bak")
    open(path, "wb").write(new)
    print("removed %d entry; %d checks left (backup: %s.bak)" % (removed, struct.unpack_from(">I", new, 0)[0], path))


if __name__ == "__main__":
    main()
