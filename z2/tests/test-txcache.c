#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "module/zz9000ethuser.h"
#include "module/zzrx.h"
static int checks,spl,reads,zz9000eth_emulator;static unsigned short word;
#define CK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d\n",__LINE__);exit(1);}}while(0)
struct info_t{void*regs;zz9000eth_wirediag_t wire_diag;};static struct info_t data;static struct info_t*info=&data;
static int splzz9000eth(void){int old=spl;CK(spl!=6);spl=6;return old;}static void splx(int old){CK(spl==6);spl=old;}
static unsigned short rd(void*p,int o){(void)p;(void)o;reads++;return word;}
#define ZZ_RD16(p,o) rd(p,o)
#define ZZ_ETH_TX 0x80
static void run(void){int s;unsigned long rc;
    /* Preserve exactly the one existing synchronous completion read. */
    { unsigned long raw=ZZ_RD16(info->regs,ZZ_ETH_TX);
      rc=zz_tx_result(raw,zz9000eth_emulator);
      s=splzz9000eth();
      info->wire_diag.tx_raw=raw;
      info->wire_diag.tx_decoded=rc;
      info->wire_diag.tx_reads++;
      info->wire_diag.tx_valid=1;
      splx(s);
    }

}
int main(void){int e,i;unsigned short words[]={0,0x100,0x200,0x300,0x400,1,0x101,0xff00,0xff,0xffff};unsigned short expected[2][10]={{0,1,2,3,4,255,255,255,255,255},{0,255,255,255,255,1,255,255,255,255}};
for(e=0;e<2;e++)for(i=0;i<10;i++){memset(&data,0,sizeof(data));reads=0;spl=2;zz9000eth_emulator=e;word=words[i];run();CK(spl==2&&reads==1&&info->wire_diag.tx_valid==1&&info->wire_diag.tx_raw==word&&info->wire_diag.tx_decoded==expected[e][i]&&info->wire_diag.tx_reads==1);run();CK(reads==2&&info->wire_diag.tx_reads==2&&spl==2);}
printf("PASS %d actual D8 TX single-read/cache/decode/SPL checks\n",checks);return 0;}
