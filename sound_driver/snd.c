/* SPDX-License-Identifier: MPL-2.0 */
/* Ahlo 1 speaker, see snd.h. Every number for the chain and the amplifier was read from this phone while it played music */
#include "snd.h"
#include "glink.h"
typedef uint32_t u32;

#define SMEM		0x80900000ull
#define SMEM_SIZE	0x200000u
#define IPCC		0x0ED18000ull
#define SMMU		0x15000000ull
#define WALL		(SMMU + 0x80000 + 0x1000 * SND_BANK)
#define LPI_PIN(n)	(0x03440000ull + 0x1000 * (n))
#define PIN(n)		(0x0F100000ull + 0x1000 * (n))
#define SDA		24
#define SCL		25
#define N(a)		(sizeof(a) / sizeof((a)[0]))

#define BUFS		8u
#define FRAMES		480u			/* 10 ms */
#define BYTES		(FRAMES * 8)
#define STREAM		0xB0000001u
#define DEVICE		0xB0000002u

struct snd_state snd;
static struct ipc link; static uint8_t arena[16384] __attribute__((aligned(8)));
static uint64_t t0;
static u32 busy, next, token, want, got, word[128], shared, quiet;
static u32 pw[320], pn, pin[3][2], i2c[2];
static int wired, ampOn, ampRun, ampBad, blockOn, clockOn, chain;

static u32 ms(void) { return (u32)((os_us() - t0) / 1000); }

/* ---- link ---- */
static uint32_t l_rd(void *c, uint32_t o) { (void)c; return o < SMEM_SIZE ? os_rd(SMEM + o) : 0; }
static void l_wr(void *c, uint32_t o, uint32_t v) { (void)c; if (o < SMEM_SIZE) os_wr(SMEM + o, v); }
static void l_mb(void *c) { (void)c; os_dsb(); }
static int l_lock(void *c) { (void)c; os_log("allocation refused\r\n"); return 1; }	/* all of it was made before the start */
static void l_unlock(void *c) { (void)c; }
static void l_bell(void *c, uint32_t s) { (void)c; os_dsb(); os_wr(IPCC + 0x0C, 3u << 16 | s); }
static uint32_t l_now(void *c) { (void)c; return (u32)(os_us() / 1000); }
static void l_event(void *c, uint32_t e, uint32_t a, uint32_t b, uint32_t d)
{
	(void)c;
	if (e != EV_GLINK_DROP && e != EV_GLINK_RX && e != EV_GLINK_TX)
		os_log("%u ms link %s %x %x %x\r\n", ms(), ipc_event_name(e), a, b, d);
}
static void l_packet(void *c, int dir, const uint8_t *p, uint32_t len)
{
	u32 w[128], n = len / 4 < 128 ? len / 4 : 128, i;

	(void)c; (void)dir;
	for (i = 0; i < n; i++)
		w[i] = p[4 * i] | (u32)p[4 * i + 1] << 8 | (u32)p[4 * i + 2] << 16 | (u32)p[4 * i + 3] << 24;
	if (n >= 14 && w[5] == 0x05001004) {		/* a buffer was played */
		i = w[4] - 0x10000;
		if (i < BUFS && w[6] == SND_DATA + i * BYTES && w[7] == 1 && (busy >> i & 1)) {
			busy &= ~(1u << i);
			snd.done++;
			snd.bad += w[9] != 0;
			return;
		}
	}
	if (n < 6 || (w[0] & 0xF) > 1 || (w[0] >> 4 & 0xF) < 6 || w[0] >> 8 != len) {
		os_log("%u ms not a packet we understand, %u bytes, %x\r\n", ms(), len, n ? w[0] : 0);
		return;
	}
	if (w[4] == want && want && w[5] != 0x02001006 && !got) {	/* 2001006 only says that the answer comes later */
		for (i = 0; i < n; i++)
			word[i] = w[i];
		got = n;
	} else if (w[5] != 0x02001006)
		os_log("%u ms came in: %x to %x, %x %x\r\n", ms(), w[5], w[3], n > 6 ? w[6] : 0, n > 7 ? w[7] : 0);
}
static const struct ipc_ops ops = { .rd32 = l_rd, .wr32 = l_wr, .mb = l_mb, .lock = l_lock, .unlock = l_unlock, .doorbell = l_bell, .now_ms = l_now, .event = l_event, .packet = l_packet };

