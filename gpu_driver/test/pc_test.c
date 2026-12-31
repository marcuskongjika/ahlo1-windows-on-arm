/* SPDX-License-Identifier: MPL-2.0 */
/* gpu.c against a pretend GPU that walks the page tables itself. usage: t SEED */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "gpu.h"
static uint32_t *pool, reg[0x40000/4], cc[0x10000/4], mm[0x10000/4], a2d[0x10000]; static uint64_t now; static int bad, tables, notable, frozen, on = 1, flushes, lazy;
static uint64_t tab_phys[1100]; static uint64_t *tab_va[1100];
#define ERR(...) do { bad++; if (bad < 20) { printf("BAD: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
struct pg { uint64_t phys; uint32_t *va; }; static struct pg *ram; static uint32_t nram;
volatile uint32_t *os_pool(uint32_t a) { if (a < GP_POOL || a >= GP_POOL + GP_POOL_SIZE) { ERR("pool %x", a); exit(1); } return pool + (a - GP_POOL) / 4; }
static uint64_t *tab(uint64_t p) { for (int i = 0; i < tables; i++) if (tab_phys[i] == p) return tab_va[i]; if (p >= GP_POOL && p < GP_POOL + 0x3000) return (uint64_t *)(pool + (p - GP_POOL) / 4); return 0; }
/* TLB: remembers translations until the flush, as the real one may */
static struct { uint32_t va; uint64_t pte; } tlb[4096]; static int ntlb;
static uint32_t *walk(uint64_t va, int write) {
	uint64_t *l1 = tab(mm[0x8020 / 4]), e = 0, *t; if (!l1 || va >> 32) return 0;
	for (int i = 0; i < ntlb; i++) if (tlb[i].va == va >> 12) e = tlb[i].pte;
	if (!e) { e = l1[va >> 30]; if ((e & 3) != 3 || !(t = tab(e & 0xFFFFFF000))) return 0; e = t[va >> 21 & 511]; if ((e & 3) != 3 || !(t = tab(e & 0xFFFFFF000))) return 0; e = t[va >> 12 & 511]; if ((e & 3) != 3) return 0; if (ntlb < 4096) { tlb[ntlb].va = va >> 12; tlb[ntlb++].pte = e; } }
	if (write && (e & 0x80)) return 0; if ((e & 0xF7F) != 0xE43) ERR("entry %lx", (long)e);
	uint64_t p = e & 0xFFFFFF000; if (p >= GP_POOL && p < GP_POOL + GP_POOL_SIZE) return pool + (p - GP_POOL + (va & 0xFFC)) / 4;
	for (uint32_t i = 0; i < nram; i++) if (ram[i].phys == p) { if (!ram[i].va) { ERR("GPU touches freed memory"); return 0; } return ram[i].va + (va & 0xFFC) / 4; }
	ERR("GPU touches foreign memory %lx", (long)p); return 0; }
static void fault(uint64_t va) { mm[0x8058 / 4] = 0x402; mm[0x8060 / 4] = va; }
static int run(uint64_t at, uint32_t n, int depth);
static int par(uint32_t v) { return __builtin_parity(v) ^ 1; }
static int op7(uint32_t op, uint32_t n, uint32_t *p, int depth) {
	uint32_t *t; switch (op) { case 0x10: case 0x65: case 0x26: case 0x12: return 0;
	case 0x3F: if (depth || n != 3) ERR("nested list"); return run(p[0] | (uint64_t)p[1] << 32, p[2], 1);
	case 0x3D: t = walk(p[0], 1); if (!t) { fault(p[0]); return 0; } *t = p[2]; return 0;
	case 0x46: if (n == 4) { t = walk(p[1], 1); if (!t) fault(p[1]); else *t = p[3]; } return 0;
	case 0x2C: { uint32_t tl = a2d[0x8405], br = a2d[0x8406], c = a2d[0x8C2F] << 24 | a2d[0x8C2C] << 16 | a2d[0x8C2D] << 8 | a2d[0x8C2E];
		for (uint32_t y = tl >> 16; y <= br >> 16; y++) for (uint32_t x = tl & 0xFFFF; x <= (br & 0xFFFF); x++) { uint32_t a = a2d[0x8C18] + y * a2d[0x8C1A] * 64 + 4 * x; if (!(t = walk(a, 1))) { fault(a); return 0; } *t = c; } return 0; }
	case 0x7E: return 1; }	/* the test's own "hang here" */
	ERR("op %x", op); return 1; }
