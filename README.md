# tDisk

tDisk is a Linux kernel module for high-performance multi-tier storage.
It combines several disks, partitions or files into one block device
(`/dev/tdX`) and keeps the frequently used data on the fastest device,
fully automatic and transparent to the filesystem on top.

A typical setup: a small SSD plus a large HDD form one disk with
(almost) the capacity of both and (mostly) the speed of the SSD.

tDisk is about performance, not redundancy. If you need both, put it on
top of (or below) e.g. mdadm.

# Features

## Combining devices
Any number of devices (up to 254) can be added to a tDisk: block devices,
partitions, regular files or plugins (see below). The capacity of the
tDisk is the sum of all devices minus a small header and a configurable
cache reserve (default 10%).

The tDisk is split into blocks of a fixed size (the *blocksize*, chosen
when the tDisk is created). A mapping table stores for each logical block
on which device and at which physical position it currently lives. This
table is stored on every device, so a tDisk can be re-assembled from its
devices at any time, in any order.

## Automatic performance measurement
When a device is added, tDisk measures its read speed. Devices are ranked
by this measurement, not by the order in which they were added. (Timing of
every single request can be enabled with `MEASURE_PERFORMANCE` in
`kernel_module/include/tdisk/config.h`.)

## Sector swapping (hot data moves to fast devices)
tDisk counts how often every block is accessed. When the disk is idle, a
background thread moves the most used blocks to the fastest device and
less used ones to slower devices. Every device has a spare block which is
used as temporary storage while two blocks are swapped, and the mapping
table is updated after each step.

## Initial optimization (new data lands on fast devices)
On a fresh tDisk it doesn't matter where data is physically stored. So
when a block is written for the first time and it is mapped to a slow
device, tDisk simply remaps it to a free block on a faster device. New
data is therefore written at the speed of the fastest device right away,
without waiting for the background optimization.

## Cache reserve
tDisk keeps some free space on the fastest device (the cache reserve,
`percent_cache`). Rarely used blocks are moved down to slower devices
during idle time, so there is always fast free space for new writes.

## Plugins
Plugins are userspace programs that act like a device, so a plugin can be
anything that can store data. A plugin is a block device `/dev/ublkbN`
(ublk, Linux >= 6.0, module `ublk_drv`) and is added to a tDisk like any
other disk, by its name:

    sudo modprobe ublk_drv
    sudo backend/plugins/filedisk/filedisk myplugin /path/to/file &
    sudo backend/tdisk add_disk /dev/td0 myplugin

The plugin creates the symlink `/run/tdisk/plugins/<name>` to its block
device, which the backend uses to find it. Included plugins:
 - **blackhole**: discards writes and returns zeros. Useful to measure the
   overhead of the plugin path. The size can be given as argument, e.g.
   `./blackhole 68719476736` for 64 GiB.
 - **filedisk**: stores the data in a file, optionally with an artificial
   delay to simulate a slow device: `./filedisk <name> <file> [delay in us]`.
 - **dropbox**: stores the data in a Dropbox account. Combined with a local
   disk for the hot data (e.g. the filesystem metadata), this gave a usable
   tDisk with a capacity of 1 EB :-) The credentials and settings are read
   from `/etc/tdisk/dropbox.conf` (or the file given as argument), see
   `backend/plugins/dropbox/dropbox.conf.example`. The file must be readable
   by its owner only. Note: the plugin still uses the Dropbox API v1, which
   Dropbox has switched off, so it needs to be ported to the API v2 to work
   again.

For kernels without ublk, the old netlink interface is still there: build
the module with `make -C kernel_module TD_CONFIG=-DTD_NETLINK` and start the
plugins with `TDISK_PLUGIN_TRANSPORT=netlink`.

Note that the mapping table is kept in RAM (about 6 bytes per block, e.g.
6 MiB for 1 TiB with 1 MiB blocks), so choose the blocksize according to the
total size.

