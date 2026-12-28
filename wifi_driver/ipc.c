/* SPDX-License-Identifier: MPL-2.0 */
/* SMEM, SMP2P, GLINK and QRTR for the WPSS link. See ipc.h. */
#include "ipc.h"

#define CTRL_PORT	0xfffffffeu
#define ANY_NODE	0xffffffffu
#define LCID		1u		/* the only channel */
#define GRANULE(x)	(((x) + 7u) & ~7u)

static const struct ipc_intent_cfg default_intents[] = { { 0x800, 5 }, { 0x2000, 3 }, { 0x4400, 2 } };

const char *ipc_event_name(uint32_t code)
{
	static const char *const n[] = { "NONE",
#define X(e) #e,
		IPC_EVENTS(X)
#undef X
	};
	return code < EV_COUNT ? n[code] : "?";
}

void ipc_ev(struct ipc *s, uint32_t code, uint32_t a, uint32_t b, uint32_t c)
{
	if (s->ops.event)
		s->ops.event(s->ops.ctx, code, a, b, c);
}

static uint32_t rd(struct ipc *s, uint32_t off) { return s->ops.rd32(s->ops.ctx, off); }
static void wr(struct ipc *s, uint32_t off, uint32_t v) { s->ops.wr32(s->ops.ctx, off, v); }
static void mb(struct ipc *s) { s->ops.mb(s->ops.ctx); }
static uint32_t now(struct ipc *s) { return s->ops.now_ms(s->ops.ctx); }
static void bell(struct ipc *s, uint32_t sig) { mb(s); s->ops.doorbell(s->ops.ctx, sig); }

static uint32_t get32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t get16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
/* 4 characters of a string as a little endian word, zero after the end */
static uint32_t name_word(const char *n, uint32_t word)
{
	uint32_t i, len = 0, v = 0;

	while (n[len])
		len++;
	for (i = 0; i < 4; i++)
		if (word * 4 + i < len)
			v |= (uint32_t)(uint8_t)n[word * 4 + i] << (8 * i);
	return v;
}

/* ------------------------------------------------------------------ SMEM */

static int smem_bad(struct ipc *s, uint32_t why, uint32_t b, uint32_t c)
{
	ipc_ev(s, EV_SMEM_BAD, why, b, c);
	return IPC_E_SMEM;
}

static int smem_open(struct ipc *s)
{
	uint32_t size = s->cfg.smem_size, toc = size - 4096, i, n, e, ver, info;
	uint32_t glob = 0, glob_size = 0;

	ver = rd(s, 64 + 7 * 4);
	if (rd(s, 192) != 1)
		return smem_bad(s, 1, rd(s, 192), ver);
	if (ver >> 16 != 12)
		return smem_bad(s, 2, ver, 0);
	if (rd(s, toc) != 0x434f5424 || rd(s, toc + 4) != 1)	/* "$TOC", version 1 */
		return smem_bad(s, 3, rd(s, toc), rd(s, toc + 4));
	n = rd(s, toc + 8);
	if (n > (4096 - 32) / 48)
		return smem_bad(s, 4, n, 0);
	s->part = 0;
	for (i = 0; i < n; i++) {
		uint32_t off, sz, hosts, a, b;

		e = toc + 32 + i * 48;
		off = rd(s, e);
		sz = rd(s, e + 4);
		hosts = rd(s, e + 12);
		a = hosts & 0xffff;
		b = hosts >> 16;
		if (!off || !sz)
			continue;
		if (a == 0xfffe && b == 0xfffe) {
			glob = off;
			glob_size = sz;
		} else if ((a == IPC_HOST_APPS && b == IPC_HOST_WPSS) ||
			   (b == IPC_HOST_APPS && a == IPC_HOST_WPSS)) {
			s->part = off;
			s->part_size = sz;
			s->cacheline = rd(s, e + 16);
		}
	}
	info = toc + 32 + n * 48;
	s->items = 512;
	if (info + 20 <= size && rd(s, info) == 0x49494953)	/* "SIII" */
		s->items = rd(s, info + 16) & 0xffff;
	if (!s->part) {				/* no private partition: the global one is used */
		s->part = glob;
		s->part_size = glob_size;
		s->cacheline = 0;
	}
	if (!s->part || (s->part & 7) || s->part >= size || s->part_size > size - s->part || s->part_size < 64)
		return smem_bad(s, 5, s->part, s->part_size);
	if (rd(s, s->part) != 0x54525024)			/* "$PRT" */
		return smem_bad(s, 6, s->part, rd(s, s->part));
	if (rd(s, s->part + 8) != s->part_size)
		return smem_bad(s, 7, rd(s, s->part + 8), s->part_size);
	ipc_ev(s, EV_SMEM_OPEN, ver, s->items, s->part);
	return IPC_OK;
}

