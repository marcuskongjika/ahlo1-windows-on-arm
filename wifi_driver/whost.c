/* SPDX-License-Identifier: ISC - register use and message order follow ath10k ce.c, snoc.c, htc.c, htt_tx.c, mac.c */
#include "whost.h"
#define CE(n) (0x240000u+(n)*0x1000u)
#define RD(o) h->p->rd(h->p->ctx,o)
#define WR(o,v) h->p->wr(h->p->ctx,o,v)
#define LOG(s,a,b) h->p->log(h->p->ctx,s,(u32)(a),(u32)(b))
#if defined(__aarch64__)
#define wmb() __asm__ volatile("dsb sy":::"memory")
#else
#define wmb() __sync_synchronize()
#endif
static const u16 RXN[12]={0,256,64,0,0,0,0,0,0,256,256,32}, TXN[12]={16,0,0,32,512,0,0,0,0,0,0,0};
static u8*palloc(wlan_t*h,u32 n,u32 al,u64*pa){
	u32 o=(h->used+al-1)&~(al-1);if(o>h->p->pool_len||n>h->p->pool_len-o){h->err=1;LOG("pool exhausted, wanted",n,h->used);return 0;}
	h->used=o+n;*pa=h->p->pool_pa+o;memset(h->p->pool+o,0,n);return h->p->pool+o;}
/* ---- copy engine ---- */
/* shadow slot 12+CE works while the core sleeps. CE5 has no slot (slot 17 in the table = firmware assert):
   direct register, so only during attach or while its interrupt is still pending */
static void dst_kick(wlan_t*h,int c){wmb();WR(0x32000+4*(12+c),h->dst[c].wr);}
static void dst_fill(wlan_t*h,int c){ring_t*r=&h->dst[c];
	while(((r->wr+1)&(r->n-1))!=r->sw){volatile u8*d=r->d+16*r->wr;u64 a=r->buf_pa+(u64)r->wr*r->bufsz;p32((u8*)d,(u32)a);p32((u8*)d+4,(u32)(a>>32)&0x1f);p32((u8*)d+8,0);p32((u8*)d+12,0);r->wr=(r->wr+1)&(r->n-1);}}
