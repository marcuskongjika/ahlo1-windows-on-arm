/* SPDX-License-Identifier: MPL-2.0 */
/* QMI client for the WLFW service (0x45): start sequence up to WLAN_MODE. See ipc.h. */
#include "ipc.h"

enum { M_IND_REG = 0x20, M_FW_READY = 0x21, M_MODE = 0x22, M_CFG = 0x23, M_CAP = 0x24, M_BDF = 0x25,
       M_CAL_REPORT = 0x26, M_MSA_READY_IND = 0x2b, M_MSA_INFO = 0x2d, M_MSA_READY = 0x2e, M_HOST_CAP = 0x34 };

#define SEG_MAX		6144u
#define MODE_OFF	4u
#define NO_NODE		0xffffffffu

static const char *const state_names[] = {
	"OFF", "IND_REG", "HOST_CAP", "MSA_INFO", "MSA_READY", "CAP", "WAIT_MSA", "REGDB", "BDF", "CAL_REPORT",
	"WAIT_FW", "FW_READY", "CFG", "MODE", "RUNNING", "MODE_OFF", "FAILED"
};

const char *wlfw_state_name(uint32_t st)
{
	return st < sizeof(state_names) / sizeof(state_names[0]) ? state_names[st] : "?";
}

static uint32_t now(struct ipc *s) { return s->ops.now_ms(s->ops.ctx); }

static uint32_t le(const uint8_t *p, uint32_t n)
{
	uint32_t v = 0;

	while (n--)
		v = v << 8 | p[n];
	return v;
}

/* ------------------------------------------------------------ encoding */

struct out { uint8_t *p; uint32_t n, max, tlv; int bad; };

static void o_bytes(struct out *o, const uint8_t *p, uint32_t n)
{
	uint32_t i;

	if (n > o->max - o->n) {
		o->bad = 1;
		return;
	}
	for (i = 0; i < n; i++)
		o->p[o->n + i] = p[i];
	o->n += n;
}
static void o_int(struct out *o, uint64_t v, uint32_t n)
{
	uint8_t b[8];
	uint32_t i;

	for (i = 0; i < n; i++)
		b[i] = (uint8_t)(v >> (8 * i));
	o_bytes(o, b, n);
}
static void o_open(struct out *o, uint32_t type)
{
	o_int(o, type, 1);
	o->tlv = o->n;
	o_int(o, 0, 2);
}
static void o_close(struct out *o)
{
	uint32_t n = o->n - o->tlv - 2;

	if (o->bad)
		return;
	o->p[o->tlv] = (uint8_t)n;
	o->p[o->tlv + 1] = (uint8_t)(n >> 8);
}
static void o_tlv(struct out *o, uint32_t type, uint64_t v, uint32_t n)
{
	o_open(o, type);
	o_int(o, v, n);
	o_close(o);
}

/* ------------------------------------------------------------ decoding */

/* length of the TLV and its value, -1 if it is not there */
static int32_t tlv(const uint8_t *p, uint32_t len, uint32_t type, const uint8_t **v)
{
	uint32_t pos = 0, n;

	while (len - pos >= 3) {
		n = le(p + pos + 1, 2);
		if (n > len - pos - 3)
			return -1;
		if (p[pos] == type) {
			*v = p + pos + 3;
			return (int32_t)n;
		}
		pos += 3 + n;
	}
	return -1;
}

/* every TLV must end exactly at the end of the message */
static int tlvs_ok(const uint8_t *p, uint32_t len)
{
	uint32_t pos = 0, n;

	while (pos < len) {
		if (len - pos < 3)
			return 0;
		n = le(p + pos + 1, 2);
		if (n > len - pos - 3)
			return 0;
		pos += 3 + n;
	}
	return 1;
}

/* ------------------------------------------------------------- machine */

static void go(struct ipc *s, enum wlfw_state st)
{
	ipc_ev(s, EV_WLFW_STATE, s->wlfw.state, st, 0);
	s->wlfw.state = st;
	s->wlfw.waiting = 0;
	s->wlfw.t_state = now(s);
}

static void fail(struct ipc *s, uint32_t msg, uint32_t why)
{
	s->wlfw.last_msg = msg;
	s->wlfw.last_error = why;
	ipc_ev(s, EV_WLFW_FAIL, msg, why, 0);
	go(s, W_FAILED);
}

