/* SPDX-License-Identifier: MIT
 *
 * Private interface between a user mode Adreno driver and the small Windows
 * kernel driver. One GPU, one ring, one GPU address space for everybody.
 * Seqnos count ring submissions of all processes, 32 bit, wrapping.
 */
#ifndef AHLOGPU_IOCTL_H
#define AHLOGPU_IOCTL_H

#define AHLOGPU_DEVICE_PATH "\\\\.\\AhloGpu"
#define AHLOGPU_ABI_VERSION 1u

#define AHLOGPU_CTL(n) CTL_CODE(0x8000u + 0x613u, 0x800u + (n), METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_AHLOGPU_INFO   AHLOGPU_CTL(0) /* out: ahlogpu_info */
#define IOCTL_AHLOGPU_ALLOC  AHLOGPU_CTL(1) /* in/out: ahlogpu_alloc */
#define IOCTL_AHLOGPU_FREE   AHLOGPU_CTL(2) /* in: ahlogpu_free */
#define IOCTL_AHLOGPU_SUBMIT AHLOGPU_CTL(3) /* in: ahlogpu_submit + IBs, out: ahlogpu_submit */
#define IOCTL_AHLOGPU_WAIT   AHLOGPU_CTL(4) /* in: ahlogpu_wait; pends, STATUS_IO_TIMEOUT if too late */
#define IOCTL_AHLOGPU_STATUS AHLOGPU_CTL(5) /* out: ahlogpu_status */
/* 6 is the log */
#define IOCTL_AHLOGPU_IMPORT AHLOGPU_CTL(7) /* in/out: ahlogpu_import */

struct ahlogpu_info {
   uint32_t abi_version;
   uint32_t chip_id;          /* 0x06010300 */
   uint32_t gmem_size;
   uint32_t highest_bank_bit; /* must match what the driver programs */
   uint32_t ubwc_swizzle;
   uint32_t macrotile_mode;
   uint64_t gmem_base;        /* UCHE_GMEM_RANGE_MIN */
   uint64_t uche_trap_base;
   uint64_t va_start;
   uint64_t va_size;
   uint32_t io_coherent;      /* 1: GPU snoops CPU caches for WRITEBACK BOs */
   uint32_t pad;
};

#define AHLOGPU_BO_WRITEBACK 1u /* cached and snooped; otherwise write combined */
#define AHLOGPU_BO_GPU_RO    2u
#define AHLOGPU_BO_LOW4G     4u /* GPU address range does not cross a 4 GiB line */

struct ahlogpu_alloc {
   uint64_t size;
   uint64_t align;
   uint32_t flags;
   uint32_t handle;           /* out, small dense integers starting at 1 */
   uint64_t iova;             /* out */
   uint64_t cpu;              /* out, address in the calling process */
};

/* Memory that the program has already, without cache (write combined). Pages of
 * the system stay locked until FREE, which waits for the GPU here. The video
 * memory of the display driver is only looked up. */
#define AHLOGPU_IMPORT_VIDEO 1u /* must be video memory. Without it: must not */
struct ahlogpu_import {
   uint64_t cpu;              /* page aligned */
   uint64_t size;
   uint32_t flags;
   uint32_t handle;           /* out */
   uint64_t iova;             /* out */
};

struct ahlogpu_free {
   uint32_t handle;           /* memory goes away once the GPU is done with it */
};

struct ahlogpu_ib {
   uint64_t iova;
   uint32_t size_dwords;
   uint32_t pad;
};

struct ahlogpu_submit {
   uint32_t ib_count;
   uint32_t seqno;            /* out */
   /* struct ahlogpu_ib ibs[ib_count] follow */
};

struct ahlogpu_wait {
   uint32_t seqno;
   uint32_t timeout_ms;       /* ~0u: forever */
};

struct ahlogpu_status {
   uint32_t retired_seqno;
   uint32_t fault_count;      /* hangs and SMMU faults since the driver started */
   uint64_t gpu_ticks;        /* CP_ALWAYS_ON_COUNTER, 19.2 MHz */
};

#endif