## Direct I/O
With the module parameter `direct_io=Y`, block devices are accessed without
their own page cache. The data is then cached only once (by the page cache
of the tDisk) and a write is on the device when the request is finished.
This is also needed for a meaningful `MEASURE_PERFORMANCE`, which otherwise
measures the page cache. It is off by default, because it is currently about
10 times slower: the requests are handled synchronously segment by segment,
and without the page cache of the devices nothing merges or reads ahead.
Files always use buffered I/O.

## Tuning
Module parameters in `/sys/module/tdisk/parameters/`:
 - `hysteresis` (default 4): sectors are only moved if their access counts
   differ by more than this value. Prevents moving data around because of
   small random differences.
 - `direct_io` (default N): see above. Used for devices added afterwards.
 - `features` (read only): the features the module was built with (see
   `kernel_module/include/tdisk/config.h`).

# Building

The kernel module was originally written for Linux 3.19 - 4.8 and has been
ported to current kernels (tested on Debian 13 with 6.12). Older kernels are
not tested anymore. Without plugins, tDisk only needs files and block
devices, so it doesn't depend on new kernel features. The userspace backend
and the plugins need:

    build-essential linux-headers-$(uname -r) libext2fs-dev libparted-dev
    libnl-3-dev libnl-genl-3-dev libcurl4-openssl-dev libjsoncpp-dev liburing-dev

Then run `make` in the root folder. It builds the kernel module and the
backend.

## Secure Boot
With Secure Boot the kernel only loads signed modules. `make` signs
`tdisk.ko` automatically if a key is found in `/var/lib/tdisk-signing`
(other keys: `make TD_SIGN_KEY=... TD_SIGN_CERT=...`). To create a key and
register it as Machine Owner Key (MOK), once per machine:

    sudo mkdir -p /var/lib/tdisk-signing
    sudo openssl req -new -x509 -newkey rsa:2048 -nodes -days 36500 -sha256 \
        -subj "/CN=tDisk module signing key/" \
        -keyout /var/lib/tdisk-signing/MOK.priv -outform DER -out /var/lib/tdisk-signing/MOK.der
    sudo chgrp -R "$(id -gn)" /var/lib/tdisk-signing
    sudo chmod 750 /var/lib/tdisk-signing; sudo chmod 640 /var/lib/tdisk-signing/MOK.priv
    sudo mokutil --import /var/lib/tdisk-signing/MOK.der   # asks for a one-time password

Then reboot. The "MOK Manager" appears on the console: choose "Enroll MOK",
"Continue", "Yes" and enter the password. The private key allows to load
modules into this kernel, so keep it readable for trusted users only.

# Usage

Load the module:

    sudo insmod kernel_module/tdisk.ko

This creates the control device `/dev/td-control`. Check `dmesg` if it
didn't load properly.

The following example combines a small and a big file into one tDisk:

    cd backend
    dd if=/dev/zero of=small-disk bs=1M count=10     # "fast" device, 10 MiB
    dd if=/dev/zero of=big-disk bs=1M count=1000     # "slow" device, 1 GiB
    sudo ./tdisk add 16384                           # new tDisk with 16 KiB blocks, prints e.g. /dev/td0
    sudo ./tdisk add_disk /dev/td0 small-disk
    sudo ./tdisk add_disk /dev/td0 big-disk

`/dev/td0` can now be used like any other disk:

    sudo mkfs.ext4 /dev/td0
    sudo mkdir /media/tdisk
    sudo mount /dev/td0 /media/tdisk

In a real setup you would use disks or partitions (e.g. `/dev/sdb`)
instead of files. **Attention: all data on a device is lost when it is
added to a tDisk for the first time!**

To take the tDisk apart, unmount it and run `sudo ./tdisk remove /dev/td0`.
Adding the same devices again later restores the tDisk with all its data.

By default the backend stores what you do in a config file (`tdisk.config`)
so the setup can be restored with `load_config_file`. Use
`--temporary=yes` to skip that. See `backend/example.config` for the format.

# Tests

`tests/` contains unit tests and integration tests (I/O integrity,
persistence, tiering with a fast and an artificially slowed down device,
plugins). They only use temporary files and loop devices:

    sudo tests/run_all.sh

