/**
  *
  * tDisk Driver
  * @author Thomas Sparber (2015-2016)
  *
  * This file contains configuration options for the tDisk driver.
  *
  * Every option has a default which can be changed here. For testing,
  * each option can also be overridden at build time without editing this
  * file, e.g.:
  *     make -C kernel_module TD_CONFIG="-DTD_NO_MOVE_SECTORS -DTD_ASYNC_OPERATIONS"
  * TD_NO_<OPTION> disables an option which is enabled by default,
  * TD_<OPTION> enables an option which is disabled by default.
  *
 **/

#ifndef CONFIG_H
#define CONFIG_H

/**
  * Defines whether the kernel should use netlink. The netlink plugin
  * interface depends on it. It is disabled by default: plugins are ublk
  * block devices now (see backend/plugins), which are added like any other
  * block device. The netlink interface is kept for kernels without ublk
  * (< 6.0), enable it with TD_NETLINK.
 **/
#if defined(TD_NETLINK) && !defined(TD_NO_NETLINK)
#define USE_NETLINK
#endif

/**
  * Defines whether plugin support should be enabled
  * Netlink support is required for this
 **/
#if defined(USE_NETLINK) && !defined(TD_NO_PLUGINS)
#define USE_PLUGINS
#endif //USE_NETLINK

/**
  * Defines whether the driver should be able to use
  * files or block devices as internal devices
 **/
#ifndef TD_NO_FILES
#define USE_FILES
#endif

/**
  * Defines whether automatic sector movement should be enabled
 **/
#ifndef TD_NO_MOVE_SECTORS
#define MOVE_SECTORS
#endif

/**
  * Defines whether automatic reset of sector access count should
  * be enabled. When the access count of a sector reaches its maximum,
  * all access counts are halved. Without this option the access counts
  * saturate at their maximum.
 **/
#ifndef TD_NO_AUTO_RESET_ACCESS_COUNT
#define AUTO_RESET_ACCESS_COUNT
#endif

/**
  * Defines whether the performance of the devices should be measured
  * for every single request
 **/
#ifdef TD_MEASURE_PERFORMANCE
#define MEASURE_PERFORMANCE
#endif

/**
  * Defines whether the performance of a device should be measured
  * (by reading from it) when it is added
 **/
#ifndef TD_NO_MEASURE_PING_PERFORMANCE
#define MEASURE_PING_PERFORMANCE
#endif

/**
  * Defines whether the driver should already try to optimize operations
  * when they are performed. This is possible for sectors which are
  * not yet used
 **/
#ifndef TD_NO_INITIAL_OPTIMIZATION
#define USE_INITIAL_OPTIMIZATION
#endif

/**
  * Defines whether parity is supported (see tdisk_parity.h). Without it
  * a tDisk always has P = 0 and disks which use parity are rejected.
 **/
#ifndef TD_NO_PARITY
#define USE_PARITY
#endif

/**
  * Defines whether the file operations of a request are submitted
  * asynchronously. This only makes a difference for internal devices
  * which support asynchronous I/O (e.g. files opened with O_DIRECT)
 **/
#ifdef TD_ASYNC_OPERATIONS
#define ASYNC_OPERATIONS
#endif

#endif //CONFIG_H