static u32 tx_free(wlan_t*h,int c){ring_t*r=&h->src[c];u32 rd=(rd32(h->rri+4*c)&0xffff)&(r->n-1);return (rd-r->wr-1)&(r->n-1);} /* read index is written to memory by the hardware */
static void src_put(ring_t*r,u64 pa,u32 len,u32 id,int gather){u8*d=(u8*)r->d+16*r->wr;p32(d,(u32)pa);p32(d+4,((u32)(pa>>32)&0x1f)|(gather?1u<<31:0));p16(d+8,(u16)len);p16(d+10,(u16)(id<<4|(gather?1:0)));p32(d+12,0);r->wr=(r->wr+1)&(r->n-1);}
static void src_kick(wlan_t*h,int c){wmb();WR(0x32000+4*c,h->src[c].wr);}
int wl_attach(wlan_t*h,const plat_t*p){
	u64 pa;memset(h,0,sizeof*h);h->p=p;
	h->rri=palloc(h,64,4096,&pa);if(!h->rri)return -1;
	u64 rri=pa;
	for(int c=0;c<12;c++){
		if(TXN[c]){ring_t*r=&h->src[c];r->n=TXN[c];r->d=palloc(h,16*r->n,64,&r->pa);if(c==0||c==3){r->bufsz=c?2048:256;r->buf=palloc(h,r->n*r->bufsz,64,&r->buf_pa);}}
		if(RXN[c]){ring_t*r=&h->dst[c];r->n=RXN[c];r->bufsz=c==5?512:2048;r->d=palloc(h,16*r->n,64,&r->pa);r->buf=palloc(h,r->n*r->bufsz,64,&r->buf_pa);
			if(r->d&&r->buf)for(u32 i=0;i<r->n;i++){u64 a=r->buf_pa+(u64)i*r->bufsz;p32((u8*)r->d+16*i,(u32)a);p32((u8*)r->d+16*i+4,(u32)(a>>32)&0x1f);}}}
	if(h->err)return -1;
	WR(0x24C004,(u32)rri);WR(0x24C008,(u32)(rri>>32)&0x1f);
	for(int c=0;c<12&&!h->err;c++)WR(CE(c)+0x18,RD(CE(c)+0x18)|0x80000); /* write read-indices to memory */
	for(int c=0;c<12&&!h->err;c++){u32 b=CE(c);
		if(TXN[c]){ring_t*r=&h->src[c];r->sw=RD(b+0x44)&(r->n-1);r->wr=RD(b+0x3C)&(r->n-1);if(h->err)return -1;
			if(r->sw!=r->wr){LOG("send ring not idle, read/write",r->sw<<16|(u32)c,r->wr);return -2;}p32((u8*)h->rri+4*c,r->sw);
			WR(b+0,(u32)r->pa);WR(b+4,(u32)(r->pa>>32));WR(b+8,r->n);WR(b+0x18,(RD(b+0x18)&~0x2ffffu)|(c==4?256:2048));WR(b+0x4C,r->n);}
		if(RXN[c]){ring_t*r=&h->dst[c];r->sw=RD(b+0x48)&(r->n-1);r->wr=RD(b+0x40)&(r->n-1);if(h->err)return -1;if(r->sw!=r->wr)LOG("receive ring not idle, read/write",r->sw<<16|(u32)c,r->wr);
			WR(b+0xC,(u32)r->pa);WR(b+0x10,(RD(b+0x10)&~0x1fu)|(u32)(r->pa>>32));WR(b+0x14,r->n);WR(b+0x18,RD(b+0x18)&~0x40000u);WR(b+0x50,r->n);}
		WR(b+0x34,0);WR(b+0x2C,0); /* no interrupts: descriptors are polled in memory */ }
	if(h->err)return -1;
	for(int c=0;c<12;c++)if(RXN[c]){dst_fill(h,c);dst_kick(h,c);}
	return 0;
}
/* ---- HTC transmit ---- */
static int wait(wlan_t*h,const int*flag,u32 ms){u32 t=h->p->ms(h->p->ctx);while(!*flag){wl_poll(h);if(h->err)return -2;if(h->p->ms(h->p->ctx)-t>ms)return -1;h->p->idle(h->p->ctx);}return 0;}
static u8*txslot(wlan_t*h,int c){u32 t=h->p->ms(h->p->ctx);while(!tx_free(h,c)){wl_poll(h);if(h->err)return 0;if(h->p->ms(h->p->ctx)-t>1000)return 0;h->p->idle(h->p->ctx);}return h->src[c].buf+h->src[c].wr*h->src[c].bufsz;}
static int ctl(wlan_t*h,u32 len){ring_t*r=&h->src[0];u8*b=r->buf+r->wr*r->bufsz;if(!len)return -1;htc_hdr(b,0,0,(u16)len,h->seq[0]++);src_put(r,r->buf_pa+(b-r->buf),len+8,0,0);src_kick(h,0);return 0;}
static u8*wbeg(wlan_t*h){u8*b=txslot(h,3);return b?b+8:0;}
#define WCAP 2040 /* CE3 takes at most 2048 bytes per descriptor */
static int wend(wlan_t*h,u32 len){ /* one WMI command in flight per credit */
	ring_t*r=&h->src[3];u8*b=r->buf+r->wr*r->bufsz;if(!len)return -1;
	int need=(int)((len+8+h->credit_size-1)/h->credit_size);u32 t=h->p->ms(h->p->ctx);
	while(h->credits<need){wl_poll(h);if(h->err)return -2;if(h->p->ms(h->p->ctx)-t>3000){LOG("no HTC credits for command",g32(b+8),h->credits);return -2;}h->p->idle(h->p->ctx);}
	h->credits-=need;htc_hdr(b,h->eid_wmi,1,(u16)len,h->seq[h->eid_wmi&7]++);
	LOG("wmi tx id/len",g32(b+8),len);src_put(r,r->buf_pa+(b-r->buf),len+8,h->eid_wmi,0);src_kick(h,3);return 0;}
#define WMI(call) do{u8*b=wbeg(h);if(!b||wend(h,call))return -1;}while(0)
/* HTT control messages use a tx descriptor slot past the data slots */
#define NTX 256
static int htt_ctl(wlan_t*h,int slot,u32(*f)(wlan_t*,u8*,u32)){u8*b=h->txd+128*(NTX+slot);u32 n=f(h,b+8,120);if(!n)return -1;htc_hdr(b,h->eid_htt,0,(u16)n,h->seq[h->eid_htt&7]++);src_put(&h->src[4],h->txd_pa+(b-h->txd),n+8,h->eid_htt,0);src_kick(h,4);return 0;}
static u32 m_ver(wlan_t*h,u8*b,u32 c){(void)h;return htt_ver_req(b,c);}
static u32 m_frag(wlan_t*h,u8*b,u32 c){return htt_frag_bank(b,c,h->frag_pa,1056);}
static u32 m_ring(wlan_t*h,u8*b,u32 c){return htt_rx_ring(b,c,h->p->pool_pa+(h->rxidx-h->p->pool),h->p->pool_pa+(h->rxring-h->p->pool),(u16)h->rx_n,2048,(u16)h->rx_alloc);}
static u32 m_aggr(wlan_t*h,u8*b,u32 c){(void)h;return htt_aggr(b,c,64,3);}
/* ---- HTT receive ring: buffers are given back in any order, found by address ---- */
static void rx_post(wlan_t*h,u32 i){u64 a=h->rxbuf_pa+(u64)i*2048;p32(h->rxbuf+i*2048+4,0);p32(h->rxring+8*h->rx_alloc,(u32)a);p32(h->rxring+8*h->rx_alloc+4,(u32)(a>>32));h->rx_alloc=(h->rx_alloc+1)&(h->rx_n-1);}
static void rx_pub(wlan_t*h){wmb();wr32(h->rxidx,h->rx_alloc);wmb();}
/* ---- data ---- */
static int tx_nwifi(wlan_t*h,const u8*da,const u8*sa,const u8*snap8,const u8*pl,u32 n,int enc,u32 tid){
	u32 i,id=NTX;for(i=0;i<NTX;i++)if(!h->txbusy[(h->txnext+i)%NTX]){id=(h->txnext+i)%NTX;break;}
	if(id==NTX||n>1500||tx_free(h,4)<2)return -1;
	h->txnext=id+1;h->txbusy[id]=1;u8*f=h->txbuf+2048*id;u64 fpa=h->txbuf_pa+2048*id;u32 len=32+n;
	p16(f,(u16)(0x0108|(enc?0x4000:0)));p16(f+2,0);memcpy(f+4,h->ap.bssid,6);memcpy(f+10,sa,6);memcpy(f+16,da,6);p16(f+22,0);memcpy(f+24,snap8,8);memcpy(f+32,pl,n);
	htt_frag_desc(h->frag+72*id,fpa,(u16)len);
	u8*d=h->txd+128*id;u32 pre=len<52?(len+3)&~3u:52,m=htt_tx(d+8,64,0,tid,!enc,(u16)len,(u16)id,h->frag_pa+72*id);
	htc_hdr(d,h->eid_htt,0,(u16)(m+pre),0);src_put(&h->src[4],h->txd_pa+128*id,m+8,0,1);src_put(&h->src[4],fpa,pre,0,0);src_kick(h,4);return (int)id;}