void wlfw_gone(struct ipc *s)
{
	s->wlfw.node = s->wlfw.port = NO_NODE;
	s->wlfw.waiting = 0;
	if (s->wlfw.state != W_OFF)
		go(s, W_OFF);
}

void wlfw_server(struct ipc *s, uint32_t node, uint32_t port)
{
	if (s->wlfw.state != W_OFF && s->wlfw.node == node && s->wlfw.port == port)
		return;				/* announced twice */
	s->wlfw.node = node;
	s->wlfw.port = port;
	s->wlfw.fw_ready = s->wlfw.msa_ready = s->wlfw.powered = 0;
	s->wlfw.file = 0;
	s->flow_pending = 0;
	go(s, W_IND_REG);
}

static int is_request(enum wlfw_state st)
{
	return st != W_OFF && st != W_WAIT_MSA && st != W_WAIT_FW && st != W_FW_READY &&
	       st != W_RUNNING && st != W_FAILED;
}

/* 0 = there is a file */
static int file_open(struct ipc *s, int kind)
{
	s->wlfw.file = 0;
	s->wlfw.file_len = s->wlfw.file_off = s->wlfw.seg = 0;
	if (s->ops.get_file(s->ops.ctx, kind, s->wlfw.board_id, &s->wlfw.file, &s->wlfw.file_len) ||
	    !s->wlfw.file || !s->wlfw.file_len) {
		s->wlfw.file = 0;
		return -1;
	}
	return 0;
}

static uint32_t build(struct ipc *s, struct out *o)
{
	const struct wlfw_cfg *c = s->wlfw.wcfg;
	uint32_t i, n;

	switch (s->wlfw.state) {
	case W_IND_REG:
		o_tlv(o, 0x10, 1, 1);		/* tell us FW_READY */
		o_tlv(o, 0x13, 1, 1);		/* tell us MSA_READY */
		o_tlv(o, 0x15, 0x4b4e454c, 4);	/* client id both Linux drivers use */
		return M_IND_REG;
	case W_HOST_CAP:
		o_tlv(o, 0x10, 0, 4);		/* no daemon */
		return M_HOST_CAP;
	case W_MSA_INFO:
		o_tlv(o, 0x01, s->cfg.msa_addr, 8);
		o_tlv(o, 0x02, s->cfg.msa_size, 4);
		return M_MSA_INFO;
	case W_MSA_READY:
		return M_MSA_READY;
	case W_CAP:
		return M_CAP;
	case W_REGDB:
	case W_BDF:
		n = s->wlfw.file_len - s->wlfw.file_off;
		if (n > SEG_MAX)
			n = SEG_MAX;
		o_tlv(o, 0x01, 1, 1);
		o_tlv(o, 0x10, 0, 4);
		o_tlv(o, 0x11, s->wlfw.file_len, 4);	/* always the whole file */
		o_tlv(o, 0x12, s->wlfw.seg, 4);
		o_open(o, 0x13);
		o_int(o, n, 2);
		o_bytes(o, s->wlfw.file + s->wlfw.file_off, n);
		o_close(o);
		o_tlv(o, 0x14, s->wlfw.file_off + n == s->wlfw.file_len, 1);
		if (s->wlfw.state == W_REGDB)
			o_tlv(o, 0x15, 4, 1);
		ipc_ev(s, EV_WLFW_BDF, (s->wlfw.state == W_REGDB ? IPC_FILE_REGDB : IPC_FILE_BOARD) << 16 |
		       s->wlfw.seg, n, s->wlfw.file_len);
		return M_BDF;
	case W_CAL_REPORT:
		o_tlv(o, 0x01, 0, 1);		/* zero calibration files */
		return M_CAL_REPORT;
	case W_CFG:
		if (c->host_version) {
			for (n = 0; c->host_version[n]; n++)
				;
			o_open(o, 0x10);
			o_bytes(o, (const uint8_t *)c->host_version, n);
			o_close(o);
		}
		o_open(o, 0x11);
		o_int(o, c->n_pipe, 1);
		for (i = 0; i < c->n_pipe; i++) {
			o_int(o, c->pipe[i].num, 4);
			o_int(o, c->pipe[i].dir, 4);
			o_int(o, c->pipe[i].entries, 4);
			o_int(o, c->pipe[i].bytes_max, 4);
			o_int(o, c->pipe[i].flags, 4);
		}
		o_close(o);
		o_open(o, 0x12);
		o_int(o, c->n_svc, 1);
		for (i = 0; i < c->n_svc; i++) {
			o_int(o, c->svc[i].service, 4);
			o_int(o, c->svc[i].dir, 4);
			o_int(o, c->svc[i].pipe, 4);
		}
		o_close(o);
		o_open(o, 0x13);
		o_int(o, c->n_shadow, 1);
		for (i = 0; i < c->n_shadow; i++) {
			o_int(o, c->shadow[i].id, 2);
			o_int(o, c->shadow[i].offset, 2);
		}
		o_close(o);
		return M_CFG;
	default:				/* W_MODE, W_MODE_OFF */
		o_tlv(o, 0x01, s->wlfw.state == W_MODE ? s->wlfw.mode : MODE_OFF, 4);
		o_tlv(o, 0x10, 0, 1);
		return M_MODE;
	}
}

