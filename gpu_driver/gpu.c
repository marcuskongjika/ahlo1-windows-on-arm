/* SPDX-License-Identifier: MPL-2.0
 * Ahlo 1 GPU driver core: takes the running GPU over from UEFI, page tables, command ring. The caller holds one lock around everything
 * except gp_retired and gp_done. The GPU stays on all the time: switching it off crashed the phone */
#include "gpu.h"

static uint32_t odd(uint32_t v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; return (0x9669 >> (v & 15)) & 1; }
static uint32_t pkt7(uint32_t op, uint32_t count) { return 0x70000000u | count | odd(count) << 15 | op << 16 | odd(op) << 23; }

static void put64(uint64_t *at, uint64_t v) { *(volatile uint64_t *)at = v; }

uint32_t gp_retired(void) { return *os_pool(GP_SEQ); }
int gp_done(uint32_t seq) { return (int32_t)(gp_retired() - seq) >= 0; }

/* Never touches the GPU before the power and clock bits say that it is on: a wrong access freezes the phone for good */
const char *gp_take(struct gp *g)
{
	volatile uint32_t *h = os_pool(GP_HAND);
	uint32_t sum = 0, v, a, b;

	if (h[G_MAGIC0] != GP_MAGIC0 || h[G_MAGIC1] != GP_MAGIC1)
		return "UEFI did not start the GPU";
	for (uint32_t i = 0; i < G_SUM; i++)
		sum += h[i] * (i + 1);
	if (sum != h[G_SUM] || h[G_VERSION] != 1 || h[G_SELF] != GP_HAND)
		return "the page from UEFI is damaged";
	if (h[G_EXIT] != GP_EXITED)
		return "UEFI did not finish its part";
	os_log("from UEFI: chip %08x wptr %u speed %u, at the exit cx %08x gx %08x core %08x smmu vote %08x, used %u times\r\n",
	       h[G_CHIP], h[G_WPTR], h[G_SPEED], h[G_EXIT_CX], h[G_EXIT_GX], h[G_EXIT_CORE], h[G_EXIT_VOTE], h[G_USED]);

	v = os_gcc(4);
	os_log("config bus %08x\r\n", v);
	if (!(v & 1) || (v & 0x80000000u))
		return "the GPU's config bus is off";
	v = os_rd(GP_CC(0x953C)); a = os_rd(GP_CC(0x905C)); b = os_rd(GP_CC(0x90A8));
	os_log("cx %08x gx %08x core %08x smmu vote %08x\r\n", v, a, b, os_rd(GP_CC(0x7000)));
	if (!(v & 0x80000000u) || !(a & 0x80000000u) || (b & 0x80000000u) || !(b & 1))
		return "the GPU is not on any more";
	if ((os_rd(GP_CC(0x7000)) & 0x80000001u) != 1)
		return "the GPU's memory wall is not on any more";

	a = os_rd(GP_REG(0x980)); os_delay(100); b = os_rd(GP_REG(0x980));
	if (b - a < 1000 || b - a > 200000)
		return "the GPU's clock does not run";
	v = os_rd(GP_BANK(0x20));
	os_log("ticks %u, wall smr %08x sctlr %08x table %08x tcr %08x\r\n", b - a, os_rd(GP_MMU(0x800)), os_rd(GP_BANK(0)), v, os_rd(GP_BANK(0x30)));
	if (os_rd(GP_MMU(0x800)) != 0x84000000u || !(os_rd(GP_BANK(0)) & 1) || v != GP_L1)
		return "the memory wall looks different";
	if (os_rd(GP_REG(0x800)) != GP_RING || (os_rd(GP_REG(0x802)) & 0x3F) != 12)
		return "the command ring looks different";
	v = os_rd(GP_REG(0x807));
	if (v >= GP_RING_DW || os_rd(GP_REG(0x806)) != v || (os_rd(GP_REG(0x210)) & ~1u))
		return "the GPU is not idle";

	g->wptr = v;
	g->seq = g->seen = h[G_USED] ? gp_retired() : 0;
	*os_pool(GP_SEQ) = g->seq;
	g->next = 0;
	g->used_pages = g->dead = g->faults = 0;
	for (uint32_t i = 0; i < GP_VA_PAGES / 32; i++)
		g->map[i] = 0;
	for (uint32_t i = 0; i < 1024; i++)
		g->l3[i] = 0;
	for (uint32_t i = 0; i < 2; i++) {
		uint64_t phys;

		g->l2[i] = os_table(&phys);
		if (!g->l2[i])
			return "no memory for page tables";
		os_dsb();
		os_pool(GP_L1)[2 * i + 1] = (uint32_t)(phys >> 32);
		os_dsb();
		os_pool(GP_L1)[2 * i] = (uint32_t)phys | GP_TABLE;
		os_dsb();
	}
	if (gp_flush(g))
		return "the memory wall does not flush";
	h[G_USED]++;
	return 0;
}