/* 0 = found, 1 = not there, < 0 = the heap is damaged */
static int smem_find(struct ipc *s, uint32_t item, uint32_t *off, uint32_t *len)
{
	uint32_t pos = 32, end = rd(s, s->part + 12), cached = rd(s, s->part + 16);
	uint32_t w, size, pad, line;

	if (end < 32 || end > cached || cached > s->part_size)
		return smem_bad(s, 8, end, cached);
	mb(s);
	while (pos + 16 <= end) {
		w = rd(s, s->part + pos);
		size = rd(s, s->part + pos + 4);
		pad = rd(s, s->part + pos + 8);
		if ((w & 0xffff) != 0xa5a5 || size > end - pos - 16 || (size & 7) ||
		    (pad >> 16) > end - pos - 16 - size || (pad & 0xffff) > size || (pad >> 16 & 7))
			return smem_bad(s, 9, pos, w);
		if (w >> 16 == item) {
			*off = s->part + pos + 16 + (pad >> 16);
			*len = size - (pad & 0xffff);
			return 0;
		}
		pos += 16 + (pad >> 16) + size;
	}
	if (pos != end)
		return smem_bad(s, 16, pos, end);
	/* entries for cached use grow down from the end, the data lies below its header */
	line = s->cacheline < 16 ? 16 : s->cacheline;
	if (line > 4096 || (line & (line - 1)))
		return 1;
	pos = s->part_size;
	while (pos >= cached + line) {
		w = rd(s, s->part + pos - line);
		size = rd(s, s->part + pos - line + 4);
		pad = rd(s, s->part + pos - line + 8);
		if ((w & 0xffff) != 0xa5a5 || size > pos - line - cached || (size & 7) || (pad & 0xffff) > size)
			return smem_bad(s, 10, pos, w);
		if (w >> 16 == item) {
			*off = s->part + pos - line - size;
			*len = size - (pad & 0xffff);
			return 0;
		}
		pos -= line + size;
	}
	return 1;
}

/* find the item or allocate it; new memory is not cleared here */
static int smem_get(struct ipc *s, uint32_t item, uint32_t want, uint32_t *off, uint32_t *len)
{
	uint32_t top, need = 16 + GRANULE(want);
	int r;

	if (item >= s->items)
		return smem_bad(s, 11, item, s->items);
	if (s->ops.lock(s->ops.ctx))
		return smem_bad(s, 12, item, 0);
	mb(s);
	r = smem_find(s, item, off, len);
	if (r == 0) {
		ipc_ev(s, EV_SMEM_FOUND, item, *off, *len);
	} else if (r > 0) {
		top = rd(s, s->part + 12);
		if (need > rd(s, s->part + 16) - top) {
			r = smem_bad(s, 13, item, top);
		} else {
			wr(s, s->part + top, 0xa5a5u | item << 16);
			wr(s, s->part + top + 4, GRANULE(want));
			wr(s, s->part + top + 8, GRANULE(want) - want);
			wr(s, s->part + top + 12, 0);
			mb(s);		/* the entry must be complete before it becomes reachable */
			wr(s, s->part + 12, top + need);
			*off = s->part + top + 16;
			*len = want;
			ipc_ev(s, EV_SMEM_ALLOC, item, *off, *len);
			r = 0;
		}
	}
	mb(s);
	s->ops.unlock(s->ops.ctx);
	if (r == 0 && (*len < want || (*off & 3)))
		return smem_bad(s, 14, item, *len);
	return r;
}

/* ----------------------------------------------------------------- SMP2P */
/* item: magic, version | features << 8, local | remote << 16, total | valid << 16, flags,
 *       then 16 x { name[16], value } */

static int s2_entry(struct ipc *s, uint32_t item, uint32_t count, const char *name)
{
	uint32_t i, w;

	for (i = 0; i < count; i++) {
		for (w = 0; w < 4; w++)
			if (rd(s, item + 20 + i * 20 + w * 4) != name_word(name, w))
				break;
		if (w == 4)
			return (int)i;
	}
	return -1;
}

static uint32_t s2_count(struct ipc *s, uint32_t item)
{
	uint32_t n = rd(s, item + 12) >> 16;

	return n > IPC_SMP2P_ENTRIES ? IPC_SMP2P_ENTRIES : n;
}

int ipc_smp2p_set(struct ipc *s, const char *name, uint32_t mask, uint32_t val)
{
	uint32_t n, w, old, e;
	int i;

	if (!s->s2_out)
		return IPC_E_STATE;
	n = s2_count(s, s->s2_out);
	i = s2_entry(s, s->s2_out, n, name);
	if (i < 0) {
		if (n >= IPC_SMP2P_ENTRIES)
			return IPC_E_SPACE;
		e = s->s2_out + 20 + n * 20;
		for (w = 0; w < 4; w++)
			wr(s, e + w * 4, name_word(name, w));
		wr(s, e + 16, val & mask);
		mb(s);
		wr(s, s->s2_out + 12, IPC_SMP2P_ENTRIES | (n + 1) << 16);
	} else {
		e = s->s2_out + 20 + (uint32_t)i * 20;
		old = rd(s, e + 16);
		if (old == ((old & ~mask) | (val & mask)))
			return IPC_OK;
		wr(s, e + 16, (old & ~mask) | (val & mask));
	}
	bell(s, IPC_SIG_SMP2P);
	return IPC_OK;
}

int ipc_smp2p_get(struct ipc *s, const char *name, uint32_t *val)
{
	int i;

	if (!s->s2_in)
		return IPC_E_STATE;
	i = s2_entry(s, s->s2_in, s2_count(s, s->s2_in), name);
	if (i < 0)
		return IPC_E_STATE;
	*val = rd(s, s->s2_in + 20 + (uint32_t)i * 20 + 16);
	return IPC_OK;
}