static void send_request(struct ipc *s)
{
	uint8_t *h = s->big + 32;
	struct out o = { 0, 0, 0, 0, 0 };
	uint32_t msg;

	o.p = h + 7;
	o.max = IPC_BIG - 32 - 7 - 4;
	msg = build(s, &o);
	if (o.bad) {
		fail(s, msg, 1);
		return;
	}
	if (!++s->wlfw.txn)
		s->wlfw.txn = 1;
	h[0] = 0;				/* request */
	h[1] = (uint8_t)s->wlfw.txn;
	h[2] = (uint8_t)(s->wlfw.txn >> 8);
	h[3] = (uint8_t)msg;
	h[4] = (uint8_t)(msg >> 8);
	h[5] = (uint8_t)o.n;
	h[6] = (uint8_t)(o.n >> 8);
	s->wlfw.msg = (uint16_t)msg;
	s->wlfw.waiting = 1;
	s->wlfw.t_req = now(s);
	ipc_ev(s, EV_QMI_REQ, msg, s->wlfw.txn, o.n);
	qrtr_send_data(s, s->wlfw.node, s->wlfw.port, 7 + o.n);
}

/* one segment was answered; the next one, or the next state */
static void file_next(struct ipc *s, enum wlfw_state after)
{
	uint32_t n = s->wlfw.file_len - s->wlfw.file_off;

	if (n > SEG_MAX) {
		s->wlfw.file_off += SEG_MAX;
		s->wlfw.seg++;
		s->wlfw.waiting = 0;
	} else {
		s->wlfw.file = 0;
		go(s, after);
	}
}

static int msa_answer(struct ipc *s, const uint8_t *p, uint32_t len)
{
	const uint8_t *v;
	int32_t n = tlv(p, len, 0x03, &v);
	uint32_t i;

	s->wlfw.n_msa = 0;
	if (n < 1 || v[0] > 2 || (uint32_t)n != 1u + v[0] * 13u)
		return -1;
	for (i = 0; i < v[0]; i++) {
		const uint8_t *r = v + 1 + i * 13;
		uint64_t a = le(r, 4) | (uint64_t)le(r + 4, 4) << 32;
		uint32_t z = le(r + 8, 4);

		if (a < s->cfg.msa_addr || a - s->cfg.msa_addr > s->cfg.msa_size ||
		    z > s->cfg.msa_size - (a - s->cfg.msa_addr))
			return -1;
		s->wlfw.msa_addr[i] = a;
		s->wlfw.msa_size[i] = z;
		s->wlfw.msa_secure[i] = r[12];
		s->wlfw.n_msa = i + 1;
		ipc_ev(s, EV_WLFW_MSA, (uint32_t)a, z, r[12]);
	}
	return 0;
}