/* Before the page tables of this driver go away */
void gp_leave(struct gp *g)
{
	for (uint32_t i = 0; i < 4; i++)
		os_pool(GP_L1)[i] = 0;
	os_dsb();
	(void)gp_flush(g);
}

int gp_flush(struct gp *g)
{
	uint64_t start;

	os_dsb();
	os_wr(GP_BANK(0x618), 0);
	os_wr(GP_BANK(0x7F0), 0);
	os_dsb();
	for (start = os_us(); os_rd(GP_BANK(0x7F4)) & 1; )
		if (os_us() - start > 100000) {
			g->dead = 1;
			return -1;
		}
	return 0;
}

/* ---- addresses ---- */

static int taken(const struct gp *g, uint32_t p) { return g->map[p / 32] >> (p % 32) & 1; }

static uint32_t find(const struct gp *g, uint32_t from, uint32_t to, uint32_t pages, uint32_t align)
{
	uint32_t base = GP_VA_START >> 12;

	for (uint32_t p = from; ; ) {
		uint32_t n;

		p = ((p + base + align - 1) & ~(align - 1)) - base;
		if (p >= to || pages > GP_VA_PAGES - p)
			return ~0u;
		for (n = 0; n < pages && !taken(g, p + n); n++) {
			/* whole words at once */
			while (!((p + n) % 32) && pages - n > 32 && !g->map[(p + n) / 32])
				n += 32;
			if (taken(g, p + n))
				break;
		}
		if (n >= pages)
			return p;
		p += n + 1;
	}
}

uint32_t gp_va_alloc(struct gp *g, uint32_t pages, uint32_t align)
{
	uint32_t p;

	/* one empty page behind every piece, so running over the end is noticed */
	if (!pages || pages >= GP_VA_PAGES || !align || (align & (align - 1)) || align > GP_VA_PAGES)
		return 0;
	pages++;
	p = find(g, g->next, GP_VA_PAGES, pages, align);
	if (p == ~0u)
		p = find(g, 0, GP_VA_PAGES, pages, align);
	if (p == ~0u)
		return 0;
	for (uint32_t i = p; i < p + pages; i++)
		g->map[i / 32] |= 1u << (i % 32);
	g->next = p + pages < GP_VA_PAGES ? p + pages : 0;
	g->used_pages += pages;
	return GP_VA_START + (p << 12);
}

void gp_va_free(struct gp *g, uint32_t iova, uint32_t pages)
{
	uint32_t p = (iova - GP_VA_START) >> 12;

	pages++;
	for (uint32_t i = p; i < p + pages; i++)
		g->map[i / 32] &= ~(1u << (i % 32));
	g->used_pages -= pages;
}

int gp_map(struct gp *g, uint32_t iova, uint64_t page, int read_only)
{
	uint32_t block = iova >> 21, l3 = iova >> 12 & 511;

	if (iova < GP_VA_START || iova >= GP_VA_END || (page & 0xFFF) || page >> 36)
		return -1;
	if (!g->l3[block]) {
		uint64_t phys;

		g->l3[block] = os_table(&phys);
		if (!g->l3[block])
			return -1;
		os_dsb();
		put64(&g->l2[block >> 9][block & 511], phys | GP_TABLE);
	}
	put64(&g->l3[block][l3], page | (read_only ? GP_PTE_RO : GP_PTE_RW));
	return 0;
}

/* gp_flush afterwards, before the memory is given back */
void gp_unmap(struct gp *g, uint32_t iova, uint32_t pages)
{
	for (uint32_t i = 0; i < pages; i++, iova += 4096)
		if (g->l3[iova >> 21])
			put64(&g->l3[iova >> 21][iova >> 12 & 511], 0);
}

/* step 0: every page is the same one. Fails: nothing is behind the address any more */
int gp_move(struct gp *g, uint32_t iova, uint32_t pages, uint64_t phys, uint32_t step)
{
	int e;

	gp_unmap(g, iova, pages);
	e = gp_flush(g);
	for (uint32_t i = 0; !e && i < pages; i++)
		if (gp_map(g, iova + (i << 12), phys + (uint64_t)i * step, 0)) {
			gp_unmap(g, iova, i);
			e = gp_flush(g);
			return e ? e : -1;
		}
	os_dsb();
	return e;
}

/* ---- commands ---- */

