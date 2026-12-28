static int pass, fail;
static void check(int yes, const char *name) {
 if(yes){pass++;printf("PASS %s\n",name);}else{fail++;printf("FAIL %s\n",name);}
}
int main(void){
 char template[]="/tmp/atl-extractor-fd-XXXXXX";
 int fd=mkstemp(template);if(fd<0) return 2;unlink(template);
 if(ftruncate(fd,100)<0 || lseek(fd,7,SEEK_SET)!=7) return 2;
 int copy=dup(fd);if(copy<0)return 2;
 struct ext e={.fd=copy,.off=10,.len=-1,.pos=0};
 check(fd_seek(&e,0,AVSEEK_SIZE)==90 && e.pos==0,"unknown length reports remaining file size");
 check(lseek(fd,0,SEEK_CUR)==7,"size query preserves caller descriptor position");
 lseek(fd,7,SEEK_SET);
 check(fd_seek(&e,-3,SEEK_END)==87 && e.pos==87,"seek relative to asset range end");
 check(lseek(fd,0,SEEK_CUR)==7,"end seek preserves caller descriptor position");
 lseek(fd,7,SEEK_SET);e.len=20;e.pos=0;
 check(fd_seek(&e,0,AVSEEK_SIZE)==20 && lseek(fd,0,SEEK_CUR)==7,"explicit length unchanged");
 check(fd_seek(&e,5,SEEK_SET)==5 && lseek(fd,0,SEEK_CUR)==7,"absolute seek remains internal");
 e.len=-1;e.off=120;
 check(fd_seek(&e,0,AVSEEK_SIZE)==0,"asset offset past file end returns empty range");
 close(copy);close(fd);printf("%d passed, %d failed\n",pass,fail);return fail!=0;
}