static int lost(void)
{
	static u32 second; u32 slave = 0, f;

	if (link.link != L_CHANNEL)
		return 1;
	if (ipc_smp2p_get(&link, "slave-kernel", &slave) == 0 && (slave & SLAVE_FATAL)) {
		os_log("%u ms THE AUDIO PROCESSOR CRASHED, %x\r\n", ms(), slave);
		return 1;
	}
	if (ms() / 1000 != second) {
		second = ms() / 1000;
		f = os_rd(WALL + 0x58) & 0x800001FF;
		if (f) {
			os_log("%u ms wall fault %x address %x %x\r\n", ms(), f, os_rd(WALL + 0x64), os_rd(WALL + 0x60));
			os_wr(WALL + 0x58, f);
		}
	}
	return 0;
}

/* one command and its answer. 0 = answered (word, got), 1 = no answer, 2 = link or processor lost */
static int ask(const char *what, u32 from, u32 to, u32 op, const u32 *p, u32 n)
{
	static u32 out[340]; u32 i, begin = ms(), sent = 0;

	if (n > 330)
		return 2;
	out[0] = 0x60 | (6 + n) * 4 << 8; out[1] = 2 | 3 << 8; out[2] = from; out[3] = to; out[4] = ++token & 0xFFFF; out[5] = op;
	for (i = 0; i < n; i++)
		out[6 + i] = p[i];
	want = out[4]; got = 0;
	while (!got) {
		if (!sent && gpr_send(&link, out, (6 + n) * 4) == 0)
			sent = 1;
		if (!ipc_poll(&link))
			os_pause(200);
		if (lost() || ms() - begin > 3000) {
			want = 0;
			os_log("%u ms %s: no answer\r\n", ms(), what);
			return link.link == L_CHANNEL ? 1 : 2;
		}
	}
	want = 0;
	return 0;
}
static int vote(const char *what, int on, u32 param, const u32 *d, u32 n)
{
	u32 p[16] = { 0, 0, 0, 16 + 4 * n, 2, param, 4 * n, 0 }, i; int ok;

	for (i = 0; i < n; i++)
		p[8 + i] = d[i];
	ok = !ask(what, 7, 2, on ? 0x0100100F : 0x01001010, p, 8 + n) && got >= 8 && word[5] != 0x02001005 && word[7] == 0;
	if (!ok || !quiet)
		os_log("%u ms %s: %s\r\n", ms(), what, ok ? "ok" : "REFUSED");
	return ok;
}