/* Room for a job of so many words. One job never goes over the end of the ring: the rest is skipped. 0: w is where it starts */
static int room_for(struct gp *g, uint32_t need, uint32_t *at)
{
	volatile uint32_t *ring = os_pool(GP_RING);
	uint32_t w = g->wptr, room, rptr = os_rd(GP_REG(0x806));

	if (rptr >= GP_RING_DW) {
		g->dead = 1;
		return -2;
	}
	room = (rptr + GP_RING_DW - w - 1) % GP_RING_DW;
	if (w + need > GP_RING_DW - 1) {
		uint32_t rest = GP_RING_DW - w;

		if (room < rest + need)
			return 1;
		ring[w] = pkt7(0x10, rest - 1);
		for (uint32_t i = 1; i < rest; i++)
			ring[w + i] = 0;
		w = 0;
	} else if (room < need) {
		return 1;
	}
	*at = w;
	return 0;
}

/* The end of every job: write everything back, then the number */
static void finish(struct gp *g, uint32_t w, uint32_t *seq)
{
	volatile uint32_t *ring = os_pool(GP_RING);

	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x00E;
	ring[w++] = pkt7(0x46, 1); ring[w++] = 24;
	ring[w++] = pkt7(0x46, 1); ring[w++] = 25;
	ring[w++] = pkt7(0x46, 4); ring[w++] = 0x80000004u; ring[w++] = GP_SEQ; ring[w++] = 0; ring[w++] = g->seq + 1;
	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x100;
	os_dsb();
	if (gp_done(g->seq)) {		/* was idle: the hang check starts now */
		g->seen = g->seq;
		g->seen_us = os_us();
	}
	*seq = ++g->seq;
	g->wptr = w;
	os_wr(GP_REG(0x807), w);
	os_dsb();
}

/* What Mesa's Turnip writes at the start of a command list for this GPU: without it a copy depends on what ran before */
static const uint32_t setup[][2] = {
	{ 0x9804, 0xF }, { 0x9805, 0 }, { 0xA0F8, 0 }, { 0xB600, 0 }, { 0x8600, 0 }, { 0xAE03, 0 }, { 0xAE00, 0 }, { 0xBE04, 0 }, { 0x9600, 0 },
	{ 0x0E12, 0x10000000 }, { 0x8E01, 1 }, { 0x8E04, 0x04100000 }, { 0xAE04, 0 }, { 0xAE0F, 0x3F }, { 0xB605, 0x44 }, { 0xBE00, 0x80 }, { 0xBE01, 0 },
	{ 0xAB20, 0 }, { 0xB182, 0 }, { 0xBB11, 0 }, { 0xA9A8, 0 }, { 0xAB00, 5 }, { 0x8E07, 0x01000001 },
};
#define COPY_WORDS 200u
#define COPY_WIDE  4096u	/* pixels */

static uint32_t reg(volatile uint32_t *ring, uint32_t w, uint32_t r, const uint32_t *v, uint32_t n)
{
	ring[w++] = 0x40000000u | n | odd(n) << 7 | r << 8 | odd(r) << 27;
	for (uint32_t i = 0; i < n; i++)
		ring[w++] = v[i];
	return w;
}

/* The 2D engine: both sides are one plain picture, 4 bytes per pixel */
static uint32_t blit(volatile uint32_t *ring, uint32_t w, uint32_t to, uint32_t from, uint32_t width, uint32_t height)
{
	const uint32_t pitch = COPY_WIDE * 4 / 64;
	const uint32_t where[] = { 0, (width - 1) | (height - 1) << 16 }, part[] = { 0, (width - 1) << 8, 0, (height - 1) << 8 };
	const uint32_t src[] = { 0x00500030, width | height << 15, from, 0, pitch << 9 }, dst[] = { 0x30, to, 0, pitch }, none[] = { 0, 0, 0 };

	w = reg(ring, w, 0x8405, where, 2);
	w = reg(ring, w, 0x8401, part, 4);
	w = reg(ring, w, 0xB4C0, src, 5);
	w = reg(ring, w, 0xB4CA, none, 3);
	w = reg(ring, w, 0x8C17, dst, 4);
	w = reg(ring, w, 0x8C20, none, 3);
	ring[w++] = pkt7(0x2C, 1); ring[w++] = 3;
	return w;
}

