int main(int argc,char **argv){
 if(argc!=2)return 2;
 char name[]="/tmp/atl-extractor-range-XXXXXX";
 int fd=mkstemp(name);if(fd<0)return 2;unlink(name);
 if(ftruncate(fd,100)<0)return 2;
 struct ext e={.fd=fd,.off=10,.len=20,.pos=5};
 uint8_t bytes[8]={0};int ok=0;
 switch(atoi(argv[1])){
  case 1:ok=fd_seek(&e,INT64_MAX,SEEK_CUR)<0&&e.pos==5;break;
  case 2:ok=fd_seek(&e,INT64_MAX,SEEK_END)<0&&e.pos==5;break;
  case 3:ok=fd_seek(&e,INT64_MAX,SEEK_SET)<0&&e.pos==5;break;
  case 4:e.pos=INT64_MAX;ok=fd_read(&e,bytes,8)==AVERROR_EOF;break;
  case 5:e.len=-1;e.pos=INT64_MAX;ok=fd_read(&e,bytes,8)<0;break;
  case 6:ok=fd_seek(&e,-2,SEEK_CUR)==3&&e.pos==3;break;
  case 7:e.pos=18;ok=fd_read(&e,bytes,8)==2&&e.pos==20&&fd_read(&e,bytes,8)==AVERROR_EOF;break;
 }
 printf("%s case %s\n",ok?"PASS":"FAIL",argv[1]);close(fd);return ok?0:1;
}
