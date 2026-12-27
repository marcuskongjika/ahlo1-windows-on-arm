// SPDX-License-Identifier: MPL-2.0
// PC test for the button code: gcc tools/keytest.c -o keytest && ./keytest
#include <stdio.h>
#include <string.h>
#include "../port_driver/keycore.h"
static KEY_STATE S; static unsigned char R[KEY_REPORT]; static int sent,bad;
static void run(int now,int n){while(n--) if(KeyStep(&S,now,R)) sent++;}
static void chk(const char*w,int ok){printf("%s %s\n",ok?"ok ":"BAD",w); bad+=!ok;}
static void fresh(void){memset(&S,0,sizeof S);memset(R,0xEE,sizeof R);sent=0;}
int main(void){
 fresh(); run(0,50); chk("nothing pressed: nothing sent",sent==0);
 run(1,3); chk("power = Windows key",sent==1&&R[0]==1&&R[1]==8&&!R[2]&&!R[3]); run(0,3); chk("released",sent==2&&!R[1]&&S.Presses==1);
 run(4,3); chk("volume up = Page Up",R[2]==0x4B&&!R[1]&&!R[3]); run(6,3); chk("both volumes",R[2]==0x4B&&R[3]==0x4E); run(2,3); chk("only down left",!R[2]&&R[3]==0x4E); run(0,3); chk("all up",!R[1]&&!R[2]&&!R[3]&&sent==6);
 fresh(); run(0,3); for(int i=0;i<9;i++) run(i&1?1:0,1); chk("bouncing: nothing yet",sent==0); run(1,5); chk("then one press",sent==1&&S.Presses==1);
 fresh(); run(1,100); chk("held since start: ignored",sent==0); run(0,3); run(1,3); chk("works after letting go",sent==1&&R[1]==8);
 fresh(); run(1,5); run(5,3); chk("other button still works meanwhile",R[2]==0x4B&&!R[1]);
 /* descriptor: walk items, count input bits */
 int bits=0,sz=0,cnt=0,col=0; for(unsigned i=0;i<sizeof KeyDescriptor;){int b=KeyDescriptor[i],l=b&3;l=l==3?4:l;int v=l?KeyDescriptor[i+1]:0;if((b&0xFC)==0x74)sz=v;if((b&0xFC)==0x94)cnt=v;if((b&0xFC)==0x80)bits+=sz*cnt;if((b&0xFC)==0xA0)col++;if((b&0xFC)==0xC0)col--;i+=1+l;if(i>sizeof KeyDescriptor)bad++;}
 chk("description matches the report size",bits==(KEY_REPORT-1)*8&&col==0);
 puts(bad?"FAILED":"ALL GOOD"); return bad;}