static void cap_answer(struct ipc *s, const uint8_t *p, uint32_t len)
{
	const uint8_t *v;
	int32_t n;
	uint32_t caps = 0, i;

	if (tlv(p, len, 0x10, &v) == 8) {
		s->wlfw.chip_id = le(v, 4);
		s->wlfw.chip_family = le(v + 4, 4);
	}
	s->wlfw.board_id = tlv(p, len, 0x11, &v) == 4 ? le(v, 4) : 0xff;
	if (tlv(p, len, 0x12, &v) == 4)
		s->wlfw.soc_id = le(v, 4);
	if (tlv(p, len, 0x13, &v) >= 4)
		s->wlfw.fw_version = le(v, 4);
	n = tlv(p, len, 0x14, &v);
	for (i = 0; n > 0 && i < (uint32_t)n && i < sizeof(s->wlfw.fw_build) - 1; i++)
		s->wlfw.fw_build[i] = (char)v[i];
	s->wlfw.fw_build[i] = 0;
	s->wlfw.foundry = tlv(p, len, 0x1d, &v) >= 1 ? (char)v[0] : 0;
	if (tlv(p, len, 0x1a, &v) == 8)
		caps = le(v, 4);
	ipc_ev(s, EV_WLFW_CAP, s->wlfw.chip_id, s->wlfw.chip_family, s->wlfw.board_id);
	ipc_ev(s, EV_WLFW_CAP2, s->wlfw.soc_id, s->wlfw.fw_version, caps);
}

static void answer(struct ipc *s, const uint8_t *p, uint32_t len)
{
	const uint8_t *v;
	uint32_t result, error, msg = s->wlfw.msg;

	if (tlv(p, len, 0x02, &v) != 4) {
		ipc_ev(s, EV_QMI_BAD, 4, msg, len);
		fail(s, msg, 2);
		return;
	}
	result = le(v, 2);
	error = le(v + 2, 2);
	ipc_ev(s, EV_QMI_RESP, msg, result << 16 | error, now(s) - s->wlfw.t_req);
	if (result) {
		/* tolerated: HOST_CAP unknown or too late, any regdb trouble, and a refused
		 * checksum on the last board file segment (ath10k goes on there as well) */
		int last = s->wlfw.file_len - s->wlfw.file_off <= SEG_MAX;

		if (!((s->wlfw.state == W_HOST_CAP && (error == 94 || error == 90)) ||
		      s->wlfw.state == W_REGDB || (s->wlfw.state == W_BDF && last))) {
			fail(s, msg, 0x10000 | error);
			return;
		}
		s->wlfw.last_msg = msg;
		s->wlfw.last_error = 0x10000 | error;
		ipc_ev(s, EV_WLFW_IGNORED, msg, error, 0);
		if (s->wlfw.state == W_REGDB)
			s->wlfw.file_off = s->wlfw.file_len;	/* give up on this file */
	}

	switch (s->wlfw.state) {
	case W_IND_REG:
		s->wlfw.fw_status = 0;
		if (tlv(p, len, 0x10, &v) == 8)
			s->wlfw.fw_status = le(v, 4) | (uint64_t)le(v + 4, 4) << 32;
		ipc_ev(s, EV_WLFW_FW_STATUS, (uint32_t)s->wlfw.fw_status, 0, 0);
		if (s->wlfw.fw_status & 2)	/* it was started before and is ready */
			go(s, W_FW_READY);
		else
			go(s, s->cfg.send_host_cap ? W_HOST_CAP : W_MSA_INFO);
		break;
	case W_HOST_CAP:
		go(s, W_MSA_INFO);
		break;
	case W_MSA_INFO:
		if (msa_answer(s, p, len))
			fail(s, msg, 3);
		else
			go(s, W_MSA_READY);
		break;
	case W_MSA_READY:
		go(s, W_CAP);
		break;
	case W_CAP:
		cap_answer(s, p, len);
		go(s, W_WAIT_MSA);
		break;
	case W_REGDB:
		file_next(s, W_BDF);
		break;
	case W_BDF:
		file_next(s, W_CAL_REPORT);
		break;
	case W_CAL_REPORT:
		go(s, W_WAIT_FW);
		break;
	case W_CFG:
		go(s, W_MODE);
		break;
	case W_MODE:
		go(s, W_RUNNING);
		break;
	case W_MODE_OFF:
		go(s, W_FW_READY);
		break;
	default:
		break;
	}
}