static int s2_init(struct ipc *s)
{
	/* the entries and their order are the ones the phone's own kernel announces */
	static const char *const names[] = { "master-kernel", "wlan", "wlan_soc_wake", "wlan_ep_power_save" };
	uint32_t len, i;
	int r = smem_get(s, IPC_SMP2P_ITEM_OUT, 340, &s->s2_out, &len);

	if (r) {
		s->s2_out = 0;
		return r;
	}
	for (i = 0; i < 340; i += 4)
		wr(s, s->s2_out + i, 0);
	wr(s, s->s2_out, 0x504d5324);
	wr(s, s->s2_out + 8, IPC_HOST_APPS | IPC_HOST_WPSS << 16);
	wr(s, s->s2_out + 12, IPC_SMP2P_ENTRIES);
	mb(s);
	wr(s, s->s2_out + 4, 2u | 1u << 8);		/* version 2, restart acknowledge */
	mb(s);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		ipc_smp2p_set(s, names[i], 0xffffffffu, 0);
	return IPC_OK;
}

static int s2_poll(struct ipc *s)
{
	uint32_t in, out, flags, n, i, v, len;
	int moved = 0;

	if (!s->s2_out || s->s2_fail)
		return 0;
	if (!s->s2_in) {
		int r = smem_find(s, IPC_SMP2P_ITEM_IN, &in, &len);

		if (r < 0)
			s->s2_fail = 1;
		if (r || len < 340 || (in & 3))
			return 0;
		s->s2_in = in;
		ipc_ev(s, EV_SMEM_FOUND, IPC_SMP2P_ITEM_IN, in, len);
	}
	in = rd(s, s->s2_in + 4);
	if (!(in & 0xff))
		return 0;
	mb(s);
	flags = rd(s, s->s2_in + 16);
	if (!s->s2_neg) {
		out = rd(s, s->s2_out + 4);
		if ((in & 0xff) == (out & 0xff)) {
			wr(s, s->s2_out + 4, (out & 0xff) | (out & in & 0xffffff00u));
			s->s2_neg = (out & in & 0x100) ? 2 : 1;
			ipc_ev(s, EV_SMP2P_VERSION, in, flags, 0);
			moved = 1;
		} else if ((in & 0xff) < (out & 0xff)) {
			wr(s, s->s2_out + 4, (out & 0xffffff00u) | (in & 0xff));
			bell(s, IPC_SIG_SMP2P);
			moved = 1;
		}
	}
	if (s->s2_neg == 2 && (flags & 1) != s->s2_ack) {
		ipc_ev(s, EV_SMP2P_RESTART, flags, 0, 0);
		for (i = 0; i < IPC_SMP2P_ENTRIES; i++)
			s->s2_val[i] = 0;
		s->s2_seen = 0;
		s->s2_ack ^= 1;
		wr(s, s->s2_out + 16, (rd(s, s->s2_out + 16) & ~2u) | s->s2_ack << 1);
		bell(s, IPC_SIG_SMP2P);
		moved = 1;
	}
	n = s2_count(s, s->s2_in);
	mb(s);
	if (n < s->s2_seen)
		s->s2_seen = n;
	for (i = 0; i < n; i++) {
		uint32_t e = s->s2_in + 20 + i * 20;

		if (i >= s->s2_seen) {
			ipc_ev(s, EV_SMP2P_NAME, i, rd(s, e), rd(s, e + 4));
			s->s2_val[i] = 0;
			s->s2_seen = i + 1;
		}
		v = rd(s, e + 16);
		if (v != s->s2_val[i]) {
			ipc_ev(s, EV_SMP2P_IN, i, s->s2_val[i], v);
			s->s2_val[i] = v;
			moved = 1;
		}
	}
	return moved;
}

/* ----------------------------------------------------------------- GLINK */

enum { G_VERSION, G_VERSION_ACK, G_OPEN, G_CLOSE, G_OPEN_ACK, G_INTENT, G_RX_DONE, G_INTENT_REQ,
       G_INTENT_REQ_ACK, G_DATA, G_CLOSE_ACK = 11, G_DATA_CONT, G_READ_NOTIF, G_RX_DONE_REUSE, G_SIGNALS };

/* descriptor words: tail and head of the local FIFO, then tail and head of the remote's */
#define D_TX_TAIL	(s->desc + 0)
#define D_TX_HEAD	(s->desc + 4)
#define D_RX_TAIL	(s->desc + 8)
#define D_RX_HEAD	(s->desc + 12)
#define TX_RESERVE	16u
#ifndef CHUNK_MAX
#define CHUNK_MAX	8192u
#endif

static void qrtr_rx(struct ipc *s, const uint8_t *p, uint32_t len);
static void qrtr_reset(struct ipc *s);
static void qrtr_hello(struct ipc *s);

static void link_bad(struct ipc *s, uint32_t why, uint32_t b, uint32_t c)
{
	ipc_ev(s, EV_GLINK_BAD, why, b, c);
	s->link = L_ERROR;
	wlfw_gone(s);
}

static void ctl(struct ipc *s, uint32_t cmd, uint32_t p1, uint32_t p2, const uint32_t *extra)
{
	struct ipc_ctl *c = &s->ctl[s->ctl_w % IPC_CTLQ];

	if (s->ctl_w - s->ctl_r >= IPC_CTLQ) {	/* cannot happen: reading stops well before */
		link_bad(s, 1, cmd, p1);
		return;
	}
	c->w[0] = cmd | p1 << 16;
	c->w[1] = p2;
	c->n = 2;
	if (extra) {
		c->w[2] = extra[0];
		c->w[3] = extra[1];
		c->n = 4;
	}
	s->ctl_w++;
}