See [tests/README.md](tests/README.md) for details and [benchmarks.md](benchmarks.md) for the results of the benchmark.

# Backend commands

Full list of commands and options of the userspace backend (`backend/tdisk`):

```
Usage: ./tdisk ([options]) [command] [command-arguments...]

The following options are available:
         --output-format=[text,json]
           Defines the output format. This can either be "text" or "json"
         --configfile=...
           The file where all configuration data should be read/written.
         --config-only=[no,yes]
           A flag whether the operations should be writte to config file only.
           If this flag is set to yes, nothing is done on the actual system
         --temporary=[no,yes]
           A flag whether the operations should only be done temporary. This
           means the actions are performed, but not stored to any config file.

The following commands are available:
         - get_tdisks
           Prints a list of all available tDisks
         - get_tdisk
           Prints details about the given tDisk. It needs the minornumber or
           path as argument
         - get_devices
           Prints all available devices which could be used for a tDisk.
         - create
           Creates a new tDisk. It needs the blocksize (e.g. 16386) and all
           the desired devices (in this order) as arguments. It is also possible
           possible to specify the minornumber: [minornumber] [blocksize] ...
         - add
           Adds a new tDisk to the system. It needs the blocksize (e.g. 16386)
           as argument. The next free minornumber is taken. It is also possible
           possible to specify the minornumber: [minornumber] [blocksize]
         - remove
           Removes the given tDisk from the system. It needs the minornumber or
           path as argument
         - add_disk
           Adds a new internal device to the tDisk. If it is a file path it is
           added as file. If not it is added as a plugin. It needs the tDisk
           minornumber/path and filename/pluginname as argument
         - remove_disk
           Removes the given internal device from the tDisk.  It needs the
           tDisk minornumber/path and device id as argument
         - get_max_sectors
           Gets the current maximum amount of sectors for the given tDisk. It
           needs the tDisk minornumber/path as argument
         - get_size_bytes
           Gets the size in bytes for the given tDisk. It needs the tDisk
           minornumber/path as argument
         - get_sector_index
           Gets information about the given sector index. It needs the tDisk
           minornumber/path and logical sector (0-max_sectors) as argument
         - get_all_sector_indices
           Returns infomration about all sector indices. It needs the tDisk
           minornumber/path as argument
         - clear_access_count
           Resets the access count of all sectors. It needs the tDisk
           minornumber/path as argument
         - get_internal_devices_count
           Gets the amount of internal devices for the given tDisk. It needs
           the tDisk minornumber/path as argument
         - get_device_info
           Gets device information of the device with the given id. It needs
           the tDisk minornumber/path and device id as argument
         - get_debug_info
           Gets debug information about the given tDisk. It needs the tDisk
           minornumber/path and an optional current debug id to get the next
           info
         - load_config_file
           Loads the given config file. It needs the path to the config file as
           argument
         - get_device_advice
           Returns a device on how to configure a given list of devices
           optimally. It needs all desired devices as agrument
         - get_files_at
           Returns all files which are located on the given disk at the given
           position. It needs the device, start and end bytes as argument
         - get_files_on_disk
           Returns all files which are located on the given internal device of
           the given tDisk. It needs the tDisk, and device index as argument
         - tdisk_post_create
           Runs the tDisk post create script which creates a filesystem,
           mounts it, creates a data folder (to hide lost+found) and prints
           the mount point. It needs the desired tDisk as argument
         - tdisk_pre_remove
           Runs the tDisk pre remove script which just unmounts the tDisk.
           It needs the desired tDisk as argument
         - performance_improvement
           Returns the performance improvement in percent of the tDisk and
           lists the top 20 files with the highest performance improvement.
           It needs the desired tDisk as argument
         - get_internal_device_usage
           Returns the dis usage in percent of the internal devices. It needs
           the desired tDisk as argument
```

# Contribution / Collaboration
If you want to contribute to this project please let me know - I am happy about every input!
