#include <sys/types.h>
#include <sys/stropts.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include "module/zz9000ethuser.h"
typedef char abi_size[(sizeof(zz9000eth_wirediag_t)==32)?1:-1];
static void timeout(int n){_exit(4);}
static int get(int f,int cmd,void *p,int n){struct strioctl s;s.ic_cmd=cmd;s.ic_timout=3;s.ic_len=n;s.ic_dp=p;return ioctl(f,I_STR,&s);}
int main(int argc,char **argv){int f,i,count=1,em=0;zz9000eth_wirediag_t d;zz9000eth_config_t c;
 if(argc>1&&!strcmp(argv[1],"--emulator")){em=1;argc--;argv++;}
 if(argc>2){return 2;}if(argc==2){count=atoi(argv[1]);if(count<1||count>80)return 2;}
 signal(SIGALRM,timeout);alarm(20);f=open("/dev/zz0",O_RDWR);if(f<0){perror("zz0");return 1;}
 if(get(f,ZZ9000ETH_GET_CONFIG,&c,sizeof(c))<0||c.mode!=1||c.flags!=em){fprintf(stderr,"unexpected loaded mode\n");return 3;}
 for(i=0;i<count;i++){
  memset(&d,0,sizeof(d));if(get(f,ZZ9000ETH_GET_WIRE_DIAG,&d,sizeof(d))<0){perror("WIRE_DIAG");return 1;}
  if(d.version!=1)return 3;
  printf("WIRE version=%lu status=%04lx ready=%lu reserved=%lu backpressure=%lu stats=%04lx dropped_sat=%lu pause_sat=%lu sample=%lu tx_valid=%lu tx_raw=%04lx tx_rc=%lu tx_reads=%lu\n",d.version,d.status,d.status&255,(d.status>>8)&127,(d.status>>15)&1,d.stats,(d.stats>>8)&255,d.stats&255,d.samples,d.tx_valid,d.tx_raw,d.tx_decoded,d.tx_reads);fflush(stdout);
  if(i+1<count)poll((struct pollfd*)0,0,100);
 }
 close(f);alarm(0);return 0;}