/* ---- playback chain ---- */
static void put(const u32 *w, u32 n) { while (n-- && pn < N(pw)) pw[pn++] = *w++; }
static void par(u32 module, u32 param, const u32 *w, u32 n)
{
	u32 h[4] = { module, param, n * 4, 0 }, z = 0;

	put(h, 4); put(w, n);
	if (n & 1)
		put(&z, 1);
}
static int send(const char *what, u32 to, u32 op)
{
	int ok;

	pw[0] = pw[1] = pw[2] = 0; pw[3] = (pn - 4) * 4;
	ok = pn < N(pw) && !ask(what, to == 1 ? 3 : 0x2001, to, op, pw, pn) && got >= 8 && word[5] == 0x02001005 && word[6] == op && word[7] == 0;
	if (!ok || !quiet)
		os_log("%u ms %s: %s\r\n", ms(), what, ok ? "ok" : "REFUSED");
	pn = 4;
	return ok;
}
static int both(const char *what, u32 op)
{
	static const u32 g[] = { 2, STREAM, DEVICE };

	pn = 4;
	par(1, 0x08001005, g, 3);
	return send(what, 1, op);
}
#define BOX(id, place) id, 7, 0x08001011, 8, 1, 0x0B001001, 0x08001012, 4, place, 0x08001013, 4, 0x1000, 0x08001014, 4, 2, 0x08001174, 4, 1, 0x080010CB, 4, 0xFFFFFFFF, 0x0800124D, 4, 1
static int chain_open(void)
{
	static const u32 graphs[] = { 2, STREAM, 3, 0x0800100E, 4, 1, 0x0800100F, 4, 2, 0x08001010, 4, 1, DEVICE, 3, 0x0800100E, 4, 2, 0x0800100F, 4, 2, 0x08001010, 4, 0xFFFFFFFF };
	static const u32 boxes[] = { 2, BOX(0xE0000001, 1), BOX(0xE0000002, 4) };
	static const u32 parts[] = { 2, STREAM, 0xE0000001, 3, 0x07001000, 0x4001, 0x07001005, 0x4003, 0x07001003, 0x4004, DEVICE, 0xE0000002, 1, 0x0700100A, 0x428F };
	static const u32 ports[] = { 4, 0x4001, 1, 0x08001015, 8, 0, 1, 0x4003, 1, 0x08001015, 8, 1, 1, 0x4004, 1, 0x08001015, 8, 1, 1, 0x428F, 1, 0x08001015, 8, 1, 0 };
	static const u32 links[] = { 3, 0x4001, 1, 0x4003, 2, 0x4003, 1, 0x4004, 2, 0x4004, 1, 0x428F, 2 };

	pn = 4;
	par(1, 0x08001001, graphs, N(graphs));
	par(1, 0x08001000, boxes, N(boxes));
	par(1, 0x08001002, parts, N(parts));
	par(1, 0x08001003, ports, N(ports));
	par(1, 0x08001004, links, N(links));
	return send("open the chain", 1, 0x01001000);
}
static int chain_formats(void)
{
	/* speaker block, first interface, data line 0, we make the clock; 48 kHz, 32 bit, left and right */
	static const u32 line[] = { 2, 0, 0x00010001 }, rate[] = { 48000, 0x00020020, 1 }, one[] = { 1 };
	static const u32 plain[] = { 1, 0x09001000, 20, 0x00010020, 0x001F0020, 0x00010001, 0x00020000, 0x00000201 };
	static const u32 split[] = { 1, 0x09001000, 20, 0x00010020, 0x001F0020, 0x00030001, 0x00020000, 0x00000201 };
	static const u32 stream[] = { 1, 0x09001000, 18, 48000, 0x00010020, 0x001F0020, 0x00020001, 0x00000201 };

	pn = 4;
	par(0x428F, 0x08001019, line, 3); par(0x428F, 0x08001017, rate, 3); par(0x428F, 0x08001018, one, 1);
	if (!send("speaker interface", 1, 0x01001006))
		return 0;
	par(0x4003, 0x08001008, plain, 8);
	if (!send("decoder format", 1, 0x01001006))
		return 0;
	par(0x4004, 0x08001008, split, 8);
	if (!send("converter format", 1, 0x01001006))
		return 0;
	par(0x4001, 0x0800100C, stream, 8);
	return send("stream format", 0x4001, 0x01001006);
}
/* our sound buffers, shared once. The number stays good until the processor restarts */
static int share(void)
{
	static const u32 p[5] = { 3 | 1 << 16, 0, SND_DATA, 1, (BUFS * BYTES + 4095) & ~4095u };

	if (!shared && !ask("share the sound memory", 3, 1, 0x0100100C, p, 5) && got >= 7 && word[5] == 0x02001001)
		shared = word[6];
	return shared != 0;
}
static void pins(int on)
{
	u32 i;

	for (i = 0; i < 3; i++) {
		if (on) {
			pin[i][0] = os_rd(LPI_PIN(10 + i)); pin[i][1] = os_rd(LPI_PIN(10 + i) + 4);
			os_wr(LPI_PIN(10 + i), (pin[i][0] & ~0x3FFu) | (i == 2 ? 2u : 1u) << 2 | 3u << 6 | 0x200);
			os_wr(LPI_PIN(10 + i) + 4, 2);
		} else {
			os_wr(LPI_PIN(10 + i), pin[i][0]);
			os_wr(LPI_PIN(10 + i) + 4, pin[i][1]);
		}
	}
	os_dsb();
}