/* -1 = no memory for it */
static int intent_add(struct ipc *s, uint32_t size)
{
	struct ipc_rx_intent *it;
	uint32_t ex[2];

	if (s->n_rxi >= IPC_MAX_RX_INTENTS || size > s->cfg.arena_size || !size ||
	    GRANULE(size) > s->cfg.arena_size - s->arena_used)
		return -1;
	it = &s->rxi[s->n_rxi++];
	it->buf = s->arena_used;
	it->size = size;
	it->fill = 0;
	it->bad = 0;
	s->arena_used += GRANULE(size);
	ex[0] = size;
	ex[1] = s->n_rxi;			/* ids start at 1 */
	ctl(s, G_INTENT, LCID, 1, ex);
	return 0;
}

static void channel_reset(struct ipc *s)
{
	uint32_t i;

	s->rcid = 0;
	s->ch_open_rx = s->ch_open_ack = s->intents_sent = 0;
	s->arena_used = s->n_rxi = 0;
	for (i = 0; i < IPC_MAX_TX_INTENTS; i++)
		s->txi[i].used = 0;
	s->ireq = 0;
	s->cur = 0;
	s->cur_off = 0;
	qrtr_reset(s);
}

static uint32_t tx_raw_space(struct ipc *s)
{
	uint32_t t = rd(s, D_TX_TAIL);

	if (t >= s->txf_size || (t & 3)) {
		link_bad(s, 2, t, s->txh);
		return 0;
	}
	return t > s->txh ? t - s->txh : s->txf_size - s->txh + t;
}

static void tx_word(struct ipc *s, uint32_t *h, uint32_t v)
{
	wr(s, s->txf + *h, v);
	*h += 4;
	if (*h >= s->txf_size)
		*h = 0;
}

static void tx_commit(struct ipc *s, uint32_t h, uint32_t w0, uint32_t w1)
{
	mb(s);				/* contents before the index */
	s->txh = h;
	wr(s, D_TX_HEAD, h);
	s->kick = 1;
	s->stat.tx_cmds++;
	ipc_ev(s, EV_GLINK_TX, w0, w1, h);
}

static int tx_room(struct ipc *s, uint32_t need)
{
	uint32_t sp = tx_raw_space(s), h;

	if (s->link == L_ERROR)
		return 0;
	if (sp >= need + TX_RESERVE) {
		s->notif = 0;
		return 1;
	}
	if (!s->notif && sp > 8) {		/* ask to be told when the reader has moved on */
		s->notif = 1;
		ipc_ev(s, EV_GLINK_FULL, need, sp, 0);
		h = s->txh;
		tx_word(s, &h, G_READ_NOTIF);
		tx_word(s, &h, 0);
		tx_commit(s, h, G_READ_NOTIF, 0);
	}
	return 0;
}

/* a free intent of the remote that takes len bytes, the smallest one */
static struct ipc_tx_intent *intent_pick(struct ipc *s, uint32_t len, int *exists)
{
	struct ipc_tx_intent *best = 0;
	uint32_t i;

	*exists = 0;
	for (i = 0; i < IPC_MAX_TX_INTENTS; i++) {
		struct ipc_tx_intent *it = &s->txi[i];

		if (!it->used || it->size < len)
			continue;
		*exists = 1;
		if (!it->busy && (!best || it->size < best->size))
			best = it;
	}
	return best;
}

static int tx_next_packet(struct ipc *s)
{
	struct ipc_tx_intent *it;
	const uint8_t *p;
	uint32_t len, t = now(s);
	int exists;

	if (s->pkt_r != s->pkt_w) {
		p = s->pkt[s->pkt_r % IPC_PKTQ].d;
		len = s->pkt[s->pkt_r % IPC_PKTQ].len;
		s->cur_big = 0;
	} else if (s->big_len) {
		p = s->big;
		len = s->big_len;
		s->cur_big = 1;
	} else {
		return 0;
	}
	it = intent_pick(s, len, &exists);
	if (it) {
		it->busy = 1;
		s->ireq = 0;
		s->cur = p;
		s->cur_len = len;
		s->cur_off = 0;
		s->cur_id = it->id;
		return 1;
	}
	if (!s->ireq) {				/* a busy one that fits gets a grace period */
		s->ireq = 1;
		s->ireq_n = 0;
		s->ireq_t = t;
		if (!exists)
			ctl(s, G_INTENT_REQ, LCID, len, 0);
	} else if (t - s->ireq_t > 500 * (s->ireq_n + 1u)) {
		if (++s->ireq_n > 20)
			link_bad(s, 3, len, (uint32_t)exists);
		else
			ctl(s, G_INTENT_REQ, LCID, len, 0);
	}
	return s->ctl_r != s->ctl_w;
}

