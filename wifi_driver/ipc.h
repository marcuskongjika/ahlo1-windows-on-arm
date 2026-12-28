/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Host side of the link to the WPSS (WLAN) processor:
 *   SMEM -> SMP2P / GLINK("IPCRTR") -> QRTR -> QMI -> WLFW service
 *
 * Portable C99, no OS calls, no allocation, polling only. One thread at a time.
 * All shared memory traffic is 32 bit wide and 4 byte aligned, so SMEM may be
 * mapped as Device or Normal-Non-Cacheable memory.
 *
 * Call order (first start and every restart of the remote processor):
 *   ipc_init()     once
 *   ipc_prepare()  while the remote processor is held in reset
 *   <release the remote processor (PAS auth and reset)>
 *   ipc_start()
 *   ipc_poll()     often (<= 1 ms in busy phases), until ipc->wlfw.state == W_FW_READY
 *   ipc_wlan_on()  then poll until W_RUNNING
 *
 * "Silent start": a boot stage calls ipc_init, ipc_prepare, releases the remote processor and
 * never calls ipc_start or ipc_poll. The operating system then calls ipc_adopt (instead of
 * ipc_init and ipc_prepare), ipc_start, ipc_poll. The boot stage watches the SMP2P bits with
 * ipc_smp2p_watch.
 */
#ifndef WPSS_IPC_H
#define WPSS_IPC_H
#include <stdint.h>
#include <stddef.h>

/* ---- callbacks ---- */
struct ipc_ops {
	void *ctx;
	uint32_t (*rd32)(void *ctx, uint32_t off);		/* off = byte offset from SMEM base */
	void (*wr32)(void *ctx, uint32_t off, uint32_t val);
	void (*mb)(void *ctx);					/* full barrier: dsb sy */
	int  (*lock)(void *ctx);				/* SMEM hwspinlock, 0 = taken */
	void (*unlock)(void *ctx);
	void (*doorbell)(void *ctx, uint32_t signal);		/* IPCC client 24, given signal */
	uint32_t (*now_ms)(void *ctx);
	void (*event)(void *ctx, uint32_t code, uint32_t a, uint32_t b, uint32_t c);
	/* optional: every QRTR packet, dir 0 = received, 1 = sent */
	void (*packet)(void *ctx, int dir, const uint8_t *p, uint32_t len);
	/* optional: rails and clock of the radio, called after CAP and before the board file */
	int  (*radio_power)(void *ctx);
	/* board file by kind; must stay valid until W_FW_READY. 0 = ok */
	int  (*get_file)(void *ctx, int kind, uint32_t board_id, const uint8_t **p, uint32_t *len);
};
enum { IPC_FILE_BOARD, IPC_FILE_REGDB };

/* ---- numbers of this SoC ---- */
#define IPC_HOST_APPS		0u
#define IPC_HOST_WPSS		13u
#define IPC_SIG_GLINK		0u
#define IPC_SIG_SMP2P		2u
#define IPC_SMP2P_ITEM_OUT	616u
#define IPC_SMP2P_ITEM_IN	617u
#define IPC_GLINK_ITEM_DESC	478u
#define IPC_GLINK_ITEM_TX	479u
#define IPC_GLINK_ITEM_RX	480u
#ifndef IPC_GLINK_FIFO_SIZE			/* smaller only in the tests */
#define IPC_GLINK_FIFO_SIZE	16384u
#endif
#define IPC_LOCAL_NODE		1u
#define IPC_LOCAL_PORT		0x4000u

