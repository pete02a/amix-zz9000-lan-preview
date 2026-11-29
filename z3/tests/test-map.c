
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
typedef char *caddr_t;
#define ZZ9000ETH_PROD_Z2 0x6d6e0003
#define ZZ9000ETH_PROD_Z3 0x6d6e0004
#define NBPP 4096
#define ZZ_WINDOW_TOP 0xa000
#define ZZ_FRAME_OFF 0x2000
#define ZZ_REGS_BYTES 0xe8
#define ZZ_ETH_MAC_HI 0x84
#define ZZ_ETH_MAC_HI2 0x86
#define ZZ_ETH_MAC_LO 0x88
#define ZZ_FW_VERSION 0xc0
#define ZZ_ABS_QUIET 0
#define ZZ_ABS_MAC 1
#define ZZ_ABS_SAY 2
#define ZZ9000ETH_FAILS "refused"
#define ZZ9000ETH_RETRY "retry"
#define CE_NOTE 0
static unsigned long checks;
#define CK(v) do{checks++;if(!(v)){fprintf(stderr,"FAIL %d\n",__LINE__);exit(1);}}while(0)
typedef struct {long board_base;int product;volatile unsigned char *regs,*frame,*txwin;unsigned char paddress[6];int map_verdict,nomem_said,spt_mapped,poll_running,poll_id;} zz9000eth_info_t;
struct fake_stats {char *ifs_name;int ifs_unit,ifs_mtu,ifs_active;};
typedef struct {zz9000eth_info_t zz9000eth_info;struct fake_stats ifstats;struct {void *q;} zz9000eth[5];} zz9000eth_board_t;
static zz9000eth_board_t zz9000eth_board[1];
static int zz9000eth_emulator,zz9000eth_io,zz9000eth_recover,zz9000eth_offsettest,zz9000eth_rxreplay,zz9000eth_number_of_boards,zz9000eth_autoconfigured;
#define ZZ9000ETH_MAXDEV 5
#define ZZ_CONFIG 4
#define ZZ_CONFIG_DISABLE 0
static int attached,detached,attacherror,writes,cancelled;
static int if_attach(struct fake_stats *s){(void)s;attached++;return attacherror;}
static void if_detach(struct fake_stats *s){(void)s;detached++;}
static void untimeout(int n){(void)n;cancelled++;}
static void wr(volatile unsigned char *p,int o,int v){(void)p;if(o!=4||v!=0)abort();writes++;}
#define ZZ_WR16(a,o,v) wr(a,o,v)
static unsigned long zz9000eth_board_phys,zz9000eth_machi,zz9000eth_maclo,zz9000eth_map_fails;
static int zz9000eth_direct_map,zz9000eth_present;
static long zz9000eth_reprobe;
static int present=1,z3=0,mapcalls,unmaps,failmap,reads,unstable;
static unsigned long phys=0x200000,span=0x400000;
static unsigned short regs[2048];static unsigned char rx[2048],tx[2048];
static int autocon(long prod,int i,long *base,long *size){CK(prod==ZZ9000ETH_PROD_Z2||prod==ZZ9000ETH_PROD_Z3);CK(i==0);*base=phys;*size=span;return present && (prod==(z3?ZZ9000ETH_PROD_Z3:ZZ9000ETH_PROD_Z2));}
static caddr_t dev_kvmap(unsigned long pa,unsigned long n,int cm,int flags){mapcalls++;CK(cm==0x40);CK(flags==1);CK(pa==phys || pa==phys+0x2000 || pa==phys+0x8000);CK(n==0xe8 || n==2048);if(mapcalls==failmap)return 0;return mapcalls==1?(char *)regs:mapcalls==2?(char *)rx:(char *)tx;}
static void dev_kvunmap(caddr_t a,unsigned long n){CK(a!=0);CK(n==0xe8||n==2048);unmaps++;}
static unsigned short rd(volatile unsigned char *a,int o){CK(a==(volatile unsigned char *)regs);reads++;return regs[o/2]+((unstable && reads>3 && o==0x84)?2:0);}
#define ZZ_RD16(a,o) rd(a,o)
static void cmn_err(int c,char *f,...){(void)c;(void)f;}
static int zz9000eth_absent();static void zz9000eth_unmap();

static int
zz9000eth_machi_ok(hi)
unsigned long hi;
{
    return (hi & 0x0100) == 0 && hi != 0 && hi != 0xFFFF;
}

