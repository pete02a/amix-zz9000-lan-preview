#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include "sha256.h"
static void stop(int n){_exit(4);}
int main(int argc,char**argv){FILE*f;unsigned char b[4096],h[32];size_t n;int i,j;struct ax_sha256 s;signal(SIGALRM,stop);alarm(300);if(argc<2)return 2;for(j=1;j<argc;j++){f=fopen(argv[j],"rb");if(!f){perror(argv[j]);return 1;}ax_sha256_init(&s);while((n=fread(b,1,sizeof b,f))>0)ax_sha256_update(&s,b,n);if(ferror(f))return 1;fclose(f);ax_sha256_final(&s,h);for(i=0;i<32;i++)printf("%02x",h[i]);printf("  %s\n",argv[j]);}return 0;}
