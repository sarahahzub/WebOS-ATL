import pathlib, re, subprocess, sys
source = pathlib.Path(sys.argv[1]).read_text()
methods=[]
for name,ret in [("fd_read","int"),("fd_seek","int64_t")]:
 m=re.search(r"(?ms)^static "+ret+" "+name+r"\([^\n]*\)\n\{.*?^\}",source)
 if not m: raise SystemExit(name+" not found")
 methods.append(m.group())
d=pathlib.Path(sys.argv[2]);d.mkdir(parents=True,exist_ok=True)
prefix="""#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#define AVERROR(e) (-(e))
#define AVERROR_EOF (-1234)
#define AVSEEK_FORCE 0x20000
#define AVSEEK_SIZE 0x10000
struct ext { int fd; int64_t off,len,pos; };
"""
test=pathlib.Path(__file__).with_name("FdRangeTest.c").read_text()
fixture=d/"fd_range_fixture.c";fixture.write_text(prefix+"\n".join(methods)+"\n"+test)
subprocess.run(["cc","-Wall","-Wextra","-Werror","-fsanitize=undefined","-fno-sanitize-recover=undefined","-o",str(d/"fd_range_fixture"),str(fixture)],check=True)
results=[subprocess.run([str(d/"fd_range_fixture"),str(i)]).returncode for i in range(1,8)]
print("passed=%d failed=%d"%(results.count(0),len(results)-results.count(0)))
sys.exit(any(results))
