/* SPDX-License-Identifier: MPL-2.0
 * Takes over the Wi-Fi processor that UEFI started, then does what Windows asks: look for networks, log in, keys, frames.
 * The password never comes here: Windows does the key exchange and only brings the keys.
 * Rules learned on the phone: no channel register before the answer to "radio on", none after "radio off" or a crash,
 * none after the set-up; only registers on the list; nothing is allocated in shared memory. */
#include "drv.h"
#include "hand.h"
#include "ipc.h"
#include "whost.h"

#define SMEM        0x80900000ull
#define SMEM_LEN    0x200000u
#define SMMU        0x15000000ull
#define BANK70      (SMMU + 0x80000 + 0x1000 * 70)
#define IPCC_SEND   0x0ED1800Cull
#define RADIO       0x22800000ull
#define POOL        0x83A00000ull
#define POOL_LEN    0x01000000u
#define E_REFUSED   4
#define E_ASLEEP    5
#define E_CRASHED   6
#define E_STOP      7

struct drv_count drv_count;
static struct ipc I;
static wlan_t W;
static uint8_t arena[163840] __attribute__((aligned(8)));
static uint8_t board[HAND_STRIDE];
static uint64_t t0;		/* start of the processor, in UEFI */
static int radio_on, closing, crashed, station;
static u32 t_watch, t_ipc;
static struct sta_req now_rq, scan_rq;	/* in hand */
static int joining, scanning, online, soft_on;
static uint8_t home[6];
static int slow = 3; static u32 t_on;	/* highest speed that has worked so far, and when the connection was complete */
static const char *broken;

static u32 hand(u32 i) { return os_rd(HAND_PAGE + 4 * i); }
static u32 age(void) { return (u32)((os_us() - t0) / 1000); }
static u32 now_ms(void) { return (u32)(os_us() / 1000); }

/* ---- link to the processor ---- */
static uint32_t i_rd(void *c, uint32_t o) { (void)c; return o < SMEM_LEN ? os_rd(SMEM + o) : 0; }
static void i_wr(void *c, uint32_t o, uint32_t v) { (void)c; if (o < SMEM_LEN) os_wr(SMEM + o, v); }
static void i_mb(void *c) { (void)c; os_dsb(); }
static int i_lock(void *c) { (void)c; os_log("allocation in shared memory refused\r\n"); return 1; }
static void i_unlock(void *c) { (void)c; }
static void i_bell(void *c, uint32_t s) { (void)c; os_dsb(); os_wr(IPCC_SEND, 24u << 16 | s); }
static uint32_t i_now(void *c) { (void)c; return now_ms(); }
static void i_event(void *c, uint32_t code, uint32_t a, uint32_t b, uint32_t d)
{
	(void)c;
	if (I.wlfw.state >= W_RUNNING && (code == EV_GLINK_TX || code == EV_GLINK_RX))
		return;
	os_log("%u ms %s %x %x %x\r\n", age(), ipc_event_name(code), a, b, d);
}
/* bdwlan.bin for board FF, with the letter of the chip maker if the processor names one */
static int i_file(void *c, int kind, uint32_t id, const uint8_t **p, uint32_t *len)
{
	uint32_t want = (uint8_t)I.wlfw.foundry;

	(void)c; *p = 0; *len = 0;
	if (kind != IPC_FILE_BOARD || id != 0xFF || hand(H_NFILES) != HAND_NFILES)
		return 1;
	for (u32 i = 0; i < HAND_NFILES; i++) {
		u32 pa = hand(H_FILE + 4 * i + 1), n = hand(H_FILE + 4 * i + 2), sum;
		uint64_t s = 0xCBF29CE484222325ull;

		if (hand(H_FILE + 4 * i) != want || pa != HAND_FILES + i * HAND_STRIDE || !n || n > HAND_STRIDE)
			continue;
		memcpy(board, os_mem(pa), n);
		for (u32 k = 0; k < n; k++)
			s = (s ^ board[k]) * 0x100000001B3ull;
		sum = (u32)s;
		if (sum != hand(H_FILE + 4 * i + 3)) {
			os_log("board file %x damaged in memory\r\n", want);
			return 1;
		}
		os_log("%u ms chip maker letter %x, sending its board file\r\n", age(), want);
		*p = board; *len = n;
		return 0;
	}
	os_log("no board file for chip maker letter %x\r\n", want);
	return 1;
}
static const struct ipc_ops iops = { .rd32 = i_rd, .wr32 = i_wr, .mb = i_mb, .lock = i_lock, .unlock = i_unlock, .doorbell = i_bell, .now_ms = i_now, .event = i_event, .get_file = i_file };
static const struct ipc_config icfg = { .smem_size = SMEM_LEN, .arena = arena, .arena_size = sizeof arena, .msa_addr = 0x82A00000, .msa_size = 0x300000 };