#define EAPOL(e) ((e)[12]==0x88&&(e)[13]==0x8e)
static int keyinfo(const u8*e,u32 n){return n>=14+7&&e[15]==3?e[14+5]<<8|e[14+6]:-1;} /* of an EAPOL key frame */
int wl_send_eth(wlan_t*h,const u8*e,u32 n){if(!h->up||n<14||(!h->authorized&&!(h->ext&&EAPOL(e))))return -1;
	if(h->ext){u8 s[8]={0xaa,0xaa,3,0,0,0,e[12],e[13]};int ea=EAPOL(e),id=tx_nwifi(h,e,e+6,s,e+14,n-14,h->ptk_in,h->ap.has_wmm?(ea?6:0):16);if(id<0)return -1;
		if(ea){int k=keyinfo(e,n);h->m4id=id;if(k>=0&&(k&0x388)==0x308)h->m4wait=0;}return 0;} /* message 4 */
	u8 s[8]={0xaa,0xaa,3,0,0,0,e[12],e[13]};return tx_nwifi(h,e,e+6,s,e+14,n-14,1,h->ap.has_wmm?0:16)<0?-1:0;}
static int mgmt_send(wlan_t*h,u32 len){ /* frame already built in the current mgmt buffer */
	u32 i=h->mgmt_next++&7;if(!len)return -1;h->mgmt_done=0;WMI(wmi_mgmt_tx(b,WCAP,0,i,h->mgmt_pa+2048*i,h->mgmt+2048*i,len));return 0;}
static u8*mgmt_buf(wlan_t*h){return h->mgmt+2048*(h->mgmt_next&7);}
/* deferred work decided inside the receive path, executed from wl_poll's caller */
static int install(wlan_t*h,u32 idx,u32 fl,const u8*k){h->key_done=0;WMI(wmi_install_key_rsc(b,WCAP,0,h->ap.bssid,idx,fl,k,16,fl&1?h->supp.gtk_rsc:0));return wait(h,&h->key_done,3000);}
static void eapol_rx(wlan_t*h,const u8*p,u32 n){u8 out[256];u32 ol;int r=supp_rx(&h->supp,p,n,out,sizeof out,&ol);static const u8 s[8]={0xaa,0xaa,3,0,0,0,0x88,0x8e};
	LOG("eapol result/len",r,ol);if(r<0)return;
	int id=tx_nwifi(h,h->ap.bssid,h->mac,s,out,ol,h->authorized,h->ap.has_wmm?6:16);if(r!=SUPP_TX)h->m4id=id;
	if(r&SUPP_INSTALL_PTK)h->kicked|=1;
	if(r&SUPP_INSTALL_GTK)h->kicked|=2;}
static void rx_msdu(wlan_t*h,u8*buf,u16 mlen){u32 n;
	if(g32(buf+64)>>14&1)h->rx_enc=g32(buf+16)>>13&1; /* msdu_end.first_msdu: mpdu_start.encrypted is valid only here */
	if(h->authorized&&!h->rx_enc&&!h->ap.open){h->stat_drop++;return;}
	{u32 at=g32(buf+4);if(at>>31&&at&1&&g32(buf+64)>>14&1){u32 i1=g32(buf+128)>>24,i2=g32(buf+132),i3=g32(buf+136),k=i1==8||i1==9?1:i1==12||i1==13?2:0,w=k==2?i2&3:k?i2>>7&1:0,m=k==2?i3>>4&15:i2&7; /* first of a bundle: how it was sent */
		h->rxkind[k]++;if(k&&w<3)h->rxbw[w]++;if(k&&m<10)h->rxmcs[m]++;}}
	int o=rx_to_eth(buf,2048,mlen,&n);if(o<0){if(h->n_show<6){h->n_show++;LOG("dropped a frame, reason/length",-o,mlen);if(h->p->raw)h->p->raw(h->p->ctx,100,buf,RXD_SIZE+48);}h->stat_drop++;return;}h->stat_rx++;
	const u8*e=buf+o;if(EAPOL(e)&&!h->ap.open){if(!memcmp(e+6,h->ap.bssid,6)&&!memcmp(e,h->mac,6)){if(!h->ext)eapol_rx(h,e+14,n-14);else{int k=keyinfo(e,n);if(k>=0&&(k&0xc8)==0xc8)h->m4wait=1;if(h->rx_eth)h->rx_eth(h->rx_ctx,e,n);}}}else if(h->authorized&&h->rx_eth)h->rx_eth(h->rx_ctx,e,n);}
