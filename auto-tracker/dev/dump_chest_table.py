#!/usr/bin/env python3
"""One-time developer tool: read every randomizer chest's save flag from an extracted Wind Waker HD game folder.

    python3 dev/dump_chest_table.py GAME_DIR [--out chest_table.json]
    python3 dev/dump_chest_table.py GAME_DIR --verify chest_table.json     (compare another region's dump)
    python3 dev/dump_chest_table.py GAME_DIR --survey survey.json          (sunken treasures and item actors, raw entries)

GAME_DIR is the extracted game (the folder with code/, content/ and meta/). The result lists, for each chest, the stage it
is in and its save flag: bit (params >> 7) & 0x1F of that stage's chest flags. Those come from the game's own stage data
and do not depend on the seed, so one dump is enough: dev/gen_chest_table.py turns it into src/chest_table.h, which is
built into the mod. The items the chests hold (they change with the seed) are not written.

--verify reads another game folder (another region, say) and reports every chest whose stage or flag differs from the
table, so a region can be confirmed without sending any files.

Archive readers (Yaz0, SARC, BFRES) and the actor entry layout follow the port's tools/shaderprep.py and
tools/rando/places.py (ZeldaWWHDRecomp, MPL-2.0). Standard library only.
"""
import json
import re
import struct

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import locdata  # noqa: E402

MAX_NAME = 128
CHEST_SHIFT, CHEST_MASK = 7, 0x1F
ACTOR_TAGS = ("ACT", "SCO", "TRE", "TGO", "TGS", "DOO")
FILE = r"(?:Stage/|@SARC@)([A-Za-z0-9_]+?)_(?:Stage|Room(\d+))\.szs@YAZ0@SARC@[^@]+\.bfres@BFRES@(?:room\.dzr|stage\.dzs)$"


def be32(d, o):
    return struct.unpack_from(">I", d, o)[0]


def fnv1a(text):
    h = 0x811C9DC5
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def yaz0(b):
    """Decode a Yaz0 block; b"" when it is not one or is malformed."""
    if len(b) < 16 or b[:4] != b"Yaz0":
        return b""
    n = be32(b, 4)
    if n > 64 * 1024 * 1024:
        return b""
    out, at = bytearray(), 16
    try:
        while len(out) < n:
            code = b[at]
            at += 1
            for bit in range(7, -1, -1):
                if len(out) >= n:
                    break
                if code & (1 << bit):
                    out.append(b[at])
                    at += 1
                else:
                    first, second = b[at], b[at + 1]
                    at += 2
                    distance = ((first & 15) << 8 | second) + 1
                    length = first >> 4
                    if not length:
                        length = b[at] + 18
                        at += 1
                    else:
                        length += 2
                    if distance > len(out):
                        return b""
                    for _ in range(min(length, n - len(out))):
                        out.append(out[-distance])
    except IndexError:
        return b""
    return bytes(out)


def sarc_files(b):
    """(name, bytes) for every file of a SARC archive."""
    if b[:4] != b"SARC":
        return []
    e = ">" if b[6:8] == b"\xfe\xff" else "<"
    hl = struct.unpack_from(e + "H", b, 4)[0]
    doff = struct.unpack_from(e + "I", b, 0xC)[0]
    n = struct.unpack_from(e + "H", b, hl + 6)[0]
    sfnt = hl + 12 + 16 * n
    out = []
    for i in range(n):
        h, attr, s, t = struct.unpack_from(e + "IIII", b, hl + 12 + 16 * i)
        name = "%08x" % h
        if attr & 0x01000000:
            off = sfnt + 8 + (attr & 0xFFFF) * 4
            end = b.index(b"\0", off)
            name = b[off:end].decode("latin1")
        out.append((name, b[doff + s:doff + t]))
    return out


def bfres_file(f, wanted):
    """An external file of a BFRES (the HD rooms embed room.dzr / stage.dzs there), or None."""
    def s32(o):
        return struct.unpack_from(">i", f, o)[0]
    g = 0x20 + 4 * 11
    if len(f) < g + 4 or f[:4] != b"FRES" or s32(g) == 0:
        return None
    go = g + s32(g)
    for i in range(1, s32(go + 4) + 1):
        e = go + 8 + 16 * i
        no = e + 8 + s32(e + 8)
        name = f[no:f.index(b"\0", no)].decode("latin1")
        if name == wanted:
            do = e + 12 + s32(e + 12)
            return f[do + s32(do):do + s32(do) + be32(f, do + 4)]
    return None


