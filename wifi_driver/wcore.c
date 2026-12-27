/* SPDX-License-Identifier: ISC - see wcore.h */
#include "wcore.h"
/* ---------------- writer ---------------- */
static void w_init(wbuf*w,u8*b,u32 c){w->b=b;w->cap=c;w->len=0;w->err=0;}
static u8*wr(wbuf*w,u32 n){if(w->err||n>w->cap-w->len){w->err=1;return 0;}u8*p=w->b+w->len;w->len+=n;return p;}
static void w8(wbuf*w,u8 v){u8*p=wr(w,1);if(p)*p=v;}
static void w16(wbuf*w,u16 v){u8*p=wr(w,2);if(p)p16(p,v);}
static void w32(wbuf*w,u32 v){u8*p=wr(w,4);if(p)p32(p,v);}
static void w64(wbuf*w,u64 v){w32(w,(u32)v);w32(w,(u32)(v>>32));}
static void wb(wbuf*w,const void*s,u32 n){u8*p=wr(w,n);if(p&&n)memcpy(p,s,n);}
static void wz(wbuf*w,u32 n){u8*p=wr(w,n);if(p&&n)memset(p,0,n);}
static void wpad4(wbuf*w,u32 s){while(!w->err&&((w->len-s)&3))w8(w,0);}
static void wmac(wbuf*w,const u8*m){wb(w,m,6);w16(w,0);}
static u32 tlv_open(wbuf*w,u16 tag){u32 a=w->len;w16(w,0);w16(w,tag);return a;}
static void tlv_close(wbuf*w,u32 a){if(!w->err)p16(w->b+a,(u16)(w->len-a-4));}
static u32 fin(wbuf*w){return w->err?0:w->len;}
#define BUF() wbuf W_,*w=&W_; w_init(w,o,cap)
#define CMD(id) BUF(); w32(w,id)

#define WMI_SUSPEND_CMD 0x11001
#define WMI_SUSPEND_TAG 0x73
/* ---------------- HTC ---------------- */
void htc_hdr(u8 h[8],u8 eid,u8 fl,u16 len,u8 seq){h[0]=eid;h[1]=fl;p16(h+2,len);h[4]=0;h[5]=seq;h[6]=h[7]=0;}
u32 htc_connect(u8*o,u32 cap,u16 svc){BUF();w16(w,HTC_CONNECT);w16(w,svc);w16(w,svc==SVC_WMI?0x100:8);wz(w,2);return fin(w);}
u32 htc_setup_complete(u8*o,u32 cap){BUF();w16(w,HTC_SETUP_COMPLETE_EX);wz(w,10);return fin(w);}
int htc_parse(const u8*b,u32 n,htc_rx*r){
	if(n<8)return -1;
	u32 len=g16(b+2),tr=0;r->ncred=0;r->eid=b[0];
	if(len>n-8)return -2;
	if(b[1]&2){tr=b[4];if(tr<4||tr>len)return -3;
		const u8*p=b+8+len-tr;u32 left=tr;
		while(left>=4){u32 l=p[1];if(l>left-4)return -4;
			if(p[0]==1)for(u32 i=0;i+4<=l&&r->ncred<8;i+=4){r->cred_eid[r->ncred]=p[4+i];r->cred_n[r->ncred++]=p[5+i];}
			p+=4+l;left-=4+l;}}
	r->pay=b+8;r->len=len-tr;return 0;
}
int htc_parse_ready(const u8*b,u32 n,htc_ready*r){if(n<8||g16(b)!=HTC_READY)return -1;r->credits=g16(b+2);r->credit_size=g16(b+4);r->max_ep=b[6];return 0;}
int htc_parse_conn(const u8*b,u32 n,htc_conn*r){if(n<8||g16(b)!=HTC_CONNECT_RESP)return -1;r->svc=g16(b+2);r->status=b[4];r->eid=b[5];r->max_msg=g16(b+6);return 0;}