/* ---- events, for the log ---- */
#define IPC_EVENTS(X) \
	X(SMEM_OPEN)		/* a=version b=item_count c=partition offset (0:13) */ \
	X(SMEM_BAD)		/* a=reason b,c=values */ \
	X(SMEM_ALLOC)		/* a=item b=offset c=size */ \
	X(SMEM_FOUND)		/* a=item b=offset c=size */ \
	X(SMP2P_IN)		/* a=entry index b=old value c=new value */ \
	X(SMP2P_NAME)		/* a=entry index b,c=first 8 characters */ \
	X(SMP2P_VERSION)	/* a=remote version/features word b=flags */ \
	X(SMP2P_RESTART)	/* a=flags in */ \
	X(GLINK_TX)		/* a=cmd | param1<<16 b=param2 c=local head after */ \
	X(GLINK_RX)		/* a=cmd | param1<<16 b=param2 c=local tail after */ \
	X(GLINK_UP)		/* a=features */ \
	X(GLINK_OTHER_CH)	/* a=remote cid b,c=first 8 characters of the name */ \
	X(GLINK_CH_OPEN)	/* a=remote cid */ \
	X(GLINK_CH_CLOSED)	/* a=remote cid */ \
	X(GLINK_BAD)		/* a=reason b,c=values; link is stopped */ \
	X(GLINK_DROP)		/* a=reason b=intent c=length */ \
	X(GLINK_FULL)		/* a=needed b=available */ \
	X(GLINK_REKICK)		/* a=head b=tail: remote did not move for a while */ \
	X(QRTR_RX)		/* a=type b=src node<<16|port&0xffff c=payload length */ \
	X(QRTR_TX)		/* a=type b=dst node<<16|port&0xffff c=payload length */ \
	X(QRTR_BAD)		/* a=reason b,c=values */ \
	X(QRTR_SERVER)		/* a=service b=instance word c=node<<16|port */ \
	X(QRTR_SERVER_GONE)	/* a=service b=instance word c=node<<16|port */ \
	X(QRTR_FLOW_BLOCK)	/* a=pending */ \
	X(QMI_REQ)		/* a=msg id b=txn c=length */ \
	X(QMI_RESP)		/* a=msg id b=result<<16|error c=time in ms */ \
	X(QMI_IND)		/* a=msg id b=length */ \
	X(QMI_BAD)		/* a=reason b,c=values */ \
	X(QMI_TIMEOUT)		/* a=msg id b=txn */ \
	X(WLFW_STATE)		/* a=old b=new */ \
	X(WLFW_FW_STATUS)	/* a=low 32 bit */ \
	X(WLFW_MSA)		/* a=address b=size c=secure flag */ \
	X(WLFW_CAP)		/* a=chip id b=chip family c=board id */ \
	X(WLFW_CAP2)		/* a=soc id b=firmware version c=capability bits */ \
	X(WLFW_BDF)		/* a=kind<<16|segment b=bytes c=total */ \
	X(WLFW_IGNORED)		/* a=msg id b=error, tolerated */ \
	X(WLFW_FAIL)		/* a=msg id b=reason */
#define X(n) EV_##n,
enum ipc_event { EV_NONE, IPC_EVENTS(X) EV_COUNT };
#undef X
const char *ipc_event_name(uint32_t code);

/* return codes */
enum { IPC_OK = 0, IPC_E_SMEM = -1, IPC_E_SPACE = -2, IPC_E_STATE = -3, IPC_E_ARG = -4 };

/* ---- WLAN configuration sent with WLAN_CFG ---- */
struct wlfw_pipe   { uint32_t num, dir, entries, bytes_max, flags; };
struct wlfw_svc    { uint32_t service, dir, pipe; };
struct wlfw_shadow { uint16_t id, offset; };
struct wlfw_cfg {
	const struct wlfw_pipe *pipe;     uint8_t n_pipe;	/* <= 12 */
	const struct wlfw_svc *svc;       uint8_t n_svc;	/* <= 24 */
	const struct wlfw_shadow *shadow; uint8_t n_shadow;	/* <= 24 */
	const char *host_version;				/* may be NULL, <= 16 */
};
extern const struct wlfw_cfg wlfw_cfg_adrastea;

/* ---- configuration ---- */
struct ipc_intent_cfg { uint32_t size, count; };
struct ipc_config {
	uint32_t smem_size;			/* 0x200000 */
	uint8_t *arena; uint32_t arena_size;	/* receive buffers, >= 80 KiB with the default list */
	const struct ipc_intent_cfg *intents; uint32_t n_intents; /* NULL = list from the phone's DT */
	uint64_t msa_addr; uint32_t msa_size;	/* 0x82a00000, 0x300000 */
	uint8_t send_host_cap;			/* 0 = like the vendor driver, 1 = like ath10k */
	uint8_t send_regdb;
	uint32_t qmi_timeout_ms;		/* 0 = 10000 */
	uint32_t fw_ready_timeout_ms;		/* 0 = 30000 */
	uint32_t msa_ready_wait_ms;		/* wait for MSA_READY_IND at most this long, 0 = 2000 */
};

/* ---- state ---- */
enum ipc_link { L_OFF, L_PREPARED, L_VERSION, L_UP, L_CHANNEL, L_ERROR };
enum wlfw_state {
	W_OFF, W_IND_REG, W_HOST_CAP, W_MSA_INFO, W_MSA_READY, W_CAP, W_WAIT_MSA,
	W_REGDB, W_BDF, W_CAL_REPORT, W_WAIT_FW, W_FW_READY,
	W_CFG, W_MODE, W_RUNNING, W_MODE_OFF, W_FAILED
};
const char *wlfw_state_name(uint32_t s);

#define IPC_MAX_RX_INTENTS	24
#define IPC_MAX_TX_INTENTS	32
#define IPC_CTLQ		64
#define IPC_PKTQ		12
#define IPC_BIG			6400
#define IPC_SMP2P_ENTRIES	16