/* the last words of the processor: item 626 in its partition or the common one */
static void crash_text(void)
{
	static const u32 parts[2] = { 0xE7000, 0x1000 };

	for (int p = 0; p < 2; p++) {
		u32 base = parts[p], size = i_rd(0, base + 8), end = i_rd(0, base + 12);

		if (i_rd(0, base) != 0x54525024 || size > SMEM_LEN - base || end > size)
			continue;
		for (u32 at = 32, n = 0; n < 256 && at + 16 <= end; n++) {
			u32 id = i_rd(0, base + at), len = i_rd(0, base + at + 4), pad = i_rd(0, base + at + 8) >> 16;

			if ((id & 0xFFFF) != 0xA5A5 || len > end || ((len | pad) & 7) || at + 16 + pad + len > end)
				break;
			if (id >> 16 == 626) {
				char t[161]; u32 k = 0, o = base + at + 16 + pad;

				for (; k < 160 && k < len; k++) {
					char ch = (char)(i_rd(0, (o + k) & ~3u) >> 8 * ((o + k) & 3));

					if (!ch)
						break;
					t[k] = ch < ' ' || ch > '~' ? '.' : ch;
				}
				t[k] = 0;
				os_log("crash text: %s\r\n", t);
				break;
			}
			at += 16 + pad + len;
		}
	}
}
static int is_crashed(void)
{
	uint32_t s = 0;

	if (crashed)
		return 1;
	if (ipc_smp2p_get(&I, "slave-kernel", &s) || !(s & SLAVE_FATAL))
		return 0;
	crashed = 1;
	os_log("%u ms THE WI-FI PROCESSOR CRASHED\r\n", age());
	crash_text();
	return 1;
}
/* once per second: did the radio touch memory it must not touch? */
static void watch(void)
{
	u32 f, g;

	if (now_ms() - t_watch < 1000)
		return;
	t_watch = now_ms();
	f = os_rd(BANK70 + 0x58) & 0x800001FF; g = os_rd(SMMU + 0x48);
	if (!f && !g)
		return;
	if (drv_count.faults++ < 20)
		os_log("%u ms wall fault %x address %x %x, global %x\r\n", age(), f, os_rd(BANK70 + 0x64), os_rd(BANK70 + 0x60), g);
	os_wr(BANK70 + 0x58, f);
}
static int turn(void)		/* everything that is not the radio. 1 = something moved */
{
	int m = ipc_poll(&I);

	watch();
	if (!W.err && is_crashed())
		W.err = E_CRASHED;
	if (!W.err && !closing && os_stop())
		W.err = E_STOP;
	if (joining && os_cancelled() >= now_rq.seq)
		W.cancel = 1;
	return m;
}

/* ---- radio registers ---- */
static int awake(void)
{
	uint64_t t = os_us();

	while (os_rd(RADIO + 0x30008) != 8)
		if (os_us() - t > 100000)
			return 0;
	return 1;
}
static int allowed(u32 o, int write)
{
	if (W.err && W.err != E_STOP)	/* a stop only ends the waiting, nothing half said */
		return 0;
	if (radio_on && is_crashed()) {
		W.err = E_CRASHED;
		return 0;
	}
	if (radio_on && !(o & 3)) {
		if (write && o >= 0x32000 && o < 0x32060)
			return 1;
		if (o >= 0x240000 && o < 0x24C00C) {
			if (awake())
				return 1;
			os_log("%u ms core asleep before register %x\r\n", age(), o);
			W.err = E_ASLEEP;
			return 0;
		}
	}
	os_log("%u ms REFUSED: register %x\r\n", age(), o);
	W.err = E_REFUSED;
	return 0;
}
static u32 p_rd(void *c, u32 o) { (void)c; return allowed(o, 0) ? os_rd(RADIO + o) : 0; }
static void p_wr(void *c, u32 o, u32 v) { (void)c; if (allowed(o, 1)) os_wr(RADIO + o, v); }
static u32 p_ms(void *c) { (void)c; return now_ms(); }
static void p_idle(void *c) { (void)c; os_idle(turn()); }
static void p_rnd(void *c, u8 *p, u32 n) { (void)c; os_random(p, n); }
static void p_log(void *c, const char *s, u32 a, u32 b) { (void)c; os_log("%u ms %s %x %x\r\n", age(), s, a, b); }
static plat_t plat = { 0, p_rd, p_wr, 0, p_ms, p_idle, p_rnd, p_log, 0, 0, POOL, POOL_LEN };

