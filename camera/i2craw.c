#include <stdio.h>
#include <stdlib.h>
#include <linux/i2c.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
int main(int argc,char**argv){
 if(argc<4){fprintf(stderr,"usage: %s bus addr r reg n | w b0 b1... | q b0... n\n",argv[0]);return 2;}
 char path[32]; snprintf(path,sizeof path,"/dev/i2c-%s",argv[1]);
 int fd=open(path,O_RDWR); if(fd<0){perror("open");return 1;}
 int addr=(int)strtol(argv[2],0,0);
 if(ioctl(fd,I2C_SLAVE,addr)<0){perror("slave");return 1;}
 if(!strcmp(argv[3],"r")){
   unsigned char reg=(unsigned char)strtol(argv[4],0,0); int n=atoi(argv[5]);
   if(write(fd,&reg,1)!=1){perror("write");return 1;}
   unsigned char buf[64]; if(n>64)n=64; int r=read(fd,buf,n); if(r<0){perror("read");return 1;}
   for(int i=0;i<r;i++)printf("%02x ",buf[i]); printf("\n"); return 0;
 } else if(!strcmp(argv[3],"q")){
   unsigned char wb[32]; int nw=0; for(int i=4;i<argc-1;i++) wb[nw++]=strtol(argv[i],0,16);
   int nr=atoi(argv[argc-1]); unsigned char rb[64]; if(nr>64)nr=64;
   struct i2c_msg msgs[2]; struct i2c_rdwr_ioctl_data d;
   msgs[0].addr=addr; msgs[0].flags=0; msgs[0].len=nw; msgs[0].buf=wb;
   msgs[1].addr=addr; msgs[1].flags=I2C_M_RD; msgs[1].len=nr; msgs[1].buf=rb;
   d.msgs=msgs; d.nmsgs=2;
   if(ioctl(fd,I2C_RDWR,&d)<0){perror("rdwr");return 1;}
   for(int i=0;i<nr;i++)printf("%02x ",rb[i]); printf("\n"); return 0;
 } else if(!strcmp(argv[3],"w")){
   unsigned char wb[64]; int nw=0; for(int i=4;i<argc && nw<64;i++) wb[nw++]=strtol(argv[i],0,16);
   int r=write(fd,wb,nw); if(r<0){perror("write");return 1;} printf("wrote %d\n",r); return 0;
 }
 fprintf(stderr,"bad mode\n"); return 2;
}