/* ---------------- WMI commands ---------------- */
u32 wmi_init(u8*o,u32 cap,const memchunk*c,u32 n,int reorder,int ext){
	CMD(1);u32 t=tlv_open(w,0x4a),r=reorder?4:0;
	w32(w,0x01000000);w32(w,53);w32(w,0x5F414351);w32(w,0x00004C4D);w32(w,0);w32(w,0);w32(w,n);tlv_close(w,t);
	const u32 cfg[44]={4,33,r,r,2,66,16,7,7,0x64,0x64,0x64,0x28,1/*native wifi*/,4,4,4,8,0,0,0,0x400,2,0,0,0,0,2,1056,2,1,0x20,2,5,22,6,0,1,1,0,0,0,0,0x200/*bundled mgmt tx completions*/};
	t=tlv_open(w,0x4b);for(int i=0;i<44;i++)w32(w,cfg[i]);tlv_close(w,t);
	t=tlv_open(w,0x12);
	for(u32 i=0;i<n;i++){u32 u=tlv_open(w,0x4c);w32(w,c[i].req_id);w32(w,(u32)c[i].pa);w32(w,c[i].size);w32(w,ext?(u32)(c[i].pa>>32):0);tlv_close(w,u);}
	tlv_close(w,t);return fin(w);
}
static void put_chan(wbuf*w,u16 f,u16 cf1,u32 flags,u8 mode,u8 dbm){
	u32 t=tlv_open(w,0x50);w32(w,f);w32(w,cf1);w32(w,0);w32(w,flags|mode);
	w8(w,0);w8(w,(u8)(dbm*2));w8(w,(u8)(dbm*2));w8(w,0);w8(w,0);w8(w,(u8)(dbm*2));w16(w,0);tlv_close(w,t);
}
u32 wmi_chan_list(u8*o,u32 cap,const chan_t*c,u32 n){
	CMD(0x3003);u32 t=tlv_open(w,0x4f);w32(w,n);tlv_close(w,t);t=tlv_open(w,0x12);
	for(u32 i=0;i<n;i++){u32 f=0x800|0x1000;if(c[i].passive||c[i].radar)f|=0x80;if(!c[i].passive)f|=0x100;if(c[i].radar)f|=0x400;
		put_chan(w,c[i].freq,c[i].freq,f,c[i].freq<3000?1:0,c[i].max_dbm);}
	tlv_close(w,t);return fin(w);
}
u32 wmi_scan(u8*o,u32 cap,u32 vdev,const u16*fr,u32 nch,const u8*ssid,u32 sl,int active,const u8*ie,u32 iel){
	static const u8 bc[6]={255,255,255,255,255,255};
	if(sl>32||(iel&&!ie))return 0;
	CMD(0x3001);u32 t=tlv_open(w,0x4d);
	w32(w,0xA001);w32(w,0xA001);w32(w,vdev);w32(w,1/*prio low*/);w32(w,0x11f);
	w32(w,50);w32(w,150);w32(w,50);w32(w,500);w32(w,0);w32(w,0);w32(w,0);w32(w,20000);w32(w,5);w32(w,(0x10|(active?0:1))^0x20);
	w32(w,0);w32(w,nch);w32(w,1/*bssids first!*/);w32(w,active?1:0);w32(w,iel);w32(w,3);wz(w,16);tlv_close(w,t);
	t=tlv_open(w,0x10);for(u32 i=0;i<nch;i++)w32(w,fr[i]);tlv_close(w,t);
	t=tlv_open(w,0x13);if(active){w32(w,sl);wb(w,ssid,sl);wz(w,32-sl);}tlv_close(w,t);
	t=tlv_open(w,0x13);wmac(w,bc);tlv_close(w,t);
	t=tlv_open(w,0x11);u32 s=w->len;wb(w,ie,iel);wpad4(w,s);tlv_close(w,t);
	return fin(w);
}
u32 wmi_scan_names(u8*o,u32 cap,u32 vdev,const u16*fr,u32 nch,const ssid_t*names,u32 n,const u8*ie,u32 iel){
	static const u8 bc[6]={255,255,255,255,255,255};
	if(!n||n>4||(iel&&!ie))return 0;for(u32 i=0;i<n;i++)if(names[i].len>32)return 0;
	CMD(0x3001);u32 t=tlv_open(w,0x4d);
	w32(w,0xA001);w32(w,0xA001);w32(w,vdev);w32(w,1/*prio low*/);w32(w,0x11f);
	w32(w,50);w32(w,150);w32(w,50);w32(w,500);w32(w,0);w32(w,0);w32(w,0);w32(w,20000);w32(w,5);w32(w,0x10^0x20);
	w32(w,0);w32(w,nch);w32(w,1/*bssids first!*/);w32(w,n);w32(w,iel);w32(w,3);wz(w,16);tlv_close(w,t);
	t=tlv_open(w,0x10);for(u32 i=0;i<nch;i++)w32(w,fr[i]);tlv_close(w,t);
	t=tlv_open(w,0x13);for(u32 i=0;i<n;i++){w32(w,names[i].len);wb(w,names[i].name,names[i].len);wz(w,32-names[i].len);}tlv_close(w,t);
	t=tlv_open(w,0x13);wmac(w,bc);tlv_close(w,t);
	t=tlv_open(w,0x11);u32 s=w->len;wb(w,ie,iel);wpad4(w,s);tlv_close(w,t);
	return fin(w);
}
u32 wmi_scan_stop(u8*o,u32 cap,u32 v){CMD(0x3002);u32 t=tlv_open(w,0x4e);w32(w,0xA001);w32(w,0xA001);w32(w,0);w32(w,v);tlv_close(w,t);return fin(w);}
u32 wmi_vdev_create(u8*o,u32 cap,u32 v,const u8*m){CMD(0x5001);u32 t=tlv_open(w,0x56);w32(w,v);w32(w,2/*STA*/);w32(w,0);wmac(w,m);tlv_close(w,t);return fin(w);}
u32 wmi_vdev_start(u8*o,u32 cap,u32 v,u16 f,u16 cf1,u8 mode,u8 dbm,u32 bcn,u32 dtim){
	CMD(0x5003);u32 t=tlv_open(w,0x58);w32(w,v);w32(w,0);w32(w,bcn);w32(w,dtim);w32(w,0);wz(w,36);wz(w,16);tlv_close(w,t);
	put_chan(w,f,cf1,0,mode,dbm);t=tlv_open(w,0x12);tlv_close(w,t);return fin(w);}
