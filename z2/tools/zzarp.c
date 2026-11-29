#include <sys/types.h>
#include <sys/stropts.h>
#include <sys/dlpi.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <signal.h>
#include <time.h>
#include <sys/poll.h>
#include <errno.h>
#include "zz9000ethuser.h"
#include "zzerrdelta.h"
static FILE *cap;
static void rec(unsigned char *b,int n){unsigned long h[4];h[0]=(unsigned long)time(0);h[1]=0;h[2]=n;h[3]=n;fwrite(h,4,4,cap);fwrite(b,1,n,cap);fflush(cap);}
static void stop(int n){static char m[]="ARP_TIMEOUT global\n";write(2,m,sizeof(m)-1);_exit(3);}
static int stats(int f,zz9000eth_status_t *st){struct strioctl si;si.ic_cmd=ZZ9000ETH_GET_STATUS;si.ic_timout=3;si.ic_len=sizeof(*st);si.ic_dp=(char*)st;return ioctl(f,I_STR,&si);}
static int warmup(int f){
 struct pollfd p;struct strbuf c,d;char cb[1024],db[2048];int r,fl,count=0;time_t end=time(0)+5;zz9000eth_status_t before,after;
 if(stats(f,&before)<0){perror("warmup-status");return 1;}
 while(time(0)<end){p.fd=f;p.events=POLLIN;p.revents=0;r=poll(&p,1,100);if(r<0){if(errno==EINTR)continue;perror("warmup-poll");return 1;}if(!r)continue;
 if(p.revents&(POLLERR|POLLHUP|POLLNVAL)){fprintf(stderr,"warmup stream error %x\n",p.revents);return 1;}
 if(p.revents&POLLIN){fl=0;c.buf=cb;c.maxlen=sizeof cb;d.buf=db;d.maxlen=sizeof db;r=getmsg(f,&c,&d,&fl);if(r<0){perror("warmup-get");return 1;}count++;}}
 if(stats(f,&after)<0){perror("warmup-status");return 1;}printf("ARP_WARMUP discarded=%d RX=%u->%u serial=%u\n",count,before.packets_received,after.packets_received,after.last_serial);fflush(stdout);return 0;
}
int main(int argc,char **argv){int f,fl=0,i,j,em=0,r;struct strbuf c,d;struct strioctl si;zz9000eth_config_t cfg;zz9000eth_status_t baseline;unsigned char cb[1024],db[2048],src[4]={0,0,0,0},dst[4]={192,168,178,82};dl_bind_req_t b;dl_unitdata_req_t *u;unsigned char req[28]={0,1,8,0,6,4,0,1};
 if(argc==2&&!strcmp(argv[1],"--emulator")){em=1;src[0]=10;src[1]=0;src[2]=2;src[3]=15;dst[0]=10;dst[1]=0;dst[2]=2;dst[3]=2;}else if(argc!=1){fprintf(stderr,"usage: zzarp-v3 [--emulator]\n");return 2;}
 signal(SIGALRM,stop);alarm(20);f=open("/dev/zz0",O_RDWR);if(f<0){perror("open");return 1;}
 si.ic_cmd=ZZ9000ETH_GET_CONFIG;si.ic_timout=3;si.ic_len=sizeof cfg;si.ic_dp=(char*)&cfg;
 if(ioctl(f,I_STR,&si)<0){perror("config");return 1;}
 if(cfg.mode!=1||cfg.flags!=em){fprintf(stderr,"STOP parameters io=%d emulator=%d\n",cfg.mode,cfg.flags);return 2;}
 if(stats(f,&baseline)<0){perror("baseline-status");close(f);return 5;}
 printf("ARP_BASELINE rxerr=%u txerr=%u nolink=%u\n",baseline.rx_errors,baseline.tx_errors,baseline.tx_nolink);
 memcpy(req+8,cfg.paddress,6);memcpy(req+14,src,4);memcpy(req+24,dst,4);
 memset(&b,0,sizeof b);b.dl_primitive=DL_BIND_REQ;b.dl_sap=0x806;b.dl_service_mode=DL_CLDLS;c.buf=(char*)&b;c.len=sizeof b;c.maxlen=sizeof b;
 if(putmsg(f,&c,0,0)<0){perror("bind-put");return 1;}c.buf=(char*)cb;c.maxlen=sizeof cb;d.buf=(char*)db;d.maxlen=sizeof db;
 r=getmsg(f,&c,&d,&fl);if(r!=0||c.len<4||*(unsigned long*)cb!=DL_BIND_ACK){fprintf(stderr,"bind-get rc=%d control=%d\n",r,c.len);return 1;}
 if(warmup(f))return 1;
 memset(cb,0,sizeof cb);u=(dl_unitdata_req_t*)cb;u->dl_primitive=DL_UNITDATA_REQ;u->dl_dest_addr_length=6;u->dl_dest_addr_offset=sizeof(*u);memset(cb+sizeof(*u),255,6);c.len=sizeof(*u)+6;d.buf=(char*)req;d.len=28;
 {unsigned char ph[24]={0xa1,0xb2,0xc3,0xd4,0,2,0,4,0,0,0,0,0,0,0,0,0,0,0xff,0xff,0,0,0,1};unsigned char frame[42];cap=fopen("/opt/zzd/arp-v3-dlpi.pcap","wb");if(!cap)return 2;fwrite(ph,1,24,cap);memset(frame,255,6);memcpy(frame+6,req+8,6);frame[12]=8;frame[13]=6;memcpy(frame+14,req,28);rec(frame,42);}
 if(putmsg(f,&c,&d,0)<0){perror("arp-put");return 1;}
 {time_t deadline=time(0)+10;struct pollfd pp;
 for(i=0;i<256&&time(0)<deadline;i++){pp.fd=f;pp.events=POLLIN;pp.revents=0;r=poll(&pp,1,500);if(r<0){if(errno==EINTR)continue;perror("receive-poll");return 1;}if(!r)continue;if(pp.revents&(POLLERR|POLLHUP|POLLNVAL)){fprintf(stderr,"receive stream error %x\n",pp.revents);return 1;}
 fl=0;c.maxlen=sizeof cb;d.buf=(char*)db;d.maxlen=sizeof db;r=getmsg(f,&c,&d,&fl);if(r!=0){fprintf(stderr,"arp-get rc=%d\n",r);return 1;}
 if(c.len>=(int)sizeof(dl_unitdata_ind_t)&&*(unsigned long*)cb==DL_UNITDATA_IND&&d.len>=28&&db[0]==0&&db[1]==1&&db[2]==8&&db[3]==0&&db[4]==6&&db[5]==4&&db[6]==0&&db[7]==2&&!memcmp(db+14,dst,4)&&!memcmp(db+18,cfg.paddress,6)&&!memcmp(db+24,src,4)){
 dl_unitdata_ind_t *a=(dl_unitdata_ind_t*)cb;unsigned char frame[2048];if(a->dl_dest_addr_length!=6||a->dl_src_addr_length!=6||a->dl_dest_addr_offset>(unsigned long)c.len-6||a->dl_src_addr_offset>(unsigned long)c.len-6||d.len>1500)return 4;
 memcpy(frame,cb+a->dl_dest_addr_offset,6);memcpy(frame+6,cb+a->dl_src_addr_offset,6);frame[12]=8;frame[13]=6;memcpy(frame+14,db,d.len);rec(frame,d.len+14);fclose(cap);
 printf("ARP_REPLY payload=%d sender=",d.len);for(j=8;j<14;j++)printf("%02x",db[j]);printf(" data=");for(j=0;j<28;j++)printf("%02x",db[j]);printf("\n");{zz9000eth_status_t st;si.ic_cmd=ZZ9000ETH_GET_STATUS;si.ic_len=sizeof st;si.ic_dp=(char*)&st;if(ioctl(f,I_STR,&si)<0){perror("status");return 5;}printf("ARP_STATUS RX=%u TX=%u delivered=%u txerr=%u rxerr=%u lastlen=%u serial=%u\n",st.packets_received,st.packets_sent,st.rx_delivered,st.tx_errors,st.rx_errors,st.last_rx_len,st.last_serial);{unsigned int rx=0,tx=0,link=0;int rc=zz_error_delta(&baseline,&st,&rx,&tx,&link);if(rc==6)fprintf(stderr,"ARP_COUNTER_RESET_OR_WRAP; no PASS claimed\n");else printf("ARP_DELTA rxerr=%u txerr=%u nolink=%u\n",rx,tx,link);if(rc){close(f);alarm(0);return rc;}}}close(f);alarm(0);return 0;}}
 {zz9000eth_status_t st;if(stats(f,&st)==0)fprintf(stderr,"ARP_TIMEOUT RX=%u TX=%u delivered=%u rxerr=%u txerr=%u lastlen=%u serial=%u\n",st.packets_received,st.packets_sent,st.rx_delivered,st.rx_errors,st.tx_errors,st.last_rx_len,st.last_serial);}if(cap)fclose(cap);close(f);alarm(0);return 3;}}