/* ---- steps ---- */
static int page_good(void)
{
	u32 s = 0x811C9DC5; uint64_t made, now = os_us();

	for (u32 i = 0; i < H_SUM; i++)
		s = (s ^ hand(i)) * 0x01000193;
	if (hand(H_MAGIC0) != HAND_MAGIC0 || hand(H_MAGIC1) != HAND_MAGIC1 || hand(H_VERSION) != 1 || hand(H_SUM) != s)
		return 0;
	t0 = hand(H_START_LO) | (uint64_t)hand(H_START_HI) << 32;
	made = hand(H_DONE_LO) | (uint64_t)hand(H_DONE_HI) << 32;
	return t0 <= made && made <= now;
}
static int wall_good(void)
{
	u32 smr = os_rd(SMMU + 0x800 + 4 * 100), s2 = os_rd(SMMU + 0xC00 + 4 * 100), sc = os_rd(BANK70), tcr = os_rd(BANK70 + 0x30), tt = os_rd(BANK70 + 0x20), tt1 = os_rd(BANK70 + 0x24), mair = os_rd(BANK70 + 0x38);
	int good = smr == 0x800104C0 && s2 == 70 && sc == 0x127 && tcr == 0x00802020 && tt == HAND_BASE && tt1 == 0x00010000 && mair == 0x44;

	os_log("wall now: %x %x %x %x %x %x %x fault %x\r\n", smr, s2, sc, tcr, tt, tt1, mair, os_rd(BANK70 + 0x58));
	/* tables: exactly the 16 MB pool */
	for (u32 i = 0; i < 1024; i++) {
		u32 lo = os_rd(HAND_BASE + 8 * i), hi = os_rd(HAND_BASE + 8 * i + 4), want = 0, k = i - 512 - 0x1D;	/* 0x83A00000 >> 21 & 511 = 0x1D */

		if (i == 2)
			want = (HAND_BASE + 0x1000) | 3;
		else if (i >= 512 && k < 8)
			want = ((u32)POOL + k * 0x200000) | 0xE41;
		if (lo != want || hi) {
			os_log("wall table entry %d is %x %x\r\n", i, hi, lo);
			return 0;
		}
	}
	return good;
}
static const char *reach(int state, const char *sorry)
{
	for (u32 t = now_ms(); (int)I.wlfw.state != state;) {
		if (I.wlfw.state == W_FAILED || I.link == L_ERROR || now_ms() - t > 12000)
			return sorry;
		os_idle(ipc_poll(&I));
		watch();
		if (is_crashed())
			return "the Wi-Fi processor crashed";
	}
	return 0;
}
static const char *take_over(void)
{
	u32 t; int r;

	os_step("take over the Wi-Fi processor");
	r = ipc_adopt(&I, &iops, &icfg);
	if (!r)
		r = ipc_start(&I);
	if (r) {
		os_log("take over: %d\r\n", r);
		return "the Wi-Fi processor could not be taken over";
	}
	for (t = now_ms(); I.wlfw.state != W_FW_READY;) {
		if (I.wlfw.state == W_FAILED || I.link == L_ERROR || now_ms() - t > 60000)
			break;
		os_idle(ipc_poll(&I));
		watch();
		if (is_crashed())
			return "the Wi-Fi processor crashed at the take over";
		if (os_stop())
			return 0;
	}
	os_log("%u ms link %d, state %s, last trouble %x %x, chip %x board %x version %x\r\n", age(), I.link, wlfw_state_name(I.wlfw.state), I.wlfw.last_msg, I.wlfw.last_error, I.wlfw.chip_id, I.wlfw.board_id, I.wlfw.fw_version);
	if (I.wlfw.state != W_FW_READY || I.wlfw.last_error)
		return "the Wi-Fi processor does not get ready";
	return 0;
}