static int glink_tx(struct ipc *s)
{
	int moved = 0;

	while (s->link != L_ERROR) {
		uint32_t h, i, w0;

		if (s->ctl_r != s->ctl_w && !s->cur_off) {
			struct ipc_ctl *c = &s->ctl[s->ctl_r % IPC_CTLQ];

			if (!tx_room(s, c->n * 4u))
				break;
			h = s->txh;
			for (i = 0; i < c->n; i++)
				tx_word(s, &h, c->w[i]);
			tx_commit(s, h, c->w[0], c->w[1]);
			s->ctl_r++;
		} else if (s->cur) {
			uint32_t left = s->cur_len - s->cur_off;
			uint32_t n = left > CHUNK_MAX ? CHUNK_MAX : left;

			if (!tx_room(s, 16 + GRANULE(n)))
				break;
			h = s->txh;
			w0 = (s->cur_off ? G_DATA_CONT : G_DATA) | LCID << 16;
			tx_word(s, &h, w0);
			tx_word(s, &h, s->cur_id);
			tx_word(s, &h, n);
			tx_word(s, &h, left - n);
			for (i = 0; i < GRANULE(n); i += 4) {
				const uint8_t *p = s->cur + s->cur_off;
				uint32_t v = 0, k;

				for (k = 0; k < 4 && i + k < n; k++)
					v |= (uint32_t)p[i + k] << (8 * k);
				tx_word(s, &h, v);
			}
			tx_commit(s, h, w0, s->cur_id);
			s->cur_off += n;
			if (s->cur_off == s->cur_len) {
				s->stat.tx_pkts++;
				if (s->cur_big)
					s->big_len = 0;
				else
					s->pkt_r++;
				s->cur = 0;
				s->cur_off = 0;
			}
		} else if (!s->ch_open_ack || !s->ch_open_rx || !tx_next_packet(s)) {
			break;
		}
		moved = 1;
	}
	if (s->link == L_ERROR)
		return 1;
	if (s->kick) {
		bell(s, IPC_SIG_GLINK);
		s->kick = 0;
		s->kick_t = now(s);
	} else {				/* a lost doorbell must not stop everything for good */
		uint32_t tail = rd(s, D_TX_TAIL);

		if (tail == s->txh || tail != s->kick_tail) {
			s->kick_tail = tail;
			s->kick_t = now(s);
		} else if (now(s) - s->kick_t > 100) {
			s->stat.rekicks++;
			ipc_ev(s, EV_GLINK_REKICK, s->txh, tail, 0);
			bell(s, IPC_SIG_GLINK);
			s->kick_t = now(s);
		}
	}
	return moved;
}

static uint32_t rx_word(struct ipc *s, uint32_t off)	/* off from the local tail */
{
	uint32_t p = s->rxt + off;

	if (p >= s->rxf_size)
		p -= s->rxf_size;
	return rd(s, s->rxf + p);
}

static void rx_data(struct ipc *s, uint32_t cid, uint32_t id, uint32_t chunk, uint32_t left)
{
	struct ipc_rx_intent *it;
	uint8_t *d;
	uint32_t i, v = 0;

	if (!s->ch_open_rx || cid != s->rcid || id == 0 || id > s->n_rxi) {
		s->stat.drops++;
		ipc_ev(s, EV_GLINK_DROP, 1, id, chunk);
		return;
	}
	it = &s->rxi[id - 1];
	if (chunk > it->size - it->fill || left > it->size - it->fill - chunk)
		it->bad = 1;
	if (!it->bad) {
		d = s->cfg.arena + it->buf + it->fill;
		for (i = 0; i < chunk; i++) {
			if (!(i & 3))
				v = rx_word(s, 16 + i);
			d[i] = (uint8_t)(v >> (8 * (i & 3)));
		}
		it->fill += chunk;
	}
	if (left)
		return;
	if (it->bad) {
		s->stat.drops++;
		ipc_ev(s, EV_GLINK_DROP, 2, id, chunk);
	} else {
		s->stat.rx_pkts++;
		qrtr_rx(s, s->cfg.arena + it->buf, it->fill);
	}
	it->fill = 0;
	it->bad = 0;
	ctl(s, G_RX_DONE_REUSE, LCID, id, 0);
}

static void rx_open(struct ipc *s, uint32_t cid, uint32_t w2, uint32_t w3, int ours)
{
	static const uint32_t name[2] = { 0x52435049, 0x00005254 };	/* "IPCRTR" */

	if (!ours) {
		ipc_ev(s, EV_GLINK_OTHER_CH, cid, w2, w3);
		return;
	}
	if (s->ch_open_rx)			/* the remote forgot the old channel */
		channel_reset(s);
	s->rcid = cid;
	s->ch_open_rx = 1;
	ctl(s, G_OPEN_ACK, cid, 0, 0);
	ctl(s, G_OPEN, LCID, 7, name);
}

static void intents_send(struct ipc *s)
{
	const struct ipc_intent_cfg *c = s->cfg.intents ? s->cfg.intents : default_intents;
	uint32_t n = s->cfg.intents ? s->cfg.n_intents : sizeof(default_intents) / sizeof(default_intents[0]);
	uint32_t i, k;

	s->intents_sent = 1;
	s->link = L_CHANNEL;
	ipc_ev(s, EV_GLINK_CH_OPEN, s->rcid, 0, 0);
	for (i = 0; i < n; i++)
		for (k = 0; k < c[i].count; k++)
			if (intent_add(s, c[i].size))
				ipc_ev(s, EV_GLINK_DROP, 3, i, c[i].size);
	qrtr_hello(s);
}

static void rx_intent(struct ipc *s, uint32_t cid, uint32_t size, uint32_t id)
{
	uint32_t i, slot = IPC_MAX_TX_INTENTS;

	if (!s->ch_open_rx || cid != s->rcid)
		return;
	for (i = IPC_MAX_TX_INTENTS; i-- > 0;)
		if (!s->txi[i].used)
			slot = i;
	for (i = 0; i < IPC_MAX_TX_INTENTS; i++)
		if (s->txi[i].used && s->txi[i].id == id)
			slot = i;
	if (slot == IPC_MAX_TX_INTENTS) {
		ipc_ev(s, EV_GLINK_DROP, 4, id, size);
		return;
	}
	s->txi[slot].used = 1;
	s->txi[slot].busy = 0;
	s->txi[slot].id = id;
	s->txi[slot].size = size;
}

