# tDisk tests

Run everything (builds the module and the filedisk plugin first):

    sudo tests/run_all.sh

Run single integration tests:

    sudo NO_BUILD=1 tests/run_all.sh test_io.sh test_tiering.sh

Only the userspace unit tests (no root, no module needed):

    make -C tests/unit test

Test another build of the module (e.g. a feature variant):

    sudo TD_KO=/path/to/tdisk.ko NO_BUILD=1 tests/run_all.sh

## Feature variants

The features in `kernel_module/include/tdisk/config.h` can be switched at build
time, e.g. `make -C kernel_module TD_CONFIG="-DTD_NO_MOVE_SECTORS"`. The loaded
module reports its features in `/sys/module/tdisk/parameters/features`; the
tests adapt their expectations to them or skip what doesn't apply.

    tests/build_matrix.sh          # builds all variants of tests/variants.sh
    sudo tests/run_matrix.sh       # builds all variants and runs the tests for each
    sudo tests/run_matrix.sh async # only one variant

Without `files` support (variant `no-files`, which enables netlink) the
tests use the `filedisk` plugin over netlink (`backend/plugins/filedisk`),
which stores the data of a plugin device in a file.

## Tests

| Test | What it checks |
|------|----------------|
| `unit/test_sector.c` | index entry format, access-count bits, logarithmic access counter, header/index size calculation (`kernel_module/src/tdisk_sector.h`) |
| `unit/test_optimizer.c` | sector optimizer (`kernel_module/src/tdisk_optimizer.h`) on simulated tDisks: terminates, optimal placement, no block lost, stale plans rejected |
| `unit/test_parity.c` | parity helpers (`kernel_module/src/tdisk_parity.h`): capacity formulas (one width and mixed widths) against brute force, format and layout, table chunks, dirty bitmap, XOR / Reed-Solomon recovery of 1 and 2 lost blocks, locating a corrupt block, stripe allocator with sectors which are moved (`td_par_swap_ok`), attach of a loaded table, merging, discard, parity in the cache reserve, spreading, rebalancing and admission (filling simulated tDisks: everything accepted is protected) |
| `test_parity_format.sh` | on-disk format 3: header checksum and generation, damaged / format 2 / unknown headers, the highest generation wins (outdated copy in both orders), parity configuration and its limits, capacity formula, configuration restored from the header, mismatching devices, status |
| `test_parity_sync.sh` | parity P=1 in the background (the optimizer runs all the time): stripes are built and calculated, checked on the disks with `tests/par_verify.py` (XOR of every stripe, members on different disks), re-assembling, overwriting, a full tDisk is protected completely, mixed device sizes, `parity_max_delay` under fio load, new data goes to the fast devices first, moving sectors keeps the stripes valid, admission with a too large visible size (`ENOSPC`, everything accepted is protected, `tests/par_fill.py`) |
| `test_basic.sh` | module load/unload, parameter validation, capacity after adding devices, self-add rejected, write cache flag, device statistics, removing an empty tDisk |
| `test_io.sh` | raw direct I/O, I/O across device and logical sector boundaries, unaligned writes, end of device, ext4 + fsck, fio random I/O with verification |
| `test_persist.sh` | data survives tDisk remove/re-add, re-add in reverse order, missing device, module reload |
| `test_access_count.sh` | access counter growth, clear_access_count keeps data, aging when the maximum is reached |
| `test_concurrency.sh` | adding a device which grows the index, removing a device and debug ioctls, all while fio writes and verifies data |
| `test_plugin.sh` | plugins with every available transport (ublk, netlink): blackhole (size, I/O), filedisk (data integrity, slow plugin, restart), file + plugin mixed, vanished plugin |
| `test_direct_io.sh` | module parameter direct_io: no double caching in the page cache of the internal block devices, data integrity, files keep working |
| `test_tiering.sh` | fast tier (loop on tmpfs) + slow tier (dm-delay): performance measurement, initial optimization, hot-sector promotion, data integrity while sectors move |

Requirements: `fio`, `dmsetup` (dm-delay), `bc`, `e2fsprogs`, `python3`, the
module `ublk_drv`, a built backend (`backend/tdisk`) and plugins (`backend/plugins`).
All fake disks live in `$TD_TEST_DIR` (default `/var/tmp/tdisk-tests`) and are removed afterwards.

## Benchmark

`benchmark.sh` measures a tDisk of about 2 GB with three tiers: a RAM disk
(brd, 256 MiB), a loop device on the system disk (1 GiB) and a slow one
(768 MiB, dm-delay with 2 ms). It runs sequential write/read, random
4k reads and writes and mixed 16k random I/O.

Then it measures the optimizer in three scenarios: refilling the cache
reserve, after writing 128 MiB and after reading a 16 MiB hotspot. For each
it waits until the optimizer is idle and records how long it took, its CPU
time, how much data it moved and how much of the data ended up on the RAM
disk. The activity of the optimizer is read from `/proc/<pid>/schedstat` of
the worker thread, so this also works for old versions of the driver.

All sizes and times can be changed with environment variables, see the
header of the script.

    sudo tests/benchmark.sh mylabel                 # results in /var/tmp/tdisk-bench-results/mylabel.txt
    tests/bench_compare.sh old.txt -- new.txt       # compares two results (or several: means are used)

To compare a change with the last commit:

    git worktree add /tmp/tdisk-base HEAD           # or a copy of the repo + git checkout .
    make -C /tmp/tdisk-base/kernel_module
    sudo TD_KO=/tmp/tdisk-base/kernel_module/tdisk.ko tests/benchmark.sh base-1
    sudo tests/benchmark.sh new-1
    tests/bench_compare.sh /var/tmp/tdisk-bench-results/base-1.txt -- /var/tmp/tdisk-bench-results/new-1.txt

The results on a VM vary a lot between runs (up to ±50% for single values).
Run each version several times, alternating, and compare the means.