u32 wmi_vdev_up(u8*o,u32 cap,u32 v,u32 aid,const u8*b){CMD(0x5005);u32 t=tlv_open(w,0x5c);w32(w,v);w32(w,aid);wmac(w,b);tlv_close(w,t);return fin(w);}
u32 wmi_vdev_simple(u8*o,u32 cap,u32 cmd,u16 tag,u32 v){CMD(cmd);u32 t=tlv_open(w,tag);w32(w,v);tlv_close(w,t);return fin(w);}
u32 wmi_vdev_param(u8*o,u32 cap,u32 v,u32 id,u32 val){CMD(0x5008);u32 t=tlv_open(w,0x5f);w32(w,v);w32(w,id);w32(w,val);tlv_close(w,t);return fin(w);}
u32 wmi_pdev_param(u8*o,u32 cap,u32 id,u32 val){CMD(0x4003);u32 t=tlv_open(w,0x52);w32(w,0);w32(w,id);w32(w,val);tlv_close(w,t);return fin(w);}
u32 wmi_pdev_suspend(u8*o,u32 cap,u32 opt){CMD(WMI_SUSPEND_CMD);u32 t=tlv_open(w,WMI_SUSPEND_TAG);w32(w,0);w32(w,opt);tlv_close(w,t);return fin(w);}
u32 wmi_sta_ps_mode(u8*o,u32 cap,u32 v,u32 on){CMD(0x9001);u32 t=tlv_open(w,0x6c);w32(w,v);w32(w,on);tlv_close(w,t);return fin(w);}
u32 wmi_peer_create(u8*o,u32 cap,u32 v,const u8*m){CMD(0x6001);u32 t=tlv_open(w,0x61);w32(w,v);wmac(w,m);w32(w,0);tlv_close(w,t);return fin(w);}
u32 wmi_peer_param(u8*o,u32 cap,u32 v,const u8*m,u32 id,u32 val){CMD(0x6004);u32 t=tlv_open(w,0x64);w32(w,v);wmac(w,m);w32(w,id);w32(w,val);tlv_close(w,t);return fin(w);}
u32 wmi_peer_assoc(u8*o,u32 cap,const peer_assoc_t*a){
	CMD(0x6005);u32 t=tlv_open(w,0x65),s;wmac(w,a->mac);w32(w,a->vdev);w32(w,1);w32(w,a->aid);w32(w,a->flags);w32(w,a->caps);w32(w,a->listen);
	w32(w,a->ht_caps);w32(w,a->max_mpdu);w32(w,a->density);w32(w,a->rate_caps);w32(w,a->nss);w32(w,a->vht_caps);w32(w,a->phymode);w32(w,0);w32(w,0);
	w32(w,a->nleg);w32(w,a->nht);tlv_close(w,t);
	t=tlv_open(w,0x11);s=w->len;wb(w,a->leg,a->nleg);wpad4(w,s);tlv_close(w,t);
	t=tlv_open(w,0x11);s=w->len;wb(w,a->ht,a->nht);wpad4(w,s);tlv_close(w,t);
	t=tlv_open(w,0x66);w32(w,a->rxmax);w32(w,a->rxmcs);w32(w,a->txmax);w32(w,a->txmcs);tlv_close(w,t);return fin(w);
}
u32 wmi_install_key(u8*o,u32 cap,u32 v,const u8*m,u32 idx,u32 fl,const u8*k,u32 kl){return wmi_install_key_rsc(o,cap,v,m,idx,fl,k,kl,0);}
u32 wmi_peer_delete(u8*o,u32 cap,u32 v,const u8*m){CMD(0x6002);u32 t=tlv_open(w,0x62);w32(w,v);wmac(w,m);tlv_close(w,t);return fin(w);}
u32 wmi_sta_ps_param(u8*o,u32 cap,u32 v,u32 id,u32 val){CMD(0x9002);u32 t=tlv_open(w,0x6d);w32(w,v);w32(w,id);w32(w,val);tlv_close(w,t);return fin(w);}
u32 wmi_sta_keepalive(u8*o,u32 cap,u32 v,u32 sec){CMD(0x1c005);u32 t=tlv_open(w,0x7f);w32(w,v);w32(w,1);w32(w,1/*null frame*/);w32(w,sec);tlv_close(w,t);t=tlv_open(w,0x80);wz(w,16);tlv_close(w,t);return fin(w);}
u32 wmi_install_key_rsc(u8*o,u32 cap,u32 v,const u8*m,u32 idx,u32 fl,const u8*k,u32 kl,const u8*rsc){
	CMD(0x5009);u32 t=tlv_open(w,0x60),s;w32(w,v);wmac(w,m);w32(w,idx);w32(w,fl);w32(w,4/*AES-CCM*/);if(rsc){wb(w,rsc,6);wz(w,2);}else wz(w,8);wz(w,16+32);w32(w,kl);w32(w,0);w32(w,0);tlv_close(w,t);
	t=tlv_open(w,0x11);s=w->len;wb(w,k,kl);wpad4(w,s);tlv_close(w,t);return fin(w);
}
u32 wmi_mgmt_tx(u8*o,u32 cap,u32 v,u32 desc,u64 pa,const u8*f,u32 len){
	u32 n=len>64?64:len,pad=(n+3)&~3u;
	CMD(0x7008);u32 t=tlv_open(w,0x1a6);w32(w,v);w32(w,desc);w32(w,0);w64(w,pa);w32(w,len);w32(w,pad);tlv_close(w,t);
	t=tlv_open(w,0x11);wb(w,f,n);wz(w,pad-n);tlv_close(w,t);return fin(w);
}

/* ---------------- WMI events ---------------- */
typedef struct {const u8*p;u32 left;} tit;
static int tnext(tit*i,u16*tag,const u8**v,u32*len){ /* 1 ok, 0 end, <0 malformed */
	if(i->left<4)return i->left?-1:0;
	u32 l=g16(i->p);*tag=g16(i->p+2);if(l>i->left-4)return -1;
	*v=i->p+4;*len=l;i->p+=4+l;i->left-=4+l;return 1;
}
static int tfind(const u8*b,u32 n,u16 want,u32 min,const u8**v,u32*len){
	tit it={b,n};u16 t;int r;while((r=tnext(&it,&t,v,len))>0)if(t==want)return *len>=min?0:-3;
	return r<0?r:-2;}
int wmi_ev_service_ready(const u8*b,u32 n,svc_ready*s){
	tit it={b,n};u16 t;const u8*v;u32 l;int r,ev=0,reg=0,bm=0,mr=0;memset(s,0,sizeof*s);
	while((r=tnext(&it,&t,&v,&l))>0){
		if(t==0x20){if(l<84)return -3;s->fw_ver=g32(v);s->abi1=g32(v+8);s->rf_chains=g32(v+36);s->ht_cap=g32(v+40);s->vht_cap=g32(v+44);s->vht_mcs=g32(v+48);s->sys_cap=g32(v+60);ev=1;}
		else if(t==0x21){if(l<36)return -3;s->regd=g32(v);s->lo2=g32(v+20);s->hi2=g32(v+24);s->lo5=g32(v+28);s->hi5=g32(v+32);reg=1;}
		else if(t==0x10&&!bm){bm=1; /* only 4 service bits are used in each 32 bit word */
			for(u32 id=0;id<128&&id/4*4+4<=l;id++)if(g32(v+id/4*4)>>(id%4)&1)s->svc[id/8]|=(u8)(1<<(id%8));}
		else if(t==0x12&&!mr){mr=1;tit j={v,l};const u8*q;u32 ql;u16 qt;int k;
			while((k=tnext(&j,&qt,&q,&ql))>0){if(qt!=0x22||ql<16)return -4;if(s->nreq>=16)return -5;
				memreq*m=&s->req[s->nreq++];m->id=g32(q);m->unit_size=g32(q+4);m->unit_info=g32(q+8);m->num_units=g32(q+12);}
			if(k<0)return k;}
	}
	return r<0?r:(ev&&reg&&bm)?0:-2;
}
int wmi_svc(const svc_ready*s,u32 id){return id<128&&(s->svc[id/8]>>(id%8)&1);}
int wmi_ev_ready(const u8*b,u32 n,wmi_ready*o){const u8*v;u32 l;int r=tfind(b,n,0x23,36,&v,&l);if(r)return r;memcpy(o->mac,v+24,6);o->status=g32(v+32);return 0;}
int wmi_ev_scan(const u8*b,u32 n,scan_ev*o){const u8*v;u32 l;int r=tfind(b,n,0x24,24,&v,&l);if(r)return r;o->type=g32(v);o->reason=g32(v+4);o->freq=g32(v+8);o->scan_id=g32(v+16);o->vdev=g32(v+20);return 0;}
int wmi_ev_vdev_start(const u8*b,u32 n,vdev_resp*o){const u8*v;u32 l;int r=tfind(b,n,0x28,16,&v,&l);if(r)return r;o->vdev=g32(v);o->status=g32(v+12);return 0;}
int wmi_ev_mgmt_rx(const u8*b,u32 n,mgmt_rx*o){const u8*v,*f;u32 l,fl;int r=tfind(b,n,0x2c,40,&v,&l);if(r)return r;if((r=tfind(b,n,0x11,0,&f,&fl)))return r;
	u32 bl=g32(v+16);if(bl>fl)return -4;o->chan=g32(v);o->snr=g32(v+4);o->rate=g32(v+8);o->phy=g32(v+12);o->status=g32(v+20);o->frame=f;o->len=bl;return 0;}

