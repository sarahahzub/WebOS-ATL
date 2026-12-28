import pathlib, re, subprocess, sys
source = pathlib.Path(sys.argv[1]).read_text()
m = re.search(r"(?ms)^static int64_t fd_seek\(void \*o, int64_t to, int whence\)\n\{.*?^\}", source)
if not m: raise SystemExit("fd_seek not found")
d=pathlib.Path(sys.argv[2]);d.mkdir(parents=True,exist_ok=True)
prefix = """#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#define AVSEEK_FORCE 0x20000
#define AVSEEK_SIZE 0x10000
struct ext { int fd; int64_t off,len,pos; };
"""
test = pathlib.Path(__file__).with_name("FdSeekTest.c").read_text()
fixture=d/"fd_seek_fixture.c";fixture.write_text(prefix+m.group()+"\n"+test)
subprocess.run(["cc","-Wall","-Wextra","-Werror","-o",str(d/"fd_seek_fixture"),str(fixture)],check=True)
subprocess.run([str(d/"fd_seek_fixture")],check=True)
