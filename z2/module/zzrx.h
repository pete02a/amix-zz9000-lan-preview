#ifndef ZZ_RX_H
#define ZZ_RX_H
/* Local protocol policy. Firmware facts, not firmware source code. */
#define ZZ_RX_EMPTY 0
#define ZZ_RX_FRAME 1
#define ZZ_RX_WAIT 2
#define ZZ_RX_BAD 3
#define ZZ_RX_FAULT 4
struct zz_rx_state {
 unsigned short serial,length;
 unsigned char waiting,repeats,fault;
};
static int zz_rx_observe(struct zz_rx_state *s,unsigned short l1,unsigned short n1,
                         unsigned short l2,unsigned short n2)
{
 if(l1!=l2 || n1!=n2)return ZZ_RX_BAD;
 if(l1==0 && n1==0){s->waiting=0;s->fault=0;s->repeats=0;return ZZ_RX_EMPTY;}
 if(n1<2 || (l1 & 0x7fff)<14 || (l1 & 0x7fff)>1518)return ZZ_RX_BAD;
 if(s->waiting && s->serial==n1 && s->length==l1){
  if(s->repeats<4)s->repeats++;
  if(s->repeats>=4)s->fault=1;
  return s->fault ? ZZ_RX_FAULT:ZZ_RX_WAIT;
 }
 /* Fresh header, including wrap/restart: no monotonic serial filter. */
 s->waiting=0;s->fault=0;s->repeats=0;return ZZ_RX_FRAME;
}
static unsigned short zz_tx_result(unsigned short word,int emulator)
{
 /* Fail closed if bits outside the selected dialect carry a result. */
 if(emulator)return (word & 0xff00) ? 255:word;
 return (word & 0x00ff) ? 255:(word>>8);
}
#endif