/* ---- the amplifier's bus, by hand on two pins: drive low, or let go and the pull-up makes it high ---- */
#define TICK 2
static void low(u32 p) { os_wr(PIN(p), (i2c[p - SDA] & ~0x3FFu) | 0x203); os_dsb(); os_delay(TICK); }
static int high(u32 p)
{
	u32 i;

	os_wr(PIN(p), (i2c[p - SDA] & ~0x3FFu) | 3); os_dsb();
	os_delay(TICK);
	for (i = 0; i < 100; i++) {
		if (os_rd(PIN(p) + 4) & 1)
			return 1;
		os_delay(1);
	}
	return 0;
}
static int bus_take(void)
{
	u32 i;

	for (i = 0; i < 2; i++) {
		i2c[i] = os_rd(PIN(SDA + i));
		/* bit 11 without bit 12: the pin belongs to another processor */
		if (i2c[i] == 0xFFFFFFFF || (i2c[i] & 0x1800) == 0x800)
			return 0;
	}
	for (i = 0; i < 2; i++)
		os_wr(PIN(SDA + i) + 4, 0);
	os_dsb();
	return high(SDA) & high(SCL);
}
static void bus_give(void) { os_wr(PIN(SDA), i2c[0]); os_wr(PIN(SCL), i2c[1]); os_dsb(); }
static int bus_start(void) { int ok = high(SDA) & high(SCL); low(SDA); low(SCL); return ok; }
static int bus_stop(void) { int ok; low(SDA); ok = high(SCL); return ok & high(SDA); }
static int bus_out(u32 b)		/* 1 = heard */
{
	int i, ok = 1;

	for (i = 7; i >= 0; i--) {
		if (b >> i & 1)
			high(SDA);
		else
			low(SDA);
		ok &= high(SCL);
		low(SCL);
	}
	os_wr(PIN(SDA), (i2c[0] & ~0x3FFu) | 3); os_dsb(); os_delay(TICK);
	ok &= high(SCL);
	ok &= !(os_rd(PIN(SDA) + 4) & 1);
	low(SCL);
	return ok;
}
static u32 bus_in(int more)
{
	u32 b = 0; int i;

	os_wr(PIN(SDA), (i2c[0] & ~0x3FFu) | 3); os_dsb();
	for (i = 0; i < 8; i++) {
		os_delay(TICK);
		high(SCL);
		b = b << 1 | (os_rd(PIN(SDA) + 4) & 1);
		low(SCL);
	}
	if (more)
		low(SDA);
	else
		high(SDA);
	high(SCL);
	low(SCL);
	return b;
}
/* the only address ever used is 34 */
static int amp_put(u32 r, u32 v)
{
	int i, ok = 0;

	for (i = 0; i < 3 && !ok; i++) {
		if (!bus_take()) {
			bus_give();
			break;
		}
		ok = bus_start() && bus_out(0x68) && bus_out(r) && bus_out(v >> 8 & 0xFF) && bus_out(v & 0xFF);
		ok &= bus_stop();
		bus_give();
	}
	if (!ok)
		os_log("%u ms amp: writing %x failed\r\n", ms(), r);
	return ok;
}
static int amp_get(u32 r, u32 *v)
{
	int i, ok = 0;

	for (i = 0; i < 3 && !ok; i++) {
		if (!bus_take()) {
			bus_give();
			break;
		}
		ok = bus_start() && bus_out(0x68) && bus_out(r) && bus_start() && bus_out(0x69);
		if (ok) {
			*v = bus_in(1) << 8;
			*v |= bus_in(0);
		}
		ok &= bus_stop();
		bus_give();
	}
	return ok;
}

