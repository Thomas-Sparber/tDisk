#!/usr/bin/env python3
"""
Checks the parity of a tDisk which is not assembled (or whose devices are read directly):
reads the sector index, the stripe table (on-disk format 3, the members are logical sectors) and the
dirty bitmap from the devices and verifies for every stripe that the parity sector is the XOR of the
data sectors (P=1) and that all members are on different devices.

usage: par_verify.py [--allow-dirty] [--quiet] <device file> <device file> ...

Output (one line): stripes=<in use> data_blocks=<members> bad=<stripes with wrong parity> dirty=<dirty stripes>
dirty_bad=<dirty stripes with wrong parity> bad_chunks=<damaged chunks of the stripe table>
The parity of dirty stripes may be outdated, so a wrong parity is only an error for stripes which are
not dirty. A dirty stripe itself counts as an error unless --allow-dirty is given.
Exit code: 0 if everything is fine.
"""
import struct
import sys
import zlib


def crc32_le(data):
    return (~zlib.crc32(data, 0xFFFFFFFF)) & 0xFFFFFFFF


def layout(max_sectors, width):
    index_end = 128 + max_sectors * 6
    cap = max_sectors // width + max_sectors // (width * 4) + 16
    shift = 0
    while ((cap + (1 << shift) - 1) >> shift) > (1 << 19):
        shift += 1
    spc = 4092 // (width * 5)
    chunks = (cap + spc - 1) // spc
    table_off = (index_end + 4095) // 4096 * 4096
    bitmap_off = table_off + chunks * 4096
    groups = (cap + (1 << shift) - 1) >> shift
    return dict(max_stripes=cap, shift=shift, spc=spc, chunks=chunks, table_off=table_off,
                bitmap_off=bitmap_off, bitmap_bytes=(groups + 7) // 8)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    allow_dirty = "--allow-dirty" in sys.argv
    quiet = "--quiet" in sys.argv
    devices = {}
    for path in args:
        f = open(path, "rb")
        h = f.read(128)
        disk = h[106]
        devices[disk] = f
        hdr = h
    parity = hdr[108]
    width = hdr[109]
    blocksize = struct.unpack_from("<I", hdr, 86)[0]
    max_sectors = struct.unpack_from("<Q", hdr, 98)[0]
    if parity != 1:
        print("not a tDisk with P=1 (P=%d)" % parity)
        return 2
    lay = layout(max_sectors, width)
    k = width - parity

    # the index and the table of the first device; the bitmap is the OR of all devices
    first = devices[sorted(devices)[0]]
    first.seek(128)
    raw = first.read(6 * max_sectors)
    index = [struct.unpack_from("<IBB", raw, 6 * l) for l in range(max_sectors)]
    members = []
    bad_chunks = 0
    for chunk in range(lay["chunks"]):
        first.seek(lay["table_off"] + chunk * 4096)
        buf = first.read(4096)
        crc = struct.unpack_from("<I", buf, 0)[0]
        if crc32_le(buf[4:]) != crc:
            bad_chunks += 1
            members.extend([[] for _ in range(lay["spc"])])
            continue
        for i in range(lay["spc"]):
            off = 4 + i * width * 5
            m = []
            for j in range(width):
                lo, hi = struct.unpack_from("<IB", buf, off + j * 5)
                v = (hi << 32) | lo
                if v == 0:
                    m.append((0, 0))
                elif v - 1 >= max_sectors:
                    m.append((-1, 0))
                else:
                    sector, _access, disk = index[v - 1]
                    m.append((disk, sector))
            members.append(m)
    members = members[:lay["max_stripes"]]

    bits = bytearray(lay["bitmap_bytes"])
    for f in devices.values():
        f.seek(lay["bitmap_off"])
        b = f.read(lay["bitmap_bytes"])
        for i, x in enumerate(b):
            bits[i] |= x

    stripes = 0
    data_blocks = 0
    bad = 0
    dirty = 0
    dirty_bad = 0
    for s, m in enumerate(members):
        if not m or all(d == 0 for d, _ in m):
            continue
        stripes += 1
        group = s >> lay["shift"]
        is_dirty = bool(bits[group >> 3] & (1 << (group & 7)))
        if is_dirty:
            dirty += 1
            if not allow_dirty:
                bad += 1
        acc = 0
        ok = True
        for j in range(k):
            d, blk = m[j]
            if d == 0:
                continue
            if d not in devices:
                ok = False
                continue
            data_blocks += 1
            devices[d].seek(blk * blocksize)
            data = devices[d].read(blocksize)
            acc ^= int.from_bytes(data, "little")
        pd, pb = m[k]
        if pd not in devices:
            ok = False
        else:
            devices[pd].seek(pb * blocksize)
            if int.from_bytes(devices[pd].read(blocksize), "little") != acc:
                ok = False
        # all disks of a stripe must be different
        disks = [d for d, _ in m if d]
        if len(set(disks)) != len(disks):
            ok = False
        if not ok:
            if is_dirty:
                dirty_bad += 1
            else:
                bad += 1
    print("stripes=%d data_blocks=%d bad=%d dirty=%d dirty_bad=%d bad_chunks=%d" % (stripes, data_blocks, bad, dirty, dirty_bad, bad_chunks))
    return 0 if bad == 0 and bad_chunks == 0 else 1


sys.exit(main())
