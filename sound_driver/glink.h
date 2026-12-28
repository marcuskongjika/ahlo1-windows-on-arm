/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Host side of the link to the audio processor: SMEM -> SMP2P / GLINK("adsp_apps") -> GPR packets.
 * Made from the Wi-Fi link (ipc.c) without QRTR and QMI. Polling only, 32 bit accesses only.
 */
#ifndef ADSP_GLINK_H
#define ADSP_GLINK_H
#include <stdint.h>
#include <stddef.h>
/* own names: the link code of the Wi-Fi can live in the same program */
#define gpr_send snd_gpr_send
#define ipc_adopt snd_ipc_adopt
#define ipc_ev snd_ipc_ev
#define ipc_event_name snd_ipc_event_name
#define ipc_init snd_ipc_init
#define ipc_poll snd_ipc_poll
#define ipc_prepare snd_ipc_prepare
#define ipc_smp2p_get snd_ipc_smp2p_get
#define ipc_smp2p_set snd_ipc_smp2p_set
#define ipc_smp2p_watch snd_ipc_smp2p_watch
#define ipc_start snd_ipc_start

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
	void (*packet)(void *ctx, int dir, const uint8_t *p, uint32_t len);	/* here: every GPR packet that came in */
};

/* ---- numbers of this SoC ---- */
#define IPC_HOST_APPS		0u
#define IPC_HOST_WPSS		2u		/* the audio processor */
#define IPC_SIG_GLINK		0u
#define IPC_SIG_SMP2P		2u
#define IPC_SMP2P_ITEM_OUT	429u
#define IPC_SMP2P_ITEM_IN	443u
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
	X(GPR_BUSY)		/* a=length */
#define X(n) EV_##n,
enum ipc_event { EV_NONE, IPC_EVENTS(X) EV_COUNT };
#undef X
const char *ipc_event_name(uint32_t code);

/* return codes */
enum { IPC_OK = 0, IPC_E_SMEM = -1, IPC_E_SPACE = -2, IPC_E_STATE = -3, IPC_E_ARG = -4 };

/* ---- configuration ---- */
struct ipc_intent_cfg { uint32_t size, count; };
struct ipc_config {
	uint32_t smem_size;			/* 0x200000 */
	uint8_t *arena; uint32_t arena_size;	/* receive buffers, >= 80 KiB with the default list */
	const struct ipc_intent_cfg *intents; uint32_t n_intents; /* NULL = list from the phone's DT */
};

/* ---- state ---- */
enum ipc_link { L_OFF, L_PREPARED, L_VERSION, L_UP, L_CHANNEL, L_ERROR };
#define IPC_MAX_RX_INTENTS	24
#define IPC_MAX_TX_INTENTS	200
#define IPC_CTLQ		64
#define IPC_PKTQ		12
#define IPC_BIG			6400
#define IPC_SMP2P_ENTRIES	16

struct ipc_rx_intent { uint32_t size, fill, buf; uint8_t bad; };
struct ipc_tx_intent { uint32_t id, size; uint8_t used, busy; };
struct ipc_ctl { uint32_t w[6]; uint8_t n; };	/* n = 2, 4 or 6 words */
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
	uint8_t rcvd_bad;
	struct ipc_ctl ctl[IPC_CTLQ]; uint32_t ctl_r, ctl_w;
	/* message being cut into chunks */
	const uint8_t *cur; uint32_t cur_len, cur_off, cur_id; uint8_t cur_big;
	struct ipc_pkt pkt[IPC_PKTQ]; uint32_t pkt_r, pkt_w;
	uint8_t big[IPC_BIG]; uint32_t big_len;
	struct { uint32_t rx_cmds, tx_cmds, rx_pkts, tx_pkts, drops, rekicks, resumes; } stat;
};

/* ---- API ---- */
int  ipc_init(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg);
int  ipc_prepare(struct ipc *s);
int  ipc_adopt(struct ipc *s, const struct ipc_ops *ops, const struct ipc_config *cfg);	/* writes nothing */
int  ipc_smp2p_watch(struct ipc *s);		/* the SMP2P part of ipc_poll alone */
int  ipc_start(struct ipc *s);
int  ipc_poll(struct ipc *s);			/* returns 1 when something moved */
int  gpr_send(struct ipc *s, const void *p, uint32_t len);	/* 0 = queued, one at a time */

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
#endif
