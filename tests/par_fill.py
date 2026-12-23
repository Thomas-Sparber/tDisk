#!/usr/bin/env python3
"""
Writes or verifies every block of a block device with a pattern which depends on the block number
and a seed (O_DIRECT, one block per write). Writes which fail with ENOSPC are counted and written to a
list, so the verification skips them.

usage: par_fill.py write <device> <blocksize> <seed> <refused list>
       par_fill.py verify <device> <blocksize> <seed> <refused list>
Output of write: "written=<n> refused=<n> errors=<n>", of verify: "ok=<n> bad=<n>"
"""
import errno
import hashlib
import mmap
import os
import sys


def pattern(seed, block, bs):
    h = hashlib.sha256(("%s-%d" % (seed, block)).encode()).digest()
    return (h * (bs // len(h) + 1))[:bs]


def main():
    mode, dev, bs, seed, listfile = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5]
    fd = os.open(dev, (os.O_RDWR if mode == "write" else os.O_RDONLY) | os.O_DIRECT)
    size = os.lseek(fd, 0, os.SEEK_END)
    n = size // bs
    buf = mmap.mmap(-1, bs)
    if mode == "write":
        written = refused = errors = 0
        with open(listfile, "w") as out:
            for b in range(n):
                buf.seek(0)
                buf.write(pattern(seed, b, bs))
                try:
                    os.pwritev(fd, [buf], b * bs)
                    written += 1
                except OSError as e:
                    if e.errno == errno.ENOSPC:
                        refused += 1
                    else:
                        errors += 1
                    out.write("%d\n" % b)
        print("written=%d refused=%d errors=%d" % (written, refused, errors))
    else:
        skip = set(int(x) for x in open(listfile).read().split())
        ok = bad = 0
        for b in range(n):
            if b in skip:
                continue
            os.preadv(fd, [buf], b * bs)
            if bytes(buf[:]) == pattern(seed, b, bs):
                ok += 1
            else:
                bad += 1
        print("ok=%d bad=%d" % (ok, bad))
    os.close(fd)


main()
