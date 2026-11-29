/* Local protocol constants, 16-bit MMIO, 128-slot backlog. See PORTING.md. */
#ifndef _AMIGA_ZZ9000ETH_H
#define _AMIGA_ZZ9000ETH_H

#include "sys/immu.h"		
#include "zz9000ethuser.h"
#include "zzrx.h"

#define ZZ9000ETH_PROD_Z2	0x6d6e0003	
#define ZZ9000ETH_PROD_Z3	0x6d6e0004	

#define ZZ_CONFIG	0x04	
#define ZZ_ETH_TX	0x80	
#define ZZ_ETH_RX	0x82	
#define ZZ_ETH_MAC_HI	0x84	
#define ZZ_ETH_MAC_HI2	0x86	
#define ZZ_ETH_MAC_LO	0x88	
#define ZZ_FW_VERSION	0xC0	

#define ZZ_CONFIG_ENABLE	1	
#define ZZ_CONFIG_DISABLE	0
#define ZZ_CONFIG_ACK_ETH	(8|16)	
#define ZZ_INT_ETH		1	

#define ZZ_FRAME_OFF	 0x2000		
#define ZZ_TXWIN_OFF	 0x6000		
#define ZZ_FRAME_BYTES	 0x8000		
#define ZZ_FRAME_SIZE	 2048		
#define ZZ_RX_FRAME_PAD	 4		
#define ZZ_RX_RING_SLOTS 128		

#define ZZ_REGS_BYTES	0xE8	
#define ZZ_REGS_PAGES	((ZZ_REGS_BYTES + NBPP - 1) / NBPP)
#define ZZ_FRAME_PAGES	((ZZ_FRAME_BYTES + NBPP - 1) / NBPP)

#define ZZ_WINDOW_TOP	(ZZ_FRAME_OFF + ZZ_FRAME_BYTES)	

#ifndef NBPP
#error "zz9000eth.h: NBPP undefined -- <sys/immu.h> must be included first"
#endif
#if (ZZ_FRAME_PAGES * NBPP) < ZZ_FRAME_BYTES
#error "ZZ_FRAME_PAGES does not cover ZZ_FRAME_BYTES -- page round-up is broken"
#endif
#if ZZ_TXWIN_OFF + ZZ_FRAME_SIZE > ZZ_FRAME_BYTES
#error "the TX window must lie inside the frame mapping"
#endif

#define ZZ_RD16(r_, o_)		(*(volatile unsigned short *)((r_) + (o_)))
#define ZZ_WR16(r_, o_, v_)	(*(volatile unsigned short *)((r_) + (o_)) = (unsigned short)(v_))

#define ETH_ADDRESS_SIZE	6
#define ETH_TYPE_SIZE		2
#define ETH_LENGTH_SIZE		2
#define ETH_CRC_LEN		4
#define ETH_HEADER_SIZE		(ETH_ADDRESS_SIZE + ETH_ADDRESS_SIZE + ETH_TYPE_SIZE)
#define ETH_MAXDATA		1500
#define ETH_MAXPACKET		(ETH_HEADER_SIZE + ETH_MAXDATA)

#define ETH_MINDATA		46		
#define ETH_MINPACKET		(ETH_HEADER_SIZE + ETH_MINDATA)	
#define MAX_BUFFER_LENGTH	1518

#define ETHERTYPE_IP		0x0800
#define ETHERTYPE_ARP		0x0806

#define ETHERTYPE_TRAIL		0x1000
#define ETHERTYPE_NTRAILER	16

#define ZZ9000ETH_MTU		ETH_MAXDATA

typedef u_char ether_addr_t[6];

struct ether_header
{
    ether_addr_t	ether_dhost;
    ether_addr_t	ether_shost;
    u_short		ether_type;
};
typedef struct ether_header ether_header_t;

#define ZZ9000ETH_MAXDEV		5	
#define ZZ9000ETH_MAXBOARDS	1	
#define ZZ9000ETH_MIN 0
#define ZZ9000ETH_MAX		ETH_MAXDATA
#define ZZ9000ETH_HIWAT		(1024 * 5)
#define ZZ9000ETH_LOWAT		(2 * ZZ9000ETH_HIWAT / 3)
#define ZZ9000ETH_INIT_PRI	(PZERO - 1)

#include "sys/inline.h"
#define splzz9000eth()		spl6()

#define ZZ9000ETH_POLL_TICKS	1	

#define ZZ9000ETH_RX_HOLD_TICKS	(HZ / 2)
#define ZZ9000ETH_RX_PEEK	16

#define blklen(bp)		((bp)->b_wptr - (bp)->b_rptr)

typedef struct
{
    queue_t		*q;
    int			state;		
    int			board_index;
    int			flags;		
    unsigned short	sap;		
} zz9000eth_t;

typedef struct
{
    long		 board_base;	
    int			 product;	
    volatile u_char	*regs;		
    volatile u_char	*frame;		
    volatile u_char	*txwin;		
    unsigned char	 paddress[6];	
    struct zz_rx_state rxstate;
    zz9000eth_recovery_t recovery;
    zz9000eth_offsetdiag_t offset_diag;
    zz9000eth_replaydiag_t replay_diag;
    zz9000eth_wirediag_t wire_diag;
    unsigned long replay_started;
    unsigned short	 last_serial;	
    unsigned short	 rx_hold_serial; 
    unsigned char	 rx_held;	
    long		 rx_hold_since;	
    volatile int	 tx_busy;	
    int			 poll_id;	
    int			 poll_running;
    int			 map_verdict;	
    unsigned char	 spt_mapped;	
    unsigned char	 nomem_said;	
} zz9000eth_info_t;

typedef struct
{
    zz9000eth_t		zz9000eth[ZZ9000ETH_MAXDEV];
    zz9000eth_status_t	zz9000eth_status;
    zz9000eth_info_t	zz9000eth_info;
    struct ifstats	ifstats;
    int			if_flags;
} zz9000eth_board_t;

#endif 