class Game:
    """Opens "content/...szs@YAZ0@SARC@x.bfres@BFRES@room.dzr" style paths through a read(relative) function."""

    def __init__(self, read):
        self.read = read
        self.cache = {}

    def fetch(self, path):
        if path in self.cache:
            return self.cache[path]
        parts = path.split("@")
        data = None
        try:
            if len(parts) == 1:
                data = self.read(parts[0])
            else:
                kind = parts[-2] if len(parts) >= 3 and parts[-2] in ("SARC", "BFRES") else parts[-1]
                if kind == "YAZ0":
                    outer = self.fetch("@".join(parts[:-1]))
                    data = yaz0(outer) if outer else None
                elif kind == "SARC":
                    outer = self.fetch("@".join(parts[:-2]))
                    data = next((d for n, d in sarc_files(outer) if n == parts[-1]), None) if outer else None
                elif kind == "BFRES":
                    outer = self.fetch("@".join(parts[:-2]))
                    data = bfres_file(outer, parts[-1]) if outer else None
        except (OSError, ValueError, struct.error):
            data = None
        # keep the small actor lists; the archives above them are large and used once
        if path.endswith((".dzr", ".dzs")) or len(self.cache) < 3:
            self.cache[path] = data
        return data


def entry_info(d, off):
    """The actor entry holding byte `off` of a dzr / dzs: (tag, params, rot_z, name), or None.

    An entry is 0x20 bytes (0x24 for scaled SCOB/TGSC): name[8], parameters u32, x y z f32, angle x y z u16, set u16.
    """
    if not d or len(d) < 4:
        return None
    n = be32(d, 0)
    if n > 256 or 4 + 12 * n > len(d):
        return None
    for i in range(n):
        e = 4 + 12 * i
        tag = d[e:e + 4].decode("latin1")
        count, start = be32(d, e + 4), be32(d, e + 8)
        size = 0x24 if tag.startswith(("SCO", "TGSC")) else 0x20
        if tag[:3] not in ACTOR_TAGS or not (start <= off < start + count * size):
            continue
        k = start + (off - start) // size * size
        if k + size > len(d):
            return None
        return tag, be32(d, k + 8), struct.unpack_from(">H", d, k + 28)[0], d[k:k + 8].split(b"\0")[0].decode("latin1")
    return None


def stage_of(path):
    m = re.search(FILE, path)
    return m.group(1) if m else None


def room_of(path):
    """The room number of a ..._RoomN path, or -1 for a stage-level file."""
    m = re.search(FILE, path)
    return int(m.group(2)) if m and m.group(2) is not None else -1


def is_chest(info):
    """A chest entry: a TRES entry, or an actor entry named like a treasure chest (takara = treasure)."""
    return info[0].startswith("TRE") or "takara" in info[3].lower() or info[3].lower().startswith("tbox")


def chest_record(game, name, paths):
    """((stage, room, flag, item), None) for a chest location, or (None, why) when it cannot be read as a chest."""
    why = "no game file for it was found"
    for path, offsets in paths:
        stage = stage_of(path)
        if stage is None or len(stage) > 8:
            continue
        data = game.fetch(path)
        if not data:
            why = "could not read %s" % path.split("@")[0]
            continue
        for off in offsets[:8]:
            info = entry_info(data, off)
            if info and is_chest(info):
                return (stage, room_of(path), (info[1] >> CHEST_SHIFT) & CHEST_MASK, (info[2] >> 8) & 0xFF), None
            why = "the entry at offset %d is %s" % (off, "%s '%s'" % (info[0], info[3]) if info else "not an actor entry")
    return None, why