static int run(uint64_t at, uint32_t n, int depth) {
	for (uint32_t i = 0; i < n; ) { uint32_t h, p[16], *t = walk(at + 4 * i, 0), c; if (!t) { fault(at + 4 * i); return 1; } h = *t; i++;
		if (h >> 28 == 4) { t = walk(at + 4 * i++, 0); if (!t) return 1; if (((h >> 27) & 1) != (uint32_t)par((h >> 8) & 0x3FFFF)) ERR("parity"); a2d[(h >> 8) & 0xFFFF] = *t; continue; }
		if (h >> 28 != 7 || ((h >> 15) & 1) != (uint32_t)par(h & 0x3FFF) || ((h >> 23) & 1) != (uint32_t)par((h >> 16) & 0x7F)) { ERR("packet %08x at %lx", h, (long)(at + 4 * i)); return 1; }
		c = h & 0x3FFF; if (i + c > n && depth) ERR("list too short"); for (uint32_t k = 0; k < c && k < 16; k++) { t = walk(at + 4 * (i + k), 0); p[k] = t ? *t : 0; } i += c;
		if (op7((h >> 16) & 0x7F, c, p, depth)) return 1; } return 0; }
static void gpu(void) { while (!frozen && reg[0x806] != reg[0x807]) { uint32_t r = reg[0x806], h = pool[(GP_RING - GP_POOL) / 4 + r], n = 1 + (h & 0x3FFF); if (r + n > GP_RING_DW) { ERR("packet over the end of the ring"); frozen = 1; return; } if (run(GP_RING + 4 * r, n, 0)) { frozen = 1; return; } reg[0x806] = (r + n) % GP_RING_DW; if (lazy && rand() % 3 == 0) return; } }
uint32_t os_gcc(uint32_t o) { now++; return o == 4 ? (on ? 1 : 0x80000000u) : 0; }
uint32_t os_rd(uint32_t o) { now++; if (!on) { ERR("GPU touched while off"); exit(1); } if (o < 0x40000) { if (!(cc[0x905C / 4] >> 31)) { ERR("GPU without power"); exit(1); } gpu(); return o == 4 * 0x980 ? (uint32_t)(now * 192 / 10) : o == 4 * 0x210 ? (frozen ? 3 : 1) : reg[o / 4]; } if (o < 0xA0000) return cc[(o - 0x90000) / 4]; if (!(cc[0x7000 / 4] & 1)) { ERR("SMMU without vote"); exit(1); } return mm[(o - 0xA0000) / 4]; }
void os_wr(uint32_t o, uint32_t v) { now++; if (o == 4 * 0x807) { if (v >= GP_RING_DW) ERR("wptr"); reg[0x807] = v; if (!lazy) gpu(); return; } if (o == GP_BANK(0x618)) { ntlb = 0; flushes++; return; } if (o == GP_BANK(0x7F0)) return; if (o == GP_BANK(0x58)) { mm[0x8058 / 4] &= ~v | 0x400; return; } ERR("write %x", o); }
uint64_t *os_table(uint64_t *p) { if (notable) return 0; tab_va[tables] = calloc(1, 4096); *p = tab_phys[tables] = 0x880000000ull + 0x1000ull * tables; return tab_va[tables++]; }
void os_dsb(void) {} uint64_t os_us(void) { return now += 2; } void os_delay(uint32_t u) { now += u; }
static int loud; void os_log(const char *f, ...) { va_list a; if (!loud) return; va_start(a, f); vprintf(f, a); va_end(a); }
static struct gp g;
static void uefi(void) { volatile uint32_t *h = os_pool(GP_HAND); uint32_t s = 0; memset(pool, 0, GP_POOL_SIZE); memset(cc, 0, sizeof cc); memset(reg, 0, sizeof reg); memset(mm, 0, sizeof mm); frozen = 0; ntlb = 0; tables = 0; notable = 0; on = 1; lazy = 0;
	uint64_t *l1 = tab(GP_L1), *l2 = tab(GP_L2), *l3 = tab(GP_L3); l1[2] = GP_L2 | 3; l2[GP_POOL >> 21 & 511] = GP_L3 | 3; for (uint32_t i = 16; i < 512; i++) l3[i] = (GP_POOL + 4096 * i) | 0xE43;
	cc[0x953C / 4] = cc[0x905C / 4] = 0x80000000u; cc[0x90A8 / 4] = 1; cc[0x7000 / 4] = 1; mm[0x800 / 4] = 0x84000000; mm[0x8000 / 4] = 0x127; mm[0x8020 / 4] = GP_L1; mm[0x8058 / 4] = 0x400; reg[0x800] = GP_RING; reg[0x802] = 0x0800020C; reg[0x806] = reg[0x807] = 2900;
	h[G_MAGIC0] = GP_MAGIC0; h[G_MAGIC1] = GP_MAGIC1; h[G_VERSION] = 1; h[G_SELF] = GP_HAND; h[G_CHIP] = 0x06010300; h[G_WPTR] = 2900; for (uint32_t i = 0; i < G_SUM; i++) s += h[i] * (i + 1); h[G_SUM] = s; h[G_EXIT] = GP_EXITED; }