static void htt_ev(wlan_t*h,const u8*b,u32 n){in_ord io;tx_compl tc;u8 mine[64]={0};if(!n)return;
	switch(b[0]){
	case 0:if(n>=3){h->htt_minor=b[1];h->htt_major=b[2];}break;
	case 3:if(n>=10&&!memcmp(b+4,h->ap.bssid,6)){h->peer_id=g16(b+2);h->have_peer=1;}break;
	case 4:if(n>=4&&g16(b+2)==h->peer_id)h->peer_gone=1;break;
	case 7:if(!htt_parse_tx_compl(b,n,&tc))for(u32 i=0;i<tc.n;i++){u16 id=g16(tc.ids+2*i);if(id<NTX&&h->txbusy[id]){h->txbusy[id]=0;h->lastdone=id+1;if(tc.status)h->tx_fail++;else h->tx_ok++;}}break;
	case 11:h->key_done=1;break; /* SEC_IND: what ath10k waits for after a key install */
	case 0x12:if(!h->rxring||htt_parse_in_ord(b,n,&io)){h->stat_drop++;break;}
		for(u32 i=0;i<io.count;i++){const u8*d=io.desc+12*i;u64 a=g32(d)|(u64)g32(d+4)<<32;u64 off=a-h->rxbuf_pa;
			if(a<h->rxbuf_pa||off>=(u64)h->rx_bufs*2048||off%2048){LOG("rx address not ours",a>>32,a);h->stat_drop++;continue;}
			u32 bi=(u32)(off/2048);if(mine[bi/8]>>(bi%8)&1){LOG("rx buffer twice",bi,0);h->stat_drop++;continue;}mine[bi/8]|=(u8)(1<<bi%8);
			if(!io.offload&&!io.frag)rx_msdu(h,h->rxbuf+off,g16(d+8));else h->stat_drop++;
			}
		for(u32 i=0;i<h->rx_bufs;i++)if(mine[i/8]>>(i%8)&1)rx_post(h,i); /* only after the whole message: a buffer named twice in it goes back once */
		rx_pub(h);break;
	}}
static void mgmt_ev(wlan_t*h,const mgmt_rx*m){const u8*f=m->frame;h->n_mgmt++;if(m->len<26||m->status&0x9){h->n_mgmt_bad++;return;}
	u8 st=f[0]&0xfc;if(st==0x80||st==0x50){bss_t b;if(parse_bss(f,m->len,&b))return;
		if(!b.chan)b.chan=(u8)m->chan;
		u32 i=0,z=0,now=h->p->ms(h->p->ctx),old=0;while(z<b.ssid_len&&!b.ssid[z])z++;if(z==b.ssid_len)b.ssid_len=0; /* a hidden name may be sent as zeros */
		while(i<h->nbss&&memcmp(h->bss[i].bssid,b.bssid,6))i++;
		if(i==NBSS){for(u32 k=0;k<NBSS;k++)if(now-h->seen[k]>=old&&!(h->up&&!memcmp(h->bss[k].bssid,h->ap.bssid,6))){old=now-h->seen[k];i=k;}
			if(old<5000){int low=(signed char)(u8)((u32)m->snr-95u);i=NBSS;for(u32 k=0;k<NBSS;k++)if(h->sig[k]<low&&!(h->up&&!memcmp(h->bss[k].bssid,h->ap.bssid,6))){low=h->sig[k];i=k;}} /* all heard just now: the weakest goes, if it is weaker than the new one */
			if(i==NBSS)return;h->bss[i].ssid_len=0;h->own[i]=0;} /* full: the one not heard for the longest time goes */
		else if(i==h->nbss){h->nbss++;h->own[i]=0;}
		else{if(m->chan==b.chan||!h->own[i])h->sig[i]=(signed char)(u8)((u32)m->snr-95u);h->seen[i]=now;if(!b.ssid_len&&h->bss[i].ssid_len)return;if(!b.dtim)b.dtim=h->bss[i].dtim;}
		h->bss[i]=b;if(m->chan==b.chan||!h->own[i])h->sig[i]=(signed char)(u8)((u32)m->snr-95u); /* next to its channel a network sounds weaker than it is */
		if(m->chan==b.chan)h->own[i]=1;h->seen[i]=now;h->probe[i]=st==0x50;
		u32 l=m->len-24;if(l>FRMAX){u32 e=12;while(e+2<=l&&e+2+f[24+e+1]<=FRMAX)e+=2u+f[24+e+1];l=e;}
		memcpy(h->fr[i],f+24,l);h->frl[i]=(u16)l;return;}
	if(memcmp(f+10,h->ap.bssid,6)||memcmp(f+4,h->mac,6))return;
	if(st==0xb0&&m->len>=30&&g16(f+26)==2){h->resp_status=g16(f+28);h->resp=1;}
	if((st==0x10||st==0x30)&&m->len>=30){h->resp_status=g16(f+26);h->aid=g16(f+28)&0x3fff;h->resp=2;h->arsp_len=m->len-24>sizeof h->arsp?sizeof h->arsp:m->len-24;memcpy(h->arsp,f+24,h->arsp_len);}
	if(st==0xc0||st==0xa0){LOG("deauth/disassoc reason",g16(f+24),st);if(h->up){h->bye=st;h->bye_reason=g16(f+24);}h->up=h->authorized=0;}}