/* ---- amplifier (AW88261 family). Only power, mute and volume start switched off ---- */
static const uint16_t set[][2] = {
	{ 0x03, 0xffff }, { 0x04, 0x7743 }, { 0x05, 0x03c0 }, { 0x06, 0x34e8 }, { 0x07, 0x0010 }, { 0x08, 0x0030 }, { 0x09, 0x626d },
	{ 0x0a, 0x0964 }, { 0x0b, 0x2590 }, { 0x0c, 0x1c64 }, { 0x0d, 0x005b }, { 0x0e, 0x4a9b }, { 0x0f, 0x5264 }, { 0x10, 0x5008 },
	{ 0x11, 0x1f20 }, { 0x12, 0x002b }, { 0x13, 0x2102 }, { 0x14, 0xc003 }, { 0x15, 0x0643 }, { 0x16, 0x000a }, { 0x30, 0x460c },
	{ 0x31, 0xc989 }, { 0x32, 0x3541 }, { 0x33, 0x4db8 }, { 0x34, 0xd6f9 }, { 0x35, 0x7ace }, { 0x36, 0xec7c }, { 0x37, 0xf18c },
	{ 0x38, 0x0800 }, { 0x3a, 0x8884 }, { 0x3b, 0x0666 }, { 0x3c, 0x0ed2 }, { 0x3d, 0x0663 }, { 0x3e, 0x01ae }, { 0x3f, 0x0505 },
	{ 0x40, 0xffa0 }, { 0x51, 0x00f3 }, { 0x52, 0x3ee8 }, { 0x53, 0x8005 }, { 0x54, 0x1708 }, { 0x55, 0x0202 }, { 0x56, 0x3800 },
	{ 0x57, 0x84c9 }, { 0x58, 0x41d6 }, { 0x59, 0x0000 }, { 0x5a, 0x0000 }, { 0x5b, 0x01c0 }, { 0x5c, 0x0049 }, { 0x60, 0x0fcd },
	{ 0x61, 0xa96c }, { 0x62, 0x4a40 }, { 0x63, 0x6077 }, { 0x64, 0x0053 }, { 0x65, 0x5ca1 }, { 0x66, 0x40f9 }, { 0x67, 0x508e },
	{ 0x68, 0x0048 }, { 0x50, 0x2162 }
};
static void amp_off(void)
{
	u32 v = 0, i;

	ampRun = 0;
	for (i = 0; ampOn && i < 3; i++) {
		amp_put(0x05, 0x03C0);
		amp_put(0x04, 0x7740);
		os_pause(1000);
		amp_put(0x04, 0x7743);
		if (amp_get(0x04, &v) && v == 0x7743)
			ampOn = 0;
	}
	if (ampOn)
		os_log("%u ms AMP DID NOT SWITCH OFF, control %x\r\n", ms(), v);
}
static int amp_clock(void)
{
	u32 v = 0, i;

	for (i = 0; i < 10; i++) {
		if (amp_get(0x01, &v) && (v & 0x402B) == 1 && (v & 0x11) == 0x11)
			return 1;
		os_pause(2000);
	}
	os_log("%u ms amp status %x: clock not locked or a fault\r\n", ms(), v);
	return 0;
}
static const char *amp_setup(void)
{
	u32 v = 0, i, bad = 0;

	if (!amp_get(0x00, &v))
		return "amp does not answer";
	if (v != 0x2113)
		return "not the amp we know";
	ampOn = 1;
	if (!amp_put(0x04, 0x7743) || !amp_put(0x00, 0x55AA))
		return "amp reset failed";
	os_pause(5000);
	for (i = 0; i < N(set); i++)
		if (!amp_put(set[i][0], set[i][1]))
			return "amp settings failed";
	for (i = 0; i < N(set); i++)
		if (!amp_get(set[i][0], &v) || v != set[i][1]) {
			os_log("amp setting %x is %x, not %x\r\n", set[i][0], v, set[i][1]);
			bad++;
		}
	return bad ? "amp settings do not hold" : NULL;
}
/* needs the running clock */
static const char *amp_start(void)
{
	ampOn = 1;
	if (!amp_put(0x04, 0x7742))
		return "amp power failed";
	os_pause(2000);
	if (!amp_clock())
		return "amp does not see the clock";
	if (!amp_put(0x04, 0x7740))
		return "amp stage failed";
	os_pause(1000);
	if (!amp_clock())
		return "amp stage reports a fault";
	if (!amp_put(0x04, 0x3740) || !amp_put(0x04, 0x3640) || !amp_put(0x05, 0x0011))
		return "amp unmute failed";
	ampRun = 1;
	return NULL;
}
static void amp_watch(void)
{
	static u32 last; u32 v = 0;

	if (!ampRun || ms() - last < 200)
		return;
	last = ms();
	if (!amp_get(0x01, &v) || (v & 0x402A) || (v & 0x11) != 0x11) {
		os_log("%u ms AMP FAULT, status %x\r\n", ms(), v);
		amp_off();
		ampBad = 1;
	}
}

/* ---- sound ---- */
/* one speaker: left and right together, without the lows it cannot play (200 Hz, second order) */
static int32_t x1, x2, y1, y2;
static int32_t shape(int32_t l, int32_t r)
{
	int32_t x = (l + r) * 2048; int64_t y;		/* average, 12 bits up */

	y = (263511885ll * ((int64_t)x - 2 * (int64_t)x1 + x2) + 526933455ll * y1 - 258678628ll * y2) >> 28;
	x2 = x1; x1 = x; y2 = y1; y1 = (int32_t)y;
	return (int32_t)y;					/* full scale = 2^27 */
}
/* Everything 14 dB up, and the gain goes down in time where that would pass the highest peak, 1 dB under full scale. The sound is
 * one step (2 ms) late, so the gain is there before the peak. Second limit: the average over some seconds, against heat in the speaker */
