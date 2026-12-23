/**
  *
  * tDisk Driver
  * All kernel headers which are used by the driver.
  *
  * The driver is built with many additional warnings (see Makefile). The
  * kernel headers themselves are not written for these warnings, so they
  * are suppressed for this file and the headers it includes, but only here:
  * the code of the driver (including its own headers) gets all warnings.
  *
 **/

#ifndef TDISK_KERNEL_HEADERS_H
#define TDISK_KERNEL_HEADERS_H

#pragma GCC system_header

#include <linux/version.h>
#include <linux/types.h>

#include <linux/aio.h>
#include <linux/atomic.h>
#include <linux/bio.h>
#include <linux/bitops.h>
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/cdrom.h>
#include <linux/compat.h>
#include <linux/completion.h>
#include <linux/crc32.h>
#include <linux/delay.h>
#include <linux/falloc.h>
#include <linux/file.h>
#include <linux/freezer.h>
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/list.h>
#include <linux/math64.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pagemap.h>
#include <linux/random.h>
#include <linux/sched/mm.h>
#include <linux/semaphore.h>
#include <linux/sort.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/timekeeping.h>
#include <linux/timer.h>
#include <linux/timex.h>
#include <linux/uio.h>
#include <linux/vmalloc.h>

#include <tdisk/config.h>

#ifdef USE_NETLINK
#include <linux/genetlink.h>
#include <linux/skbuff.h>
#include <net/genetlink.h>
#include <net/net_namespace.h>
#include <net/sock.h>
#endif //USE_NETLINK

#endif //TDISK_KERNEL_HEADERS_H
