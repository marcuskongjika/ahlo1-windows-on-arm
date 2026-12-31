/* SPDX-License-Identifier: MPL-2.0
 * Ahlo 1 GPU: what UEFI leaves in memory, and the part of the driver that does not depend on Windows */
#ifndef AHLO_GPU_H
#define AHLO_GPU_H
#include <stdint.h>

/* 2 MB of reserved memory without cache, in front of the Wi-Fi pool. The GPU sees it from GP_RING on, at the same address */
#define GP_POOL       0x83800000u
#define GP_POOL_SIZE  0x00200000u
#define GP_L1         0x83800000u	/* page tables: 4 entries of 1 GB */
#define GP_L2         0x83801000u	/* the GB of this pool */
#define GP_L3         0x83802000u	/* the 2 MB of this pool */
#define GP_HAND       0x83803000u	/* left by UEFI */
#define GP_META       0x83804000u	/* only during the start */
#define GP_RING       0x83810000u
#define GP_RING_DW    8192u
#define GP_SQE        0x83820000u
#define GP_SQE_SIZE   0x00010000u
#define GP_FENCE      0x83830000u	/* +0 test, +0x40 start, +0x100 last finished job */
#define GP_SEQ        (GP_FENCE + 0x100u)
#define GP_PIC        0x83900000u	/* 256 x 256 test picture */

#define GP_MAGIC0     0x4F4C4841u
#define GP_MAGIC1     0x55504741u
#define GP_EXITED     0x54495845u
enum { G_MAGIC0, G_MAGIC1, G_VERSION, G_SELF, G_CHIP, G_WPTR, G_SPEED, G_SUM, G_USED, G_EXIT, G_EXIT_CX, G_EXIT_GX, G_EXIT_CORE, G_EXIT_VOTE, G_WORDS };

/* registers */
#define GP_GPU        0x03D00000u
#define GP_GPU_SIZE   0x000B0000u	/* GPU, GPUCC at +0x90000, its SMMU at +0xA0000 */
#define GP_GCC        0x00181000u
#define GP_REG(r)     (4u * (r))
#define GP_CC(o)      (0x90000u + (o))
#define GP_MMU(o)     (0xA0000u + (o))
#define GP_BANK(o)    (0xA8000u + (o))

/* page table entries: no cache, outer shareable, not global, user access, used */
#define GP_PTE_RW     0xE43u
#define GP_PTE_RO     0xEC3u
#define GP_TABLE      3u

/* GPU addresses for programs. Below: GMEM at 1 MB. Above: the pool */
#define GP_VA_START   0x10000000u
#define GP_VA_END     0x80000000u
#define GP_VA_PAGES   ((GP_VA_END - GP_VA_START) >> 12)
#define GP_MAX_IBS    512u	/* per job, so that a job always fits into the ring */

struct gp_ib { uint64_t iova; uint32_t dwords, pad; };

struct gp {
	uint32_t wptr, seq;		/* last submitted */
	uint32_t next;			/* where the search for free addresses starts */
	uint32_t used_pages;
	uint32_t dead;			/* the GPU does not answer any more */
	uint32_t faults;
	uint32_t seen;			/* for the hang check */
	uint64_t seen_us;
	uint64_t *l2[2];
	uint64_t *l3[1024];
	uint32_t map[GP_VA_PAGES / 32];
};

/* from the system */
uint32_t os_rd(uint32_t offset);			/* GP_GPU + offset */
void     os_wr(uint32_t offset, uint32_t value);
uint32_t os_gcc(uint32_t offset);			/* GP_GCC + offset */
volatile uint32_t *os_pool(uint32_t address);
uint64_t *os_table(uint64_t *phys);			/* 4 KB without cache, filled with zero, lives until the driver goes */
void     os_dsb(void);
uint64_t os_us(void);
void     os_delay(uint32_t us);
void     os_log(const char *format, ...);

const char *gp_take(struct gp *g);
void     gp_leave(struct gp *g);
uint32_t gp_va_alloc(struct gp *g, uint32_t pages, uint32_t align);	/* address, 0 = none */
void     gp_va_free(struct gp *g, uint32_t iova, uint32_t pages);
int      gp_map(struct gp *g, uint32_t iova, uint64_t page, int read_only);
void     gp_unmap(struct gp *g, uint32_t iova, uint32_t pages);
int      gp_flush(struct gp *g);
int      gp_move(struct gp *g, uint32_t iova, uint32_t pages, uint64_t phys, uint32_t step);	/* other memory behind an address, the GPU must be done with it */
int      gp_copy(struct gp *g, uint32_t to, uint32_t from, uint32_t dwords, uint32_t *seq);	/* same results as gp_submit */
int      gp_submit(struct gp *g, const struct gp_ib *ibs, uint32_t count, uint32_t *seq);	/* 0 ok, 1 ring full, -1 refused, -2 dead */
uint32_t gp_retired(void);
int      gp_done(uint32_t seq);
int      gp_health(struct gp *g);			/* call now and then while jobs are waiting, 0 = fine */
#endif