static int glink_rx(struct ipc *s)
{
	uint32_t budget, i, off, len;
	int moved = 0;

	if (!s->rxf) {
		int r = smem_find(s, IPC_GLINK_ITEM_RX, &off, &len);

		if (r < 0) {
			link_bad(s, 4, 0, 0);
			return 1;
		}
		if (r)
			return 0;
		if (len < 64 || (len & 7) || (off & 3)) {
			link_bad(s, 5, off, len);
			return 1;
		}
		s->rxf = off;
		s->rxf_size = len;
		ipc_ev(s, EV_SMEM_FOUND, IPC_GLINK_ITEM_RX, off, len);
	}
	for (budget = 0; budget < 64 && s->link != L_ERROR; budget++) {
		uint32_t head = rd(s, D_RX_HEAD), avail, w0, w1, cmd, p1, need = 8, w2 = 0, w3 = 0;
		int ours = 1;

		if (head >= s->rxf_size) {
			link_bad(s, 6, head, s->rxt);
			break;
		}
		avail = head >= s->rxt ? head - s->rxt : s->rxf_size - s->rxt + head;
		/* every command may produce answers: stop reading while they pile up */
		if (avail < 8 || s->ctl_w - s->ctl_r > IPC_CTLQ - 32 || s->pkt_w - s->pkt_r > IPC_PKTQ - 4)
			break;
		mb(s);				/* index before contents */
		w0 = rx_word(s, 0);
		w1 = rx_word(s, 4);
		cmd = w0 & 0xffff;
		p1 = w0 >> 16;
		if (cmd == G_OPEN) {
			need = 8 + GRANULE(w1 & 0xffff);
		} else if (cmd == G_INTENT) {
			need = w1 > s->rxf_size / 8 ? s->rxf_size : 8 + w1 * 8;
		} else if (cmd == G_DATA || cmd == G_DATA_CONT) {
			need = 16;
			if (avail >= 16) {
				w2 = rx_word(s, 8);
				w3 = rx_word(s, 12);
				need = w2 > s->rxf_size ? s->rxf_size : 16 + GRANULE(w2);
			}
		} else if (cmd > G_SIGNALS || cmd == 10) {
			link_bad(s, 7, w0, w1);
			break;
		}
		if (need >= s->rxf_size) {
			link_bad(s, 8, w0, w1);
			break;
		}
		if (avail < need)
			break;			/* the rest is still being written */
		ipc_ev(s, EV_GLINK_RX, w0, w1, s->rxt);

		switch (cmd) {
		case G_VERSION:
			if (p1 == 1)
				s->features &= w1;
			ctl(s, G_VERSION_ACK, 1, s->features, 0);
			break;
		case G_VERSION_ACK:
			if (p1 == 1 && (w1 & s->features) == s->features) {
				s->ver_acked = 1;
				if (s->link == L_VERSION)
					s->link = L_UP;
				ipc_ev(s, EV_GLINK_UP, s->features, 0, 0);
			} else {
				s->features &= p1 == 1 ? w1 : 0;
				ctl(s, G_VERSION, 1, s->features, 0);
			}
			break;
		case G_OPEN: {
			static const char want[8] = "IPCRTR";
			uint32_t n = w1 & 0xffff;

			for (i = 0; i < 7; i++)
				if (i >= n || (uint8_t)(rx_word(s, 8 + (i & ~3u)) >> (8 * (i & 3))) != (uint8_t)want[i])
					ours = 0;
			if (n)
				w2 = rx_word(s, 8);
			if (n > 4)
				w3 = rx_word(s, 12);
			rx_open(s, p1, w2, w3, ours);
			break;
		}
		case G_OPEN_ACK:
			if (p1 == LCID && s->ch_open_rx && !s->ch_open_ack) {
				s->ch_open_ack = 1;
				intents_send(s);
			}
			break;
		case G_CLOSE:
			ctl(s, G_CLOSE_ACK, p1, 0, 0);
			if (s->ch_open_rx && p1 == s->rcid) {
				ipc_ev(s, EV_GLINK_CH_CLOSED, p1, 0, 0);
				channel_reset(s);
				s->link = L_UP;
				ctl(s, G_CLOSE, LCID, 0, 0);
			}
			break;
		case G_INTENT:
			for (i = 0; i < w1; i++)
				rx_intent(s, p1, rx_word(s, 8 + i * 8), rx_word(s, 12 + i * 8));
			break;
		case G_RX_DONE:
		case G_RX_DONE_REUSE:
			for (i = 0; i < IPC_MAX_TX_INTENTS; i++)
				if (s->ch_open_rx && p1 == s->rcid && s->txi[i].used && s->txi[i].id == w1) {
					s->txi[i].busy = 0;
					s->txi[i].used = cmd == G_RX_DONE_REUSE;
				}
			break;
		case G_INTENT_REQ:
			if (s->ch_open_rx && p1 == s->rcid) {
				int r = intent_add(s, w1);

				if (r)
					ipc_ev(s, EV_GLINK_DROP, 5, 0, w1);
				ctl(s, G_INTENT_REQ_ACK, LCID, r ? 0 : 1, 0);
			}
			break;
		case G_DATA:
		case G_DATA_CONT:
			rx_data(s, p1, w1, w2, w3);
			break;
		case G_READ_NOTIF:
			s->kick = 1;
			break;
		default:			/* INTENT_REQ_ACK, CLOSE_ACK, SIGNALS: nothing to do */
			break;
		}
		s->rxt += need;
		if (s->rxt >= s->rxf_size)
			s->rxt -= s->rxf_size;
		mb(s);				/* everything read before the space is given back */
		wr(s, D_RX_TAIL, s->rxt);
		s->stat.rx_cmds++;
		moved = 1;
	}
	return moved;
}