static const u16 chans[] = { 2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 5180, 5200, 5220, 5240, 5745, 5765, 5785, 5805, 5825 };
#define N2G 11u
#define NCH 20u

/* ---- frames ---- */
static struct { u32 n; u8 d[1600]; } held[4]; static u32 nheld;
/* the access point repeats this phone's own broadcasts: Windows must not see them, it would find its address in use.
 * Nothing may reach Windows before it knows that the login worked, the first key message is often faster */
static void rx_eth(void *c, const u8 *f, u32 n)
{
	(void)c;
	if (!memcmp(f + 6, W.mac, 6))
		return;
	if (!joining) {
		os_rx(f, n);
		return;
	}
	if (nheld < 4 && n <= sizeof held[0].d) {
		memcpy(held[nheld].d, f, n);
		held[nheld++].n = n;
	}
}
static void drain(void) { const uint8_t *f; uint32_t n; while (os_tx(&f, &n)) { os_tx_done(); drv_count.tx_drop++; } }
/* 0 nothing, 1 moved something, -1 the radio takes nothing any more */
static int pump(void)
{
	static u32 stuck; const uint8_t *f; uint32_t n; int moved = 0;

	if (!online || !W.up) {
		drain();
		stuck = 0;
		return 0;
	}
	for (int k = 0; k < 32 && os_tx(&f, &n); k++) {
		int good = n >= 14 && n <= 1514 && f[12] >= 6 && (W.authorized || (f[12] == 0x88 && f[13] == 0x8E));	/* a type, not an old length field */

		if (good && wl_send_eth(&W, f, n)) {
			if (!stuck)
				stuck = now_ms() | 1;
			return now_ms() - stuck > 5000 ? -1 : moved;
		}
		if (!good)
			drv_count.tx_drop++;
		else
			drv_count.tx++;
		stuck = 0;
		moved = 1;
		os_tx_done();
	}
	return moved;
}

/* ---- link ---- */
static void drop(void)		/* lets go of the network, says nothing to Windows */
{
	online = 0; t_on = 0;
	drain();
	W.cancel = 0;
	if ((W.st_vdev || W.st_peer) && wl_disconnect(&W) && !W.err)
		broken = "the radio does not let go of the network";
}
static void lost(int why, int reason)
{
	drv_count.lost++;
	/* a new kind of rate that does not work out in this place: the next login is a step slower */
	if (t_on && W.fp.ht && slow && (now_ms() - t_on < 20000 || !why)) {
		slow = slow > 1 ? 1 : 0;
		os_log("%u ms lost soon after a fast login, speed step %d from now on\r\n", age(), slow);
	}
	drop();
	os_lost(home, why, reason);
	os_state("READY, NOT CONNECTED");
}
static void leave(int tell)	/* because Windows wants it */
{
	int was = online;

	if (W.up)
		(void)wl_goodbye(&W);
	drop();
	if (was && tell)
		os_lost(home, LOST_BY_HOST, 0);
	if (was)
		os_state("READY, NOT CONNECTED");
}

