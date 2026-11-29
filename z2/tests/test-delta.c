#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "zz9000ethuser.h"
#include "zzerrdelta.h"
static int checks;
#define CK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d\n",__LINE__);exit(1);}}while(0)
int main(void){zz9000eth_status_t b,a;unsigned int rx,tx,link;int i,r;memset(&b,0,sizeof b);a=b;
CK(sizeof(unsigned int)==4);CK(zz_error_delta(&b,&a,&rx,&tx,&link)==0&&rx==0&&tx==0&&link==0);
b.rx_errors=1;b.tx_errors=7;b.tx_nolink=3;a=b;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==0&&rx==0&&tx==0&&link==0);
for(i=0;i<3;i++){a=b;if(i==0)a.rx_errors++;if(i==1)a.tx_errors++;if(i==2)a.tx_nolink++;r=zz_error_delta(&b,&a,&rx,&tx,&link);CK(r==5);CK(rx==(i==0)&&tx==(i==1)&&link==(i==2));}
for(i=0;i<3;i++){a=b;if(i==0)a.rx_errors--;if(i==1)a.tx_errors--;if(i==2)a.tx_nolink--;rx=tx=link=99;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==6);CK(rx==99&&tx==99&&link==99);}
b.rx_errors=UINT_MAX;b.tx_errors=b.tx_nolink=0;a=b;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==0);a.rx_errors=0;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==6);
for(i=0;i<1024;i++){b.rx_errors=i;b.tx_errors=i+1;b.tx_nolink=i+2;a=b;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==0);a.rx_errors+=2;CK(zz_error_delta(&b,&a,&rx,&tx,&link)==5&&rx==2&&tx==0&&link==0);}
printf("PASS %d ARP error-delta checks\n",checks);return 0;}