/* ---------------- HTT ---------------- */
u32 htt_ver_req(u8*o,u32 cap){if(cap<4)return 0;memset(o,0,4);return 4;}
u32 htt_frag_bank(u8*o,u32 cap,u64 pa,u16 count){BUF();w8(w,6);w8(w,0);w8(w,1);w8(w,72);w64(w,pa);wz(w,24);w16(w,0);w16(w,(u16)(count-1));wz(w,12);wz(w,12);return fin(w);}
u32 htt_rx_ring(u8*o,u32 cap,u64 ipa,u64 rpa,u16 n,u16 bsz,u16 idx){
	/* word offsets in the rx descriptor: hdr status, payload, ppdu start/end, mpdu start/end, msdu start/end, attention, frag info */
	static const u16 dw[10]={74,90,27,37,4,26,7,12,1,2};
	BUF();w8(w,2);w8(w,1);w16(w,0);w64(w,ipa);w64(w,rpa);w16(w,n);w16(w,bsz);w16(w,0xffff);w16(w,idx);for(int i=0;i<10;i++)w16(w,dw[i]);return fin(w);
}
u32 htt_aggr(u8*o,u32 cap,u8 ampdu,u8 amsdu){if(cap<4)return 0;o[0]=5;o[1]=ampdu;o[2]=amsdu;o[3]=0;return 4;}
u32 htt_tx(u8*o,u32 cap,u32 v,u32 tid,int noenc,u16 len,u16 id,u64 fpa){
	BUF();w8(w,1);w8(w,(u8)(1|(noenc?4:0)|1<<5/*nwifi*/));w16(w,(u16)(v|(tid&31)<<6|1<<11));
	w16(w,len);w16(w,id);w64(w,fpa);w16(w,0xffff);w16(w,0);return fin(w);}
void htt_frag_desc(u8 d[72],u64 pa,u16 len){memset(d,0,72);p32(d+24,(u32)pa);p16(d+28,(u16)(pa>>32));p16(d+30,len);}
int htt_parse_in_ord(const u8*b,u32 n,in_ord*o){if(n<8||b[0]!=0x12)return -1;o->tid=b[1]&31;o->offload=b[1]>>5&1;o->frag=b[1]>>6&1;o->peer=g16(b+2);o->vdev=b[4];o->count=g16(b+6);if((u32)o->count*12>n-8)return -2;o->desc=b+8;return 0;}
int htt_parse_tx_compl(const u8*b,u32 n,tx_compl*o){if(n<4||b[0]!=7)return -1;o->status=b[1]&7;o->n=b[2];if((u32)o->n*2>n-4)return -2;o->ids=b+4;return 0;}
int rx_to_eth(u8*buf,u32 blen,u16 mlen,u32*elen){
	static const u8 snap[6]={0xaa,0xaa,3,0,0,0};
	if(blen<RXD_SIZE||mlen>blen-RXD_SIZE)return -1;
	u32 att=g32(buf+4);if(!(att>>31))return -2;            /* MSDU_DONE */
	if(att&(1u<<30|1u<<29|1u<<28|1u<<17|1u<<3))return -3;  /* FCS, decrypt, MIC, length, peer errors */
	u32 pad=0; /* WCN3990: no L3 padding, the field at 80 is not used by ath10k nor by the vendor in-order path */
	u8*h=buf+RXD_SIZE+pad;if(mlen<pad+24+8)return -4;
	u16 fc=g16(h);if((fc&0xc)!=8||(fc&0x300)!=0x200)return -5; /* data from the AP only */
	if((g32(buf+36)>>8&3)!=1)return -7;                     /* msdu_start.info1: decapsulation must be native wifi, raw = not decrypted */
	if(memcmp(h+24,snap,6))return -6;
	u8 da[6],sa[6];memcpy(da,h+4,6);memcpy(sa,h+16,6);
	u8*e=h+24+6-12;memcpy(e,da,6);memcpy(e+6,sa,6);*elen=mlen-pad-24-6+12;return (int)(e-buf);
}

