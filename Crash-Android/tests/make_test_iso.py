#!/usr/bin/env python3
"""Builds a tiny ISO9660 image shaped like the CB2 disc (SCUS_941.54, SYSTEM.CNF, S0..S3 level files)
so the importer can be tested without the game. Usage: make_test_iso.py out.iso"""
import struct, sys

SECTOR = 2048
files = {}   # path -> bytes
files["SYSTEM.CNF"] = b"BOOT = cdrom:\\SCUS_941.54;1\r\nTCB = 4\r\n"
files["SCUS_941.54"] = b"PS-X EXE" + bytes(2040) + b"\x01\x02\x03"
for d in range(4):
    for i in range(3):
        files[f"S{d}/S{d}00{i:04X}.NSF"] = bytes([d * 16 + i]) * (3000 + i)

def both(n):  # 32-bit both-endian
    return struct.pack("<I", n) + struct.pack(">I", n)

def rec(name, lba, size, is_dir):
    nm = name.encode()
    ln = 33 + len(nm)
    if ln % 2: ln += 1
    r = bytearray(ln)
    r[0] = ln
    r[2:10] = both(lba)
    r[10:18] = both(size)
    r[25] = 2 if is_dir else 0
    r[28:32] = struct.pack("<H", 1) + struct.pack(">H", 1)
    r[32] = len(nm)
    r[33:33 + len(nm)] = nm
    return bytes(r)

def dir_sector(entries, self_lba, parent_lba):
    out = rec("\x00", self_lba, SECTOR, True) + rec("\x01", parent_lba, SECTOR, True)
    for e in entries: out += e
    assert len(out) <= SECTOR
    return out + bytes(SECTOR - len(out))

# layout: 16 system area sectors, 16 PVD, 17 terminator, 18 root, 19..22 S0..S3, data after
root_lba = 18
dir_lba = {f"S{d}": 19 + d for d in range(4)}
next_lba = 23
placed = {}
for path, data in files.items():
    placed[path] = (next_lba, len(data))
    next_lba += (len(data) + SECTOR - 1) // SECTOR

root_entries = [rec(n + ";1", *placed[n], False) for n in ("SYSTEM.CNF", "SCUS_941.54")]
root_entries += [rec(d, dir_lba[d], SECTOR, True) for d in dir_lba]
img = bytearray(next_lba * SECTOR)
def put(lba, data): img[lba * SECTOR: lba * SECTOR + len(data)] = data
pvd = bytearray(SECTOR)
pvd[0] = 1; pvd[1:6] = b"CD001"; pvd[6] = 1
pvd[156:156 + 34] = rec("\x00", root_lba, SECTOR, True)[:34]
put(16, bytes(pvd))
term = bytearray(SECTOR); term[0] = 255; term[1:6] = b"CD001"; term[6] = 1
put(17, bytes(term))
put(root_lba, dir_sector(root_entries, root_lba, root_lba))
for d, lba in dir_lba.items():
    kids = [rec(p.split("/")[1] + ";1", *placed[p], False) for p in files if p.startswith(d + "/")]
    put(lba, dir_sector(kids, lba, root_lba))
for path, data in files.items():
    put(placed[path][0], data)
open(sys.argv[1], "wb").write(img)
print("wrote", sys.argv[1], len(img), "bytes")