#define STEP	96u
#define PEAK	239243174				/* times 8 = 1 dB under full scale */
#define TOP	1913945392ll
#define GAIN	328458					/* 14 dB, 65536 = 1 */
#define WARM	104000000ll				/* highest average power: 10 dB under a square at full scale, which is 2^30. snd1-1 allowed 6 */
static int32_t late[STEP], g0, lateG, heat; static int64_t warm;
static int32_t gain_for(const int32_t *s)
{
	int32_t top = 1; u32 k; int64_t g;

	for (k = 0; k < STEP; k++) {
		int32_t a = s[k] < 0 ? -s[k] : s[k];

		if (a > top)
			top = a;
	}
	g = ((int64_t)PEAK << 16) / top;
	return g > GAIN ? GAIN : (int32_t)g;
}
static void louder_reset(void)
{
	for (u32 k = 0; k < STEP; k++)
		late[k] = 0;
	g0 = lateG = GAIN; heat = 65536; warm = 0;
}
static void louder(int32_t *s)				/* STEP samples in, the STEP before them out */
{
	int32_t mine = gain_for(s), g1 = mine < lateG ? mine : lateG; u32 k; int64_t sum = 0;

	if (g1 > g0 + g0 / 512 + 1)
		g1 = g0 + g0 / 512 + 1;			/* back up slowly, 8 dB a second */
	for (k = 0; k < STEP; k++) {
		int64_t g = g0 + ((int64_t)(g1 - g0) * (int32_t)k) / (int32_t)STEP, y = (late[k] * g) >> 16;

		y = (y * heat) >> 13;			/* / 65536 * 8 */
		y = y > TOP ? TOP : y < -TOP ? -TOP : y;
		late[k] = s[k];
		s[k] = (int32_t)y;
		sum += (y >> 16) * (y >> 16);		/* full scale = 2^15 */
	}
	g0 = g1; lateG = mine;
	warm += (sum / (int32_t)STEP - warm) / 1024;	/* about 2 s */
	if (warm > WARM)
		heat -= heat / 2048;
	else if (heat < 65536)
		heat += 1 + (65536 - heat) / 4096;
}
static int feed(void)
{
	static int16_t lr[FRAMES * 2]; static int32_t one[FRAMES]; static u32 out[17], filled = ~0u; u32 n, i, have, at;

	for (n = 0; n < BUFS; n++) {
		i = next % BUFS; at = SND_DATA + i * BYTES;
		if (busy >> i & 1)
			return 0;
		if (filled != next) {
			u32 k;

			have = os_pull(lr, FRAMES);
			snd.dry += have < FRAMES;
			for (k = 0; k < FRAMES; k++)
				one[k] = k < have ? shape(lr[2 * k], lr[2 * k + 1]) : shape(0, 0);
			for (k = 0; k < FRAMES; k += STEP)
				louder(one + k);
			for (k = 0; k < FRAMES; k++) {
				os_wr(at + 8 * k, (u32)one[k]);
				os_wr(at + 8 * k + 4, (u32)one[k]);
			}
			os_dsb();
			filled = next;
			out[0] = 0x60 | sizeof out << 8; out[1] = 2 | 3 << 8; out[2] = 0x2001; out[3] = 0x4001; out[4] = 0x10000 + i; out[5] = 0x0400100A;
			out[6] = at; out[7] = 1; out[8] = shared; out[9] = BYTES;
		}
		if (gpr_send(&link, out, sizeof out))	/* full: next round */
			return 0;
		busy |= 1u << i;
		next++;
		snd.sent++;
		ipc_poll(&link);
	}
	return 1;
}

