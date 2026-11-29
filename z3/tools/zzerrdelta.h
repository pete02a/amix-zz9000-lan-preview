#ifndef ZZERRDELTA_H
#define ZZERRDELTA_H
/* No wrap/reset is silently accepted as success. Native unsigned int is32B. */
static int zz_error_delta(const zz9000eth_status_t *b,const zz9000eth_status_t *a,
 unsigned int *rx,unsigned int *tx,unsigned int *link)
{
 if(a->rx_errors<b->rx_errors || a->tx_errors<b->tx_errors || a->tx_nolink<b->tx_nolink)return 6;
 *rx=a->rx_errors-b->rx_errors;*tx=a->tx_errors-b->tx_errors;*link=a->tx_nolink-b->tx_nolink;
 return (*rx || *tx || *link)?5:0;
}
#endif
