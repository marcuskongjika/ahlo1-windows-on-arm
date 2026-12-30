// Copy and guard rules, compared with a slow and simple version
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../src/copy.h"
#define W 97
#define H 61
static unsigned char a[(W+13)*4*H+64], b[(W+7)*4*H+64], c[sizeof b];
int main(void){ unsigned sp=(W+13)*4, dp=(W+7)*4, bad=0, big=0; srand(4450);
 for(int n=0;n<200000;n++){ long l=rand()%140-20,t=rand()%100-20,r=rand()%140-20,o=rand()%100-20; if(n%50==0){l=-2147483647-1;r=2147483647;} if(n%70==0){t=-2147483647-1;o=2147483647;}
  if(n%200==0){for(unsigned i=0;i<sizeof a;i++)a[i]=(unsigned char)rand();} memset(b,0xEE,sizeof b); memset(c,0xEE,sizeof c); unsigned want=0;
  for(long y=0;y<H;y++)for(long x=0;x<W;x++)if(x>=l&&x<r&&y>=t&&y<o){memcpy(c+y*dp+x*4,a+y*sp+x*4,4);want+=4;}
  unsigned got=AhloCopyRect(b,dp,a,sp,W,H,l,t,r,o); if(got!=want||memcmp(b,c,sizeof b))bad++; if(want==W*H*4)big++; }
 int g=AhloMayStart(0)&&AhloMayStart(1)&&!AhloMayStart(2)&&!AhloMayStart(0xFFFFFFFFu)&&!AhloWorks(9,99999)&&!AhloWorks(500,19999)&&AhloWorks(10,20000);
 printf("copy: 200000 cases, %u wrong, %u full screen; guard rules %s\n",bad,big,g?"right":"WRONG"); return bad||!g; }