void wlfw_rx(struct ipc *s, const uint8_t *p, uint32_t len)
{
	uint32_t type, txn, msg, n;

	if (len < 7) {
		ipc_ev(s, EV_QMI_BAD, 1, len, 0);
		return;
	}
	type = p[0];
	txn = le(p + 1, 2);
	msg = le(p + 3, 2);
	n = le(p + 5, 2);
	p += 7;
	if (n != len - 7 || !tlvs_ok(p, n)) {
		ipc_ev(s, EV_QMI_BAD, 2, msg, len);
		return;
	}
	if (type == 4) {
		ipc_ev(s, EV_QMI_IND, msg, n, 0);
		if (msg == M_FW_READY)
			s->wlfw.fw_ready = 1;
		else if (msg == M_MSA_READY_IND)
			s->wlfw.msa_ready = 1;
	} else if (type == 2 && s->wlfw.waiting && txn == s->wlfw.txn && msg == s->wlfw.msg) {
		answer(s, p, n);
	} else {
		ipc_ev(s, EV_QMI_BAD, 3, type << 16 | msg, txn);
	}
}

int wlfw_poll(struct ipc *s)
{
	enum wlfw_state before = s->wlfw.state;
	uint32_t t = now(s), waited = t - s->wlfw.t_state;

	if (is_request(before)) {
		if (s->wlfw.waiting) {
			if (t - s->wlfw.t_req > s->cfg.qmi_timeout_ms) {
				ipc_ev(s, EV_QMI_TIMEOUT, s->wlfw.msg, s->wlfw.txn, 0);
				fail(s, s->wlfw.msg, 4);
			}
			return s->wlfw.state != before;
		}
		if (before == W_MSA_READY && waited < 20)	/* ath10k waits here as well */
			return 0;
		if ((before == W_REGDB || before == W_BDF) && !s->wlfw.file &&
		    file_open(s, before == W_BDF ? IPC_FILE_BOARD : IPC_FILE_REGDB)) {
			if (before == W_BDF)
				fail(s, M_BDF, 5);
			else
				go(s, W_BDF);
			return 1;
		}
		if (s->big_len)
			return 0;
		if (s->flow_pending >= 10) {
			if (t - s->wlfw.t_req > s->cfg.qmi_timeout_ms) {
				ipc_ev(s, EV_QRTR_FLOW_BLOCK, s->flow_pending, 0, 0);
				fail(s, s->wlfw.msg, 6);
			}
			return 0;
		}
		send_request(s);
		return 1;
	}
	if (before == W_WAIT_MSA && (s->wlfw.msa_ready || waited > s->cfg.msa_ready_wait_ms)) {
		if (!s->wlfw.msa_ready)		/* the vendor driver never waits for it */
			ipc_ev(s, EV_WLFW_IGNORED, M_MSA_READY_IND, 0, 0);
		if (!s->wlfw.powered && s->ops.radio_power && s->ops.radio_power(s->ops.ctx)) {
			fail(s, 0, 7);
			return 1;
		}
		s->wlfw.powered = 1;
		go(s, s->cfg.send_regdb ? W_REGDB : W_BDF);
	} else if (before == W_WAIT_FW) {
		if (s->wlfw.fw_ready)
			go(s, W_FW_READY);
		else if (waited > s->cfg.fw_ready_timeout_ms)
			fail(s, M_FW_READY, 4);
	}
	return s->wlfw.state != before;
}

int ipc_wlan_on(struct ipc *s, const struct wlfw_cfg *cfg, uint32_t mode)
{
	uint32_t n = 0;

	if (s->wlfw.state != W_FW_READY)
		return IPC_E_STATE;
	if (cfg->n_pipe > 12 || cfg->n_svc > 24 || cfg->n_shadow > 24)
		return IPC_E_ARG;
	while (cfg->host_version && cfg->host_version[n])
		if (++n > 16)
			return IPC_E_ARG;
	s->wlfw.wcfg = cfg;
	s->wlfw.mode = mode;
	go(s, W_CFG);
	return IPC_OK;
}

int ipc_wlan_off(struct ipc *s)
{
	if (s->wlfw.state != W_RUNNING)
		return IPC_E_STATE;
	go(s, W_MODE_OFF);
	return IPC_OK;
}
