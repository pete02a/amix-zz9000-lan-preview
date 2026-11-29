/* Local ZZ9000 Z2/Z3 DLM port for AMIX 1.1.2 k46.
 * Derived from isoriano1968/amix-gate c6dc447, MIT: see LICENSE/NOTICE.
 * io=0: read-only probe. io=1: polling, exact ACK and TX; CONFIG only disables ETH IRQ.
 * emulator=1: explicit Amiberry TX-status dialect. Default is real firmware.
 * The preserved upstream tree documents the original static driver.
 */
#include "sys/types.h"
#include "sys/param.h"
#include "sys/signal.h"
#include "sys/errno.h"
#include "sys/psw.h"
#include "sys/pcb.h"
#include "sys/user.h"
#include "sys/sysmacros.h"	
#include "sys/immu.h"		
#include "sys/stream.h"
#include "sys/stropts.h"
#include "sys/queue.h"
#include "sys/sbd.h"
#include "sys/debug.h"
#include "sys/systm.h"
#include "sys/cred.h"
#include "sys/dlpi.h"
#include "sys/cmn_err.h"
#include "sys/socket.h"
#include "sys/sockio.h"
#undef _KERNEL
#include "net/if.h"
#define _KERNEL 1
#include "zzrx.h"
#include "zz9000eth.h"
#include "sys/conf.h"
#include "sys/moddefs.h"
#include "sys/amixddi.h"

extern int	autocon();
extern caddr_t dev_kvmap();
extern void dev_kvunmap();
#define ZZ_KVMAPPED 2
extern int	timeout();
extern void	bcopy(), bzero();

#ifndef min
#define min(a,b)	((a) < (b) ? (a) : (b))
#endif

extern char *panicstr;

void zz9000eth_autoconfig();
void zz9000ethinit();
static void zz9000eth_poll();
static void zz9000eth_drain();
static void zz9000eth_tx_drain();
static void toss_packet_up_stream();
static void zz9000eth_rx_want();
static int  zz9000ethopen(), zz9000ethclose(), zz9000ethwput(), zz9000ethwsrv();
static int  zz9000ethrsrv();
static void zz9000ethioctl(), zz9000eth_ioc_nak();
static int  zz9000eth_ioc_arg();
static int  zz9000ethproto(), zz9000ethxmit();
static void zz_errorack();
static int  zz9000eth_map(), zz9000eth_initialize();
static void zz9000eth_unmap();
static int  zz9000eth_absent();
#define ZZ_ABS_QUIET	0	
#define ZZ_ABS_MAC	1	
#define ZZ_ABS_SAY	2	

static struct module_info zz9000eth_minfo =
{
    0x7A7A, "zz9000eth", ZZ9000ETH_MIN, ZZ9000ETH_MAX, ZZ9000ETH_HIWAT, ZZ9000ETH_LOWAT,
};

static struct qinit zz9000ethrinit =
{
    NULL, zz9000ethrsrv, zz9000ethopen, zz9000ethclose, NULL, &zz9000eth_minfo, NULL,
};

static struct qinit zz9000ethwinit =
{
    zz9000ethwput, zz9000ethwsrv, NULL, NULL, NULL, &zz9000eth_minfo, NULL,
};

struct streamtab zz9000ethinfo =		
{
    &zz9000ethrinit, &zz9000ethwinit, NULL, NULL,
};

static zz9000eth_board_t zz9000eth_board[ZZ9000ETH_MAXBOARDS];
static int zz9000eth_number_of_boards;
static int zz9000eth_autoconfigured;

unsigned long zz9000eth_board_phys, zz9000eth_machi, zz9000eth_maclo;
unsigned char zz9000eth_present;
unsigned char zz9000eth_direct_map;	

long zz9000eth_reprobe;
unsigned long zz9000eth_map_fails;	
unsigned long zz9000eth_spt_freed;	

unsigned long zz9000eth_rx_holds, zz9000eth_rx_resumed;
unsigned long zz9000eth_rx_force_ticks;

unsigned long zz9000eth_rx_stale, zz9000eth_rx_skipped;

#define ZZ9000ETH_FAILS	"opens fail errno"
#define ZZ9000ETH_RETRY	"will retry"

static unsigned char zz9000eth_bcast[ETH_ADDRESS_SIZE] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};

#define ZZ9000ETH_CONFIG(r_, x_)	ZZ_WR16((r_), ZZ_CONFIG, (x_))

#define zz9000eth_push(a,n) ((void)0)
#define zz9000eth_inval(a,n) ((void)0)
#define zz9000eth_sync() ((void)0)
static int zz9000eth_io;
static int zz9000eth_emulator;
static int zz9000eth_recover;
static int zz9000eth_offsettest;
static int zz9000eth_rxreplay;
unsigned long zz9000eth_rx_unstable, zz9000eth_rx_ackwait;
unsigned long zz9000eth_rx_faults;
static void zz_copy_from(unsigned char *dst, volatile unsigned char *src, int n)
{
    int i; unsigned short w;
    for(i=0;i<n;i+=2) {
        w=ZZ_RD16(src,i); dst[i]=(unsigned char)(w>>8);
        if(i+1<n) dst[i+1]=(unsigned char)w;
    }
}
static void zz_copy_to(volatile unsigned char *dst, unsigned char *src, int n)
{
    int i; unsigned short w;
    for(i=0;i<n;i+=2) {
        w=(unsigned short)src[i]<<8;
        if(i+1<n) w|=src[i+1];
        ZZ_WR16(dst,i,w);
    }
}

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

void
zz9000eth_autoconfig()
{
    if (zz9000eth_autoconfigured)
	return;
    zz9000eth_autoconfigured = 1;
    zz9000eth_number_of_boards = 0;

    if (zz9000eth_map(0) == 0)
	zz9000eth_number_of_boards = 1;
}