static void wmi_ev(wlan_t*h,const u8*b,u32 n){if(n<4)return;
	u32 id=g32(b)&0xffffff;b+=4;n-=4;scan_ev s;mgmt_rx m;vdev_resp v;wmi_ready r;
	switch(id){
	case 1:if(h->have_svc)break;h->have_svc=wmi_ev_service_ready(b,n,&h->svc)?-1:1;break;
	case 2:if(!wmi_ev_ready(b,n,&r)){memcpy(h->fw_mac,r.mac,6);h->have_wready=1;}break;
	case 0x3001:if(!wmi_ev_scan(b,n,&s)){if(s.type&1)h->scan_on=1;if(s.type&(0x10|0x40))h->scan_bad=1;if(s.type&(2|0x10|0x40)){LOG("scan event type/reason",s.type,s.reason);h->scan_done=1;}}break;
	case 0x7001:if(!wmi_ev_mgmt_rx(b,n,&m))mgmt_ev(h,&m);break;
	case 0x7006:case 0x7007:h->mgmt_done=1;break;
	case 0x5001:if(!wmi_ev_vdev_start(b,n,&v)){h->vstart_status=(int)v.status;h->vstart=1;}break;
	case 0x5003:h->key_done=1;break;
	case 0xb001:{const u8*q=b+4;if(n<12||g16(q-4)<8||g32(q+4)!=2)break;} /* only reason 2 = beacon miss */ /* fall through */
	case 0x5002:if(id==0x5002){h->vstopped=1;break;} /* fall through */
	case 0x6001:LOG("beacon miss / kickout event",id,0);if(h->up){h->bye=1;h->bye_reason=0;}h->up=h->authorized=0;break;
	default:LOG("wmi event not handled id/len",id,n);
	}}
static void htc_ev(wlan_t*h,const u8*b,u32 n){htc_rx r;if(htc_parse(b,n,&r)){LOG("bad HTC frame",n,b[0]);return;}
	for(int i=0;i<r.ncred;i++)if(h->eid_wmi&&r.cred_eid[i]==h->eid_wmi)h->credits+=r.cred_n[i];
	if(!r.len)return;
	if(r.eid==0){if(!htc_parse_ready(r.pay,r.len,&h->rdy))h->have_rdy=1;else if(!htc_parse_conn(r.pay,r.len,&h->conn))h->have_conn=1;else if(r.len>=2&&g16(r.pay)==6)h->suspended=1;}
	else if(r.eid==h->eid_wmi)wmi_ev(h,r.pay,r.len);else if(r.eid==h->eid_htt)htt_ev(h,r.pay,r.len);}
static void ce_rx(wlan_t*h,int c){ring_t*r=&h->dst[c];u32 k=0; /* looks only at memory */
	while(k++<r->n){volatile u8*d=r->d+16*r->sw;u32 n=rd32(d+8)&0xffff;if(!n)break;
		wmb();wr32(d+8,0);if(h->p->raw)h->p->raw(h->p->ctx,c,r->buf+r->sw*r->bufsz,n<=r->bufsz?n:r->bufsz);if(n<=r->bufsz)htc_ev(h,r->buf+r->sw*r->bufsz,n);r->sw=(r->sw+1)&(r->n-1);}
	if(k>1){dst_fill(h,c);dst_kick(h,c);}}
void wl_poll(wlan_t*h){if(h->depth)return;
	h->depth=1;
	for(int c=0;c<12;c++)if(RXN[c])ce_rx(h,c); /* memory only: never a CE register, never the GIC */
	h->depth=0;}
