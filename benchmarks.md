# tDisk benchmarks

Comparison of the state before the rework (commit `060ece6`, driver 1.1) and
after it (driver 2.0). Measured with `tests/benchmark.sh`, compared with
`tests/bench_compare.sh`.

## Setup

| | |
|---|---|
| Machine | VM, 2 vCPUs, 3.8 GiB RAM, Debian 13, kernel 6.12.122 |
| tDisk | 1.8 GiB, blocksize 16 KiB, cache reserve 10 % |
| Tier 1 | RAM disk (brd), 256 MiB |
| Tier 2 | loop device on the system disk, 1 GiB |
| Tier 3 | loop device, 768 MiB, slowed down with dm-delay (2 ms) |
| Runs | 2 per version, alternating; values are means |
| Driver settings | defaults (`direct_io=N`, `hysteresis=4`) |

The slow device is added first, so the driver has to find the fastest device
by measuring. The variation between two runs of the same version is below 1 %
for most values, about ±10 % for random 4k writes.

## Throughput

| Phase | 1.1 | 2.0 | Change |
|---|---:|---:|---:|
| Sequential write, 1 MiB, whole tDisk | 30.9 MiB/s | 32.3 MiB/s | +4.5 % |
| Sequential read, 1 MiB, whole tDisk | 148.1 MiB/s | 148.5 MiB/s | +0.3 % |
| Random read 4k, QD16 | 775 IOPS | 781 IOPS | +0.8 % |
| Random write 4k, QD16 | 32,941 IOPS | 32,258 IOPS | −2.1 % (within noise) |
| Random read/write 16k (70/30), QD16 | 427 / 182 IOPS | 406 / 173 IOPS | −5 % |
| Hotspot reads 4k after optimization | 178,408 IOPS | 166,237 IOPS | −6.8 % |

The throughput is unchanged. The work of the driver per request is the same;
the time is spent on the devices.

## Memory

| | 1.1 | 2.0 | Change |
|---|---:|---:|---:|
| RAM for the sector index (this tDisk) | 6.6 MB | 0.8 MB | −88 % |
| Bytes per block | ~51 | 6 | |
| Example: 1 TiB with 16 KiB blocks | ~3.4 GB | ~0.4 GB | |

## Memory with parity
Parity (see README) needs additional memory. The numbers are independent of
the stripe width (the stripe table has about 1.25 stripes per `width` blocks
with `width` members of 5 bytes):
| | per block | 1 TiB with 16 KiB blocks | 1 TiB with 64 KiB blocks |
|---|---:|---:|---:|
| sector index (RAM and every device) | 6 B | 0.4 GB | 0.1 GB |
| state of every logical sector (RAM) | 5 B | 0.3 GB | 0.1 GB |
| stripe table (RAM and every device) | 6.25 B | 0.4 GB | 0.1 GB |
| **total RAM with parity** | **17.25 B** | **1.1 GB** | **0.3 GB** |
## Optimizer

For each scenario the benchmark waits until the optimizer is idle and
measures duration, CPU time of the worker thread, moved data and the result.

| Scenario | | 1.1 | 2.0 |
|---|---|---:|---:|
| **Noise**: after random I/O on the whole tDisk, the access counts differ only randomly | duration | 986 s | 358 s |
| | CPU | 495 s | 9 s |
| | moved | 1,209 MiB | 651 MiB |
| **Cache reserve**: refill the free space on the RAM disk | duration | 2.2 s | 0.4 s |
| | CPU | 1.8 s | 0.0 s |
| **Write**: 128 MiB written once | duration | 156 s | 0.3 s |
| | CPU | 85 s | 0.0 s |
| | moved | 203 MiB | 0 MiB |
| **Hotspot**: 16 MiB read repeatedly | duration | 32 s | 13 s |
| | CPU | 16 s | 0.4 s |
| | on RAM disk afterwards | 100 % | 100 % |

Notes:
- 2.0 doesn't move data which was written only once (access count 1): the
  hysteresis requires a difference of more than 4. 1.1 moved 203 MiB for that.
  `echo 0 > /sys/module/tdisk/parameters/hysteresis` gives the old behaviour.
- 1.1 caused several "soft lockup" warnings (CPU blocked up to 78 s) while
  optimizing. 2.0 caused none.

## Direct I/O

`direct_io=Y` (block devices without their own page cache), one tDisk on a
single fast loop device, `dd` with 1 MiB blocks:

| | buffered (default) | direct_io |
|---|---:|---:|
| Write | 355 MB/s | 31 MB/s |
| Read | 269 MB/s | 34 MB/s |

The worker handles the segments of a request synchronously, one after the
other. Without the page cache of the devices nothing is merged or read ahead.
That's why `direct_io` is off by default (see README).

## Running the benchmark

    sudo tests/benchmark.sh mylabel     # results in /var/tmp/tdisk-bench-results/mylabel.txt
    tests/bench_compare.sh a-1.txt a-2.txt -- b-1.txt b-2.txt

See `tests/README.md` for comparing a change with an older commit.
