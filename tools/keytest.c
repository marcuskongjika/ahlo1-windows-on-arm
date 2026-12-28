// SPDX-License-Identifier: MPL-2.0
// PC test for the button code: gcc tools/keytest.c -o keytest && ./keytest
#include <stdio.h>
#include <string.h>
#include "../port_driver/keycore.h"
static KEY_STATE S; static unsigned char R[KEY_BOTH]; static int k,v,bad;
static void run(int now,int n){while(n--){int s=KeyStep(&S,now,R); k+=s&1; v+=s>>1;}}
static void chk(const char*w,int ok){printf("%s %s\n",ok?"ok ":"BAD",w); bad+=!ok;}
static void fresh(void){memset(&S,0,sizeof S);memset(R,0xEE,sizeof R);k=v=0;}
int main(void){
 fresh(); run(0,50); chk("nothing pressed: nothing sent",!k&&!v);
 run(1,3); chk("power = Windows key, volume quiet",k==1&&v==0&&R[0]==1&&R[1]==8&&!R[2]&&!R[3]&&R[4]==2&&!R[5]); run(0,3); chk("released",k==2&&!v&&!R[1]&&S.Presses==1);
 run(4,3); chk("volume up, keyboard quiet",k==2&&v==1&&R[5]==1&&!R[1]&&!R[2]&&!R[3]); run(0,3); chk("up released",v==2&&!R[5]);
 run(2,3); chk("volume down",v==3&&R[5]==2); run(6,3); chk("both",v==4&&R[5]==3); run(0,3); chk("all up",v==5&&!R[5]&&k==2);
 run(5,3); chk("power and up together: both reports",k==3&&v==6&&R[1]==8&&R[5]==1);
 fresh(); run(0,3); for(int i=0;i<9;i++) run(i&1?4:0,1); chk("bouncing: nothing yet",!v); run(4,5); chk("then one press",v==1&&S.Presses==1);
 fresh(); run(2,100); chk("held since start: ignored",!k&&!v); run(0,3); run(2,3); chk("works after letting go",v==1&&R[5]==2);
 int bits[3]={0},sz=0,cnt=0,col=0,id=0; for(unsigned i=0;i<sizeof KeyDescriptor;){int b=KeyDescriptor[i],l=b&3;l=l==3?4:l;int x=l?KeyDescriptor[i+1]:0; switch(b&0xFC){case 0x74:sz=x;break;case 0x94:cnt=x;break;case 0x84:id=x;break;case 0x80:bits[id]+=sz*cnt;break;case 0xA0:col++;break;case 0xC0:col--;} i+=1+l;}
 chk("description matches both report sizes",bits[1]==(KEY_REPORT-1)*8&&bits[2]==(VOL_REPORT-1)*8&&col==0);
 puts(bad?"FAILED":"ALL GOOD"); return bad;}