static int
zz9000eth_initialize(board_index)
int board_index;
{
    zz9000eth_board_t *board = &zz9000eth_board[board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;
    zz9000eth_t *zp;
    int n, e;

    if ((e = zz9000eth_map(board_index)) != 0)
	return e;

    for (n = 0, zp = board->zz9000eth; n < ZZ9000ETH_MAXDEV; ++n, ++zp) {
	zp->q = (queue_t *)NULL;
	zp->sap = 0;
	zp->state = DL_UNBOUND;
    }

    bzero((caddr_t)&info->recovery,sizeof(info->recovery));
    info->recovery.version=1;info->recovery.enabled=zz9000eth_recover;
    info->recovery.limit=1;
    if(zz9000eth_io && !zz9000eth_emulator)
        info->recovery.last_caps=ZZ_RD16(info->regs,0x8a);
    bzero((caddr_t)&info->offset_diag,sizeof(info->offset_diag));
    info->offset_diag.version=1;info->offset_diag.enabled=zz9000eth_offsettest;
    info->offset_diag.limit=2;info->offset_diag.last_requested=2;
    info->offset_diag.last_caps=info->recovery.last_caps;
    bzero((caddr_t)&info->replay_diag,sizeof(info->replay_diag));
    info->replay_diag.version=1;info->replay_diag.enabled=zz9000eth_rxreplay;
    info->replay_diag.last_caps=info->recovery.last_caps;info->replay_started=0;
    bzero((caddr_t)&info->wire_diag,sizeof(info->wire_diag));
    info->wire_diag.version=1;
    info->rx_held = 0;
    info->tx_busy = 0;

    bzero((caddr_t)&board->zz9000eth_status, sizeof(board->zz9000eth_status));
    board->zz9000eth_status.board_state = ZZ9000ETH_BOARD_RUNNING;

    if(zz9000eth_io) ZZ9000ETH_CONFIG(info->regs, ZZ_CONFIG_DISABLE);

    bzero((caddr_t)&info->rxstate,sizeof(info->rxstate));
    info->last_serial=0;
    if (zz9000eth_io && !info->poll_running) {
	info->poll_running = 1;
	info->poll_id = timeout(zz9000eth_poll, (caddr_t)(long)board_index,
				ZZ9000ETH_POLL_TICKS);
    }
    return 0;
}

static int
zz9000ethopen(q, devp, flag, sflag, credp)
register queue_t *q;
dev_t *devp;
int flag, sflag;
cred_t *credp;
{
    register zz9000eth_t *zp;
    register int minor_device, board_index, sap_index;
    zz9000eth_board_t *board;
    int s, e;

    if (sflag == MODOPEN || sflag == CLONEOPEN)
	return EINVAL;

    zz9000eth_autoconfig();

    minor_device = getminor(*devp);
    board_index = minor_device & 0x0F;
    sap_index = (minor_device & 0xF0) >> 4;

    if (board_index >= ZZ9000ETH_MAXBOARDS)
	return ENODEV;
    board = &zz9000eth_board[board_index];

    if (board->zz9000eth_status.board_state != ZZ9000ETH_BOARD_RUNNING) {
	
	if ((e = zz9000eth_initialize(board_index)) != 0)
	    return e;
    }
    if (board->zz9000eth_info.regs == 0)
	return ENXIO;

    if (sap_index == 0) {
	for (sap_index = 0, zp = board->zz9000eth;
	     sap_index < ZZ9000ETH_MAXDEV;
	     sap_index++, zp++)
	    if (!zp->q)
		break;
    } else
	--sap_index;

    if (sap_index >= ZZ9000ETH_MAXDEV)
	return ENOSPC;

    *devp = makedevice(getmajor(*devp), (((sap_index + 1) << 4) | board_index));

    zp = &board->zz9000eth[sap_index];

    s = splzz9000eth();
    if (zp->q) {
	splx(s);
	return EBUSY;
    }
    q->q_ptr = (char *)zp;
    WR(q)->q_ptr = (char *)zp;
    zp->board_index = board_index;
    zp->flags = 0;
    zp->state = DL_UNBOUND;
    zp->sap = 0;
    zp->q = q;
    splx(s);

    board->ifstats.ifs_unit = board_index;
    board->ifstats.ifs_active = zz9000eth_io;
    board->if_flags = IFF_BROADCAST | IFF_NOTRAILERS | (zz9000eth_io ? IFF_RUNNING:0);

    return 0;
}

static int
zz9000ethclose(q)
register queue_t *q;
{
    register zz9000eth_t *zp = (zz9000eth_t *)q->q_ptr;
    register zz9000eth_board_t *board = &zz9000eth_board[zp->board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;
    int dev;

    zp->q = 0;
    OTHERQ(q)->q_ptr = NULL;
    q->q_ptr = NULL;

    for (dev = 0, zp = board->zz9000eth; dev < ZZ9000ETH_MAXDEV; ++dev, ++zp)
	if (zp->q)
	    break;

    if (dev >= ZZ9000ETH_MAXDEV) {		
	if (info->poll_running) {
	    info->poll_running = 0;
	    untimeout(info->poll_id);
	}
	if (info->regs)
	    if(zz9000eth_io) ZZ9000ETH_CONFIG(info->regs, ZZ_CONFIG_DISABLE);
	board->zz9000eth_status.board_state = ZZ9000ETH_BOARD_RESET;
	board->ifstats.ifs_active = 0;
    }
    return 0;
}

static int
zz9000ethwput(q, mp)
register queue_t *q;
register mblk_t *mp;
{
    if((mp->b_datap->db_type==M_IOCTL && blklen(mp)<sizeof(struct iocblk)) ||
       (mp->b_datap->db_type==M_IOCDATA && blklen(mp)<sizeof(struct copyresp))) {
        freemsg(mp);return 0;
    }
    if(mp->b_datap->db_type==M_FLUSH && blklen(mp)<1) {freemsg(mp);return 0;}
    switch (mp->b_datap->db_type) {
    case M_FLUSH:
	if (*mp->b_rptr & FLUSHW) {
	    flushq(q, FLUSHALL);
	    *mp->b_rptr &= ~FLUSHW;
	}
	if (*mp->b_rptr & FLUSHR)
	    qreply(q, mp);
	else
	    freemsg(mp);
	break;

    case M_PROTO:
    case M_PCPROTO:
	
	(void)zz9000ethproto(q, mp);
	break;

    case M_IOCTL:
    case M_IOCDATA:
	zz9000ethioctl(q, mp);
	break;

    default:
	freemsg(mp);
	break;
    }
    return 0;
}

static int
zz9000ethwsrv(q)
queue_t *q;
{
    mblk_t *mp;

    while ((mp = getq(q)) != NULL) {
	if (!zz9000ethxmit(q, mp)) {
	    putbq(q, mp);
	    break;
	}
    }
    return 0;
}

static int
zz9000ethxmit(q, mp)
queue_t *q;
mblk_t *mp;
{
    register zz9000eth_t *zp = (zz9000eth_t *)q->q_ptr;
    zz9000eth_board_t *board = &zz9000eth_board[zp->board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;
    dl_unitdata_req_t *dp = (dl_unitdata_req_t *)mp->b_rptr;
    static unsigned char tmp[ETH_MAXPACKET + 2];
    unsigned char *ap;
    mblk_t *m;
    int s, n, pktsize;
    unsigned long rc;

    s = splzz9000eth();			
    if (info->tx_busy || info->regs == 0) {
	splx(s);
	return 0;			
    }
    info->tx_busy = 1;
    splx(s);

    if(!zz9000eth_io) { info->tx_busy=0; freemsg(mp); board->zz9000eth_status.tx_errors++; return 1; }
    n=0; pktsize=0;
    for(m=mp->b_cont;m;m=m->b_cont) {
        if(++pktsize>1024 || blklen(m)<0 || blklen(m)>ETH_MAXDATA-n) {
            info->tx_busy=0;freemsg(mp);board->zz9000eth_status.tx_errors++;return 1;
        }
        n+=blklen(m);
    }
    pktsize = ETH_HEADER_SIZE;
    ap = mp->b_rptr + dp->dl_dest_addr_offset;
    bcopy((caddr_t)ap, (caddr_t)&tmp[0], ETH_ADDRESS_SIZE);
    bcopy((caddr_t)info->paddress, (caddr_t)&tmp[6], ETH_ADDRESS_SIZE);
    bcopy((caddr_t)&zp->sap, (caddr_t)&tmp[12], ETH_TYPE_SIZE);  
    board->zz9000eth_status.last_tx_sap = zp->sap;

    n = ETH_MAXDATA;
    for (m = mp->b_cont; m && n > 0; m = m->b_cont) {
	int copy = min(blklen(m), n);		
	if (copy <= 0)
	    continue;				
	bcopy((caddr_t)m->b_rptr, (caddr_t)&tmp[pktsize], copy);
	pktsize += copy;
	n -= copy;
    }
    freemsg(mp);

    if (pktsize < ETH_MINPACKET) {
	bzero((caddr_t)&tmp[pktsize], ETH_MINPACKET - pktsize);
	pktsize = ETH_MINPACKET;
    }

    zz_copy_to(info->txwin,tmp,pktsize);
    
    zz9000eth_push((unsigned long)info->txwin, (unsigned long)pktsize);
    zz9000eth_sync();

    ZZ_WR16(info->regs, ZZ_ETH_TX, pktsize);
    zz9000eth_sync();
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

    info->tx_busy = 0;			

    if (rc == 0) {
	board->zz9000eth_status.packets_sent++;
	board->ifstats.ifs_opackets++;
	if (zp->sap == ETHERTYPE_ARP) board->zz9000eth_status.tx_arp++;
	if (zp->sap == ETHERTYPE_IP)  board->zz9000eth_status.tx_ip++;
    } else if (rc == 1) {
	board->zz9000eth_status.tx_nolink++;	
    } else {
	board->zz9000eth_status.tx_errors++;
	board->ifstats.ifs_oerrors++;
    }
    return 1;
}

static void
zz9000eth_rx_want(board_index, packet, wantp, readyp)
int board_index;
unsigned char *packet;
int *wantp, *readyp;
{
    zz9000eth_board_t *board = &zz9000eth_board[board_index];
    zz9000eth_t *zp = board->zz9000eth;
    ether_header_t *eh = (ether_header_t *)packet;
    int j, want = 0, ready = 0;

    for (j = 0; j < ZZ9000ETH_MAXDEV; j++, zp++) {
	if (!zp->q)
	    continue;
	if (!(zp->flags & ZZ9000ETH_RAW_DATA)) {
	    if (zp->sap != eh->ether_type)
		continue;
	    if (bcmp((char *)eh->ether_dhost,
		     (char *)board->zz9000eth_info.paddress, ETH_ADDRESS_SIZE) &&
		bcmp((char *)eh->ether_dhost,
		     (char *)zz9000eth_bcast, ETH_ADDRESS_SIZE))
		continue;
	}
	want |= 1 << j;
	if (canput(zp->q->q_next))
	    ready |= 1 << j;
    }
    *wantp = want;
    *readyp = ready;
}

/* Source-pinned FW2.9.1: ETH_CONFIG offset2 toggles rebuild the RX ring.
 * Never re-ACK a stale header. Explicit opt-in, real FW only, one recovery attempt/board-open lifecycle.
 * A successful controlled rebuild defines a fresh receive epoch, at the cost
 * of dropping queued traffic. This is NOT a hardware-validated recovery yet. */
static int
zz9000eth_rx_recover(board_index)
int board_index;
{
    zz9000eth_board_t *board=&zz9000eth_board[board_index];
    zz9000eth_info_t *info=&board->zz9000eth_info;
    zz9000eth_recovery_t *r=&info->recovery;
    unsigned short caps;
    int saved_spl;
    if(!zz9000eth_io || zz9000eth_emulator || !zz9000eth_recover ||
       !info->regs || !info->rxstate.fault || r->attempts>=r->limit) return 0;
    saved_spl=splzz9000eth();
    r->attempts++;
    caps=ZZ_RD16(info->regs,0x8a);r->last_caps=caps;
    if((caps & 0x0007)!=0x0007 || (caps & 0xfef8)!=0) {
        r->last_result=ZZ_RECOVERY_UNSUPPORTED;r->failures++;splx(saved_spl);return 0;
    }
    if(!(caps & 0x0100)) {
        r->last_result=ZZ_RECOVERY_NOT_READY;r->failures++;splx(saved_spl);return 0;
    }
    /* At least one of these commands changes the requested layout. Read/write
     * order is serialized MMIO16; no MAC write or shared CONFIG RMW. */
    ZZ_WR16(info->regs,0x8a,0x1001);
    ZZ_WR16(info->regs,0x8a,0x1000);
    caps=ZZ_RD16(info->regs,0x8a);r->last_caps=caps;
    if(caps!=0x0107) {
        r->last_result=ZZ_RECOVERY_FAILED;r->failures++;
        cmn_err(CE_NOTE,"zz9000eth: controlled RX rebuild not ready; automatic budget exhausted");
        splx(saved_spl);return 0;
    }
    info->rxstate.serial=0;info->rxstate.length=0;
    info->rxstate.waiting=0;info->rxstate.repeats=0;info->rxstate.fault=0;
    info->rx_held=0;info->last_serial=0;
    board->zz9000eth_status.last_serial=0;
    board->zz9000eth_status.last_rx_len=0;
    r->last_result=ZZ_RECOVERY_OK;r->successes++;
    cmn_err(CE_NOTE,"zz9000eth: controlled RX rebuild completed; queued traffic discarded");
    splx(saved_spl);return 1;
}

/* D3 test fixture: injects software RX_FAULT, not a firmware reset.
 * Caller holds SPL6. Never writes a fabricated header or ACK. */
static int
zz9000eth_test_recovery(board_index)
int board_index;
{
    zz9000eth_board_t *b=&zz9000eth_board[board_index];
    zz9000eth_info_t *info=&b->zz9000eth_info;
    int i;
    if(!zz9000eth_io || zz9000eth_emulator || !zz9000eth_recover)
        return EACCES;
    if(info->recovery.attempts>=info->recovery.limit || info->rxstate.fault || info->tx_busy)
        return EBUSY;
    for(i=0;i<ZZ9000ETH_MAXDEV;i++)
        if(b->zz9000eth[i].q && b->zz9000eth[i].state!=DL_UNBOUND)
            return EBUSY;
    info->rxstate.fault=1;
    zz9000eth_rx_faults++;
    b->zz9000eth_status.rx_errors++;
    b->ifstats.ifs_ierrors++;
    cmn_err(CE_NOTE,"zz9000eth: D3 TEST injected software RX_FAULT; real ring recovery follows");
    if(!zz9000eth_rx_recover(board_index))return EIO;
    return 0;
}

/* D5 explicit test control. Caller holds SPL6. A pair guarantees a fresh
 * RX epoch even if the requested mode was already active. No MAC/config RMW.
 * Valid with bound IP streams: queued packets may be lost, TCP must resume. */
static int
zz9000eth_set_offset_test(board_index, on)
int board_index, on;
{
    zz9000eth_board_t *b=&zz9000eth_board[board_index];
    zz9000eth_info_t *info=&b->zz9000eth_info;
    zz9000eth_offsetdiag_t *r=&info->offset_diag;
    unsigned short caps;
    if(on!=0 && on!=1)return EINVAL;
    if(!zz9000eth_io || zz9000eth_emulator || !zz9000eth_offsettest || zz9000eth_recover)
        return EACCES;
    if(!info->regs)return ENXIO;
    if(info->tx_busy || info->rxstate.fault || r->attempts>=r->limit)return EBUSY;
    if((r->attempts==0 && on!=1) || (r->attempts==1 && on!=0))return EINVAL;
    r->attempts++;r->last_requested=on;
    caps=ZZ_RD16(info->regs,0x8a);r->last_caps=caps;
    if(caps!=0x0107) {
        r->failures++;r->last_result=(caps==7)?ZZ_RECOVERY_NOT_READY:ZZ_RECOVERY_UNSUPPORTED;
        return ENXIO;
    }
    ZZ_WR16(info->regs,0x8a,on?0x1000:0x1001);
    ZZ_WR16(info->regs,0x8a,on?0x1001:0x1000);
    caps=ZZ_RD16(info->regs,0x8a);r->last_caps=caps;
    if(caps!=0x0107) {
        r->failures++;r->last_result=ZZ_RECOVERY_FAILED;
        info->rxstate.fault=1;zz9000eth_rx_faults++;
        b->zz9000eth_status.rx_errors++;b->ifstats.ifs_ierrors++;
        cmn_err(CE_NOTE,"zz9000eth: D5 offset-test rebuild failed; stop test");return EIO;
    }
    info->rxstate.serial=0;info->rxstate.length=0;
    info->rxstate.waiting=0;info->rxstate.repeats=0;info->rxstate.fault=0;
    info->rx_held=0;info->last_serial=0;
    b->zz9000eth_status.last_serial=0;b->zz9000eth_status.last_rx_len=0;
    r->last_result=ZZ_RECOVERY_OK;r->successes++;
    cmn_err(CE_NOTE,"zz9000eth: D5 offset-test requested=%d; RX epoch rebuilt; queued traffic discarded",on);
    return 0;
}

/* D7 controlled timing fixture. No fabricated header, ACK, or RX_FAULT.
 * Only explicit opt-in. A real ACK state is retained across a real FW pair.
 * Empty observations may be deliberately skipped for at most 3 seconds to
 * reproduce a poll that missed the empty interval. This is NOT a spontaneous
 * firmware crash or a power-loss test. Caller serialization is SPL6. */
static void
zz_d7_abort(d, result)
zz9000eth_replaydiag_t *d;
int result;
{
    if(d->stage!=ZZ_R7_ABORT && d->stage!=ZZ_R7_DONE) {
        d->stage=ZZ_R7_ABORT;d->result=result;d->failures++;
    }
}
static int
zz_d7_restart(info)
zz9000eth_info_t *info;
{
    zz9000eth_replaydiag_t *d=&info->replay_diag;
    d->last_caps=ZZ_RD16(info->regs,0x8a);
    if(d->last_caps!=0x0107)return EIO;
    ZZ_WR16(info->regs,0x8a,0x1001);
    ZZ_WR16(info->regs,0x8a,0x1000);
    d->test_pairs++;
    d->last_caps=ZZ_RD16(info->regs,0x8a);
    return d->last_caps==0x0107?0:EIO;
}
static int
zz_d7_arm(board_index)
int board_index;
{
    zz9000eth_board_t *b=&zz9000eth_board[board_index];
    zz9000eth_info_t *i=&b->zz9000eth_info;
    zz9000eth_replaydiag_t *d=&i->replay_diag;
    if(!zz9000eth_io || zz9000eth_emulator || !zz9000eth_recover ||
       !zz9000eth_rxreplay || zz9000eth_offsettest)return EACCES;
    if(!i->regs || !i->frame)return ENXIO;
    if(d->arms || i->tx_busy || i->rxstate.fault || i->recovery.attempts)return EBUSY;
    d->arms=1;d->stage=ZZ_R7_SEED;i->replay_started=(unsigned long)lbolt;
    if(zz_d7_restart(i)) {zz_d7_abort(d,ZZ_R7_CAPS);return EIO;}
    /* Initial, announced epoch only. The SECOND pair below does NOT reset it. */
    bzero((caddr_t)&i->rxstate,sizeof(i->rxstate));i->rx_held=0;i->last_serial=0;
    b->zz9000eth_status.last_serial=0;b->zz9000eth_status.last_rx_len=0;
    return 0;
}
static int
zz_d7_gate(info,l1,n1,l2,n2)
zz9000eth_info_t *info;
unsigned short l1,n1,l2,n2;
{
    zz9000eth_replaydiag_t *d=&info->replay_diag;
    if(d->stage<ZZ_R7_SEED || d->stage>ZZ_R7_FAULT)return 0;
    if((unsigned long)lbolt-info->replay_started>=3UL*HZ) {
        zz_d7_abort(d,ZZ_R7_TIME);return 0;
    }
    if(d->stage!=ZZ_R7_REPLAY)return 0;
    if(l1!=l2 || n1!=n2)return 1;
    if(l1==0 && n1==0){d->skipped_empty++;return 1;}
    d->replay_serial=n1;d->replay_length=l1;
    if(n1!=d->seed_serial || l1!=d->seed_length || !info->rxstate.waiting ||
       info->rxstate.serial!=d->seed_serial || info->rxstate.length!=d->seed_length) {
        zz_d7_abort(d,ZZ_R7_MISMATCH);return 0;
    }
    d->collisions=1;d->stage=ZZ_R7_FAULT;info->replay_started=(unsigned long)lbolt;
    return 0;
}
static void
zz_d7_after_ack(board_index,length,serial)
int board_index;
unsigned short length,serial;
{
    zz9000eth_info_t *i=&zz9000eth_board[board_index].zz9000eth_info;
    zz9000eth_replaydiag_t *d=&i->replay_diag;
    int saved;
    if(d->stage==ZZ_R7_FAULT){d->unexpected_acks++;zz_d7_abort(d,ZZ_R7_ACK);return;}
    if(d->stage!=ZZ_R7_SEED)return;
    saved=splzz9000eth();
    d->seed_serial=serial;d->seed_length=length;
    if(serial!=2 || (length&0x8000) || !i->rxstate.waiting ||
       i->rxstate.serial!=serial || i->rxstate.length!=length) {
        zz_d7_abort(d,ZZ_R7_MISMATCH);splx(saved);return;
    }
    if(i->tx_busy){zz_d7_abort(d,ZZ_R7_BUSY);splx(saved);return;}
    if(zz_d7_restart(i)) {
        zz_d7_abort(d,ZZ_R7_CAPS);splx(saved);return;
    }
    /* Deliberately preserve ALL observer fields and the real ACK state. */
    d->stage=ZZ_R7_REPLAY;i->replay_started=(unsigned long)lbolt;
    splx(saved);
}
static void
zz_d7_after_recovery(board_index)
int board_index;
{
    zz9000eth_info_t *i=&zz9000eth_board[board_index].zz9000eth_info;
    zz9000eth_replaydiag_t *d=&i->replay_diag;
    if(d->stage!=ZZ_R7_FAULT)return;
    if(!i->rxstate.fault && i->recovery.attempts==1 &&
       i->recovery.successes==1 && !i->recovery.failures) {
        d->recovered=1;d->stage=ZZ_R7_DONE;d->result=ZZ_R7_OK;
    } else zz_d7_abort(d,ZZ_R7_RECOVER);
}

/* Stable headers/full frame before exact ACK, at most 16 frames per call. */
static void
zz9000eth_drain(board_index)
int board_index;
{
    zz9000eth_board_t *board=&zz9000eth_board[board_index];
    zz9000eth_info_t *info=&board->zz9000eth_info;
    static unsigned char rxbuff[MAX_BUFFER_LENGTH];
    unsigned short l1,s1,l2,s2;
    int len,shift,n,want,ready,verdict,was_fault;
    if(!zz9000eth_io || !info->regs) return;
    board->zz9000eth_status.drain_calls++;
    for(n=0;n<16;n++) {
        l1=ZZ_RD16(info->frame,0);s1=ZZ_RD16(info->frame,2);
        l2=ZZ_RD16(info->frame,0);s2=ZZ_RD16(info->frame,2);
        if(zz_d7_gate(info,l1,s1,l2,s2))break;
        was_fault=info->rxstate.fault;
        verdict=zz_rx_observe(&info->rxstate,l1,s1,l2,s2);
        if(verdict==ZZ_RX_FAULT && !was_fault) {
            zz9000eth_rx_faults++;
            board->zz9000eth_status.rx_errors++;
            board->ifstats.ifs_ierrors++;
            cmn_err(CE_NOTE,"zz9000eth: RX header stalled after ACK; serial=%u length=%u; waiting for empty/change or controlled restart",s1,l1);
        }
        if(verdict!=ZZ_RX_FRAME) {
            info->rx_held=0;
            if(verdict==ZZ_RX_WAIT) zz9000eth_rx_ackwait++;
            if(verdict==ZZ_RX_BAD) zz9000eth_rx_unstable++;
            if(verdict==ZZ_RX_FAULT) {
                zz9000eth_rx_recover(board_index);zz_d7_after_recovery(board_index);
            }
            break;
        }
        len=l1 & 0x7fff; shift=(l1 & 0x8000) ? 2:0;
        zz_copy_from(rxbuff,info->frame+ZZ_RX_FRAME_PAD+shift,len);
        if(l1!=ZZ_RD16(info->frame,0) || s1!=ZZ_RD16(info->frame,2)) {
            zz9000eth_rx_unstable++; break;
        }
        zz9000eth_rx_want(board_index,rxbuff,&want,&ready);
        if(want & ~ready) {
            if(!info->rx_held || info->rx_hold_serial!=s1) {
                info->rx_held=1;info->rx_hold_serial=s1;info->rx_hold_since=(long)lbolt;
            }
            if((unsigned long)((long)lbolt-info->rx_hold_since)<ZZ9000ETH_RX_HOLD_TICKS) {
                zz9000eth_rx_holds++;break;
            }
            zz9000eth_rx_force_ticks++;
        }
        info->rx_held=0;
        ZZ_WR16(info->regs,ZZ_ETH_RX,s1);
        info->rxstate.waiting=1; info->rxstate.serial=s1;info->rxstate.length=l1;
        info->rxstate.repeats=0; info->last_serial=s1;
        board->zz9000eth_status.last_serial=s1;
        board->zz9000eth_status.last_rx_len=len;
        board->zz9000eth_status.packets_received++;board->ifstats.ifs_ipackets++;
        zz_d7_after_ack(board_index,l1,s1);
        toss_packet_up_stream((char *)rxbuff,board_index,len,ready);
    }
}

static void
zz9000eth_poll(arg)
caddr_t arg;
{
    int board_index = (int)(long)arg;
    zz9000eth_board_t *board = &zz9000eth_board[board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;

    if (panicstr)
	return;

    if (board->zz9000eth_status.board_state == ZZ9000ETH_BOARD_RUNNING) {
	zz9000eth_drain(board_index);
	zz9000eth_tx_drain(board_index);
    }
    if (info->poll_running)
	info->poll_id = timeout(zz9000eth_poll, arg, ZZ9000ETH_POLL_TICKS);
}

static int
zz9000ethrsrv(q)
queue_t *q;
{
    zz9000eth_t *zp = (zz9000eth_t *)q->q_ptr;
    zz9000eth_board_t *board;
    int s;

    if (zp == NULL || panicstr)
	return 0;
    board = &zz9000eth_board[zp->board_index];
    s = splzz9000eth();
    if (board->zz9000eth_status.board_state == ZZ9000ETH_BOARD_RUNNING &&
	board->zz9000eth_info.rx_held) {
	zz9000eth_rx_resumed++;
	zz9000eth_drain(zp->board_index);
    }
    splx(s);
    return 0;
}

static void
zz9000eth_tx_drain(board_index)
int board_index;
{
    zz9000eth_t *zp = zz9000eth_board[board_index].zz9000eth;
    mblk_t *mp;
    int n;

    for (n = 0; n < ZZ9000ETH_MAXDEV; n++, zp++) {
	if (zp->q) {
	    queue_t *wrq = WR(zp->q);
	    while ((mp = getq(wrq)) != NULL) {
		if (!zz9000ethxmit(wrq, mp)) {
		    putbq(wrq, mp);
		    break;		
		}
	    }
	}
    }
}

static void
zz_errorack(queue_t *q,mblk_t *m,unsigned long prim,int err)
{
    dl_error_ack_t *a;freemsg(m);m=allocb(sizeof(*a),BPRI_MED);if(!m)return;
    a=(dl_error_ack_t *)m->b_wptr;bzero((caddr_t)a,sizeof(*a));
    a->dl_primitive=DL_ERROR_ACK;a->dl_error_primitive=prim;
    a->dl_errno=DL_SYSERR;a->dl_unix_errno=err;
    m->b_datap->db_type=M_PCPROTO;m->b_wptr+=sizeof(*a);qreply(q,m);
}

static int
zz9000ethproto(q, mp)
queue_t *q;
mblk_t *mp;
{
    register union DL_primitives *p = (union DL_primitives *)mp->b_rptr;
    register zz9000eth_t *zp = (zz9000eth_t *)q->q_ptr;
    zz9000eth_board_t *board = &zz9000eth_board[zp->board_index];

    int clen=blklen(mp);
    if(clen<(int)sizeof(unsigned long)) { freemsg(mp);return 1; }
    if((p->dl_primitive==DL_BIND_REQ && (clen<(int)sizeof(dl_bind_req_t) ||
        zp->state!=DL_UNBOUND || p->bind_req.dl_sap>65535UL)) ||
       (p->dl_primitive==DL_UNITDATA_REQ &&
        (clen<(int)sizeof(dl_unitdata_req_t) || zp->state!=DL_IDLE ||
         p->unitdata_req.dl_dest_addr_length!=ETH_ADDRESS_SIZE ||
         p->unitdata_req.dl_dest_addr_offset<sizeof(dl_unitdata_req_t) ||
         p->unitdata_req.dl_dest_addr_offset>(unsigned long)clen ||
         ETH_ADDRESS_SIZE>(unsigned long)clen-p->unitdata_req.dl_dest_addr_offset))) {
        zz_errorack(q,mp,p->dl_primitive,EINVAL);return 1;
    }
    switch (p->dl_primitive) {
    case DL_UNITDATA_REQ:
	if (q->q_first || !zz9000ethxmit(q, mp))
	    putq(q, mp);
	break;

    case DL_ATTACH_REQ:
    {
	dl_ok_ack_t *okp;
	freemsg(mp);
	if (!(mp = allocb(sizeof(dl_ok_ack_t), BPRI_MED)))
	    return 1;
	okp = (dl_ok_ack_t *)mp->b_wptr;
	mp->b_datap->db_type = M_PCPROTO;
	okp->dl_primitive = DL_OK_ACK;
	okp->dl_correct_primitive = DL_ATTACH_REQ;
	mp->b_wptr += sizeof(dl_ok_ack_t);
	zp->state = DL_UNBOUND;
	qreply(q, mp);
	return 1;
    }

    case DL_DETACH_REQ:
    {
	dl_ok_ack_t *okp;
	freemsg(mp);
	if (!(mp = allocb(sizeof(dl_ok_ack_t), BPRI_MED)))
	    return 1;
	okp = (dl_ok_ack_t *)mp->b_wptr;
	mp->b_datap->db_type = M_PCPROTO;
	okp->dl_primitive = DL_OK_ACK;
	okp->dl_correct_primitive = DL_DETACH_REQ;
	mp->b_wptr += sizeof(dl_ok_ack_t);
	zp->state = DL_UNBOUND;
	qreply(q, mp);
	return 1;
    }

    case DL_BIND_REQ:
    {
	dl_bind_req_t *reqp = (dl_bind_req_t *)mp->b_rptr;
	dl_bind_ack_t *ackp;
	unsigned long sap = reqp->dl_sap;

	freemsg(mp);
	if (!(mp = allocb(sizeof(*ackp) + ETH_ADDRESS_SIZE, BPRI_MED)))
	    return 1;
	zp->sap = sap;
	board->zz9000eth_status.last_bound_sap = zp->sap;
	zp->state = DL_IDLE;
	mp->b_datap->db_type = M_PCPROTO;
	ackp = (dl_bind_ack_t *)mp->b_wptr;
	ackp->dl_primitive = DL_BIND_ACK;
	ackp->dl_sap = zp->sap;
	ackp->dl_addr_length = ETH_ADDRESS_SIZE;
	ackp->dl_addr_offset = sizeof(*ackp);
	ackp->dl_max_conind = 0;
	ackp->dl_growth = 0;
	mp->b_wptr += sizeof(*ackp);
	bcopy((caddr_t)board->zz9000eth_info.paddress, (caddr_t)mp->b_wptr,
	      ETH_ADDRESS_SIZE);
	mp->b_wptr += ETH_ADDRESS_SIZE;
	qreply(q, mp);
	return 1;
    }

    case DL_UNBIND_REQ:
    {
	dl_ok_ack_t *okp;
	freemsg(mp);
	if (!(mp = allocb(sizeof(dl_ok_ack_t), BPRI_MED)))
	    return 1;
	okp = (dl_ok_ack_t *)mp->b_wptr;
	mp->b_datap->db_type = M_PCPROTO;
	okp->dl_primitive = DL_OK_ACK;
	okp->dl_correct_primitive = DL_UNBIND_REQ;
	mp->b_wptr += sizeof(dl_ok_ack_t);
	zp->state = DL_UNBOUND;
	zp->sap = 0;
	qreply(q, mp);
	return 1;
    }

    case DL_INFO_REQ:
    {
	dl_info_ack_t *ackp;
	freemsg(mp);
	if (!(mp = allocb(sizeof(dl_info_ack_t) + ETH_ADDRESS_SIZE, BPRI_MED)))
	    return 1;
	mp->b_datap->db_type = M_PCPROTO;
	ackp = (dl_info_ack_t *)mp->b_wptr;
	ackp->dl_primitive = DL_INFO_ACK;
	ackp->dl_max_sdu = ETH_MAXDATA;
	ackp->dl_min_sdu = 1;
	ackp->dl_addr_length = zp->state==DL_IDLE ? ETH_ADDRESS_SIZE:0;
	ackp->dl_mac_type = DL_ETHER;
	ackp->dl_reserved = 0;
	ackp->dl_current_state = zp->state;
	ackp->dl_max_idu = ETH_MAXDATA;
	ackp->dl_service_mode = DL_CLDLS;
	ackp->dl_qos_length = 0;
	ackp->dl_qos_offset = 0;
	ackp->dl_qos_range_length = 0;
	ackp->dl_qos_range_offset = 0;
	ackp->dl_provider_style = DL_STYLE1;
	ackp->dl_growth = 0;
	if (zp->state == DL_IDLE) {
	    ackp->dl_addr_offset = sizeof(dl_info_ack_t);
	    mp->b_wptr += sizeof(dl_info_ack_t);
	    bcopy((caddr_t)board->zz9000eth_info.paddress, (caddr_t)mp->b_wptr,
		  ETH_ADDRESS_SIZE);
	    mp->b_wptr += ETH_ADDRESS_SIZE;
	} else {
	    ackp->dl_addr_offset = 0;
	    mp->b_wptr += sizeof(dl_info_ack_t);
	}
	qreply(q, mp);
	return 1;
    }

    default:
    {
	dl_error_ack_t *ep;
	unsigned long bad_primitive = p->dl_primitive;

	freemsg(mp);
	if (!(mp = allocb(sizeof(dl_error_ack_t), BPRI_MED)))
	    return 1;
	ep = (dl_error_ack_t *)mp->b_wptr;
	mp->b_datap->db_type = M_PCPROTO;
	ep->dl_primitive = DL_ERROR_ACK;
	ep->dl_error_primitive = bad_primitive;
	ep->dl_errno = DL_BADPRIM;
	ep->dl_unix_errno = 0;
	mp->b_wptr += sizeof(dl_error_ack_t);
	qreply(q, mp);
	return 1;
    }
    }
    return 0;
}

static void
toss_packet_up_stream(packet, board_index, count, ready)
char *packet;
int board_index, count, ready;
{
    int j, length;
    unsigned short sap;
    zz9000eth_board_t *board = &zz9000eth_board[board_index];
    zz9000eth_info_t *info = &board->zz9000eth_info;
    zz9000eth_t *zp = board->zz9000eth;
    ether_header_t *packet_header = (ether_header_t *)packet;
    int sap_matched = 0;

    sap = packet_header->ether_type;
    board->zz9000eth_status.last_rx_sap = sap;
    if (sap == ETHERTYPE_ARP) board->zz9000eth_status.rx_arp_seen++;
    if (sap == ETHERTYPE_IP)  board->zz9000eth_status.rx_ip_seen++;

    length = count - ETH_HEADER_SIZE;

    for (j = 0; j < ZZ9000ETH_MAXDEV; j++, zp++) {
	mblk_t *mp = (mblk_t *)NULL;

	if (!zp->q)
	    continue;

	if (zp->flags & ZZ9000ETH_RAW_DATA) {
	    if (ready & (1 << j)) {
		if ((mp = allocb(count, BPRI_MED)) != NULL) {
		    mp->b_datap->db_type = M_DATA;
		    bcopy((caddr_t)packet, (caddr_t)mp->b_wptr, count);
		    mp->b_wptr += count;
		    putnext(zp->q, mp);
		} else
		    board->zz9000eth_status.allocbs_failed++;
	    } else
		board->zz9000eth_status.couldnt_put++;
	} else if (zp->sap == sap) {
	    sap_matched = 1;

	    if (bcmp((char *)packet_header->ether_dhost,
		     (char *)info->paddress, ETH_ADDRESS_SIZE) &&
		bcmp((char *)packet_header->ether_dhost,
		     (char *)zz9000eth_bcast, sizeof(zz9000eth_bcast))) {
		board->zz9000eth_status.rx_not_for_us++;
		continue;
	    }

	    if (ready & (1 << j)) {
		if ((mp = allocb(sizeof(union DL_primitives) +
				 (2 * ETH_ADDRESS_SIZE), BPRI_MED)) != NULL &&
		    (mp->b_cont = allocb(length, BPRI_MED)) != NULL) {
		    register dl_unitdata_ind_t *dp =
			(dl_unitdata_ind_t *)mp->b_wptr;

		    dp->dl_primitive = DL_UNITDATA_IND;
		    dp->dl_dest_addr_length = ETH_ADDRESS_SIZE;
		    dp->dl_dest_addr_offset = sizeof(union DL_primitives);
		    dp->dl_src_addr_length = ETH_ADDRESS_SIZE;
		    dp->dl_src_addr_offset =
			sizeof(union DL_primitives) + ETH_ADDRESS_SIZE;
		    dp->dl_reserved = 0;

		    bcopy((caddr_t)&packet_header->ether_dhost,
			  (caddr_t)mp->b_wptr + dp->dl_dest_addr_offset,
			  ETH_ADDRESS_SIZE);
		    bcopy((caddr_t)&packet_header->ether_shost,
			  (caddr_t)mp->b_wptr + dp->dl_src_addr_offset,
			  ETH_ADDRESS_SIZE);
		    mp->b_wptr += sizeof(union DL_primitives) +
			(2 * ETH_ADDRESS_SIZE);
		    mp->b_datap->db_type = M_PROTO;

		    bcopy((caddr_t)&packet[ETH_HEADER_SIZE],
			  (caddr_t)mp->b_cont->b_wptr, length);
		    mp->b_cont->b_wptr += length;
		    mp->b_cont->b_datap->db_type = M_DATA;

		    putnext(zp->q, mp);
		    board->zz9000eth_status.rx_delivered++;
		} else {
		    board->zz9000eth_status.allocbs_failed++;
		    if (mp)
			freemsg(mp);
		}
	    } else
		board->zz9000eth_status.couldnt_put++;
	}
    }

    if (!sap_matched)
	board->zz9000eth_status.rx_no_sap++;
}

static void
zz9000eth_ioc_nak(q, mp, err)
queue_t *q;
mblk_t *mp;
int err;
{
    register struct iocblk *iocbp = (struct iocblk *)mp->b_rptr;

    if (mp->b_cont) {
	freemsg(mp->b_cont);
	mp->b_cont = NULL;
    }
    mp->b_datap->db_type = M_IOCNAK;
    iocbp->ioc_count = 0;
    iocbp->ioc_rval = 0;
    iocbp->ioc_error = err;
    putnext(RD(q), mp);
}

static int
zz9000eth_ioc_arg(mp, iocbp, argp)
mblk_t *mp;
struct iocblk *iocbp;
caddr_t *argp;
{
    *argp = (caddr_t)0;

    if (iocbp->ioc_count != TRANSPARENT)
	return 1;
    if (mp->b_cont == NULL || blklen(mp->b_cont) < (int)sizeof(caddr_t))
	return 0;
    *argp = *(caddr_t *)mp->b_cont->b_rptr;
    return 1;
}

static void
zz9000ethioctl(q, mp)
queue_t *q;
mblk_t *mp;
{
    register struct iocblk *iocbp = (struct iocblk *)mp->b_rptr;
    register zz9000eth_t *zp = (zz9000eth_t *)q->q_ptr;
    register zz9000eth_board_t *board = &zz9000eth_board[zp->board_index];

    if (mp->b_datap->db_type == M_IOCDATA) {
	register struct copyresp *csp = (struct copyresp *)mp->b_rptr;
	if (csp->cp_rval) {		
	    freemsg(mp);
	    return;
	}
	mp->b_datap->db_type = M_IOCACK;
	freemsg(unlinkb(mp));
	iocbp->ioc_count = 0;
	iocbp->ioc_rval = 0;
	iocbp->ioc_error = 0;
	putnext(RD(q), mp);
	return;
    }

    switch (iocbp->ioc_cmd) {
    case SIOCSIFFLAGS:
    case SIOCGIFFLAGS:
	mp->b_datap->db_type = M_IOCACK;
	putnext(RD(q), mp);
	return;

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

    case ZZ9000ETH_TEST_RECOVERY:
    {
        int saved, err;
        if(!iocbp->ioc_cr || iocbp->ioc_uid!=0) {
            zz9000eth_ioc_nak(q,mp,EPERM);return;
        }
        if(iocbp->ioc_count!=sizeof(unsigned long) || !mp->b_cont ||
           blklen(mp->b_cont)!=sizeof(unsigned long) ||
           *(unsigned long *)mp->b_cont->b_rptr!=ZZ9000ETH_TEST_TOKEN) {
            zz9000eth_ioc_nak(q,mp,EINVAL);return;
        }
        saved=splzz9000eth();err=zz9000eth_test_recovery(zp->board_index);splx(saved);
        if(err){zz9000eth_ioc_nak(q,mp,err);return;}
        freemsg(mp->b_cont);mp->b_cont=NULL;
        iocbp->ioc_count=0;iocbp->ioc_error=0;iocbp->ioc_rval=0;
        mp->b_datap->db_type=M_IOCACK;putnext(RD(q),mp);return;
    }

    case ZZ9000ETH_ARM_RX_REPLAY:
    {
        int saved,err;
        if(!iocbp->ioc_cr || iocbp->ioc_uid!=0){zz9000eth_ioc_nak(q,mp,EPERM);return;}
        if(iocbp->ioc_count!=sizeof(unsigned long) || !mp->b_cont ||
           blklen(mp->b_cont)!=sizeof(unsigned long) ||
           *(unsigned long*)mp->b_cont->b_rptr!=ZZ9000ETH_RX_REPLAY_TOKEN) {
            zz9000eth_ioc_nak(q,mp,EINVAL);return;
        }
        saved=splzz9000eth();err=zz_d7_arm(zp->board_index);splx(saved);
        if(err){zz9000eth_ioc_nak(q,mp,err);return;}
        freemsg(mp->b_cont);mp->b_cont=NULL;iocbp->ioc_count=0;
        iocbp->ioc_error=0;iocbp->ioc_rval=0;mp->b_datap->db_type=M_IOCACK;
        putnext(RD(q),mp);return;
    }

    case ZZ9000ETH_SET_OFFSET_TEST:
    {
        int saved,err;unsigned long token;
        if(!iocbp->ioc_cr || iocbp->ioc_uid!=0){zz9000eth_ioc_nak(q,mp,EPERM);return;}
        if(iocbp->ioc_count!=sizeof(unsigned long) || !mp->b_cont ||
           blklen(mp->b_cont)!=sizeof(unsigned long)) {zz9000eth_ioc_nak(q,mp,EINVAL);return;}
        token=*(unsigned long*)mp->b_cont->b_rptr;
        if((token & ~1UL)!=ZZ9000ETH_OFFSET_TOKEN){zz9000eth_ioc_nak(q,mp,EINVAL);return;}
        saved=splzz9000eth();err=zz9000eth_set_offset_test(zp->board_index,(int)(token&1));splx(saved);
        if(err){zz9000eth_ioc_nak(q,mp,err);return;}
        freemsg(mp->b_cont);mp->b_cont=NULL;
        iocbp->ioc_count=0;iocbp->ioc_error=0;iocbp->ioc_rval=0;
        mp->b_datap->db_type=M_IOCACK;putnext(RD(q),mp);return;
    }

    case ZZ9000ETH_NUMBER_OF_BOARDS:
    {
	caddr_t arg;

	if (!zz9000eth_ioc_arg(mp, iocbp, &arg)) {
	    zz9000eth_ioc_nak(q, mp, EINVAL);
	    return;
	}
	if (mp->b_cont) {
	    freemsg(mp->b_cont);
	    mp->b_cont = NULL;
	}
	if (!(mp->b_cont = allocb(sizeof(int), BPRI_MED))) {
	    zz9000eth_ioc_nak(q, mp, ENOMEM);
	    return;
	}
	*(int *)mp->b_cont->b_rptr = zz9000eth_number_of_boards;
	mp->b_cont->b_wptr += sizeof(int);
	if (iocbp->ioc_count == TRANSPARENT) {
	    struct copyreq *creq = (struct copyreq *)mp->b_rptr;
	    mp->b_datap->db_type = M_COPYOUT;
	    creq->cq_addr = arg;
	    mp->b_wptr = mp->b_rptr + sizeof *creq;
	    creq->cq_size = sizeof(int);
	    creq->cq_flag = 0;
	    creq->cq_private = (mblk_t *)0;
	} else {
	    iocbp->ioc_count = sizeof(int);
	    mp->b_datap->db_type = M_IOCACK;
	}
	putnext(RD(q), mp);
	return;
    }

    case ZZ9000ETH_GET_STATUS:
    case ZZ9000ETH_GET_RX_DIAG:
    case ZZ9000ETH_GET_RECOVERY:
    case ZZ9000ETH_GET_OFFSET_DIAG:
    case ZZ9000ETH_GET_RX_REPLAY:
    {
	caddr_t arg;
	int s, bytes;
        zz9000eth_rxdiag_t d;
        bytes = iocbp->ioc_cmd == ZZ9000ETH_GET_RX_REPLAY ? sizeof(zz9000eth_replaydiag_t) :
            iocbp->ioc_cmd == ZZ9000ETH_GET_OFFSET_DIAG ? sizeof(zz9000eth_offsetdiag_t) :
            iocbp->ioc_cmd == ZZ9000ETH_GET_RECOVERY ? sizeof(zz9000eth_recovery_t) :
            (iocbp->ioc_cmd == ZZ9000ETH_GET_RX_DIAG ? sizeof(d) : sizeof(zz9000eth_status_t));

	if (!zz9000eth_ioc_arg(mp, iocbp, &arg)) {
	    zz9000eth_ioc_nak(q, mp, EINVAL);
	    return;
	}
	if (mp->b_cont) {
	    freemsg(mp->b_cont);
	    mp->b_cont = NULL;
	}
	if (!(mp->b_cont = allocb(bytes, BPRI_MED))) {
	    zz9000eth_ioc_nak(q, mp, ENOMEM);
	    return;
	}
	
	s = splzz9000eth();
	board->zz9000eth_status.if_ipackets = board->ifstats.ifs_ipackets;
	board->zz9000eth_status.if_opackets = board->ifstats.ifs_opackets;
	board->zz9000eth_status.if_ierrors = board->ifstats.ifs_ierrors;
	board->zz9000eth_status.if_oerrors = board->ifstats.ifs_oerrors;
        if(iocbp->ioc_cmd == ZZ9000ETH_GET_RX_REPLAY) {
            *(zz9000eth_replaydiag_t *)mp->b_cont->b_rptr=board->zz9000eth_info.replay_diag;
        } else if(iocbp->ioc_cmd == ZZ9000ETH_GET_OFFSET_DIAG) {
            *(zz9000eth_offsetdiag_t *)mp->b_cont->b_rptr=board->zz9000eth_info.offset_diag;
        } else if(iocbp->ioc_cmd == ZZ9000ETH_GET_RECOVERY) {
            *(zz9000eth_recovery_t *)mp->b_cont->b_rptr=board->zz9000eth_info.recovery;
        } else if(iocbp->ioc_cmd == ZZ9000ETH_GET_RX_DIAG) {
            bzero((caddr_t)&d,sizeof d);d.version=1;
            d.fault=board->zz9000eth_info.rxstate.fault;
            d.repeats=board->zz9000eth_info.rxstate.repeats;
            d.serial=board->zz9000eth_info.rxstate.serial;
            d.length=board->zz9000eth_info.rxstate.length;
            d.fault_events=zz9000eth_rx_faults;d.holds=zz9000eth_rx_holds;
            d.forced_drops=zz9000eth_rx_force_ticks;
            d.unstable=zz9000eth_rx_unstable;d.ackwait=zz9000eth_rx_ackwait;
            *(zz9000eth_rxdiag_t *)mp->b_cont->b_rptr=d;
        } else {
	*(zz9000eth_status_t *)mp->b_cont->b_rptr = board->zz9000eth_status;
        }
	splx(s);
	mp->b_cont->b_wptr += bytes;
	if (iocbp->ioc_count == TRANSPARENT) {
	    struct copyreq *creq = (struct copyreq *)mp->b_rptr;
	    mp->b_datap->db_type = M_COPYOUT;
	    creq->cq_addr = arg;
	    mp->b_wptr = mp->b_rptr + sizeof *creq;
	    creq->cq_size = bytes;
	    creq->cq_flag = 0;
	    creq->cq_private = (mblk_t *)0;
	} else {
	    iocbp->ioc_count = bytes;
	    mp->b_datap->db_type = M_IOCACK;
	}
	putnext(RD(q), mp);
	return;
    }

    case ZZ9000ETH_GET_CONFIG:
    case ZZ9000ETH_PROBE_FW:
    case ZZ9000ETH_PROBE_STATUS:
    case ZZ9000ETH_PROBE_STATS:
    case ZZ9000ETH_PROBE_CAPS:
    case ZZ9000ETH_PROBE_RX_LENGTH:
    case ZZ9000ETH_PROBE_RX_SERIAL:
    {
        caddr_t arg; zz9000eth_config_t cfg; unsigned long value;
        char *data; int bytes; zz9000eth_info_t *info=&board->zz9000eth_info;
        if(!zz9000eth_ioc_arg(mp,iocbp,&arg)) {zz9000eth_ioc_nak(q,mp,EINVAL);return;}
        if(iocbp->ioc_cmd==ZZ9000ETH_GET_CONFIG) {
            bzero((caddr_t)&cfg,sizeof cfg);cfg.board_base=info->board_base;
            bcopy((caddr_t)info->paddress,(caddr_t)cfg.paddress,6);
            cfg.mode=zz9000eth_io;cfg.flags=zz9000eth_emulator;
            data=(char*)&cfg;bytes=sizeof cfg;
        } else {
            if(zz9000eth_io || !info->regs || !info->frame) {zz9000eth_ioc_nak(q,mp,EPERM);return;}
            switch(iocbp->ioc_cmd) {
            case ZZ9000ETH_PROBE_FW: value=ZZ_RD16(info->regs,0xc0);break;
            case ZZ9000ETH_PROBE_STATUS: value=ZZ_RD16(info->regs,0x8c);break;
            case ZZ9000ETH_PROBE_STATS: value=ZZ_RD16(info->regs,0x8e);break;
            case ZZ9000ETH_PROBE_CAPS: value=ZZ_RD16(info->regs,0xe6);break;
            case ZZ9000ETH_PROBE_RX_LENGTH: value=ZZ_RD16(info->frame,0);break;
            default: value=ZZ_RD16(info->frame,2);break;
            }
            data=(char*)&value;bytes=sizeof value;
        }
        if(mp->b_cont){freemsg(mp->b_cont);mp->b_cont=0;}
        if(!(mp->b_cont=allocb(bytes,BPRI_MED))){zz9000eth_ioc_nak(q,mp,ENOMEM);return;}
        bcopy(data,(caddr_t)mp->b_cont->b_wptr,bytes);mp->b_cont->b_wptr+=bytes;
        if(iocbp->ioc_count==TRANSPARENT) {
            struct copyreq *cr=(struct copyreq*)mp->b_rptr;
            mp->b_datap->db_type=M_COPYOUT;cr->cq_addr=arg;
            mp->b_wptr=mp->b_rptr+sizeof *cr;cr->cq_size=bytes;cr->cq_flag=0;cr->cq_private=0;
        }else {iocbp->ioc_count=bytes;mp->b_datap->db_type=M_IOCACK;}
        putnext(RD(q),mp);return;
    }
    case ZZ9000ETH_CLEAR_STATUS:
	zz9000eth_ioc_nak(q, mp, EINVAL);
	return;

    default:
	zz9000eth_ioc_nak(q, mp, EINVAL);
	return;
    }
}

void
zz9000ethinit()
{
    zz9000eth_autoconfig();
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
struct mod_drv_data zz9000eth_drvdata[]={ {
 {0},0,0,
 {0,0,0,0,0,0,0,0,0,0,(struct tty *)0,&zz9000ethinfo,(int *)0},
 58,1,
} };
MOD_DRV_WRAPPER(zz9000eth,zz9000eth_load,zz9000eth_unload,zz9000eth_halt,
                "ZZ9000 Z2 ethernet zz0 (polled)");