/* ---- looking for networks ---- */
static u32 scan_t, scan_part;
static int cancelled(const struct sta_req *q) { return os_cancelled() >= q->seq; }
static void tell(u32 i)
{
	struct sta_bss b = { W.bss[i].bssid, W.fr[i], W.frl[i], W.probe[i], W.bss[i].chan, W.sig[i], now_ms() - W.seen[i] };

	os_bss(&b);
}
static int look(const struct sta_req *q, const u16 *ch, u32 n)
{
	ssid_t s[1 + RQ_NAMES]; u32 k = 1;

	s[0].len = 0;
	for (u32 i = 0; i < q->nname && i < RQ_NAMES; i++)
		if (q->name[i].len && q->name[i].len <= 32) {
			s[k].len = q->name[i].len;
			memcpy(s[k++].name, q->name[i].name, 32);
		}
	return wl_scan_start(&W, ch, n, s, q->passive ? 0 : k);
}
static void scan_end(int result)
{
	u32 n = 0, took = now_ms() - scan_t;

	scanning = 0;
	if (!W.err && !W.scan_done)
		(void)wl_scan_abort(&W);
	for (u32 i = 0; i < W.nbss; i++) {
		int mine = online && !memcmp(W.bss[i].bssid, home, 6);

		if (mine)
			drv_count.rssi = W.sig[i];
		if (mine || now_ms() - W.seen[i] <= took + 200) {
			tell(i);
			n++;
		}
	}
	os_log("%u ms scan %u: %u networks, result %d, %u ms\r\n", age(), scan_rq.seq, n, result, took);
	drv_count.scans++;
	os_done(&scan_rq, result);
}
static void scan_step(void)
{
	u32 took = now_ms() - scan_t, limit = scan_rq.max_ms < 2500 ? 2500 : scan_rq.max_ms > 12000 ? 12000 : scan_rq.max_ms;

	if (cancelled(&scan_rq)) {
		scan_end(DONE_CANCELLED);
		return;
	}
	if (W.scan_done && !W.scan_bad && !scan_part) {
		scan_part = 1;
		if (look(&scan_rq, chans + N2G, NCH - N2G))
			scan_end(DONE_FAILED);
		return;
	}
	if (W.scan_done || took > limit)	/* what was found until then is good */
		scan_end(W.scan_bad ? DONE_FAILED : DONE_OK);
}