def build(read):
    """{"chests": [{name, stage, flag[, room]}], "skipped": [{name, why}]} from read(relative path) -> bytes.

    Chests of one stage that share a flag are told apart by their room when every one of them has its own room (the
    Great Sea keeps its chest flags per room); those entries carry "room". Otherwise they cannot be told apart and are left out.
    """
    game = Game(read)
    by_flag, skipped = {}, []
    for name, paths in locdata.CHESTS:
        rec, why = chest_record(game, name, paths)
        if rec is None:
            skipped.append({"name": name, "why": why})
            continue
        by_flag.setdefault((rec[0].lower(), rec[2]), []).append((name, rec))
    chests = []
    for group in by_flag.values():
        rooms = [rec[1] for _, rec in group]
        if len(group) > 1 and (-1 in rooms or len(set(rooms)) != len(rooms)):
            for n, rec in group:
                skipped.append({"name": n, "why": "shares stage %s flag %d with %s, in the same room" % (rec[0], rec[2], ", ".join(m for m, _ in group if m != n))})
            continue
        for name, (stage, room, flag, _item) in group:
            c = {"name": name, "stage": stage, "flag": flag}
            if len(group) > 1:
                c["room"] = room
            chests.append(c)
    return {"format": 1, "chests": sorted(chests, key=lambda c: c["name"]), "skipped": sorted(skipped, key=lambda c: c["name"])}


def survey(read):
    """[{name, kind, entries: [{file, offset, tag, actor, params, rot_z}]}] for the sunken treasures and the item actors.

    Raw actor entries only (no interpretation): used to work out which save flag each of these checks sets.
    """
    game = Game(read)
    rows = []
    for kind, locations in (("sunken treasure", getattr(locdata, "TREASURES", [])), ("item actor", getattr(locdata, "ACTORS", []))):
        for name, paths in locations:
            entries = []
            for path, offsets in paths:
                data = game.fetch(path)
                for off in offsets[:16]:
                    info = entry_info(data, off) if data else None
                    row = {"file": path.split("@")[0].rsplit("/", 1)[-1] + " " + path.rsplit("@", 1)[-1], "offset": off}
                    if info:
                        row.update({"tag": info[0], "actor": info[3], "params": "0x%08X" % info[1], "rot_z": "0x%04X" % info[2]})
                    else:
                        row["why"] = "no actor entry" if data else "file not readable"
                    entries.append(row)
            rows.append({"name": name, "kind": kind, "entries": entries})
    return rows


def compare(table, other):
    """Differences between two tables, as lines of text."""
    mine = {c["name"]: c for c in table["chests"]}
    theirs = {c["name"]: c for c in other["chests"]}
    lines = []
    for name in sorted(set(mine) | set(theirs)):
        a, b = mine.get(name), theirs.get(name)
        if a is None or b is None:
            lines.append("%s: only in the %s table" % (name, "dump" if b is None else "verified"))
        elif (a["stage"].lower(), a["flag"], a.get("room", -1)) != (b["stage"].lower(), b["flag"], b.get("room", -1)):
            lines.append("%s: %s flag %d room %d here, %s flag %d room %d there" % (name, a["stage"], a["flag"], a.get("room", -1), b["stage"], b["flag"], b.get("room", -1)))
    return lines


def main():
    ap = argparse.ArgumentParser(description="Read the chest save flags from an extracted Wind Waker HD game folder")
    ap.add_argument("game", help="the extracted game folder (code/, content/, meta/)")
    ap.add_argument("--out", default="chest_table.json")
    ap.add_argument("--survey", help="write the raw entries of the sunken treasures and item actors to this file instead")
    ap.add_argument("--verify", help="a chest_table.json to compare this game folder against")
    args = ap.parse_args()
    if not os.path.isdir(os.path.join(args.game, "content")):
        sys.exit("%s has no content folder: give the extracted game folder." % args.game)

    def read(rel):
        with open(os.path.join(args.game, *rel.split("/")), "rb") as f:
            return f.read()

    if args.survey:
        rows = survey(read)
        with open(args.survey, "w") as f:
            json.dump(rows, f, indent=1)
        print("Wrote %s: %d locations, %d entries read" % (args.survey, len(rows), sum(1 for r in rows for e in r["entries"] if "tag" in e)))
        return 0
    table = build(read)
    print("%d chests with a known save flag, %d left out" % (len(table["chests"]), len(table["skipped"])))
    for s in table["skipped"]:
        print("  left out: %s (%s)" % (s["name"], s["why"]))
    if args.verify:
        with open(args.verify) as f:
            diff = compare(table, json.load(f))
        print("identical to %s" % args.verify if not diff else "%d difference(s):\n  %s" % (len(diff), "\n  ".join(diff)))
        return 0 if not diff else 1
    with open(args.out, "w") as f:
        json.dump(table, f, indent=1)
    print("Wrote", args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
