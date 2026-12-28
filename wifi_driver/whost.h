/* whost: copy engine rings, HTC credits, bring-up, scan, connect, data. Polling, single threaded. SPDX: ISC, see wcore.h */
#pragma once
#include "wcore.h"
typedef struct {
	void*ctx; u32(*rd)(void*,u32 off); void(*wr)(void*,u32 off,u32 v);  /* off from 0x22800000 */
	int(*irq)(void*,int ce);        /* pending at the interrupt controller (GICD_ISPENDR), never a WLAN register */
	u32(*ms)(void*); void(*idle)(void*); void(*rnd)(void*,u8*,u32); void(*log)(void*,const char*,u32,u32);
	void(*raw)(void*,int ce,const u8*,u32); /* optional: every received message */
	u8*pool; u64 pool_pa; u32 pool_len;
} plat_t;
typedef struct { volatile u8*d; u64 pa; u32 n,sw,wr,bufsz; u8*buf; u64 buf_pa; } ring_t;
#define NBSS 64
#define FRMAX 1200
typedef struct {
	const plat_t*p; u32 used; ring_t src[12],dst[12]; volatile u8*rri; int err;
	u8 seq[8],eid_wmi,eid_htt; int credits; u32 credit_size;
	htc_ready rdy; int have_rdy; htc_conn conn; int have_conn;
	svc_ready svc; int have_svc,have_wready; u8 fw_mac[6],mac[6];
	memchunk chunk[16]; u32 nchunk;
	int htt_major,htt_minor; u8*rxring; volatile u8*rxidx; u8*rxbuf; u64 rxbuf_pa; u32 rx_n,rx_bufs,rx_alloc;
	u8*frag; u64 frag_pa; u8*txd; u64 txd_pa; u8*txbuf; u64 txbuf_pa; u8 txbusy[256]; u32 tx_ok,tx_fail,txnext;
	u8*mgmt; u64 mgmt_pa; u32 mgmt_next; int mgmt_done;
	int scan_on,scan_done,scan_bad; u32 n_mgmt,n_mgmt_bad; bss_t bss[NBSS]; signed char sig[NBSS]; u32 nbss;
	int vstart,vstart_status,key_done,have_peer,resp,kicked; u16 peer_id,aid,seqno,resp_status;
	bss_t ap; supp_t supp; int up,authorized; u32 stat_rx,stat_drop,n_show; char pass[64];
	int suspended,rx_enc,m4id,vstopped,peer_gone,st_vdev,st_peer,st_up,depth;u32 lastdone;
	void(*rx_eth)(void*,const u8*,u32); void*rx_ctx;
	/* login by the system: it gets the EAPOL frames and brings the keys */
	int fast; fast_t fp;							/* fast: highest speed allowed, see fast_plan. Set it after wl_attach */
	u8 own[NBSS]; u32 rxkind[3],rxbw[3],rxmcs[10];				/* own: signal was heard on the network's own channel. How the frames came in: old, HT, VHT; 20/40/80 MHz */
	int ext,cancel,ptk_in,gtk_in,m4wait; u32 t_ptk; u8 bye; u16 bye_reason;	/* bye: 0xc0 deauthentication, 0xa0 disassociation, 1 lost */
	u8 areq[600],arsp[800]; u32 areq_len,arsp_len;				/* bodies, without the 24 byte header */
	u8 fr[NBSS][FRMAX],probe[NBSS]; u16 frl[NBSS]; u32 seen[NBSS];		/* last beacon or probe response of each network, body only */
} wlan_t;
int  wl_attach(wlan_t*,const plat_t*);              /* rings; call only after QMI wlan_cfg + wlan_mode succeeded */
int  wl_bringup(wlan_t*,const u8 mac[6]);           /* HTC .. WMI ready .. HTT */
int  wl_station(wlan_t*);                           /* after wl_bringup: the station interface */
int  wl_suspend(wlan_t*);                           /* before WLAN mode off, like ath10k_core_stop */
int  wl_scan(wlan_t*,const u16*freq,u32 n,int active);   /* channel list and one scan */
int  wl_channels(wlan_t*,const u16*freq,u32 n);          /* at most 40; radar channels are only listened to */
int  wl_scan_more(wlan_t*,const u16*freq,u32 n,int active); /* adds to the list of networks */
int  wl_scan_abort(wlan_t*);                         /* ends a running scan early */
int  wl_station_off(wlan_t*);
int  wl_scan_start(wlan_t*,const u16*freq,u32 n,const ssid_t*names,u32 nnames); /* names 0 = only listen. Ends with scan_done, scan_bad */
int  wl_assoc(wlan_t*,int bss_index);                 /* login without keys; an open network is ready after it. cancel ends it early */
int  wl_key(wlan_t*,int group,u32 idx,const u8 key[16],const u8 rsc[6]);
int  wl_authorize(wlan_t*);                           /* after the keys */
int  wl_find(wlan_t*,const u8 bssid[6]);
int  wl_connect(wlan_t*,int bss_index,const char*pass);
int  wl_connect_key(wlan_t*,int bss_index,const u8 pmk[32]);
int  wl_goodbye(wlan_t*);                             /* tells the access point that this phone leaves */
int  wl_send_eth(wlan_t*,const u8*frame,u32 len);
void wl_poll(wlan_t*); int wl_disconnect(wlan_t*);
int  wl_service(wlan_t*);                           /* call after wl_poll, not from callbacks: installs a new group key */