/* ---- login ---- */
static u16 freq(u32 c) { return (u16)(c < 14 ? 2407 + 5 * c : 5000 + 5 * c); }
static int fits(const struct sta_req *q, int i)
{
	bss_t *b = &W.bss[i];

	if (!b->ssid_len) {			/* hidden: Windows knows the name */
		b->ssid_len = q->name[0].len;
		memcpy(b->ssid, q->name[0].name, 32);
	}
	return b->ssid_len == q->name[0].len && !memcmp(b->ssid, q->name[0].name, b->ssid_len) && (q->open ? b->open : b->rsn_ok && b->rsn_len);
}
static void find_again(const struct sta_req *q, u32 c)	/* it is not on the list (any more): ask on its channel */
{
	u16 f = freq(c); u32 k = 0, t = now_ms();

	while (k < NCH && chans[k] != f)
		k++;
	if (k == NCH || look(q, &f, 1))
		return;
	while (!W.scan_done && !W.err && !W.cancel && now_ms() - t < 2000) {
		wl_poll(&W);
		os_idle(turn());
	}
	if (!W.scan_done && !W.err)
		(void)wl_scan_abort(&W);
}
/* Windows' list is not in a useful order: best speed first, the ones not heard last */
static void best_first(const struct sta_req *q, u8 (*c)[6], u8 *ch, u32 n)
{
	u32 v[RQ_BSS];

	for (u32 k = 0; k < n; k++) {
		int i = wl_find(&W, c[k]);

		v[k] = i < 0 || !fits(q, i) ? 0 : 1 + fast_worth(&W.svc, &W.bss[i], W.sig[i], W.fast);
	}
	for (u32 k = 1; k < n; k++)
		for (u32 j = k; j && v[j] > v[j - 1]; j--) {
			u32 t = v[j]; u8 m[6], h = ch[j];

			v[j] = v[j - 1]; v[j - 1] = t;
			ch[j] = ch[j - 1]; ch[j - 1] = h;
			memcpy(m, c[j], 6); memcpy(c[j], c[j - 1], 6); memcpy(c[j - 1], m, 6);
		}
	for (u32 k = 0; k < n; k++) {
		int i = wl_find(&W, c[k]);

		if (v[k])
			os_log("   choice %u: channel %d, %d dBm, HT %d VHT %d, worth %u\r\n", k + 1, ch[k], W.sig[i], W.bss[i].has_ht, W.bss[i].has_vht, v[k] >> 8);
	}
}
static void join(struct sta_req *q)
{
	u32 t = now_ms(), told = 0; int won = 0, was = online; u8 old[6], cand[RQ_BSS][6], ch[RQ_BSS]; u32 n = q->nbss < RQ_BSS ? q->nbss : RQ_BSS;

	memcpy(old, home, 6);
	memcpy(cand, q->bssid, sizeof cand); memcpy(ch, q->chan, sizeof ch);
	if (W.up)
		(void)wl_goodbye(&W);
	drop();
	joining = 1; nheld = 0; W.cancel = 0;
	os_state("LOGGING IN");
	if (!n)			/* no list from Windows: the own one, by name */
		for (u32 i = 0; i < W.nbss && n < RQ_BSS; i++)
			if (fits(q, (int)i)) {
				memcpy(cand[n], W.bss[i].bssid, 6);
				ch[n++] = W.bss[i].chan;
			}
	W.fast = os_speed();
	if (W.fast > slow)
		W.fast = slow;
	best_first(q, cand, ch, n);
	for (u32 k = 0; k < n && !won && !W.err && !W.cancel && !broken && now_ms() - t < 9000; k++) {
		struct sta_join j; int i = wl_find(&W, cand[k]), r;

		if (i < 0 || !fits(q, i)) {
			find_again(q, ch[k]);
			i = wl_find(&W, cand[k]);
			if (i < 0 || !fits(q, i) || W.err || W.cancel) {
				os_log("%u ms login %u: access point %u of %u not usable\r\n", age(), q->seq, k + 1, n);
				continue;
			}
		}
		r = wl_assoc(&W, i);
		if (r && W.fp.ht && !W.err && !W.cancel && (r == -2 || (r == -7 && W.resp_status != 17))) {	/* 17: full, no matter how */
			int f = W.fast;

			os_log("%u ms fast login refused: %d, status %x. Now with the old rates\r\n", age(), r, W.resp_status);
			W.fast = 0;
			r = wl_assoc(&W, i);
			W.fast = f;
		}
		os_log("%u ms login %u: access point %u of %u, channel %d, %d dBm: %d, status %x\r\n", age(), q->seq, k + 1, n, W.bss[i].chan, W.sig[i], r, W.resp_status);
		won = !r && W.up;
		if (won)
			os_log("   speed kind %d, %d MHz, up to %u kbit/s, flags mode %d center %d\r\n", W.fp.vht && W.fp.kbps > 54000 ? 2 : W.fp.kbps > 54000 ? 1 : 0, 20 << W.fp.bw, W.fp.kbps, W.fp.mode, W.fp.cf);
		memset(&j, 0, sizeof j);
		j.ok = won; j.open = q->open; j.chan = W.bss[i].chan; j.rssi = W.sig[i]; j.status = W.resp_status; j.step = r;
		j.bssid = W.bss[i].bssid;
		j.kbps = W.fp.kbps; j.mhz = 20 << W.fp.bw; j.kind = W.fp.kbps == 54000 ? 0 : W.fp.vht ? 2 : 1;
		if (won) {
			memcpy(home, W.bss[i].bssid, 6);
			online = 1;
			drv_count.connects++;
			t_on = q->open ? now_ms() : 0;
			drv_count.rssi = j.rssi;
			j.req = W.areq; j.nreq = W.areq_len; j.resp = W.arsp; j.nresp = W.arsp_len;
			j.bss = (struct sta_bss){ W.bss[i].bssid, W.fr[i], W.frl[i], W.probe[i], W.bss[i].chan, W.sig[i], now_ms() - W.seen[i] };
		} else
			drop();
		told++;
		os_joined(&j);
	}
	if (!won && was)
		os_lost(old, LOST_BY_HOST, 0);
	os_log("%u ms login %u: %s after %u ms, %u key messages waiting\r\n", age(), q->seq, won ? "yes" : W.cancel ? "cancelled" : told ? "no" : "network not found", now_ms() - t, nheld);
	os_state(!won ? "LOGIN FAILED" : q->open ? "CONNECTED" : "LOGGED IN, WAITING FOR THE KEYS");
	os_done(q, won ? DONE_OK : W.cancel ? DONE_CANCELLED : DONE_FAILED);
	W.cancel = 0;
	joining = 0;
	for (u32 i = 0; won && i < nheld; i++)
		os_rx(held[i].d, held[i].n);
	nheld = 0;
}
static int key(struct sta_req *q)
{
	int r;

	if (!online || !W.up)
		return -1;
	/* message 4 of the key exchange must be out before the key is in, it is on its way through Windows */
	if (!q->group)
		for (u32 t = now_ms(); W.m4wait && W.up && !W.err && now_ms() - t < 300;) {
			wl_poll(&W);
			(void)pump();
			os_idle(turn());
		}
	if (!q->group && W.m4wait)
		os_log("%u ms key %u: message 4 not seen\r\n", age(), q->seq);
	W.m4wait = 0;
	r = wl_key(&W, q->group, q->idx, q->key, q->rsc);
	os_log("%u ms key %u: %s %u: %d\r\n", age(), q->seq, q->group ? "group" : "pair", q->idx, r);
	return r;
}