static const u32 core[] = { 2 }, clk[] = { 1, 0x10B, 3072000, 1, 0 };
static void off(void)
{
	amp_off();
	snd.playing = 0;
	if (link.link == L_CHANNEL) {
		if (chain > 1)
			both("stop", 0x01001003);
		if (chain)
			both("close", 0x01001004);
	}
	chain = 0;
	if (wired)
		pins(0);
	wired = 0;
	if (clockOn && link.link == L_CHANNEL)
		vote("speaker clock off", 0, 0x0800102C, clk, 2);
	clockOn = 0;
	busy = 0;
}
static const char *on(void)
{
	const char *r; u32 begin;

	quiet = snd.starts > 3;
	snd.starts++;
	x1 = x2 = y1 = y2 = 0; busy = 0; ampBad = 0;
	louder_reset();
	if (!vote("speaker clock on", 1, 0x0800102C, clk, 5))
		return "speaker clock refused";
	clockOn = 1;
	pins(1);
	wired = 1;
	if (!chain_open())
		return "chain refused";
	chain = 1;
	if (!chain_formats())
		return "format refused";
	if (!share())
		return "memory refused";
	if (!both("prepare", 0x01001001))
		return "prepare refused";
	if (!both("start", 0x01001002))
		return "start refused";
	chain = 2;
	for (begin = ms(); ms() - begin < 40;) {	/* the clock has to run before the amplifier */
		feed();
		if (!ipc_poll(&link))
			os_pause(500);
		if (lost())
			return "lost at the start";
	}
	if ((r = amp_start()) != NULL)
		return r;
	snd.playing = 1;
	os_log("%u ms PLAYING, start %u took %u ms\r\n", ms(), snd.starts, ms() - begin);
	return NULL;
}

static const char *opened(void)
{
	static const struct ipc_config cfg = { .smem_size = SMEM_SIZE, .arena = arena, .arena_size = sizeof arena };
	const char *r; u32 begin, i; int e, up = 0;

	if ((e = ipc_adopt(&link, &ops, &cfg)) != 0 || (e = ipc_start(&link)) != 0) {
		os_log("link: %d\r\n", e);
		return "the link cannot be taken over";
	}
	for (begin = ms(); link.link != L_CHANNEL; ) {
		if (!ipc_poll(&link))
			os_pause(500);
		if (link.link == L_ERROR || ms() - begin > 10000 || os_stop())
			return "no audio channel";
	}
	for (i = 0, begin = ms(); i < 40 && !up && ms() - begin < 15000; i++) {
		e = ask("ready?", 3, 1, 0x01001021, NULL, 0);
		if (e == 2)
			return "lost while asking for the sound system";
		up = !e && got >= 7 && word[5] == 0x02001007 && word[6] == 1;
		if (!up)
			os_pause(250000);
	}
	if (!up)
		return "sound system not ready";
	if (!vote("audio block on", 1, 0x08001032, core, 1))
		return "audio block refused";
	blockOn = 1;
	if ((r = amp_setup()) != NULL)
		return r;
	os_log("%u ms amp set\r\n", ms());
	return NULL;
}

const char *snd_run(void)
{
	const char *r; u32 fails = 0, calm = 0, begun = 0, i; int moved, w;
	uint8_t *z = (uint8_t *)&snd;

	for (i = 0; i < sizeof snd; i++)
		z[i] = 0;
	t0 = os_us(); busy = next = want = got = shared = quiet = 0; token = 0x100;
	wired = ampOn = ampRun = ampBad = blockOn = clockOn = chain = 0;
	os_step("take the link over");
	r = opened();
	if (!r) {
		snd.open = 1;
		os_step("ready to play");
	}
	while (!r && !os_stop()) {
		moved = ipc_poll(&link);
		if (lost()) {
			r = "the audio processor is gone";
			break;
		}
		w = os_want();
		if (w > 0)
			calm = ms();
		if (!snd.playing && w > 0 && fails < 3) {
			const char *e = on();

			if (e) {
				os_log("%u ms start failed: %s\r\n", ms(), e);
				off();
				fails++;
				os_pause(500000);
			}
			begun = ms();
		} else if (snd.playing) {
			feed();
			amp_watch();
			if (ampBad) {
				snd.faults++;
				fails++;
				off();
			} else if (w < 0 || (!w && ms() - calm > 2000)) {
				off();
				os_log("%u ms quiet, played %u, bad %u, dry %u\r\n", ms(), snd.done, snd.bad, snd.dry);
			} else if (fails && ms() - begun > 60000)
				fails = 0;
		} else if (!snd.playing && w > 0)
			(void)os_pull(NULL, FRAMES / 2);	/* broken: Windows must still get rid of its sound */
		os_idle(moved, (int)snd.playing);
	}
	off();
	if (blockOn && link.link == L_CHANNEL)
		vote("audio block off", 0, 0x08001032, core, 1);
	blockOn = 0;
	snd.open = 0;
	os_step(r ? r : "stopped");
	return r;
}