/* ---- sequences ---- */
static int connect_svc(wlan_t*h,u16 svc,u8*eid){u8*b=txslot(h,0);if(!b)return -1;h->have_conn=0;if(ctl(h,htc_connect(b+8,200,svc))||wait(h,&h->have_conn,5000)||h->conn.svc!=svc||h->conn.status){LOG("HTC connect failed svc/status",svc,h->conn.status);return -1;}*eid=h->conn.eid;return 0;}
int wl_bringup(wlan_t*h,const u8 mac[6]){
	u64 pa;memcpy(h->mac,mac,6);
	if(wait(h,&h->have_rdy,5000)){LOG("no HTC READY",0,0);return -1;}
	LOG("HTC ready credits/size",h->rdy.credits,h->rdy.credit_size);if(!h->rdy.credit_size)return -1;
	h->credits=1;h->credit_size=h->rdy.credit_size; /* ath10k uses one credit only on this chip */
	if(connect_svc(h,SVC_HTT,&h->eid_htt)||connect_svc(h,SVC_WMI,&h->eid_wmi))return -2;
	u8*b0=txslot(h,0);if(!b0||ctl(h,htc_setup_complete(b0+8,200)))return -2;
	if(wait(h,&h->have_svc,5000)||h->have_svc<0){LOG("no SERVICE READY",h->have_svc,0);return -3;}
	LOG("service ready fw/abi",h->svc.fw_ver,h->svc.abi1);if(!wmi_svc(&h->svc,0x41)){LOG("no full rx reorder: not supported here",0,0);return -3;}
	for(u32 i=0;i<h->svc.nreq;i++){memreq*q=&h->svc.req[i];u32 n=q->num_units;if(q->unit_info&6)n=34;else if(q->unit_info&1)n=5;
		if(n>4096||q->unit_size>h->p->pool_len||(u64)n*((q->unit_size+3)&~3u)>h->p->pool_len||h->nchunk>=16)return -4;u32 sz=n*((q->unit_size+3)&~3u);LOG("fw memory request id/bytes",q->id,sz);if(!palloc(h,sz,4096,&pa))return -4;h->chunk[h->nchunk++]=(memchunk){q->id,pa,sz};}
	WMI(wmi_init(b,WCAP,h->chunk,h->nchunk,1,0));
	if(wait(h,&h->have_wready,5000))return -5;
	/* HTT memory: 1024 slot ring with 512 buffers, tx */
	h->rx_n=1024;h->rx_bufs=512;h->rxring=palloc(h,8*h->rx_n,4096,&pa);h->rxidx=palloc(h,4,64,&pa);h->rxbuf=palloc(h,2048*h->rx_bufs,2048,&h->rxbuf_pa);
	h->frag=palloc(h,72*1056,4096,&h->frag_pa);h->txd=palloc(h,128*(NTX+4),128,&h->txd_pa);h->txbuf=palloc(h,2048*NTX,2048,&h->txbuf_pa);h->mgmt=palloc(h,2048*8,2048,&h->mgmt_pa);
	if(h->err)return -4;
	LOG("pool used",h->used,h->p->pool_len);
	for(u32 i=0;i<h->rx_bufs;i++)rx_post(h,i);
	rx_pub(h);
	if(htt_ctl(h,0,m_ver)||wait(h,&h->htt_major,3000)){LOG("no HTT version",0,0);return -6;}
	LOG("HTT version",h->htt_major,h->htt_minor);
	if(htt_ctl(h,1,m_frag)||htt_ctl(h,2,m_ring)||htt_ctl(h,3,m_aggr))return -6;
	return 0;}
int wl_suspend(wlan_t*h){h->suspended=0;WMI(wmi_pdev_suspend(b,WCAP,1));return wait(h,&h->suspended,1000);}
int wl_station(wlan_t*h){
	WMI(wmi_pdev_param(b,WCAP,34,1));WMI(wmi_pdev_param(b,WCAP,35,0));WMI(wmi_pdev_param(b,WCAP,37,1));
	WMI(wmi_vdev_create(b,WCAP,0,h->mac));
	WMI(wmi_vdev_param(b,WCAP,0,0x30,1)); /* tx encapsulation: native wifi */
	WMI(wmi_vdev_param(b,WCAP,0,0x22,h->svc.rf_chains>1?2:1)); /* streams, as ath10k add_interface */
	LOG("antennas, HT",h->svc.rf_chains,h->svc.ht_cap);LOG("VHT, rates",h->svc.vht_cap,h->svc.vht_mcs);
	if(wmi_svc(&h->svc,0x1d))WMI(wmi_sta_keepalive(b,WCAP,0,30));WMI(wmi_sta_ps_param(b,WCAP,0,0,0));WMI(wmi_sta_ps_param(b,WCAP,0,1,1));WMI(wmi_sta_ps_param(b,WCAP,0,2,0)); /* as ath10k add_interface; keepalive period as the vendor */
	return 0;
}
int wl_channels(wlan_t*h,const u16*fr,u32 n){
	chan_t c[40];if(!n||n>40)return -1;
	for(u32 i=0;i<n;i++){u8 r=fr[i]>=5250&&fr[i]<=5730;c[i]=(chan_t){fr[i],r,r,20};}
	WMI(wmi_chan_list(b,WCAP,c,n));return 0;}
int wl_station_off(wlan_t*h){WMI(wmi_vdev_simple(b,WCAP,0x5002,0x57,0));return 0;}
int wl_scan(wlan_t*h,const u16*fr,u32 n,int active){if(wl_channels(h,fr,n))return -1;h->nbss=0;return wl_scan_more(h,fr,n,active);}
int wl_scan_more(wlan_t*h,const u16*fr,u32 n,int active){
	u8 ie[64];if(!n||n>64)return -1;
	h->scan_on=h->scan_done=h->scan_bad=0;
	u32 l=mk_probe_ies(ie,sizeof ie,n&&fr[0]>3000);WMI(wmi_scan(b,WCAP,0,fr,n,ie,0,active,ie,l));
	if(wait(h,&h->scan_on,3000)&&!h->scan_done)return -2;
	if(wait(h,&h->scan_done,25000)){if(h->err)return -2;LOG("scan does not end, stopping it",0,0);WMI(wmi_scan_stop(b,WCAP,0));(void)wait(h,&h->scan_done,3000);return -3;}
	if(h->scan_bad)return -4;
	return (int)h->nbss;}
