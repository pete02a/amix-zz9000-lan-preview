#ifndef _AMIGA_ZZ9000ETHUSER_H
#define _AMIGA_ZZ9000ETHUSER_H
/*
 * zz9000ethuser.h -- user-facing definitions (ioctls + status/config structs)
 * for the MNT ZZ9000 AMIX ethernet driver.  Contains NO kernel types so a
 * userland status/diagnostic tool can include it directly (mirrors hydrauser.h).
 */

#define ZZ9000ETHIOC		('z'<<8)	/* 'Z' is zz9000's and z3660eth's */
#define ZZ9000ETH_CLEAR_STATUS	(ZZ9000ETHIOC|1)
#define ZZ9000ETH_GET_STATUS	(ZZ9000ETHIOC|2)
#define ZZ9000ETH_GET_CONFIG	(ZZ9000ETHIOC|3)
#define ZZ9000ETH_NUMBER_OF_BOARDS (ZZ9000ETHIOC|5)

/* Separate versioned, cached-only diagnostic ABI. Existing GET_STATUS unchanged.
 * Event counters are module-lifetime; fault is the current per-open RX latch. */
#define ZZ9000ETH_GET_RX_DIAG (ZZ9000ETHIOC|0x20)
typedef struct {
 unsigned long version,fault,repeats,serial,length;
 unsigned long fault_events,holds,forced_drops,unstable,ackwait;
} zz9000eth_rxdiag_t;

/* D2 opt-in recovery diagnostics; D1 ABI remains unchanged. Cached only. */
#define ZZ9000ETH_GET_RECOVERY (ZZ9000ETHIOC|0x21)
typedef struct {
 unsigned long version,enabled,limit,attempts,successes,failures,last_caps,last_result;
} zz9000eth_recovery_t;
#define ZZ_RECOVERY_NONE 0
#define ZZ_RECOVERY_UNSUPPORTED 1
#define ZZ_RECOVERY_NOT_READY 2
#define ZZ_RECOVERY_OK 3
#define ZZ_RECOVERY_FAILED 4

#define ZZ9000ETH_PROBE_FW (ZZ9000ETHIOC|0x10)
#define ZZ9000ETH_PROBE_STATUS (ZZ9000ETHIOC|0x11)
#define ZZ9000ETH_PROBE_STATS (ZZ9000ETHIOC|0x12)
#define ZZ9000ETH_PROBE_CAPS (ZZ9000ETHIOC|0x13)
#define ZZ9000ETH_PROBE_RX_LENGTH (ZZ9000ETHIOC|0x14)
#define ZZ9000ETH_PROBE_RX_SERIAL (ZZ9000ETHIOC|0x15)
/* GET_CONFIG: cached MAC/base, mode=io, flags=emulator. No MMIO reads. */
#define ZZ9000ETH_RAW_DATA	(1)

enum ZZ9000ETH_BOARD_STATE
{
    ZZ9000ETH_BOARD_RESET,
    ZZ9000ETH_BOARD_RUNNING
};

/*
 * Runtime counters, readable via ZZ9000ETH_GET_STATUS (and the diagnostic
 * globals below).  Kept deliberately verbose like the Hydra driver so the
 * datapath can be characterised over the serial console / a /dev probe during
 * the real-HW bring-up (as z3660eth's, z3660net ETHERNET-SCOPING.md).
 */
typedef struct
{
    unsigned int	board_state;
    unsigned int	packets_sent;
    unsigned int	packets_received;
    unsigned int	allocbs_failed;
    unsigned int	couldnt_put;
    unsigned int	tx_errors;	/* trigger returned rc 2/3/4 */
    unsigned int	tx_nolink;	/* trigger returned rc 1 (no carrier) */
    unsigned int	rx_errors;
    unsigned int	rx_delivered;
    unsigned int	rx_no_sap;
    unsigned int	rx_not_for_us;
    unsigned int	rx_bad_size;
    unsigned int	rx_overrun;	/* slot pointer past the 32-slot ring */
    unsigned int	last_rx_sap;
    unsigned int	last_tx_sap;
    unsigned int	last_bound_sap;
    unsigned int	last_serial;
    unsigned int	last_rx_len;
    unsigned int	tx_arp;
    unsigned int	tx_ip;
    unsigned int	rx_arp_seen;
    unsigned int	rx_ip_seen;
    unsigned int	drain_calls;	/* poll/ISR drain invocations */
    unsigned int	if_ipackets;
    unsigned int	if_opackets;
    unsigned int	if_ierrors;
    unsigned int	if_oerrors;
} zz9000eth_status_t;

typedef struct
{
    long		board_base;
    unsigned char	paddress[6];
    int			mode;
    int			flags;
} zz9000eth_config_t;

/* D5 test-only gated RX-offset control, default disabled. */
#define ZZ9000ETH_SET_OFFSET_TEST (ZZ9000ETHIOC|0x23)
#define ZZ9000ETH_GET_OFFSET_DIAG (ZZ9000ETHIOC|0x24)
#define ZZ9000ETH_OFFSET_TOKEN 0x4f465430UL
/* last_requested2 means unknown, not current layout readback. */
typedef struct {
 unsigned long version,enabled,limit,attempts,successes,failures;
 unsigned long last_requested,last_caps,last_result;
} zz9000eth_offsetdiag_t;

/* D7 private controlled real-ring/retained-observer timing test. */
#define ZZ9000ETH_ARM_RX_REPLAY (ZZ9000ETHIOC|0x25)
#define ZZ9000ETH_GET_RX_REPLAY (ZZ9000ETHIOC|0x26)
#define ZZ9000ETH_RX_REPLAY_TOKEN 0x52585037UL
#define ZZ_R7_IDLE 0
#define ZZ_R7_SEED 1
#define ZZ_R7_REPLAY 2
#define ZZ_R7_FAULT 3
#define ZZ_R7_DONE 4
#define ZZ_R7_ABORT 5
#define ZZ_R7_OK 1
#define ZZ_R7_CAPS 2
#define ZZ_R7_TIME 3
#define ZZ_R7_MISMATCH 4
#define ZZ_R7_RECOVER 5
#define ZZ_R7_ACK 6
#define ZZ_R7_BUSY 7
typedef struct {
 unsigned long version,enabled,stage,arms,test_pairs,seed_serial,seed_length;
 unsigned long replay_serial,replay_length,collisions,recovered,failures;
 unsigned long skipped_empty,unexpected_acks,last_caps,result;
} zz9000eth_replaydiag_t;

/* D8 root-only read snapshot. No register writes, no status clear.
 * status/stats are separate 16-bit reads, not an atomic firmware pair.
 * tx cache is the existing synchronous completion read, not a second read. */
#define ZZ9000ETH_GET_WIRE_DIAG (ZZ9000ETHIOC|0x27)
typedef struct {
 unsigned long version,status,stats,samples,tx_valid,tx_raw,tx_decoded,tx_reads;
} zz9000eth_wirediag_t;
#endif /* _AMIGA_ZZ9000ETHUSER_H */

/* D3 TEST-ONLY explicit root request, never in D1/D2. */
#define ZZ9000ETH_TEST_RECOVERY 0x7a22
#define ZZ9000ETH_TEST_TOKEN 0x44335431UL
