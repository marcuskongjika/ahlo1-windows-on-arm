/* wcore: minimal OS independent host side for WCN3990 (HTC, WMI-TLV, HTT, 802.11 STA, WPA2-PSK).
 * Message layouts follow ath10k: Copyright (c) 2005-2011 Atheros Communications Inc.,
 * 2011-2017 Qualcomm Atheros, Inc., 2018-2019 The Linux Foundation. SPDX-License-Identifier: ISC */
#pragma once
#include <stdint.h>
#include <stddef.h>
#if __STDC_HOSTED__ && !defined(WL_OWN_STRING)
#include <string.h>
#else /* UEFI / kernel: supplied by the environment */
#define memcpy wl_cpy
#define memmove wl_move
#define memset wl_set
#define memcmp wl_cmp
#define strlen wl_len
void*memcpy(void*,const void*,size_t);void*memmove(void*,const void*,size_t);void*memset(void*,int,size_t);int memcmp(const void*,const void*,size_t);size_t strlen(const char*);
#endif
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
static inline u16 g16(const u8*p){return (u16)(p[0]|p[1]<<8);}
static inline u32 g32(const u8*p){return p[0]|(u32)p[1]<<8|(u32)p[2]<<16|(u32)p[3]<<24;}
static inline void p16(u8*p,u16 v){p[0]=(u8)v;p[1]=(u8)(v>>8);}
static inline void p32(u8*p,u32 v){p16(p,(u16)v);p16(p+2,(u16)(v>>16));}
static inline u32 rd32(const volatile void*p){return *(const volatile u32*)p;} static inline u16 rd16(const volatile void*p){return *(const volatile u16*)p;}
static inline void wr32(volatile void*p,u32 v){*(volatile u32*)p=v;} /* aligned, single access: memory shared with the hardware */
/* bounded writer: on overflow 'err' is set and nothing more is written */
typedef struct { u8 *b; u32 cap, len; int err; } wbuf;
/* ---- HTC ---- */
enum { HTC_READY=1, HTC_CONNECT=2, HTC_CONNECT_RESP=3, HTC_SETUP_COMPLETE_EX=5 };
enum { SVC_RSVD_CTRL=1, SVC_WMI=0x100, SVC_HTT=0x300 };
void htc_hdr(u8 h[8],u8 eid,u8 flags,u16 len,u8 seq);
u32  htc_connect(u8*o,u32 cap,u16 svc); u32 htc_setup_complete(u8*o,u32 cap);
typedef struct { u8 eid; const u8*pay; u32 len; u8 cred_eid[8],cred_n[8]; int ncred; } htc_rx;
int  htc_parse(const u8*,u32,htc_rx*);
typedef struct { u16 credits, credit_size; u8 max_ep; } htc_ready;  int htc_parse_ready(const u8*,u32,htc_ready*);
typedef struct { u16 svc; u8 status, eid; u16 max_msg; } htc_conn;  int htc_parse_conn(const u8*,u32,htc_conn*);
/* ---- WMI commands: le32 command id + TLVs; return length, 0 = did not fit / bad argument ---- */
typedef struct { u32 req_id; u64 pa; u32 size; } memchunk;
typedef struct { u16 freq; u8 passive,radar; u8 max_dbm; } chan_t;
u32 wmi_init(u8*,u32,const memchunk*,u32 n,int full_reorder,int ext_addr);
u32 wmi_chan_list(u8*,u32,const chan_t*,u32 n);
u32 wmi_scan(u8*,u32,u32 vdev,const u16*freq,u32 nch,const u8*ssid,u32 ssidlen,int active,const u8*ie,u32 ielen);
typedef struct { u8 len, name[32]; } ssid_t;
u32 wmi_scan_names(u8*o,u32 cap,u32 vdev,const u16*fr,u32 nch,const ssid_t*names,u32 n,const u8*ie,u32 iel); /* active; an empty name asks everybody */
u32 wmi_scan_stop(u8*,u32,u32 vdev);
u32 wmi_vdev_create(u8*,u32,u32 vdev,const u8*mac);
u32 wmi_vdev_start(u8*,u32,u32 vdev,u16 freq,u16 cf1,u8 phymode,u8 dbm,u32 bcn,u32 dtim);
u32 wmi_vdev_up(u8*,u32,u32 vdev,u32 aid,const u8*bssid);
u32 wmi_vdev_simple(u8*,u32,u32 cmd,u16 tag,u32 vdev);
u32 wmi_vdev_param(u8*,u32,u32 vdev,u32 id,u32 val); u32 wmi_pdev_param(u8*,u32,u32 id,u32 val);
u32 wmi_sta_ps_mode(u8*,u32,u32 vdev,u32 on); u32 wmi_pdev_suspend(u8*,u32,u32 opt);
u32 wmi_peer_create(u8*,u32,u32 vdev,const u8*mac); u32 wmi_peer_param(u8*,u32,u32 vdev,const u8*mac,u32 id,u32 val);
typedef struct { const u8*mac; u32 vdev,aid,flags,caps,listen,ht_caps,max_mpdu,density,rate_caps,nss,vht_caps,phymode;
	const u8*leg; u32 nleg; const u8*ht; u32 nht; u32 rxmax,rxmcs,txmax,txmcs; } peer_assoc_t;