int wl_scan_start(wlan_t*h,const u16*fr,u32 n,const ssid_t*names,u32 nn){
	u8 ie[64];if(!n||n>64)return -1;
	h->scan_on=h->scan_done=h->scan_bad=0;u32 l=mk_probe_ies(ie,sizeof ie,fr[0]>3000);
	if(nn)WMI(wmi_scan_names(b,WCAP,0,fr,n,names,nn,ie,l));else WMI(wmi_scan(b,WCAP,0,fr,n,ie,0,0,ie,l));
	if(wait(h,&h->scan_on,3000)&&!h->scan_done)return -2;
	return 0;}
int wl_scan_abort(wlan_t*h){if(!h->scan_on||h->scan_done)return 0;WMI(wmi_scan_stop(b,WCAP,0));return wait(h,&h->scan_done,3000);}
static u16 ch2f(u8 c){return (u16)(c==14?2484:c<14?2407+5*c:5000+5*c);}
int wl_disconnect(wlan_t*h){ /* order of ath10k: vdev down, peer delete (wait for unmap), vdev stop (wait for the event) */
	h->up=h->authorized=0;
	if(h->st_peer){if(h->st_up)WMI(wmi_vdev_simple(b,WCAP,0x5007,0x5e,0));h->st_up=0;h->peer_gone=0;WMI(wmi_peer_delete(b,WCAP,0,h->ap.bssid));if(wait(h,&h->peer_gone,3000))LOG("no peer unmap",0,0);h->st_peer=0;}
	if(h->st_vdev){h->vstopped=0;WMI(wmi_vdev_simple(b,WCAP,0x5006,0x5d,0));if(wait(h,&h->vstopped,5000))return -1;h->st_vdev=0;}
	wipe(&h->supp,sizeof h->supp);h->kicked=h->ptk_in=h->gtk_in=h->m4wait=0;return 0;}