struct bo { uint32_t iova, pages, first, seq; };
static int get(struct bo *b, uint32_t pages, uint32_t align, int ro) { b->iova = gp_va_alloc(&g, pages, align); if (!b->iova) return 0; if (b->iova & (align * 4096 - 1) || b->iova < GP_VA_START || b->iova + 4096ull * pages > GP_VA_END) ERR("address %x", b->iova); b->pages = pages; b->first = nram; b->seq = 0;
	for (uint32_t i = 0; i < pages; i++) { ram[nram].phys = 0x900000000ull + 0x1000ull * ((nram * 7919u) % 1000003u); ram[nram].va = malloc(4096); memset(ram[nram].va, 0x5A, 4096); if (gp_map(&g, b->iova + 4096 * i, ram[nram].phys, ro)) ERR("map"); nram++; } return 1; }
static uint32_t *at(struct bo *b, uint32_t off) { return ram[b->first + off / 4096].va + (off & 4095) / 4; }
static void put(struct bo *b) { gp_unmap(&g, b->iova, b->pages); if (gp_flush(&g)) ERR("flush"); gp_va_free(&g, b->iova, b->pages); for (uint32_t i = 0; i < b->pages; i++) { free(ram[b->first + i].va); ram[b->first + i].va = 0; } b->iova = 0; }
static uint32_t w7(uint32_t op, uint32_t n) { return 0x70000000 | n | par(n) << 15 | op << 16 | par(op) << 23; }
static void refuse(const char *what) { const char *r = gp_take(&g); printf("%-26s -> %s\n", what, r ? r : "TAKEN"); if (!r) bad++; }
int main(int c, char **v) { srand(c > 1 ? atoi(v[1]) : 1); pool = malloc(GP_POOL_SIZE); ram = calloc(3000000, sizeof *ram); uint32_t seq, jobs = 0, full = 0; struct bo B[200] = { 0 }; const char *r;
	uefi(); loud = 1; r = gp_take(&g); loud = 0; if (r) { printf("take: %s\n", r); return 1; }
	for (int round = 0; round < 6000; round++) { struct bo *b = &B[rand() % 200]; if (b->iova) { if (gp_done(b->seq)) put(b); else gpu(); continue; }
		if (round == 3000) lazy = 1;
		if (!get(b, 1 + (rand() % 20 ? rand() % 8 : rand() % 300), 1u << rand() % 6, 0)) { ERR("no address"); break; }
		uint32_t lists = 1 + (rand() % 10 ? rand() % 6 : rand() % 512), n = 0; static struct gp_ib ib[512]; uint32_t want = rand();
		uint32_t *p = at(b, 0); p[n++] = w7(0x3D, 3); p[n++] = b->iova + 4096 * (b->pages - 1) + 2048; p[n++] = 0; p[n++] = want; for (uint32_t i = 0; i < lists; i++) ib[i] = (struct gp_ib){ b->iova, 4, 0 };
		int e; while ((e = gp_submit(&g, ib, lists, &seq)) == 1) { full++; gpu(); if (gp_health(&g)) { ERR("hang?"); break; } } if (e) { ERR("submit %d", e); break; } b->seq = seq; jobs++;
		if (!lazy && (!gp_done(seq) || *at(b, 4096 * (b->pages - 1) + 2048) != want)) { ERR("result of job %u", seq); break; } }
	lazy = 0; gpu(); if (!gp_done(g.seq) || g.dead || g.faults) ERR("end: done %u of %u, dead %u, faults %u", gp_retired(), g.seq, g.dead, g.faults); for (int i = 0; i < 200; i++) if (B[i].iova) put(&B[i]);
	if (g.used_pages) ERR("%u addresses lost", g.used_pages); printf("%u jobs, ring full %u times, %d tables, %d flushes\n", jobs, full, tables, flushes);
	/* the memory behind an address moves: the GPU must not use what it remembers, and the old place must stay as it was */
	for (int round = 0; round < 300; round++) { struct bo job, old; uint32_t pages = 1 + rand() % 40, first = nram, n = 0, page = rand() % pages, was = rand(), is = rand(); get(&job, 1, 1, 0); get(&old, pages, 1, 0); first = nram;
		for (uint32_t i = 0; i < pages; i++, nram++) { ram[nram].phys = 0xA00000000ull + 0x1000ull * nram; ram[nram].va = calloc(1, 4096); }
		uint32_t *p = at(&job, 0); p[n++] = w7(0x3D, 3); p[n++] = old.iova + 4096 * page + 64; p[n++] = 0; p[n++] = was; struct gp_ib ib = { job.iova, 4, 0 }; if (gp_submit(&g, &ib, 1, &seq) || !gp_done(seq) || *at(&old, 4096 * page + 64) != was) ERR("before the move");
		int same = round % 3 == 2; if (gp_move(&g, old.iova, pages, ram[first].phys, same ? 0 : 4096)) ERR("move"); p[3] = is; if (gp_submit(&g, &ib, 1, &seq) || !gp_done(seq)) ERR("job after the move");
		if (ram[first + (same ? 0 : page)].va[16] != is) ERR("not in the new place"); if (*at(&old, 4096 * page + 64) != was) ERR("still draws into the old place"); if (gp_health(&g) || g.faults) ERR("fault after the move");
		put(&old); put(&job); for (uint32_t i = 0; i < pages; i++) { free(ram[first + i].va); ram[first + i].va = 0; } }
	if (g.used_pages) ERR("addresses lost after moving"); { struct bo x; get(&x, 4, 1, 0); if (!gp_move(&g, x.iova, 4, 0x1001, 4096)) ERR("crooked address taken"); uint32_t *p = at(&x, 0); (void)p; if (walk(x.iova, 0)) ERR("something is left after a failed move"); put(&x); }
	/* wrong use */ struct gp_ib w = { 0x83810000u, 4, 0 }; if (gp_submit(&g, &w, 1, &seq) != -1) ERR("pool as list"); w.iova = GP_VA_END - 8; if (gp_submit(&g, &w, 1, &seq) != -1) ERR("over the end"); if (gp_submit(&g, &w, 0, &seq) != -1 || gp_submit(&g, &w, 513, &seq) != -1) ERR("count"); if (gp_va_alloc(&g, GP_VA_PAGES, 1) || gp_va_alloc(&g, 1, 3) || gp_va_alloc(&g, 0, 1)) ERR("alloc");
	{ struct bo a, b2; get(&a, 100000, 1, 0); if (gp_va_alloc(&g, 400000, 1)) ERR("too much given"); get(&b2, 2, 1, 1); uint32_t *p = at(&a, 0); p[0] = w7(0x3D, 3); p[1] = b2.iova; p[2] = 0; p[3] = 7; w = (struct gp_ib){ a.iova, 4, 0 }; if (gp_submit(&g, &w, 1, &seq)) ERR("ro job"); gp_health(&g); if (g.faults != 1 || *at(&b2, 0) == 7) ERR("read only memory was written"); put(&b2);
	  p[1] = a.iova + 100000u * 4096; if (gp_submit(&g, &w, 1, &seq)) ERR("behind the end"); gp_health(&g); if (g.faults != 2) ERR("no fault behind the end");
	  gp_leave(&g); if (pool[0] | pool[2] | tab(GP_L1)[1]) ERR("tables still there"); r = gp_take(&g); if (r) ERR("second take: %s", r); if (g.seq != seq) ERR("sequence lost"); get(&a, 1, 1, 0); at(&a, 0)[0] = w7(0x7E, 0); w = (struct gp_ib){ a.iova, 1, 0 }; if (gp_submit(&g, &w, 1, &seq)) ERR("hang job"); loud = 1; for (int i = 0; i < 100 && !g.dead; i++) { now += 100000; gp_health(&g); } loud = 0; if (!g.dead || gp_done(seq) || gp_submit(&g, &w, 1, &seq) != -2) ERR("hang not noticed"); }
	uefi(); os_pool(GP_HAND)[G_MAGIC0] = 0; on = 0; refuse("no GPU image"); uefi(); os_pool(GP_HAND)[G_CHIP]++; on = 0; refuse("damaged page"); uefi(); os_pool(GP_HAND)[G_EXIT] = 0; on = 0; refuse("no exit"); uefi(); cc[0x905C / 4] = 0; refuse("inner power off"); uefi(); cc[0x90A8 / 4] = 0x80000000u; refuse("core clock off"); uefi(); cc[0x7000 / 4] = 0; refuse("no SMMU vote"); uefi(); mm[0x800 / 4] = 0; refuse("no wall"); uefi(); frozen = 1; reg[0x806] = 5; refuse("not idle"); uefi(); notable = 1; refuse("no memory");
	printf(bad ? "%d ERRORS\n" : "ALL GOOD, %d errors\n", bad); return bad != 0; }