struct ipc_rx_intent { uint32_t size, fill, buf; uint8_t bad; };
struct ipc_tx_intent { uint32_t id, size; uint8_t used, busy; };
struct ipc_ctl { uint32_t w[4]; uint8_t n; };	/* n = 2 or 4 words */
struct ipc_pkt { uint32_t len; uint8_t d[56]; };

struct ipc {
	struct ipc_ops ops;
	struct ipc_config cfg;

	/* smem */
	uint32_t part, part_size, cacheline, items;
	/* smp2p */
	uint32_t s2_out, s2_in, s2_ack;
	uint32_t s2_val[IPC_SMP2P_ENTRIES], s2_seen;
	uint8_t s2_neg, s2_fail;
	/* glink */
	enum ipc_link link;
	uint32_t desc, txf, txf_size, rxf, rxf_size;
	uint32_t txh, rxt;		/* copies of the two indices this side owns */
	uint8_t kick;
	uint32_t features;
	uint32_t rcid; uint8_t ch_open_rx, ch_open_ack, intents_sent, ver_acked;
	uint32_t arena_used, n_rxi;
	struct ipc_rx_intent rxi[IPC_MAX_RX_INTENTS];
	struct ipc_tx_intent txi[IPC_MAX_TX_INTENTS];
	uint8_t ireq, ireq_n; uint32_t ireq_t;	/* waiting for a receive buffer of the remote */
	uint8_t notif;
	uint32_t kick_tail, kick_t;
	struct ipc_ctl ctl[IPC_CTLQ]; uint32_t ctl_r, ctl_w;
	/* message being cut into chunks */
	const uint8_t *cur; uint32_t cur_len, cur_off, cur_id; uint8_t cur_big;
	/* qrtr */
	uint32_t node; uint8_t hello_sent, hello_rcvd;
	struct ipc_pkt pkt[IPC_PKTQ]; uint32_t pkt_r, pkt_w;
	uint8_t big[IPC_BIG]; uint32_t big_len;
	uint32_t flow_pending;
	/* wlfw */
	struct {
		enum wlfw_state state;
		uint32_t node, port;
		uint16_t txn, msg; uint8_t waiting;
		uint32_t t_req, t_state;
		uint8_t fw_ready, msa_ready, powered, file_loaded;
		const uint8_t *file; uint32_t file_len, file_off, seg;
		uint32_t mode; const struct wlfw_cfg *wcfg;
		uint32_t last_msg, last_error;
		/* results */
		uint32_t chip_id, chip_family, board_id, soc_id, fw_version;
		char fw_build[129];
		char foundry;			/* chip maker letter, 0 = none; part of the board file name */
		uint64_t fw_status;
		uint32_t n_msa; uint64_t msa_addr[2]; uint32_t msa_size[2]; uint8_t msa_secure[2];
	} wlfw;
	struct { uint32_t rx_cmds, tx_cmds, rx_pkts, tx_pkts, drops, rekicks, resumes; } stat;
};

/* ---- API ---- */
int  ipc_init(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg);
int  ipc_prepare(struct ipc *s);
int  ipc_adopt(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg);	/* writes nothing */
int  ipc_smp2p_watch(struct ipc *s);		/* the SMP2P part of ipc_poll alone */
int  ipc_start(struct ipc *s);
int  ipc_poll(struct ipc *s);			/* returns 1 when something moved */
int  ipc_wlan_on(struct ipc *s, const struct wlfw_cfg *cfg, uint32_t mode);	/* in W_FW_READY */
int  ipc_wlan_off(struct ipc *s);						/* in W_RUNNING */

/* SMP2P bits, names as in the device tree ("slave-kernel", "wlan", "master-kernel") */
int  ipc_smp2p_get(struct ipc *s, const char *name, uint32_t *val);	/* 0 = entry exists */
int  ipc_smp2p_set(struct ipc *s, const char *name, uint32_t mask, uint32_t val);
#define SLAVE_FATAL	(1u << 0)
#define SLAVE_READY	(1u << 1)
#define SLAVE_HANDOVER	(1u << 2)
#define SLAVE_STOP_ACK	(1u << 3)
#define SLAVE_SHUTDOWN_ACK (1u << 7)

/* internal, between the two files */
void ipc_ev(struct ipc *s, uint32_t code, uint32_t a, uint32_t b, uint32_t c);
void wlfw_server(struct ipc *s, uint32_t node, uint32_t port);
void wlfw_gone(struct ipc *s);
void wlfw_rx(struct ipc *s, const uint8_t *p, uint32_t len);
int  wlfw_poll(struct ipc *s);
void qrtr_send_data(struct ipc *s, uint32_t node, uint32_t port, uint32_t n);
#endif