/* ---------------- 802.11 ---------------- */
const u8 RSN_IE[22]={0x30,20,1,0,0,0x0f,0xac,4,1,0,0,0x0f,0xac,4,1,0,0,0x0f,0xac,2,0,0};
int parse_bss(const u8*f,u32 n,bss_t*b){
	int wpa=0;if(n<36)return -1;
	u8 st=f[0]&0xfc;if(st!=0x80&&st!=0x50)return -2;
	memset(b,0,sizeof*b);memcpy(b->bssid,f+16,6);b->bcn=g16(f+32);b->cap=g16(f+34);
	const u8*p=f+36;u32 l=n-36;
	while(l>=2&&(u32)p[1]+2<=l){const u8*d=p+2;u32 k=p[1];
		switch(p[0]){
		case 0:if(k<=32){memcpy(b->ssid,d,k);b->ssid_len=(u8)k;}break;
		case 1:case 50:for(u32 i=0;i<k&&b->nrates<16;i++)b->rates[b->nrates++]=d[i];break;
		case 3:if(k)b->chan=d[0];break;
		case 5:if(k>=2)b->dtim=d[1];break;
		case 45:if(k>=26){memcpy(b->ht,d,26);b->has_ht=1;}break;
		case 61:if(k>=22){memcpy(b->htop,d,22);if(!b->chan)b->chan=d[0];}break;
		case 191:if(k>=12){memcpy(b->vht,d,12);b->has_vht=1;}break;
		case 192:if(k>=5)memcpy(b->vhtop,d,5);break;
		case 221:if(k>=5&&!memcmp(d,"\x00\x50\xf2\x02",4))b->has_wmm=1;if(k>=4&&!memcmp(d,"\x00\x50\xf2\x01",4))wpa=1;break;
		case 48:if(k+2<=64){memcpy(b->rsn,p,k+2);b->rsn_len=(u8)(k+2);}
			if(k>=12&&!memcmp(d+2,"\x00\x0f\xac\x04",4)){ /* group CCMP; look for pairwise CCMP and PSK */
				u32 c=g16(d+6),q=8,pw=0,ak=0;for(;c&&q+4<=k;c--,q+=4)if(!memcmp(d+q,"\x00\x0f\xac\x04",4))pw=1;
				if(!c&&q+2<=k){c=g16(d+q);q+=2;for(;c&&q+4<=k;c--,q+=4)if(!memcmp(d+q,"\x00\x0f\xac\x02",4))ak=1;
					if(!c&&q+2<=k&&(g16(d+q)&0x40))ak=0; /* PMF required: not supported */}
				b->rsn_ok=pw&&ak;}break;
		}
		p+=2+k;l-=2+k;}
	b->open=!(b->cap&0x10)&&!b->rsn_len&&!wpa;return 0;
}
const u8*ie_find(const u8*p,u32 n,u8 id,u32 min){while(n>=2&&p[1]+2u<=n){if(p[0]==id&&p[1]>=min)return p+2;n-=p[1]+2u;p+=p[1]+2u;}return 0;}
void fast_plan(const svc_ready*s,const bss_t*b,int max,fast_t*o){
	int g5=b->chan>14;u8 c=b->chan;u32 n,h=s->ht_cap,k,map=0;
	memset(o,0,sizeof*o);o->nss=1;o->mode=g5?0:1;o->cf=(u16)(c==14?2484:g5?5000+5*c:2407+5*c);o->kbps=54000;
	if(max<=0||!b->has_ht||!b->has_wmm||!(h&1))return; /* no fast rates without WMM */
	n=s->rf_chains<1?1:s->rf_chains>2?2:s->rf_chains;o->nss=(u8)n;o->ht=1;
	k=2|0x1000|0xc;if(h&2)k|=0x20;if(h&0x800)k|=0x40;if(h&8&&n>1)k|=0x80;k|=(h>>4&3)<<8;if(h&0x40||(h&0x3000)==0x3000)k|=1;if(h&0x80)k|=0x8000;if(s->vht_cap&3)k|=0x800;
	o->hown=k;
	if(g5&&max>=2&&b->ht[0]&2&&b->htop[1]&4){int up=c>=149?(c-149)%8==0:(c-36)%8==0,sec=b->htop[1]&3;if(c!=165&&sec==(up?1:3)){o->bw=1;o->cf=(u16)(5000+5*(up?c+2:c-2));}}
	if(!o->bw)k&=~(0x2u|0x40u|0x1000u);
	p16(o->hi,(u16)k);o->hi[2]=3|5<<2;for(u32 i=0;i<n;i++)o->hi[3+i]=0xff;o->hi[15]=1;
	if(g5&&max>=2&&b->has_vht&&s->vht_cap){
		o->vht=1;o->vown=s->vht_cap&~(0xcu|0x800|0x1000|0xe000|0x70000|0x80000|0x100000); /* no 160 MHz, no beam forming: that crashed a sister phone */
		if(n<2)o->vown&=~0x80u;
		for(u32 i=0;i<8;i++)map|=(i<n?2u:3u)<<2*i;
		p32(o->vi,o->vown);p16(o->vi+4,(u16)map);p16(o->vi+8,(u16)map);
		u8 mid=c>=36&&c<=48?42:c>=149&&c<=161?155:0;
		if(o->bw&&max>=3&&mid&&b->vhtop[0]&&(b->vhtop[0]>1||b->vhtop[1]==mid||b->vhtop[2]==mid)){o->bw=2;o->cf=(u16)(5000+5*mid);}
	}
	o->mode=o->bw==2?10:!g5?5:o->bw?6:4;
}
/* the speed to expect at this signal, from the weakest signal the standard asks a receiver to understand, minus the 6 dB real ones are better */
u32 fast_worth(const svc_ready*s,const bss_t*b,int dbm,int max){
	static const signed char need[10]={-82,-79,-77,-74,-70,-66,-65,-64,-59,-57};static const u16 kb[10]={72,144,217,289,433,578,650,722,867,963};
	fast_t f;fast_plan(s,b,max,&f);int m=-1,top=f.vht?(f.bw?9:8):f.ht?7:6;
	while(m<top&&dbm+6-3*f.bw>=need[m+1])m++;
	u32 v=m<0?0:kb[m]*(f.bw==2?9u:f.bw?4u:2u)*f.nss;
	if(!f.ht)v/=2;if(f.cf<3000)v=v*6/10; /* no bundles; a crowded band */
	return v*256+(u32)(dbm<-127?0:dbm>0?127:dbm+127);
}
void fast_peer(fast_t*o,const u8*ah,const u8*av,peer_assoc_t*a,u8 mcs[16]){
	static const u8 dens[8]={0,1,1,1,2,4,8,16};u32 cap,n=0,top=0;
	a->phymode=o->cf<3000?1:0;a->nss=1;o->kbps=54000;
	if(!o->ht||!ah)return;
	cap=g16(ah)&(o->hown|~(1u|2|0x10|0x20|0x40|0x1000));if(!(o->hown&0x80))cap&=~0x300u;if(!(o->hown&0x300))cap&=~0x80u;
	a->flags|=0x1000;a->max_mpdu=(1u<<(13+(ah[2]&3)))-1;a->density=dens[ah[2]>>2&7];a->ht_caps=cap;a->rate_caps=8;
	if(cap&1)a->flags|=0x10000;
	if(o->bw){a->flags|=0x2000;a->rate_caps|=2;}
	if(cap&0x60)a->rate_caps|=4;
	if(cap&0x80){a->rate_caps|=0x20;a->flags|=0x8000;}
	if(cap&0x300){a->rate_caps|=(cap>>8&3)<<6;a->flags|=0x8000;}
	if(o->nss>1&&ah[4])a->rate_caps|=1;
	for(u32 i=0;i<16;i++)if(i/8<o->nss&&ah[3+i/8]>>(i%8)&1){mcs[n++]=(u8)i;top=i/8+1;}
	if(!n)for(;n<8;n++)mcs[n]=(u8)n;
	a->ht=mcs;a->nht=n;a->nss=top?top:1;
	a->phymode=o->cf<3000?5:o->bw?6:4;o->kbps=(o->bw?150000u:72200u)*a->nss;
	if(!o->vht||!av)return;
	u32 v=g32(av),rx=g16(av+4),tx=g16(av+8),own,e;top=0;
	cap=v&(0x10u|0x00200000|0x00400000|0x03800000|0x0c000000|0x10000000|0x20000000);
	cap|=(v&3)<(o->vown&3)?v&3:o->vown&3;cap|=v&o->vown&0x20;if(o->vown&0x80)cap|=v&0x700;if(o->vown&0x700)cap|=v&0x80;
	for(u32 i=0;i<8;i++){own=i<o->nss?2:3;u32 r=rx>>2*i&3,t=tx>>2*i&3; /* what both sides can do */
		if(t!=3&&(own==3||own<t))t=own;if(r!=3&&(own==3||own<r))r=own;
		rx=(rx&~(3u<<2*i))|r<<2*i;tx=(tx&~(3u<<2*i))|t<<2*i;if(r!=3)top=i+1;}
	a->flags|=0x2000000;a->vht_caps=cap;e=(1u<<(13+(cap>>23&7)))-1;if(e>a->max_mpdu)a->max_mpdu=e;
	if(o->bw==2)a->flags|=0x4000000;
	if(!top)top=1;
	a->nss=top<o->nss?top:o->nss;
	a->rxmax=g16(av+6);a->rxmcs=rx;a->txmax=g16(av+10);a->txmcs=tx;
	a->phymode=8u+o->bw;o->kbps=(o->bw==2?433300u:o->bw?200000u:86700u)*a->nss;
}
static void mhdr(wbuf*w,u16 fc,const u8*da,const u8*sa,u16 seq){w16(w,fc);w16(w,0);wb(w,da,6);wb(w,sa,6);wb(w,da,6);w16(w,(u16)(seq<<4));}
u32 mk_auth(u8*o,u32 cap,const u8*sa,const u8*b,u16 seq){BUF();mhdr(w,0xb0,b,sa,seq);w16(w,0);w16(w,1);w16(w,0);return fin(w);}
u32 mk_assoc(u8*o,u32 cap,const u8*sa,const bss_t*b,u16 seq,const u8*ht,const u8*vht){
	BUF();mhdr(w,0,b->bssid,sa,seq);w16(w,(u16)((b->open?0x0001:0x0011)|(b->cap&0x0420)));w16(w,10);
	w8(w,0);w8(w,b->ssid_len);wb(w,b->ssid,b->ssid_len);
	u32 n1=b->nrates>8?8:b->nrates;w8(w,1);w8(w,(u8)n1);wb(w,b->rates,n1);
	if(b->nrates>8){w8(w,50);w8(w,(u8)(b->nrates-8));wb(w,b->rates+8,b->nrates-8);}
	if(!b->open)wb(w,RSN_IE,22);
	if(ht&&b->has_ht){w8(w,45);w8(w,26);wb(w,ht,26);}
	if(vht&&b->has_vht){w8(w,191);w8(w,12);wb(w,vht,12);}
	if(b->has_wmm)wb(w,"\xdd\x07\x00\x50\xf2\x02\x00\x01\x00",9);
	return fin(w);
}
u32 mk_probe_ies(u8*o,u32 cap,int b5){static const u8 r2[]={1,8,0x82,0x84,0x8b,0x96,12,18,24,36,50,4,48,72,96,108},r5[]={1,8,12,18,24,36,48,72,96,108};
	BUF();if(b5)wb(w,r5,sizeof r5);else wb(w,r2,sizeof r2);return fin(w);}