/* Copies a block. Both addresses must be multiples of 64 */
int gp_copy(struct gp *g, uint32_t to, uint32_t from, uint32_t dwords, uint32_t *seq)
{
	static const uint32_t start[][2] = { { 0x8C01, 0 }, { 0x8C00, 0x00F03000 }, { 0x8400, 0x00F03000 }, { 0xACC0, 0x0000F180 } };
	volatile uint32_t *ring = os_pool(GP_RING);
	uint32_t w = 0, rows = dwords / COPY_WIDE, rest = dwords % COPY_WIDE, all = 0xFFFFF;
	int e;

	if (g->dead)
		return -2;
	if (!dwords || rows > 16384 || ((to | from) & 63) || to < GP_VA_START || from < GP_VA_START || to + 4ull * dwords > GP_VA_END || from + 4ull * dwords > GP_VA_END)
		return -1;
	e = room_for(g, COPY_WORDS, &w);
	if (e)
		return e;
	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x101;
	ring[w++] = pkt7(0x46, 1); ring[w++] = 0x31;
	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x00D;
	w = reg(ring, w, 0xBB08, &all, 1);
	ring[w++] = pkt7(0x26, 0);
	for (uint32_t i = 0; i < sizeof setup / sizeof *setup; i++)
		w = reg(ring, w, setup[i][0], &setup[i][1], 1);
	ring[w++] = pkt7(0x43, 3); ring[w++] = 0x00040000; ring[w++] = 0; ring[w++] = 0;	/* nothing left from the job before */
	for (uint32_t i = 0; i < sizeof start / sizeof *start; i++)
		w = reg(ring, w, start[i][0], &start[i][1], 1);
	if (rows)
		w = blit(ring, w, to, from, COPY_WIDE, rows);
	if (rows && rest)
		ring[w++] = pkt7(0x26, 0);
	if (rest)
		w = blit(ring, w, to + 4 * rows * COPY_WIDE, from + 4 * rows * COPY_WIDE, rest, 1);
	for (uint32_t ev = 0x1D; ev >= 0x1C; ev--) {	/* out of the colour cache */
		ring[w++] = pkt7(0x46, 4); ring[w++] = ev; ring[w++] = GP_FENCE + 0x80; ring[w++] = 0; ring[w++] = 0;
	}
	ring[w++] = pkt7(0x26, 0);
	finish(g, w, seq);
	return 0;
}

int gp_submit(struct gp *g, const struct gp_ib *ibs, uint32_t count, uint32_t *seq)
{
	volatile uint32_t *ring = os_pool(GP_RING);
	uint32_t need = 32 + 4 * count, w = 0;
	int e;

	if (g->dead)
		return -2;
	if (!count || count > GP_MAX_IBS)
		return -1;
	for (uint32_t i = 0; i < count; i++) {
		uint64_t end = ibs[i].iova + 4ull * ibs[i].dwords;

		if (!ibs[i].dwords || ibs[i].dwords > 0xFFFFF || (ibs[i].iova & 3) || ibs[i].iova < GP_VA_START || ibs[i].iova >= GP_VA_END || end > GP_VA_END)
			return -1;
	}
	e = room_for(g, need, &w);
	if (e)
		return e;

	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x101;
	ring[w++] = pkt7(0x46, 1); ring[w++] = 0x31;	/* forget what the caches know */
	ring[w++] = pkt7(0x65, 1); ring[w++] = 0x00D;
	for (uint32_t i = 0; i < count; i++) {
		ring[w++] = pkt7(0x3F, 3);
		ring[w++] = (uint32_t)ibs[i].iova;
		ring[w++] = 0;
		ring[w++] = ibs[i].dwords;
	}
	finish(g, w, seq);
	return 0;
}

int gp_health(struct gp *g)
{
	uint32_t fsr, done = gp_retired();

	if (g->dead)
		return -1;
	fsr = os_rd(GP_BANK(0x58)) & 0xC00001FEu;	/* bits 9 and 10 only name the format */
	if (fsr) {
		g->faults++;
		if (g->faults <= 8)
			os_log("GPU used a wrong address: fsr %08x address %08x%08x why %08x, job %u of %u\r\n", fsr, os_rd(GP_BANK(0x64)), os_rd(GP_BANK(0x60)), os_rd(GP_BANK(0x68)), done, g->seq);
		os_wr(GP_BANK(0x58), fsr);
	}
	if (done != g->seen || done == g->seq) {
		g->seen = done;
		g->seen_us = os_us();
	} else if (os_us() - g->seen_us > 3000000) {
		g->dead = 1;
		g->faults++;
		os_log("GPU HANGS in job %u of %u: rptr %u wptr %u status %08x int %08x hw fault %08x cp int %08x protect %08x ib1 %08x%08x left %u ib2 %08x%08x left %u\r\n", done + 1, g->seq,
		       os_rd(GP_REG(0x806)), os_rd(GP_REG(0x807)), os_rd(GP_REG(0x210)), os_rd(GP_REG(0x201)), os_rd(GP_REG(0x821)), os_rd(GP_REG(0x823)), os_rd(GP_REG(0x824)),
		       os_rd(GP_REG(0x929)), os_rd(GP_REG(0x928)), os_rd(GP_REG(0x92A)), os_rd(GP_REG(0x92C)), os_rd(GP_REG(0x92B)), os_rd(GP_REG(0x92D)));
		return -1;
	}
	return 0;
}