/* only the waiting for the access point can be cut short: a half started interface confuses the radio */
static int answer(wlan_t*h,u32 ms){u32 t=h->p->ms(h->p->ctx);while(!h->resp){wl_poll(h);if(h->err||h->cancel)return -2;if(h->p->ms(h->p->ctx)-t>ms)return -1;h->p->idle(h->p->ctx);}return 0;}
static int connect(wlan_t*h,int i,const char*pass,const u8*pmk){
	if(i<0||(u32)i>=h->nbss||(!h->bss[i].rsn_ok&&!(h->ext&&h->bss[i].open))||wl_disconnect(h))return -1;
	h->m4id=-1;
	h->ap=h->bss[i];h->have_peer=h->vstart=h->resp=h->up=h->authorized=h->kicked=0;
	supp_t*s=&h->supp;memset(s,0,sizeof*s);h->bye=0;h->areq_len=h->arsp_len=0;if(h->ext){}else if(pmk)memcpy(s->pmk,pmk,32);else pbkdf2_psk(pass,h->ap.ssid,h->ap.ssid_len,s->pmk);memcpy(s->aa,h->ap.bssid,6);memcpy(s->spa,h->mac,6);h->p->rnd(h->p->ctx,s->snonce,32);memcpy(s->rsn,h->ap.rsn,64);s->rsn_len=h->ap.rsn_len;
	u16 f=ch2f(h->ap.chan);fast_t*fp=&h->fp;fast_plan(&h->svc,&h->ap,h->fast,fp);
	u32 bi=h->ap.bcn?h->ap.bcn:100,dt=h->ap.dtim?h->ap.dtim:1;
	h->st_vdev=1;WMI(wmi_vdev_start(b,WCAP,0,f,fp->cf,fp->mode,20,bi,dt));if(wait(h,&h->vstart,5000)||h->vstart_status){LOG("vdev start failed",h->vstart_status,0);return -2;}
	WMI(wmi_sta_ps_mode(b,WCAP,0,0));
	h->st_peer=1;WMI(wmi_peer_create(b,WCAP,0,h->ap.bssid));if(wait(h,&h->have_peer,3000))return -3;
	for(int step=1;step<=2;step++){int ok=0;for(int t=0;t<3&&!ok&&!h->cancel;t++){h->resp=0;
			u32 l=step==1?mk_auth(mgmt_buf(h),2048,h->mac,h->ap.bssid,h->seqno++):mk_assoc(mgmt_buf(h),2048,h->mac,&h->ap,h->seqno++,fp->ht?fp->hi:0,fp->vht?fp->vi:0);
			if(step==2&&l>24&&l-24<=sizeof h->areq){h->areq_len=l-24;memcpy(h->areq,mgmt_buf(h)+24,l-24);}
			if(mgmt_send(h,l))return -4;
			if(!answer(h,500)&&h->resp==step)ok=1;}
		LOG(step==1?"auth status":"assoc status",ok?h->resp_status:0xffff,h->aid);if(!ok||h->resp_status){if(!ok)h->resp_status=0xffff;return step==1?-4:-7;}}
	u8 leg[16];u32 nl=0;for(u32 k=0;k<h->ap.nrates&&nl<12;k++){u8 r=h->ap.rates[k]&0x7f;leg[nl++]=(u8)(r|((r==2||r==4||r==11||r==22)?0x80:0));}
	peer_assoc_t a;memset(&a,0,sizeof a);a.mac=h->ap.bssid;a.aid=h->aid;a.flags=1|(h->ap.open?0:4)|(h->ap.has_wmm?2:0);a.caps=h->ap.cap;a.listen=10;a.leg=leg;a.nleg=nl;
	u32 il=h->arsp_len>6?h->arsp_len-6:0;const u8*ah=ie_find(h->arsp+6,il,45,26),*av=ie_find(h->arsp+6,il,191,12);u8 mcs[16];fast_peer(fp,ah,av,&a,mcs);
	WMI(wmi_peer_assoc(b,WCAP,&a));
	if(a.flags&0x1000){u32 ps=g16(ah)>>2&3;WMI(wmi_peer_param(b,WCAP,0,h->ap.bssid,1,ps==0?1:ps==1?2:0));} /* its power saving with several antennas */
	memset(h->rxkind,0,sizeof h->rxkind);memset(h->rxbw,0,sizeof h->rxbw);memset(h->rxmcs,0,sizeof h->rxmcs);
	h->st_up=1;WMI(wmi_vdev_up(b,WCAP,0,h->aid,h->ap.bssid));h->up=1;
	if(h->ext)return h->ap.open?wl_authorize(h):0;
	if(wait(h,&h->kicked,10000)){LOG("no 4-way handshake",0,0);return -5;}
	u32 t=h->p->ms(h->p->ctx);while(h->m4id>=0&&h->txbusy[h->m4id]&&h->p->ms(h->p->ctx)-t<200){wl_poll(h);h->p->idle(h->p->ctx);} /* message 4 must leave unencrypted */
	h->kicked=0;if(install(h,0,0,s->ptk+32)||install(h,s->gtk_idx,1,s->gtk))return -6;wipe(s->tptk,48);s->have_tptk=0;
	WMI(wmi_peer_param(b,WCAP,0,h->ap.bssid,3,1));h->authorized=1;return 0;
}
int wl_authorize(wlan_t*h){WMI(wmi_peer_param(b,WCAP,0,h->ap.bssid,3,1));if(!h->up)return -8;h->authorized=1;return 0;}
int wl_assoc(wlan_t*h,int i){h->ext=1;return connect(h,i,0,0);}
int wl_find(wlan_t*h,const u8*a){for(u32 i=0;i<h->nbss;i++)if(!memcmp(h->bss[i].bssid,a,6))return (int)i;return -1;}
int wl_key(wlan_t*h,int group,u32 idx,const u8*key,const u8*rsc){
	if(!h->up||h->ap.open||idx>3)return -1;
	if(!group){u32 t=h->p->ms(h->p->ctx);while(h->m4id>=0&&h->txbusy[h->m4id]&&h->p->ms(h->p->ctx)-t<200){wl_poll(h);h->p->idle(h->p->ctx);}} /* message 4 must leave unencrypted */
	u8*used=wbeg(h);h->key_done=0;WMI(wmi_install_key_rsc(b,WCAP,0,h->ap.bssid,group?idx:0,group?1:0,key,16,group?rsc:0));
	if(wait(h,&h->key_done,3000))return -2;
	if(used)wipe(used-8,256); /* the radio has read it */
	if(group)h->gtk_in=1;else{h->ptk_in=1;h->t_ptk=h->p->ms(h->p->ctx);}return 0;}
int wl_connect(wlan_t*h,int i,const char*pass){return connect(h,i,pass,0);}
int wl_connect_key(wlan_t*h,int i,const u8*pmk){return connect(h,i,0,pmk);}
int wl_goodbye(wlan_t*h){u8*f=mgmt_buf(h);memset(f,0,26);f[0]=0xc0;memcpy(f+4,h->ap.bssid,6);memcpy(f+10,h->mac,6);memcpy(f+16,h->ap.bssid,6);p16(f+22,(u16)(h->seqno++<<4));p16(f+24,3);if(mgmt_send(h,26))return -1;return wait(h,&h->mgmt_done,500);}
int wl_service(wlan_t*h){if(!h->authorized||!(h->kicked&3))return 0;
	if(h->kicked&1){u32 t=h->p->ms(h->p->ctx);while(h->m4id>=0&&h->txbusy[h->m4id]&&h->p->ms(h->p->ctx)-t<200){wl_poll(h);h->p->idle(h->p->ctx);}
		h->kicked&=~1;if(install(h,0,0,h->supp.ptk+32))return -1;if(!(h->kicked&2))return 0;} /* the access point changed the pairwise key */
	h->kicked&=~2;return install(h,h->supp.gtk_idx,1,h->supp.gtk);}