/* AutoConfig and CI/SER mapping; all partial failure paths unmap. */
static int
zz9000eth_map(board_index)
int board_index;
{
    zz9000eth_board_t *board = &zz9000eth_board[board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;
    long base, size;
    unsigned long hi, mid, lo, bp;

    if (info->regs)
	return 0;
    if (info->map_verdict) {		
	if (!zz9000eth_reprobe)
	    return info->map_verdict;
	zz9000eth_reprobe = 0;
	info->map_verdict = 0;
    }

    /* Prefer the existing Z2 function, otherwise the Z3 function. autocon()
     * only searches the loader board table; it does not claim the board. */
    info->product=3;
    if (!autocon(ZZ9000ETH_PROD_Z2, board_index, &base, &size)) {
        info->product=4;
        if (!autocon(ZZ9000ETH_PROD_Z3, board_index, &base, &size))
            return zz9000eth_absent(board_index, ENXIO, "no Z2/Z3 board", ZZ_ABS_QUIET);
    }
    bp=(unsigned long)base;
    /* Test the whole reported aperture without overflowing the 32-bit bus.
     * Z2 retains its existing <16MiB guard. Z3 accepts UAE's 256MiB layout
     * as well as real high mappings; never infer a fixed physical base.
     * Reject unaligned bases before dev_kvmap, which maps physical pages. */
    if (!bp || (bp & (NBPP-1)) || (unsigned long)size < ZZ_WINDOW_TOP ||
        (info->product == 3 && (bp >= 0x01000000UL ||
                               (unsigned long)size > 0x01000000UL-bp)) ||
        (info->product == 4 && (bp < 0x10000000UL || bp > 0xffffffffUL ||
                               (unsigned long)size > 0xffffffffUL-bp)))
        return zz9000eth_absent(board_index, ENXIO, "invalid board range", ZZ_ABS_SAY);
    cmn_err(CE_NOTE,"zz9000eth Z3a: product=%d base=0x%x size=0x%x io=%d",
            info->product,bp,(unsigned long)size,zz9000eth_io);
    info->board_base=base; zz9000eth_board_phys=bp;
    zz9000eth_direct_map=0; info->spt_mapped=2;
    info->regs=(volatile unsigned char *)dev_kvmap(bp,(unsigned long)ZZ_REGS_BYTES,0x40,1);
    info->frame=(volatile unsigned char *)dev_kvmap(bp+ZZ_FRAME_OFF,2048UL,0x40,1);
    info->txwin=(volatile unsigned char *)dev_kvmap(bp+0x8000UL,2048UL,0x40,1);
    if (info->regs == 0 || info->frame == 0 || info->txwin == 0) {
	
	zz9000eth_unmap(info);
	zz9000eth_map_fails++;
	if (!info->nomem_said) {
	    info->nomem_said = 1;
	    cmn_err(CE_NOTE,
		"zz9000eth: ZZ9000 Zorro %s ethernet not mapped (no kernel VA); "
		ZZ9000ETH_RETRY, info->product == 3 ? "II" : "III");
	}
	return ENOMEM;
    }
    
    hi=ZZ_RD16(info->regs,ZZ_ETH_MAC_HI);
    mid=ZZ_RD16(info->regs,ZZ_ETH_MAC_HI2);
    lo=ZZ_RD16(info->regs,ZZ_ETH_MAC_LO);
    if(hi!=ZZ_RD16(info->regs,ZZ_ETH_MAC_HI) || mid!=ZZ_RD16(info->regs,ZZ_ETH_MAC_HI2) ||
       lo!=ZZ_RD16(info->regs,ZZ_ETH_MAC_LO) ||
       ZZ_RD16(info->regs,ZZ_FW_VERSION)<(zz9000eth_emulator ? 0x0208 : 0x0209))
        return zz9000eth_absent(board_index,ENXIO,"unstable MAC or old firmware",ZZ_ABS_SAY);
    zz9000eth_machi = hi;
    zz9000eth_maclo = (mid << 16) | lo;
    if (!zz9000eth_machi_ok(hi) || (mid==0xffff && lo==0xffff))
	return zz9000eth_absent(board_index, ENXIO, "MAC reads",
			       ZZ_ABS_SAY | ZZ_ABS_MAC);

    info->paddress[0] = (unsigned char)(hi >> 8);
    info->paddress[1] = (unsigned char)hi;
    info->paddress[2] = (unsigned char)(mid >> 8);
    info->paddress[3] = (unsigned char)mid;
    info->paddress[4] = (unsigned char)(lo >> 8);
    info->paddress[5] = (unsigned char)lo;

    zz9000eth_present = 1;
    return 0;
}

static void
zz9000eth_unmap(info)
zz9000eth_info_t *info;
{
    if(info->regs) dev_kvunmap((caddr_t)info->regs,(unsigned long)ZZ_REGS_BYTES);
    if(info->frame) dev_kvunmap((caddr_t)info->frame,2048UL);
    if(info->txwin) dev_kvunmap((caddr_t)info->txwin,2048UL);
    info->spt_mapped=0;

    info->regs = 0;
    info->frame = 0;
    info->txwin = 0;
}

static int
zz9000eth_absent(board_index, e, why, how)
int board_index, e;
char *why;
int how;
{
    zz9000eth_info_t *info = &zz9000eth_board[board_index].zz9000eth_info;

    zz9000eth_unmap(info);
    zz9000eth_present = 0;
    zz9000eth_map_fails++;
    info->map_verdict = e;
#ifndef ZZ9000ETH_DEBUG
    if (!(how & ZZ_ABS_SAY))
	return e;
#endif
    if (!(how & ZZ_ABS_SAY))
	cmn_err(CE_NOTE, "zz9000eth: no ZZ9000 (%s); " ZZ9000ETH_FAILS " %d",
	    why, e);
    else if (how & ZZ_ABS_MAC)
	cmn_err(CE_NOTE,
	    "zz9000eth: ZZ9000 Zorro %s: ethernet does not answer (%s 0x%x 0x%x); "
	    ZZ9000ETH_FAILS " %d", info->product == 3 ? "II" : "III",
	    why, zz9000eth_machi, zz9000eth_maclo, e);
    else
	cmn_err(CE_NOTE, "zz9000eth: ZZ9000 Zorro %s: %s; " ZZ9000ETH_FAILS " %d",
	    info->product == 3 ? "II" : "III", why, e);
    return e;
}

static int zz_param(char *p, int *emu, int *io, int *recover, int *offsettest, int *rxreplay)
{
    int v; char *n;
    *emu=0;*io=0;*recover=0;*offsettest=0;*rxreplay=0;if(!p) return 0;
    while(*p) {
        while(*p==' ')p++;
        if(!*p)break;
        n=p;while(*p && *p!='=')p++;
        if(!*p)return EINVAL;
        v=*(++p)-'0';if(v<0 || v>1 || (p[1] && p[1]!=' '))return EINVAL;
        if(n[0]=='i' && n[1]=='o' && n[2]=='=')*io=v;
        else if(n[0]=='e' && n[1]=='m' && n[2]=='u' && n[3]=='l' && n[4]=='a' &&
                n[5]=='t' && n[6]=='o' && n[7]=='r' && n[8]=='=')*emu=v;
        else if(n[0]=='r' && n[1]=='e' && n[2]=='c' && n[3]=='o' &&
                n[4]=='v' && n[5]=='e' && n[6]=='r' && n[7]=='=')*recover=v;
        else if(n[0]=='o' && n[1]=='f' && n[2]=='f' && n[3]=='s' && n[4]=='e' && n[5]=='t' && n[6]=='t' && n[7]=='e' && n[8]=='s' && n[9]=='t' && n[10]=='=')*offsettest=v;
        else if(n[0]=='r' && n[1]=='x' && n[2]=='r' && n[3]=='e' && n[4]=='p' && n[5]=='l' && n[6]=='a' && n[7]=='y' && n[8]=='=')*rxreplay=v;
        else return EINVAL;
        p++;
    }
    return 0;
}
int zz9000eth_load(char *params)
{
    zz9000eth_board_t *b=&zz9000eth_board[0]; int e;
    e=zz_param(params,&zz9000eth_emulator,&zz9000eth_io,&zz9000eth_recover,&zz9000eth_offsettest,&zz9000eth_rxreplay);if(e)return e;
    if(zz9000eth_recover && (!zz9000eth_io || zz9000eth_emulator))return EINVAL;
    if(zz9000eth_offsettest && (!zz9000eth_io || zz9000eth_emulator || zz9000eth_recover))return EINVAL;
    if(zz9000eth_rxreplay && (!zz9000eth_io || zz9000eth_emulator || !zz9000eth_recover || zz9000eth_offsettest))return EINVAL;
    /* Stage D: io=1 explicitly authorizes CONFIG=0, RX ACK and TX. */
    cmn_err(CE_NOTE,"zz9000eth Z3a-probe: load io=%d emulator=%d recover=%d offsettest=%d rxreplay=%d",zz9000eth_io,zz9000eth_emulator,zz9000eth_recover,zz9000eth_offsettest,zz9000eth_rxreplay);
    zz9000eth_autoconfigured=1;
    e=zz9000eth_map(0);if(e){zz9000eth_autoconfigured=0;return e;}
    b->ifstats.ifs_name="zz";b->ifstats.ifs_unit=0;b->ifstats.ifs_mtu=1500;
    b->ifstats.ifs_active=0;
    e=if_attach(&b->ifstats);
    if(e){zz9000eth_unmap(&b->zz9000eth_info);zz9000eth_present=0;zz9000eth_autoconfigured=0;return e;}
    zz9000eth_number_of_boards=1;return 0;
}
int zz9000eth_unload()
{
    zz9000eth_board_t *b=&zz9000eth_board[0];int i;
    if(b->zz9000eth_info.poll_running)return EBUSY;
    for(i=0;i<ZZ9000ETH_MAXDEV;i++)if(b->zz9000eth[i].q)return EBUSY;
    if(zz9000eth_number_of_boards)if_detach(&b->ifstats);
    zz9000eth_unmap(&b->zz9000eth_info);
    zz9000eth_number_of_boards=0;zz9000eth_autoconfigured=0;zz9000eth_present=0;return 0;
}
void zz9000eth_halt()
{
    zz9000eth_info_t *i=&zz9000eth_board[0].zz9000eth_info;
    if(i->poll_running){i->poll_running=0;untimeout(i->poll_id);}
    if(zz9000eth_io && i->regs)ZZ_WR16(i->regs,ZZ_CONFIG,ZZ_CONFIG_DISABLE);
}
static void reset(void){memset(zz9000eth_board,0,sizeof(zz9000eth_board));memset(regs,0,sizeof(regs));regs[0x84/2]=0x6882;regs[0x86/2]=0xf200;regs[0x88/2]=0x0100;regs[0xc0/2]=0x0209;present=1;z3=0;mapcalls=unmaps=failmap=reads=unstable=0;phys=0x200000;span=0x400000;zz9000eth_emulator=0;zz9000eth_io=0;zz9000eth_number_of_boards=0;zz9000eth_autoconfigured=0;attached=detached=attacherror=writes=cancelled=0;}
int main(void){int n,a,b,c,d,e;
 reset();present=0;CK(zz9000eth_map(0)==ENXIO);CK(mapcalls==0&&reads==0);
 reset();span=0x1000;CK(zz9000eth_map(0)==ENXIO);CK(mapcalls==0&&reads==0);
 reset();phys=0x40000000;CK(zz9000eth_map(0)==ENXIO);CK(mapcalls==0);
 for(n=1;n<=3;n++){reset();failmap=n;CK(zz9000eth_map(0)==ENOMEM);CK(unmaps==2);CK(!zz9000eth_board[0].zz9000eth_info.regs);}
 reset();CK(zz9000eth_map(0)==0);CK(mapcalls==3&&reads==7);zz9000eth_unmap(&zz9000eth_board[0].zz9000eth_info);CK(unmaps==3);
 reset();unstable=1;CK(zz9000eth_map(0)==ENXIO);CK(unmaps==3);
 reset();regs[0x84/2]=0xffff;CK(zz9000eth_map(0)==ENXIO);CK(unmaps==3);
 reset();regs[0xc0/2]=0x0208;CK(zz9000eth_map(0)==ENXIO);CK(unmaps==3);
 reset();regs[0xc0/2]=0x0208;zz9000eth_emulator=1;CK(zz9000eth_map(0)==0);zz9000eth_unmap(&zz9000eth_board[0].zz9000eth_info);
 CK(zz_param(0,&a,&b,&c,&d,&e)==0&&a==0&&b==0);
 CK(zz_param("emulator=1 io=1",&a,&b,&c,&d,&e)==0&&a==1&&b==1);
 CK(zz_param("io=2",&a,&b,&c,&d,&e)==EINVAL);CK(zz_param("unknown=1",&a,&b,&c,&d,&e)==EINVAL);
 CK(zz_param("io=1bad",&a,&b,&c,&d,&e)==EINVAL);CK(zz_param("io",&a,&b,&c,&d,&e)==EINVAL);
 reset();present=0;CK(zz9000eth_load(0)==ENXIO);CK(attached==0&&writes==0);
 reset();attacherror=ENOMEM;CK(zz9000eth_load(0)==ENOMEM);CK(unmaps==3&&!zz9000eth_present&&writes==0);
 reset();CK(zz9000eth_load(0)==0);CK(attached==1&&writes==0&&zz9000eth_io==0);
 zz9000eth_halt();CK(writes==0);CK(zz9000eth_unload()==0);CK(detached==1&&unmaps==3);
 reset();CK(zz9000eth_load("io=1")==0);CK(mapcalls==3&&reads==7&&writes==0&&attached==1);zz9000eth_halt();CK(writes==1);CK(zz9000eth_unload()==0);
 reset();CK(zz9000eth_load("emulator=1 io=0")==0);CK(writes==0);zz9000eth_halt();CK(writes==0);CK(zz9000eth_unload()==0);

 CK(zz_param("io=1 recover=1",&a,&b,&c,&d,&e)==0&&a==0&&b==1&&c==1);
 CK(zz_param("recover=2",&a,&b,&c,&d,&e)==EINVAL);
 reset();CK(zz9000eth_load("io=0 recover=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("io=1 emulator=1 recover=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("io=1 emulator=0 recover=1")==0&&zz9000eth_recover==1&&writes==0);zz9000eth_halt();CK(writes==1);CK(zz9000eth_unload()==0);
 reset();CK(zz9000eth_load("io=1 emulator=0")==0&&zz9000eth_recover==0&&writes==0);zz9000eth_halt();CK(zz9000eth_unload()==0);

 CK(zz_param("io=1 offsettest=1",&a,&b,&c,&d,&e)==0&&d==1&&c==0);
 CK(zz_param("offsettest=2",&a,&b,&c,&d,&e)==EINVAL);
 reset();CK(zz9000eth_load("offsettest=1 io=0")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("offsettest=1 io=1 emulator=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("offsettest=1 io=1 recover=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("offsettest=1 io=1 recover=0 emulator=0")==0&&zz9000eth_offsettest==1&&writes==0);zz9000eth_halt();CK(writes==1);CK(zz9000eth_unload()==0);

 CK(zz_param("io=1 recover=1 rxreplay=1",&a,&b,&c,&d,&e)==0&&e==1&&c==1&&d==0);
 CK(zz_param("rxreplay=2",&a,&b,&c,&d,&e)==EINVAL);
 reset();CK(zz9000eth_load("rxreplay=1 io=0 recover=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("rxreplay=1 io=1 emulator=1 recover=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("rxreplay=1 io=1 recover=0")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("rxreplay=1 io=1 recover=1 offsettest=1")==EINVAL&&mapcalls==0&&reads==0&&writes==0);
 reset();CK(zz9000eth_load("rxreplay=1 io=1 recover=1 emulator=0 offsettest=0")==0&&zz9000eth_rxreplay==1&&writes==0);zz9000eth_halt();CK(writes==1);CK(zz9000eth_unload()==0);
 reset();CK(zz9000eth_load("io=1")==0&&zz9000eth_rxreplay==0&&writes==0);zz9000eth_halt();CK(zz9000eth_unload()==0);
 /* Z3 actual mapping functions: no writes even in failure paths. */
 { unsigned long bases[]={0x10000000UL,0x40000000UL,0x50000000UL,0x80000000UL,0xf0000000UL}; unsigned int j;
   for(j=0;j<sizeof(bases)/sizeof(bases[0]);j++){
     reset();z3=1;phys=bases[j];span=0x08000000UL;
     CK(zz9000eth_load("io=0")==0);CK(zz9000eth_board[0].zz9000eth_info.product==4);
     CK(zz9000eth_board_phys==phys&&mapcalls==3&&reads==7&&writes==0);
     zz9000eth_halt();CK(writes==0);CK(zz9000eth_unload()==0&&unmaps==3);
   }
 }
 for(n=1;n<=3;n++){reset();z3=1;phys=0x40000000;span=0x08000000;failmap=n;CK(zz9000eth_map(0)==ENOMEM);CK(unmaps==2&&reads==0&&writes==0);}
 reset();z3=1;phys=0x40000000;span=ZZ_WINDOW_TOP-1;CK(zz9000eth_map(0)==ENXIO&&mapcalls==0&&reads==0);
 reset();z3=1;phys=0x40000001;span=0x08000000;CK(zz9000eth_map(0)==ENXIO&&mapcalls==0);
 reset();z3=1;phys=0x00200000;CK(zz9000eth_map(0)==ENXIO&&mapcalls==0);
 reset();z3=1;phys=0xf8000000UL;span=0x10000000;CK(zz9000eth_map(0)==ENXIO&&mapcalls==0);
 reset();z3=1;phys=0xfffff000UL;span=ZZ_WINDOW_TOP;CK(zz9000eth_map(0)==ENXIO&&mapcalls==0);
 reset();z3=1;phys=0x40000000;span=0x08000000;unstable=1;CK(zz9000eth_map(0)==ENXIO&&unmaps==3&&writes==0);
 reset();z3=1;phys=0x40000000;span=0x08000000;attacherror=ENOMEM;CK(zz9000eth_load("io=0")==ENOMEM&&unmaps==3&&writes==0);
 printf("PASS %lu mapping/cleanup/parameter checks (actual functions)\n",checks);return 0;}