static void serve(struct sta_req *q)
{
	if (scanning && q->kind != RQ_KEY)
		scan_end(DONE_CANCELLED);
	switch (q->kind) {
	case RQ_SCAN:
		if (!soft_on || cancelled(q)) {
			os_done(q, DONE_CANCELLED);
			return;
		}
		scan_rq = *q;
		scan_t = now_ms(); scan_part = 0; scanning = 1;
		if (look(q, chans, N2G))
			scan_end(DONE_FAILED);
		return;
	case RQ_JOIN:
		if (!soft_on || cancelled(q))
			os_done(q, DONE_CANCELLED);
		else
			join(q);
		return;
	case RQ_KEY:
		q->on = (uint8_t)key(q);
		wipe(q->key, sizeof q->key);
		os_done(q, q->on ? DONE_FAILED : DONE_OK);
		return;
	case RQ_RADIO:
		soft_on = q->on;
		if (!soft_on)
			leave(1);
		os_state(soft_on ? "READY, NOT CONNECTED" : "SWITCHED OFF IN WINDOWS");
		break;
	case RQ_LEAVE:
		leave(1);
		break;
	case RQ_RESET:
		leave(0);
		break;
	default:
		os_done(q, DONE_FAILED);
		return;
	}
	os_log("%u ms request %u kind %d done\r\n", age(), q->seq, q->kind);
	os_done(q, DONE_OK);
}
/* until something breaks or Windows ends it */
static void station_loop(void)
{
	u32 seen = 0, last = now_ms();

	while (!W.err && !broken) {
		int moved = 0, r;

		wl_poll(&W);
		if (W.err)
			break;
		if (online && !W.up) {
			lost(W.bye == 0xC0 ? LOST_DEAUTH : W.bye == 0xA0 ? LOST_DISASSOC : LOST_SIGNAL, W.bye_reason);
			continue;
		}
		if (online && !W.authorized && W.ptk_in && (W.gtk_in || now_ms() - W.t_ptk > 300)) {
			r = wl_authorize(&W);
			t_on = now_ms();
			os_log("%u ms keys in, port open: %d\r\n", age(), r);
			os_state("CONNECTED");
		}
		if (scanning)
			scan_step();
		if (W.err || broken)
			break;
		if (os_next(&now_rq)) {
			serve(&now_rq);
			wipe(&now_rq, sizeof now_rq);
			moved = 1;
			continue;
		}
		r = pump();
		if (r < 0) {
			os_log("%u ms the radio sends nothing any more\r\n", age());
			lost(LOST_SIGNAL, 0);
			continue;
		}
		moved |= r;
		if (W.stat_rx + W.tx_ok != seen) {
			seen = W.stat_rx + W.tx_ok;
			drv_count.rx = W.stat_rx; drv_count.tx_fail = W.tx_fail;
			moved = 1;
		}
		if (now_ms() - t_ipc >= 5) {
			t_ipc = now_ms();
			turn();
		}
		if (now_ms() - last >= (online && now_ms() - t_on < 180000 ? 10000u : 60000u)) {
			last = now_ms();
			if (online)
				os_log("%u ms bundles old %u HT %u VHT %u, 20/40/80 MHz %u %u %u, rates %u %u %u %u %u %u %u %u %u %u\r\n", age(), W.rxkind[0], W.rxkind[1], W.rxkind[2], W.rxbw[0], W.rxbw[1], W.rxbw[2],
					W.rxmcs[0], W.rxmcs[1], W.rxmcs[2], W.rxmcs[3], W.rxmcs[4], W.rxmcs[5], W.rxmcs[6], W.rxmcs[7], W.rxmcs[8], W.rxmcs[9]);
			os_log("%u ms frames in %u dropped %u, out %u failed %u not sent %u, scans %u\r\n", age(), W.stat_rx, W.stat_drop, W.tx_ok, W.tx_fail, drv_count.tx_drop, drv_count.scans);
		}
		os_idle(moved);
	}
}

