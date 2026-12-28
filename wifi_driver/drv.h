/* SPDX-License-Identifier: MPL-2.0 - Wi-Fi driver core of the Ahlo 1 port, without anything of Windows */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* supplied by the system. Addresses are physical; everything is called from the one driver thread */
uint32_t os_rd(uint64_t pa); void os_wr(uint64_t pa, uint32_t v); void os_dsb(void);
uint8_t *os_mem(uint64_t pa);			/* pool and hand-over memory, uncached but not device memory */
uint64_t os_us(void);				/* the processor's own counter, the same one UEFI uses */
void os_idle(int moved);			/* moved = something happened: come back soon. Otherwise up to 1 ms. Also takes new requests */
int  os_stop(void);				/* 1 = Windows wants this to end */
void os_random(uint8_t *p, uint32_t n);
void os_log(const char *f, ...);		/* %s %d %u %x only. Never names, addresses of networks or keys */
void os_step(const char *next);			/* log it and save the log */
int  os_speed(void);				/* 0 old rates, 1 HT 20 MHz, 2 up to 40, 3 up to 80. Asked before every login */
void os_state(const char *text);		/* for the person at the screen */
void os_rx(const uint8_t *frame, uint32_t len);	/* Ethernet frames, both ways */
int  os_tx(const uint8_t **frame, uint32_t *len);	/* oldest frame Windows wants to send, 0 = none */
void os_tx_done(void);				/* that frame is done with */

/* what Windows asks for, one after the other */
enum { RQ_SCAN = 1, RQ_JOIN, RQ_LEAVE, RQ_RESET, RQ_RADIO, RQ_KEY };
enum { DONE_OK, DONE_FAILED, DONE_CANCELLED };
#define RQ_NAMES 3
#define RQ_BSS 8
struct sta_req {
	int kind; uint32_t seq;			/* seq counts up, never 0 */
	void *tag;				/* the system's own */
	uint8_t nname, passive; struct { uint8_t len, name[32]; } name[RQ_NAMES];	/* scan: also ask for these. join: name[0] */
	uint32_t max_ms;
	uint8_t open, nbss, bssid[RQ_BSS][6], chan[RQ_BSS];
	uint8_t on;
	uint8_t group, idx, key[16], rsc[6];
};
int  os_next(struct sta_req *q);		/* 1 = here is the next one */
uint32_t os_cancelled(void);			/* every request up to this number is to end soon */
void os_done(struct sta_req *q, int result);
struct sta_bss { const uint8_t *bssid, *body; uint32_t len; int probe, chan, rssi; uint32_t age_ms; };
void os_bss(const struct sta_bss *b);
struct sta_join { int ok, open, chan, rssi, step, status, kind, mhz; uint32_t kbps;	/* kind 0 old, 1 HT, 2 VHT */
	 const uint8_t *bssid, *req, *resp; uint32_t nreq, nresp; struct sta_bss bss; };
void os_joined(const struct sta_join *j);	/* one per access point that was tried; after a good one the link is up */
enum { LOST_BY_HOST, LOST_DEAUTH, LOST_DISASSOC, LOST_SIGNAL };
void os_lost(const uint8_t bssid[6], int why, int reason);	/* the link is down */
void os_ready(int on);				/* the radio can be used now, or not any more */

const char *drv_run(const uint8_t mac[6]);	/* returns when stopped (NULL) or broken for good */
extern struct drv_count { uint32_t connects, lost, tx_drop, faults, rx, tx, tx_fail, scans; int rssi; } drv_count;
#ifdef __cplusplus
}
#endif