u32 wmi_peer_assoc(u8*,u32,const peer_assoc_t*);
u32 wmi_install_key(u8*,u32,u32 vdev,const u8*mac,u32 idx,u32 flags,const u8*key,u32 klen);
u32 wmi_install_key_rsc(u8*,u32,u32 vdev,const u8*mac,u32 idx,u32 flags,const u8*key,u32 klen,const u8*rsc); /* rsc: 6 bytes, lowest first, or 0 */
u32 wmi_peer_delete(u8*,u32,u32 vdev,const u8*mac); u32 wmi_sta_ps_param(u8*,u32,u32 vdev,u32 id,u32 val); u32 wmi_sta_keepalive(u8*,u32,u32 vdev,u32 seconds);
u32 wmi_mgmt_tx(u8*,u32,u32 vdev,u32 desc,u64 pa,const u8*frame,u32 len);
/* ---- WMI events (input starts after the command id) ---- */
typedef struct { u32 id,unit_size,unit_info,num_units; } memreq;
typedef struct { u32 fw_ver,abi1,rf_chains,ht_cap,vht_cap,vht_mcs,sys_cap,lo2,hi2,lo5,hi5,regd; u8 svc[16]; u32 nreq; memreq req[16]; } svc_ready;
int wmi_ev_service_ready(const u8*,u32,svc_ready*); int wmi_svc(const svc_ready*,u32 id);
typedef struct { u8 mac[6]; u32 status; } wmi_ready; int wmi_ev_ready(const u8*,u32,wmi_ready*);
typedef struct { u32 type,reason,freq,scan_id,vdev; } scan_ev; int wmi_ev_scan(const u8*,u32,scan_ev*);
typedef struct { u32 chan,snr,rate,phy,status; const u8*frame; u32 len; } mgmt_rx; int wmi_ev_mgmt_rx(const u8*,u32,mgmt_rx*);
typedef struct { u32 vdev,status; } vdev_resp; int wmi_ev_vdev_start(const u8*,u32,vdev_resp*);
/* ---- HTT ---- */
u32 htt_ver_req(u8*,u32); u32 htt_frag_bank(u8*,u32,u64 pa,u16 count);
u32 htt_rx_ring(u8*,u32,u64 idx_pa,u64 ring_pa,u16 entries,u16 bufsz,u16 init_idx); u32 htt_aggr(u8*,u32,u8 ampdu,u8 amsdu);
u32 htt_tx(u8*,u32,u32 vdev,u32 tid,int no_encrypt,u16 len,u16 id,u64 frag_pa); void htt_frag_desc(u8 d[72],u64 pa,u16 len);
typedef struct { u8 tid,offload,frag,vdev; u16 peer,count; const u8*desc; } in_ord; int htt_parse_in_ord(const u8*,u32,in_ord*);
typedef struct { u8 status; u16 n; const u8*ids; } tx_compl; int htt_parse_tx_compl(const u8*,u32,tx_compl*);
#define RXD_SIZE 360
int rx_to_eth(u8*buf,u32 buflen,u16 msdu_len,u32*eth_len); /* in place; returns offset of the ethernet frame or <0 */
/* ---- 802.11 ---- */
typedef struct { u8 bssid[6],ssid[32],ssid_len; u16 cap,bcn; u8 chan,rates[16],nrates,rsn_ok,rsn[64],rsn_len,has_ht,has_vht,has_wmm,ht[26],htop[22],vht[12],vhtop[5],dtim;  u8 open; } bss_t;
int parse_bss(const u8*frame,u32 len,bss_t*);
u32 mk_auth(u8*,u32,const u8*sa,const u8*bssid,u16 seq);
/* ---- fast rates (Wi-Fi 4 and 5), same rules as mac80211 + ath10k ---- */
typedef struct { u8 ht,vht,bw,nss,mode; u16 cf; u8 hi[26],vi[12]; u32 hown,vown,kbps; } fast_t; /* bw 0/1/2 = 20/40/80 MHz, mode and cf for the vdev start, hi/vi = our elements for the login */
void fast_plan(const svc_ready*,const bss_t*,int max,fast_t*); /* max 0 old rates, 1 HT 20 MHz, 2 up to 40, 3 up to 80 */
void fast_peer(fast_t*,const u8*ap_ht,const u8*ap_vht,peer_assoc_t*,u8 mcs[16]); /* elements of the login answer, 0 = it has none */
u32 fast_worth(const svc_ready*,const bss_t*,int dbm,int max); /* how good is this access point: bigger is better */
const u8*ie_find(const u8*,u32 n,u8 id,u32 min);
u32 mk_assoc(u8*,u32,const u8*sa,const bss_t*,u16 seq,const u8*ht,const u8*vht); u32 mk_probe_ies(u8*,u32,int band5);
extern const u8 RSN_IE[22];
/* ---- crypto + WPA2 supplicant ---- */
void sha1(const u8*,u32,u8 o[20]); void hmac_sha1(const u8*k,u32 kl,const u8*const*v,const u32*l,int n,u8 o[20]);
void pbkdf2_psk(const char*pass,const u8*ssid,u32 sl,u8 pmk[32]); void prf(const u8*k,u32 kl,const char*label,const u8*d,u32 dl,u8*o,u32 ol);
void aes128_enc(const u8 k[16],const u8 in[16],u8 out[16]);
void aes_wrap(const u8 k[16],const u8*in,u32 n8,u8*out); int aes_unwrap(const u8 k[16],const u8*in,u32 n8,u8*out);
typedef struct { u8 pmk[32],aa[6],spa[6],anonce[32],snonce[32],ptk[48],tptk[48],gtk[16],gtk_idx,have_ptk,have_tptk,have_gtk,rsn[64],rsn_len,replay[8],seen,ptk_nonce[32],gtk_rsc[8]; } supp_t;
enum { SUPP_TX=1, SUPP_INSTALL_PTK=2, SUPP_INSTALL_GTK=4 }; /* temporal key = ptk+32 */
void wipe(void*,u32);
int supp_rx(supp_t*,const u8*in,u32 len,u8*out,u32 cap,u32*olen);