const char *drv_run(const uint8_t mac[6])
{
	const char *sorry, *why = ""; uint32_t s = 0; int r;

	radio_on = closing = crashed = station = 0; W.err = 0;
	joining = scanning = online = 0; soft_on = 1; broken = 0; slow = 3; t_on = 0;
	os_step("look at the page from UEFI");
	if (!page_good())
		return "UEFI did not start the Wi-Fi processor";
	if (hand(H_USED))
		return "already used since the last start, restart the phone";
	os_log("processor started %u ms ago, hand-over %x, exit %x votes %x processor %x wall %x %x %x faults %x %x at %u ms\r\n", age(), hand(H_SLAVE), hand(H_EXIT), hand(H_EXIT_VOTES), hand(H_EXIT_SLAVE), hand(H_EXIT_SMR), hand(H_EXIT_S2CR),
		hand(H_EXIT_SCTLR), hand(H_EXIT_FSR), hand(H_EXIT_GFSR), (u32)(((hand(H_EXIT_LO) | (uint64_t)hand(H_EXIT_HI) << 32) - t0) / 1000));
	if (!wall_good())
		return "the memory wall for the radio is gone";
	os_wr(HAND_PAGE + 4 * H_USED, 1);
	os_dsb();
	t_watch = t_ipc = now_ms();

	sorry = take_over();
	if (sorry || I.wlfw.state != W_FW_READY)
		return sorry;
	if (ipc_smp2p_get(&I, "slave-kernel", &s) || !(s & SLAVE_READY))
		return "the Wi-Fi processor is not running";
	os_step("radio on");
	if (ipc_wlan_on(&I, &wlfw_cfg_adrastea, 0))
		return "radio could not be switched on";
	sorry = reach(W_RUNNING, "radio on: no good answer");
	if (sorry)
		return sorry;
	(void)awake();
	os_log("%u ms radio awake %x, shadow table %x\r\n", age(), os_rd(RADIO + 0x30008), os_rd(RADIO + 0x300E0));
	if (os_rd(RADIO + 0x30008) != 8 || os_rd(RADIO + 0x300E0) != 0xF860B9)
		return "the radio is not as expected";
	os_step("channels and hello");
	radio_on = closing = 1;	/* under 20 s, and it can only be ended properly once it is through */
	plat.pool = os_mem(POOL);
	if (wl_attach(&W, &plat)) {
		radio_on = 0;
		return "channels not ready";
	}
	r = wl_bringup(&W, mac);
	os_log("%u ms hello: %d, trouble %d\r\n", age(), r, W.err);
	if (!r) {
		W.rx_eth = rx_eth;
		station = 1;
		if (wl_station(&W) || wl_channels(&W, chans, NCH))
			r = -20;
	}
	closing = 0;
	if (r) {
		sorry = W.err == E_CRASHED ? "the Wi-Fi processor crashed at the hello" : "the radio did not answer as expected";
		goto off;
	}
	os_step("ready");
	os_state("READY, NOT CONNECTED");
	os_ready(1);
	station_loop();
	sorry = broken;
	os_log("%u ms end of work: trouble %d, %s\r\n", age(), W.err, broken ? broken : "-");
	if (scanning) {
		scanning = 0;
		os_done(&scan_rq, DONE_CANCELLED);
	}
	if (online && W.err != E_STOP) {
		online = 0;
		os_lost(home, LOST_SIGNAL, 0);
	}
	os_ready(0);

off:	/* leave in the order Linux uses. A crashed or confused radio is not touched again */
	closing = 1;
	if (W.err == E_STOP)
		W.err = 0;
	if (!W.err && W.have_wready) {
		os_step("radio off");
		(void)wl_scan_abort(&W);
		if (W.up)
			wl_goodbye(&W);
		if (W.st_vdev || W.st_peer)
			(void)wl_disconnect(&W);
		if (!W.err && station)
			(void)wl_station_off(&W);
		if (!W.err)
			os_log("suspend: %d\r\n", wl_suspend(&W));
	}
	radio_on = 0;
	wipe(&W.supp, sizeof W.supp);
	if (W.err == E_CRASHED)
		return "the Wi-Fi processor crashed";
	if (W.err)
		sorry = "the channels to the radio broke";
	if (!ipc_wlan_off(&I)) {
		why = reach(W_FW_READY, "radio off: no good answer");
		if (why)
			os_log("%s\r\n", why);
	}
	return sorry;
}
