#include <sys/types.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "module/zz9000ethuser.h"
#define ZZ9000ETH_MAXDEV 5
#define DL_UNBOUND 1
#define CE_NOTE 0
#define M_IOCACK 7
#define RD(x) (x)
#define blklen(x) ((x)->b_wptr-(x)->b_rptr)
static int checks;
#define CK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d\n",__LINE__);exit(1);}}while(0)
struct info{zz9000eth_wirediag_t wire_diag;unsigned char *regs;};
typedef struct info zz9000eth_info_t;
typedef struct{struct info zz9000eth_info;}zz9000eth_board_t;
static zz9000eth_board_t zz9000eth_board[1];static int zz9000eth_io;
static int spl,calls,reads;
static int splzz9000eth(void){int old=spl;spl=6;return old;}
static void splx(int n){CK(spl==6);spl=n;}
static unsigned long rd(unsigned char*p,int o){CK(spl==6);reads++;return p[o]*256UL+p[o+1];}
#define ZZ_RD16(p,o) rd(p,o)
struct cred{int cr_uid;};struct iocblk{int ioc_cmd;struct cred*ioc_cr;unsigned long ioc_count;int ioc_error,ioc_rval;};
#define ioc_uid ioc_cr->cr_uid
struct db{int db_type;};typedef struct mblk{unsigned char*b_rptr,*b_wptr;struct mblk*b_cont;struct db*b_datap;}mblk_t;
struct zp_t{int board_index;};static struct zp_t z;static struct zp_t*zp=&z;
static int error,freed,replies;
static void zz9000eth_ioc_nak(void*q,mblk_t*m,int e){(void)q;(void)m;error=e;}
static void freemsg(mblk_t*m){(void)m;freed++;}
static void putnext(void*q,mblk_t*m){(void)q;CK(m->b_datap->db_type==M_IOCACK);replies++;}
static void request(void*q,mblk_t*mp,struct iocblk*iocbp){zz9000eth_board_t *board=&zz9000eth_board[0];switch(iocbp->ioc_cmd){
    case ZZ9000ETH_GET_WIRE_DIAG:
    {
        zz9000eth_wirediag_t d;
        zz9000eth_info_t *info=&board->zz9000eth_info;
        int saved;
        if(!iocbp->ioc_cr || iocbp->ioc_uid!=0) {
            zz9000eth_ioc_nak(q,mp,EPERM);return;
        }
        if(iocbp->ioc_count!=sizeof(d) || !mp->b_cont ||
           blklen(mp->b_cont)!=sizeof(d)) {
            zz9000eth_ioc_nak(q,mp,EINVAL);return;
        }
        if(!zz9000eth_io || !info->regs) {
            zz9000eth_ioc_nak(q,mp,ENXIO);return;
        }
        saved=splzz9000eth();
        info->wire_diag.status=ZZ_RD16(info->regs,0x8c);
        info->wire_diag.stats=ZZ_RD16(info->regs,0x8e);
        info->wire_diag.samples++;
        d=info->wire_diag;
        splx(saved);
        bcopy((caddr_t)&d,(caddr_t)mp->b_cont->b_rptr,sizeof(d));
        mp->b_cont->b_wptr=mp->b_cont->b_rptr+sizeof(d);
        iocbp->ioc_count=sizeof(d);iocbp->ioc_error=0;iocbp->ioc_rval=0;
        mp->b_datap->db_type=M_IOCACK;putnext(RD(q),mp);return;
    }

default:abort();}}
static struct cred cr;static struct iocblk io;static mblk_t msg,cont;static struct db db;static zz9000eth_wirediag_t d;static unsigned char regs[256];
static void reset(void){memset(zz9000eth_board,0,sizeof zz9000eth_board);memset(regs,0,sizeof regs);zz9000eth_board[0].zz9000eth_info.regs=regs;zz9000eth_board[0].zz9000eth_info.wire_diag.version=1;zz9000eth_io=1;error=freed=replies=spl=reads=0;cr.cr_uid=0;io.ioc_cmd=ZZ9000ETH_GET_WIRE_DIAG;io.ioc_cr=&cr;io.ioc_count=sizeof d;msg.b_cont=&cont;msg.b_datap=&db;cont.b_rptr=(unsigned char*)&d;cont.b_wptr=cont.b_rptr+sizeof d;}
static void run(int e){request(0,&msg,&io);CK(error==e&&spl==0);if(e!=0)CK(!replies&&!reads&&!freed);}
int main(void){int n;reset();regs[0x8c]=0x81;regs[0x8d]=0x80;regs[0x8e]=0xfe;regs[0x8f]=0xff;run(0);CK(replies==1&&reads==2&&d.version==1&&d.status==0x8180&&d.stats==0xfeff&&d.samples==1&&!d.tx_valid&&!d.tx_reads);run(0);CK(d.samples==2&&reads==4);
reset();cr.cr_uid=1;run(EPERM);reset();io.ioc_cr=0;run(EPERM);
for(n=0;n<6;n++){reset();if(n==0)io.ioc_count=0;if(n==1)io.ioc_count=(unsigned long)-1;if(n==2)msg.b_cont=0;if(n==3)cont.b_wptr--;if(n==4)cont.b_wptr++;if(n==5)io.ioc_count++;run(EINVAL);}
reset();zz9000eth_io=0;run(ENXIO);reset();zz9000eth_board[0].zz9000eth_info.regs=0;run(ENXIO);
reset();zz9000eth_board[0].zz9000eth_info.wire_diag.tx_valid=1;zz9000eth_board[0].zz9000eth_info.wire_diag.tx_raw=0x100;zz9000eth_board[0].zz9000eth_info.wire_diag.tx_decoded=1;zz9000eth_board[0].zz9000eth_info.wire_diag.tx_reads=7;run(0);CK(d.tx_valid==1&&d.tx_raw==0x100&&d.tx_decoded==1&&d.tx_reads==7);
printf("PASS %d actual D8 root/length/gates/SPL/snapshot/txcache checks\n",checks);return 0;}