/* ---------------- crypto ---------------- */
#define ROL(x,n) ((x)<<(n)|(x)>>(32-(n)))
typedef struct {u32 h[5];u64 n;u8 b[64];} sctx;
static void sblk(sctx*c,const u8*p){u32 w[80],a=c->h[0],b=c->h[1],d=c->h[2],e=c->h[3],f=c->h[4];
	for(int i=0;i<16;i++)w[i]=(u32)p[4*i]<<24|(u32)p[4*i+1]<<16|(u32)p[4*i+2]<<8|p[4*i+3];
	for(int i=16;i<80;i++)w[i]=ROL(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
	for(int i=0;i<80;i++){u32 t,k;if(i<20){t=(b&d)|(~b&e);k=0x5A827999;}else if(i<40){t=b^d^e;k=0x6ED9EBA1;}else if(i<60){t=(b&d)|(b&e)|(d&e);k=0x8F1BBCDC;}else{t=b^d^e;k=0xCA62C1D6;}
		t+=ROL(a,5)+f+k+w[i];f=e;e=d;d=ROL(b,30);b=a;a=t;}
	c->h[0]+=a;c->h[1]+=b;c->h[2]+=d;c->h[3]+=e;c->h[4]+=f;}
static void sini(sctx*c){static const u32 h[5]={0x67452301,0xEFCDAB89,0x98BADCFE,0x10325476,0xC3D2E1F0};memcpy(c->h,h,20);c->n=0;}
static void supd(sctx*c,const u8*p,u32 n){while(n--){c->b[c->n++&63]=*p++;if(!(c->n&63))sblk(c,c->b);}}
static void sfin(sctx*c,u8*o){u64 bits=c->n*8;u8 x=0x80;supd(c,&x,1);x=0;while((c->n&63)!=56)supd(c,&x,1);for(int i=7;i>=0;i--){x=(u8)(bits>>(8*i));supd(c,&x,1);}
	for(int i=0;i<20;i++)o[i]=(u8)(c->h[i/4]>>(24-8*(i%4)));}
void sha1(const u8*d,u32 n,u8 o[20]){sctx c;sini(&c);supd(&c,d,n);sfin(&c,o);}
void hmac_sha1(const u8*k,u32 kl,const u8*const*v,const u32*l,int n,u8 o[20]){
	u8 kb[64]={0},p[64];if(kl>64)sha1(k,kl,kb);else memcpy(kb,k,kl);
	sctx c;
	for(int i=0;i<64;i++)p[i]=kb[i]^0x36;
	sini(&c);supd(&c,p,64);for(int i=0;i<n;i++)supd(&c,v[i],l[i]);sfin(&c,o);
	for(int i=0;i<64;i++)p[i]=kb[i]^0x5c;
	sini(&c);supd(&c,p,64);supd(&c,o,20);sfin(&c,o);}
void pbkdf2_psk(const char*pass,const u8*ssid,u32 sl,u8 pmk[32]){
	u32 pl=(u32)strlen(pass);
	for(u8 blk=1;blk<=2;blk++){u8 u[20],t[20],ctr[4]={0,0,0,blk};const u8*v[2]={ssid,ctr};u32 l[2]={sl,4};
		hmac_sha1((const u8*)pass,pl,v,l,2,u);memcpy(t,u,20);
		for(int i=1;i<4096;i++){const u8*x=u;u32 xl=20;hmac_sha1((const u8*)pass,pl,&x,&xl,1,u);for(int j=0;j<20;j++)t[j]^=u[j];}
		memcpy(pmk+20*(blk-1),t,blk==1?20:12);}
}
void prf(const u8*k,u32 kl,const char*lab,const u8*d,u32 dl,u8*o,u32 ol){
	u8 z=0,ctr=0,h[20];const u8*v[4]={(const u8*)lab,&z,d,&ctr};u32 l[4]={(u32)strlen(lab),1,dl,1};
	while(ol){u32 n=ol>20?20:ol;hmac_sha1(k,kl,v,l,4,h);memcpy(o,h,n);o+=n;ol-=n;ctr++;}}
static u8 SB[256],IS[256];static int sb_ok;
static u8 xt(u8 a){return (u8)(a<<1^(a&0x80?0x1b:0));}
static u8 gm(u8 a,u8 b){u8 r=0;while(b){if(b&1)r^=a;a=xt(a);b>>=1;}return r;}
static void sbox(void){if(sb_ok)return;u8 p=1,q=1;do{p=(u8)(p^xt(p));q^=(u8)(q<<1);q^=(u8)(q<<2);q^=(u8)(q<<4);if(q&0x80)q^=9;
	u8 x=(u8)(q^(u8)(q<<1|q>>7)^(u8)(q<<2|q>>6)^(u8)(q<<3|q>>5)^(u8)(q<<4|q>>4)^0x63);SB[p]=x;IS[x]=p;}while(p!=1);SB[0]=0x63;IS[0x63]=0;sb_ok=1;}
static void ks(const u8*k,u8 w[176]){sbox();memcpy(w,k,16);u8 rc=1;for(int i=16;i<176;i+=4){u8 t[4];memcpy(t,w+i-4,4);if(i%16==0){u8 a=t[0];t[0]=SB[t[1]]^rc;t[1]=SB[t[2]];t[2]=SB[t[3]];t[3]=SB[a];rc=xt(rc);}for(int j=0;j<4;j++)w[i+j]=w[i-16+j]^t[j];}}
void aes128_enc(const u8 k[16],const u8 in[16],u8 out[16]){u8 w[176],s[16],t[16];ks(k,w);for(int i=0;i<16;i++)s[i]=in[i]^w[i];
	for(int r=1;r<=10;r++){for(int i=0;i<16;i++)t[i]=SB[s[(i+4*(i%4))%16]];
		if(r<10)for(int c=0;c<16;c+=4){u8 a=t[c],b=t[c+1],d=t[c+2],e=t[c+3],x=a^b^d^e;s[c]=a^x^xt(a^b);s[c+1]=b^x^xt(b^d);s[c+2]=d^x^xt(d^e);s[c+3]=e^x^xt(e^a);}else memcpy(s,t,16);
		for(int i=0;i<16;i++)s[i]^=w[16*r+i];}
	memcpy(out,s,16);}
static void aes128_dec(const u8 k[16],const u8 in[16],u8 out[16]){u8 w[176],s[16],t[16];ks(k,w);for(int i=0;i<16;i++)s[i]=in[i]^w[160+i];
	for(int r=9;r>=0;r--){for(int i=0;i<16;i++)t[(i+4*(i%4))%16]=IS[s[i]];
		for(int i=0;i<16;i++)t[i]^=w[16*r+i];
		if(r)for(int c=0;c<16;c+=4)for(int i=0;i<4;i++)s[c+i]=gm(t[c+i],14)^gm(t[c+(i+1)%4],11)^gm(t[c+(i+2)%4],13)^gm(t[c+(i+3)%4],9);else memcpy(s,t,16);}
	memcpy(out,s,16);}
void aes_wrap(const u8 k[16],const u8*in,u32 n,u8*o){u8 a[16];memmove(o+8,in,8*n);memset(a,0xa6,8);
	for(u32 j=0,c=1;j<6;j++)for(u32 i=1;i<=n;i++,c++){memcpy(a+8,o+8*i,8);aes128_enc(k,a,a);memcpy(o+8*i,a+8,8);a[7]^=(u8)c;a[6]^=(u8)(c>>8);}
	memcpy(o,a,8);}
int aes_unwrap(const u8 k[16],const u8*in,u32 n,u8*o){u8 a[16],d=0;if(n<2)return -1;memcpy(a,in,8);memmove(o,in+8,8*(n-1));n--;
	for(u32 c=6*n,j=0;j<6;j++)for(u32 i=n;i>=1;i--,c--){a[7]^=(u8)c;a[6]^=(u8)(c>>8);memcpy(a+8,o+8*(i-1),8);aes128_dec(k,a,a);memcpy(o+8*(i-1),a+8,8);}
	for(int i=0;i<8;i++)d|=a[i]^0xa6;
	return d?-1:0;}

/* ---------------- WPA2-PSK supplicant (4-way + group rekey, key descriptor version 2) ----------------
 * EAPOL: ver type len16be | desc keyinfo16be keylen16be replay8 nonce32 iv16 rsc8 id8 mic16 dlen16be data */
void wipe(void*p,u32 n){volatile u8*q=p;while(n--)*q++=0;}
static int ct_ne(const u8*a,const u8*b,u32 n){u8 d=0;while(n--)d|=*a++^*b++;return d;}
static void mic(const u8*kck,const u8*pdu,u32 len,u8 out[16]){static const u8 z[16];u8 h[20];const u8*v[3]={pdu,z,pdu+97};u32 l[3]={81,16,len-97};hmac_sha1(kck,16,v,l,3,h);memcpy(out,h,16);}
static int micbad(const u8*kck,const u8*p,u32 len){u8 m[16];mic(kck,p,len,m);return ct_ne(m,p+81,16);}
static u32 reply(const u8*kck,u16 ki,const u8*rep,const u8*nonce,const u8*kd,u16 kdl,u8*o,u32 cap){
	u32 n=99+kdl;if(cap<n)return 0;
	memset(o,0,n);o[0]=1;o[1]=3;o[2]=(u8)((n-4)>>8);o[3]=(u8)(n-4);o[4]=2;o[5]=(u8)(ki>>8);o[6]=(u8)ki;memcpy(o+9,rep,8);
	if(nonce)memcpy(o+17,nonce,32);
	o[97]=(u8)(kdl>>8);o[98]=(u8)kdl;if(kdl)memcpy(o+99,kd,kdl);
	mic(kck,o,n,o+81);return n;}
static int get_gtk(const u8*kd,u32 n,u8 gtk[16],u8*idx){ /* KDE: dd 22 00-0f-ac 01 keyid 00 gtk[16] */
	while(n>=2&&!(kd[0]==0xdd&&kd[1]==0)){u32 l=kd[1];if(l+2>n)return -1;
		if(kd[0]==0xdd&&l==22&&!memcmp(kd+2,"\x00\x0f\xac\x01",4)){if(!(kd[6]&3))return -1;memcpy(gtk,kd+8,16);*idx=kd[6]&3;return 0;}
		kd+=2+l;n-=2+l;}
	return -1;}
int supp_rx(supp_t*s,const u8*p,u32 len,u8*o,u32 cap,u32*ol){
	*ol=0;if(len<99||p[1]!=3||p[4]!=2)return -1;
	u32 pl=(u32)p[2]<<8|p[3];if(pl+4>len||pl<95)return -1;
	len=pl+4;u16 ki=(u16)(p[5]<<8|p[6]);u32 kdl=(u32)p[97]<<8|p[98];if(kdl>len-99)return -1;
	if((ki&7)!=2||!(ki&0x80)||(ki&0xc00))return -2;       /* HMAC-SHA1/AES, from the AP, no error/request */
	if(s->seen&&memcmp(p+9,s->replay,8)<=0)return -3;       /* replay counter must grow */
	if((ki&8)&&!(ki&0x100)){                                 /* message 1 (not authenticated: only touches tptk) */
		u8 d[76];int c=memcmp(s->aa,s->spa,6)<0;memcpy(d,c?s->aa:s->spa,6);memcpy(d+6,c?s->spa:s->aa,6);
		c=memcmp(p+17,s->snonce,32)<0;memcpy(d+12,c?p+17:s->snonce,32);memcpy(d+44,c?s->snonce:p+17,32);
		memcpy(s->anonce,p+17,32);prf(s->pmk,32,"Pairwise key expansion",d,76,s->tptk,48);s->have_tptk=1;
		*ol=reply(s->tptk,0x010a,p+9,s->snonce,RSN_IE,22,o,cap);return *ol?SUPP_TX:-9;}
	if(!(ki&0x100)||!(ki&0x1000)||kdl<32||kdl%8)return -6;
	int m3=ki&8,fresh=0;const u8*k,*nonce=s->anonce;
	if(m3&&s->have_tptk&&!micbad(s->tptk,p,len)){k=s->tptk;fresh=!s->have_ptk||memcmp(s->ptk,s->tptk,48);}
	else if(s->have_ptk&&!micbad(s->ptk,p,len)){k=s->ptk;nonce=s->ptk_nonce;}
	else return -5;
	u8 kd[512],gtk[16],gi;if(kdl>sizeof kd)return -6;
	if(aes_unwrap(k+16,p+99,kdl/8,kd))return -7;
	memcpy(s->gtk_rsc,p+65,8);
	u32 kn=kdl-8;
	if(m3){ /* ANonce as in message 1, RSN element byte for byte as in the beacon (downgrade check) */
		if(memcmp(p+17,nonce,32))return -8;
		if(!s->rsn_len||kn<s->rsn_len||memcmp(kd,s->rsn,s->rsn_len))return -10;}
	if(get_gtk(kd,kn,gtk,&gi)){wipe(kd,sizeof kd);return -11;}wipe(kd,sizeof kd);
	*ol=reply(k,m3?0x030a:0x0302,p+9,0,0,0,o,cap);if(!*ol)return -9;
	memcpy(s->replay,p+9,8);s->seen=1;
	int r=SUPP_TX;if(fresh){memcpy(s->ptk,s->tptk,48);memcpy(s->ptk_nonce,s->anonce,32);s->have_ptk=1;r|=SUPP_INSTALL_PTK;} /* never reinstall a key (KRACK) */
	if(!s->have_gtk||gi!=s->gtk_idx||memcmp(gtk,s->gtk,16)){memcpy(s->gtk,gtk,16);s->gtk_idx=gi;s->have_gtk=1;r|=SUPP_INSTALL_GTK;}
	wipe(gtk,16);
	return r;
}