/* ------------------------------------------------------------------ QRTR */

enum { Q_DATA = 1, Q_HELLO, Q_BYE, Q_NEW_SERVER, Q_DEL_SERVER, Q_DEL_CLIENT, Q_RESUME_TX };

static void qrtr_reset(struct ipc *s)
{
	s->node = ANY_NODE;
	s->hello_sent = s->hello_rcvd = 0;
	s->pkt_r = s->pkt_w = 0;
	s->big_len = 0;
	s->flow_pending = 0;
	wlfw_gone(s);
}

static void qrtr_header(uint8_t *h, uint32_t type, uint32_t src_port, uint32_t node, uint32_t port,
			uint32_t size, uint32_t confirm)
{
	put32(h, 1);
	put32(h + 4, type);
	put32(h + 8, IPC_LOCAL_NODE);
	put32(h + 12, src_port);
	put32(h + 16, confirm);
	put32(h + 20, size);
	put32(h + 24, node);
	put32(h + 28, port);
}

static void qrtr_ctl(struct ipc *s, uint32_t type, uint32_t src_port, uint32_t node, uint32_t port,
		     uint32_t a, uint32_t b)
{
	struct ipc_pkt *k = &s->pkt[s->pkt_w % IPC_PKTQ];
	uint32_t i;

	if (s->pkt_w - s->pkt_r >= IPC_PKTQ)
		return;				/* cannot happen: reading stops before */
	for (i = 0; i < sizeof(k->d); i++)
		k->d[i] = 0;
	qrtr_header(k->d, type, src_port, node, port, 20, 0);
	put32(k->d + 32, type);
	put32(k->d + 36, a);
	put32(k->d + 40, b);
	k->len = 52;
	s->pkt_w++;
	ipc_ev(s, EV_QRTR_TX, type, node << 16 | (port & 0xffff), 20);
	if (s->ops.packet)
		s->ops.packet(s->ops.ctx, 1, k->d, k->len);
}

static void qrtr_hello(struct ipc *s)
{
	if (!s->hello_sent) {
		s->hello_sent = 1;
		qrtr_ctl(s, Q_HELLO, CTRL_PORT, s->node, CTRL_PORT, 0, 0);
	}
}

/* a QMI message of n bytes is ready in s->big + 32 */
void qrtr_send_data(struct ipc *s, uint32_t node, uint32_t port, uint32_t n)
{
	uint32_t i;

	s->flow_pending++;
	for (i = n; i & 3; i++)
		s->big[32 + i] = 0;
	qrtr_header(s->big, Q_DATA, IPC_LOCAL_PORT, node, port, n, s->flow_pending == 5);
	s->big_len = 32 + i;
	ipc_ev(s, EV_QRTR_TX, Q_DATA, node << 16 | (port & 0xffff), n);
	if (s->ops.packet)
		s->ops.packet(s->ops.ctx, 1, s->big, s->big_len);
}

