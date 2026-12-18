# tDisk tests

Run everything (builds the module first):

    sudo tests/run_all.sh

Run single integration tests:

    sudo NO_BUILD=1 tests/run_all.sh test_io.sh test_tiering.sh

Only the userspace unit tests (no root, no module needed):

    make -C tests/unit test

| Test | What it checks |
|------|----------------|
| `unit/test_sector.c` | access-count bit layout, header/index size calculation (`kernel_module/src/tdisk_sector.h`) |
| `test_basic.sh` | module load/unload, parameter validation, capacity after adding devices, self-add rejected, write cache flag |
| `test_io.sh` | raw direct I/O, I/O across device boundaries, unaligned writes, end of device, ext4 + fsck, fio random I/O with verification |
| `test_persist.sh` | data survives tDisk remove/re-add, re-add in reverse order and module reload |
| `test_tiering.sh` | fast tier (loop on tmpfs) + slow tier (dm-delay): performance measurement, initial optimization, hot-sector promotion, data integrity while sectors move |
| `test_plugin.sh` | netlink plugin path with the blackhole plugin: register, size, I/O across file + plugin device, clean error when the plugin is gone |

Requirements: `fio`, `dmsetup` (dm-delay), `bc`, `e2fsprogs`, a built backend (`backend/tdisk`).
All fake disks live in `$TD_TEST_DIR` (default `/tmp/tdisk-tests`) and are removed afterwards.
