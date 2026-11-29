#include <sys/types.h>
#include <sys/stropts.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "zz9000ethuser.h"
static int get(int f,int cmd,void *p,int n){struct strioctl s;s.ic_cmd=cmd;s.ic_timout=3;s.ic_len=n;s.ic_dp=p;return ioctl(f,I_STR,&s);}
int main(int argc,char **argv){int f,i,em=0,rdonly=0;zz9000eth_config_t c;zz9000eth_status_t st;zz9000eth_rxdiag_t d;zz9000eth_recovery_t r;
 while(argc>1){
  if(!strcmp(argv[1],"--emulator"))em=1;
  else if(!strcmp(argv[1],"--readonly"))rdonly=1;
  else break;
  argc--;argv++;
 }
 if(argc>2||(argc==2&&strcmp(argv[1],"info")&&strcmp(argv[1],"stats"))){fprintf(stderr,"usage: zzd [--emulator] [--readonly] info|stats\n");return 2;}
 f=open("/dev/zz0",O_RDWR);if(f<0){perror("open zz0");return 1;}
 if(get(f,ZZ9000ETH_GET_CONFIG,&c,sizeof c)<0){perror("GET_CONFIG");return 1;}
 printf("D_CONFIG io=%d emulator=%d base=0x%08lx MAC=",c.mode,c.flags,c.board_base);for(i=0;i<6;i++)printf("%s%02x",i?":":"",c.paddress[i]);printf("\n");
 if(c.mode!=(rdonly?0:1)||c.flags!=em){fprintf(stderr,"STOP: unexpected loaded parameters\n");close(f);return 3;}
 if(rdonly){unsigned long fw;
 if(get(f,ZZ9000ETH_PROBE_FW,&fw,sizeof fw)<0){perror("PROBE_FW");close(f);return 4;}
 printf("D_PROBE_FW version=0x%04lx (read only)\n",fw);
 }
 if(argc==2&&!strcmp(argv[1],"stats")){
 if(get(f,ZZ9000ETH_GET_STATUS,&st,sizeof st)<0){perror("GET_STATUS");return 1;}
 printf("D_STATUS state=%u RX=%u TX=%u delivered=%u rxerr=%u txerr=%u nolink=%u lastlen=%u serial=%u\n",st.board_state,st.packets_received,st.packets_sent,st.rx_delivered,st.rx_errors,st.tx_errors,st.tx_nolink,st.last_rx_len,st.last_serial);
 if(get(f,ZZ9000ETH_GET_RX_DIAG,&d,sizeof d)<0){perror("GET_RX_DIAG (D1 module required)");close(f);return 4;}
 if(d.version!=1){fprintf(stderr,"STOP: unsupported RX diagnostic version\n");close(f);return 4;}
 printf("D_RX_DIAG version=%lu fault=%lu repeats=%lu serial=%lu length=0x%04lx events=%lu holds=%lu forced_drops=%lu unstable=%lu ackwait=%lu\n",d.version,d.fault,d.repeats,d.serial,d.length,d.fault_events,d.holds,d.forced_drops,d.unstable,d.ackwait);
 if(get(f,ZZ9000ETH_GET_RECOVERY,&r,sizeof r)<0){perror("GET_RECOVERY (D2 module required)");close(f);return 4;}
 if(r.version!=1){fprintf(stderr,"STOP: unsupported recovery diagnostic version\n");close(f);return 4;}
 printf("D_RX_RECOVERY enabled=%lu limit=%lu attempts=%lu ok=%lu failed=%lu caps=0x%04lx result=%lu\n",r.enabled,r.limit,r.attempts,r.successes,r.failures,r.last_caps,r.last_result);


 }
 close(f);return 0;}