static void qrtr_rx(struct ipc *s, const uint8_t *p, uint32_t len)
{
	uint32_t type, sn, sp, dn, dp, size, confirm, hl;

	if (s->ops.packet)
		s->ops.packet(s->ops.ctx, 0, p, len);
	if (len >= 32 && get32(p) == 1) {
		type = get32(p + 4);
		sn = get32(p + 8);
		sp = get32(p + 12);
		confirm = get32(p + 16);
		size = get32(p + 20);
		dn = get32(p + 24);
		dp = get32(p + 28);
		hl = 32;
	} else if (len >= 16 && p[0] == 3) {
		type = p[1];
		confirm = p[2] & 1;
		hl = 16u + p[3];
		size = get32(p + 4);
		sn = get16(p + 8);
		sp = get16(p + 10);
		dn = get16(p + 12);
		dp = get16(p + 14);
		if (sp == 0xfffe)
			sp = CTRL_PORT;
		if (dp == 0xfffe)
			dp = CTRL_PORT;
	} else {
		ipc_ev(s, EV_QRTR_BAD, 1, len, len >= 4 ? get32(p) : 0);
		return;
	}
	if (dp == 0xffff)
		dp = CTRL_PORT;
	if (size > len || hl > len || ((size + 3) & ~3u) + hl != len) {
		ipc_ev(s, EV_QRTR_BAD, 2, len, size);
		return;
	}
	p += hl;
	ipc_ev(s, EV_QRTR_RX, type, sn << 16 | (sp & 0xffff), size);
	if (s->node == ANY_NODE)
		s->node = sn;

	if (type == Q_DATA) {
		if (confirm) {
			s->stat.resumes++;
			qrtr_ctl(s, Q_RESUME_TX, dp, sn, sp, dn, dp);
		}
		if (dp == IPC_LOCAL_PORT && sn == s->wlfw.node && sp == s->wlfw.port)
			wlfw_rx(s, p, size);
		else
			ipc_ev(s, EV_QRTR_BAD, 3, sp, dp);
		return;
	}
	if (type == Q_HELLO) {
		s->hello_rcvd = 1;
		qrtr_hello(s);
		return;
	}
	if (type == Q_BYE) {
		s->hello_sent = 0;		/* the next HELLO gets an answer again */
		wlfw_gone(s);
		return;
	}
	if (size < 12 || ((type == Q_NEW_SERVER || type == Q_DEL_SERVER) && size < 20)) {
		ipc_ev(s, EV_QRTR_BAD, 4, type, size);
		return;
	}
	switch (type) {
	case Q_NEW_SERVER:
	case Q_DEL_SERVER: {
		uint32_t svc = get32(p + 4), ins = get32(p + 8), node = get32(p + 12), port = get32(p + 16);

		if (!svc && !ins)
			break;			/* end of a list */
		ipc_ev(s, type == Q_NEW_SERVER ? EV_QRTR_SERVER : EV_QRTR_SERVER_GONE, svc, ins,
		       node << 16 | (port & 0xffff));
		if (type == Q_NEW_SERVER && svc == 0x45 && ins == 1)
			wlfw_server(s, node, port);
		else if (type == Q_DEL_SERVER && node == s->wlfw.node && port == s->wlfw.port)
			wlfw_gone(s);
		break;
	}
	case Q_DEL_CLIENT:
		if (get32(p + 4) == s->wlfw.node && get32(p + 8) == s->wlfw.port)
			wlfw_gone(s);
		break;
	case Q_RESUME_TX:
		if (get32(p + 4) == s->wlfw.node && get32(p + 8) == s->wlfw.port)
			s->flow_pending = 0;
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------- API */

static int common_init(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg)
{
	uint8_t *z = (uint8_t *)s;
	size_t i;

	for (i = 0; i < sizeof(*s); i++)
		z[i] = 0;
	s->ops = *ops;
	s->cfg = *cfg;
	if (cfg->smem_size < 16384 || (cfg->smem_size & 4095) || !cfg->arena)
		return IPC_E_ARG;
	if (!s->cfg.qmi_timeout_ms)
		s->cfg.qmi_timeout_ms = 10000;
	if (!s->cfg.fw_ready_timeout_ms)
		s->cfg.fw_ready_timeout_ms = 30000;
	if (!s->cfg.msa_ready_wait_ms)
		s->cfg.msa_ready_wait_ms = 2000;
	s->node = ANY_NODE;
	return smem_open(s);
}

int ipc_init(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg)
{
	int r = common_init(s, ops, cfg);

	return r ? r : s2_init(s);
}

static void link_reset(struct ipc *s)
{
	channel_reset(s);
	s->txh = s->rxt = 0;
	s->rxf = 0;
	s->ctl_r = s->ctl_w = 0;
	s->notif = s->kick = s->ver_acked = 0;
	s->kick_tail = 0;
	s->features = 1;			/* intent reuse */
	s->link = L_PREPARED;
}

int ipc_prepare(struct ipc *s)
{
	uint32_t len, i;
	int r;

	if (!s->part || !s->s2_out)
		return IPC_E_STATE;
	r = smem_get(s, IPC_GLINK_ITEM_DESC, 32, &s->desc, &len);
	if (!r)
		r = smem_get(s, IPC_GLINK_ITEM_TX, IPC_GLINK_FIFO_SIZE, &s->txf, &s->txf_size);
	if (r)
		return r;
	if (s->txf_size & 7)
		return smem_bad(s, 15, s->txf_size, 0);
	/* All four indices: the remote is in reset, and its old write index would otherwise
	 * make a polling reader take left-over bytes for commands. */
	for (i = 0; i < 32; i += 4)
		wr(s, s->desc + i, 0);
	mb(s);
	link_reset(s);
	return IPC_OK;
}

int ipc_adopt(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg)
{
	uint32_t len, out;
	int r = common_init(s, ops, cfg);

	if (r)
		return r;
	mb(s);
	if (smem_find(s, IPC_SMP2P_ITEM_OUT, &out, &len) || len < 340 || (out & 3))
		return smem_bad(s, 17, IPC_SMP2P_ITEM_OUT, 0);
	if (smem_find(s, IPC_GLINK_ITEM_DESC, &s->desc, &len) || len < 32 || (s->desc & 3))
		return smem_bad(s, 17, IPC_GLINK_ITEM_DESC, 0);
	if (smem_find(s, IPC_GLINK_ITEM_TX, &s->txf, &s->txf_size) || s->txf_size != IPC_GLINK_FIFO_SIZE || (s->txf & 3))
		return smem_bad(s, 17, IPC_GLINK_ITEM_TX, 0);
	if (rd(s, out) != 0x504d5324 || rd(s, out + 8) != (IPC_HOST_APPS | IPC_HOST_WPSS << 16))
		return smem_bad(s, 18, rd(s, out), rd(s, out + 8));
	/* only a link on which nothing was ever said or taken from this side can be continued */
	if (rd(s, D_TX_TAIL) || rd(s, D_TX_HEAD) || rd(s, D_RX_TAIL))
		return smem_bad(s, 19, rd(s, D_TX_HEAD), rd(s, D_RX_TAIL));
	s->s2_out = out;
	s->s2_ack = rd(s, out + 16) >> 1 & 1;
	link_reset(s);
	return IPC_OK;
}

int ipc_smp2p_watch(struct ipc *s) { return s2_poll(s); }

int ipc_start(struct ipc *s)
{
	if (s->link != L_PREPARED)
		return IPC_E_STATE;
	s->link = L_VERSION;
	ctl(s, G_VERSION, 1, s->features, 0);
	s->kick_t = now(s);
	return IPC_OK;
}

int ipc_poll(struct ipc *s)
{
	int moved = s2_poll(s);

	if (s->link >= L_VERSION && s->link != L_ERROR) {
		moved |= glink_rx(s);
		moved |= wlfw_poll(s);
		if (s->link != L_ERROR)
			moved |= glink_tx(s);
	}
	return moved;
}
