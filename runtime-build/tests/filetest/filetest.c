/* filetest: FILE as NDK libraries use it: through functions, and through the macros of the headers for API < 21, which
 * read bionic's struct __sFILE themselves. Every check runs in its own process, so a crash or a hang is one failure.
 * The functions are looked up like the linker does for an app, bionic_<name> first:
 *   arm-linux-gnueabi-gcc -O2 -o filetest filetest.c -ldl && LD_LIBRARY_PATH=<rt>/atl/lib ./filetest <rt>/atl/lib/libc_bio.so.0 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mntent.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wchar.h>

/* <stdio.h> of the NDK for API < 21 */
struct bionic_sbuf { unsigned char *_base; int _size; };
typedef struct {
	unsigned char *_p;
	int _r;
	int _w;
#if defined(__LP64__)
	int _flags;
	int _file;
#else
	short _flags;
	short _file;
#endif
	struct bionic_sbuf _bf;
	int _lbfsize;
	void *_cookie, *_close, *_read, *_seek, *_write;
	struct bionic_sbuf _ext;
	unsigned char *_up;
	int _ur;
	unsigned char _ubuf[3], _nbuf[1];
	struct bionic_sbuf _lb;
	int _blksize;
	long _offset;
} BFILE;
_Static_assert(sizeof(BFILE) == (sizeof(long) == 8 ? 152 : 84), "struct __sFILE");
#define __SEOF 0x0020
#define __SERR 0x0040
#define m_feof(p) (((p)->_flags & __SEOF) != 0)
#define m_ferror(p) (((p)->_flags & __SERR) != 0)
#define m_clearerr(p) ((void)((p)->_flags &= ~(__SERR | __SEOF)))
#define m_fileno(p) ((p)->_file)
#define m_getc(p) (--(p)->_r < 0 ? srget(p) : (int)(*(p)->_p++))
static int (*srget)(BFILE *), (*swbuf)(int, BFILE *);
static __attribute__((noinline)) int m_putc(int c, BFILE *p)
{
	if (--p->_w >= 0 || (p->_w >= p->_lbfsize && (char)c != '\n'))
		return (*p->_p++ = c);
	return swbuf(c, p);
}

#define FUNCTIONS(X) \
	X(BFILE *, fopen, (const char *, const char *)) X(BFILE *, freopen, (const char *, const char *, BFILE *)) \
	X(BFILE *, fdopen, (int, const char *)) X(BFILE *, popen, (const char *, const char *)) X(BFILE *, tmpfile, (void)) \
	X(BFILE *, fmemopen, (void *, size_t, const char *)) X(BFILE *, open_memstream, (char **, size_t *)) \
	X(BFILE *, open_wmemstream, (wchar_t **, size_t *)) X(BFILE *, setmntent, (const char *, const char *)) \
	X(BFILE *, funopen, (const void *, int (*)(void *, char *, int), int (*)(void *, const char *, int), long (*)(void *, long, int), int (*)(void *))) \
	X(int, fclose, (BFILE *)) X(int, pclose, (BFILE *)) X(int, endmntent, (BFILE *)) X(struct mntent *, getmntent, (BFILE *)) \
	X(int, fileno, (BFILE *)) X(int, feof, (BFILE *)) X(int, ferror, (BFILE *)) X(void, clearerr, (BFILE *)) \
	X(size_t, fread, (void *, size_t, size_t, BFILE *)) X(size_t, fwrite, (const void *, size_t, size_t, BFILE *)) \
	X(int, fgetc, (BFILE *)) X(int, fputc, (int, BFILE *)) X(int, ungetc, (int, BFILE *)) X(char *, fgets, (char *, int, BFILE *)) \
	X(int, fputs, (const char *, BFILE *)) X(int, fflush, (BFILE *)) X(int, fprintf, (BFILE *, const char *, ...)) \
	X(int, fwprintf, (BFILE *, const wchar_t *, ...)) X(int, fwscanf, (BFILE *, const wchar_t *, ...)) \
	X(int, fseek, (BFILE *, long, int)) X(long, ftell, (BFILE *)) X(void, rewind, (BFILE *)) \
	X(int, fseeko, (BFILE *, long, int)) X(long, ftello, (BFILE *)) X(int, fseeko64, (BFILE *, off64_t, int)) \
	X(off64_t, ftello64, (BFILE *)) X(int, fgetpos, (BFILE *, long *)) X(int, fsetpos, (BFILE *, const long *)) \
	X(int, setvbuf, (BFILE *, char *, int, size_t)) X(char *, fgetln, (BFILE *, size_t *)) \
	X(size_t, __fread_chk, (void *, size_t, size_t, BFILE *, size_t)) X(int, malloc_info, (int, BFILE *))
#define DECLARE(type, name, args) static type(*b_##name) args;
FUNCTIONS(DECLARE)
static BFILE *sF;

static void *app_symbol(const char *name)
{
	char wrapped[64];
	snprintf(wrapped, sizeof(wrapped), "bionic_%s", name);
	void *s = dlsym(RTLD_DEFAULT, wrapped);
	return s ? s : dlsym(RTLD_DEFAULT, name);
}

static char path[64], text[20001];

/* returns from the check */
#define CHECK(x) do { if (!(x)) { snprintf(why, 200, "line %d: %s (errno %d)", __LINE__, #x, errno); return 1; } } while (0)
static char *why;

static int write_text(const char *p, const char *s, size_t n)
{
	int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	int ok = fd >= 0 && write(fd, s, n) == (ssize_t)n;
	close(fd);
	return ok;
}

static int file_is(const char *p, const char *s, size_t n)
{
	static char buf[sizeof(text) * 2];
	int fd = open(p, O_RDONLY);
	ssize_t r = read(fd, buf, sizeof(buf));
	close(fd);
	return r == (ssize_t)n && !memcmp(buf, s, n);
}

static int number(void)
{
	struct stat a, b;
	BFILE *f = b_fopen(path, "w");
	CHECK(f);
	CHECK(m_fileno(f) == b_fileno(f));
	CHECK(!fstat(m_fileno(f), &a) && !stat(path, &b) && a.st_ino == b.st_ino);
	CHECK(!b_fclose(f));
	CHECK(!b_fopen("/no/such/file", "r") && errno == ENOENT);
	return 0;
}

/* std::fstream of libstdc++: fopen(), then read(), write() and lseek() on fileno() */
static int fstream(void)
{
	char buf[sizeof(text)];
	BFILE *f = b_fopen(path, "w");
	CHECK(f && write(m_fileno(f), text, 5000) == 5000);
	CHECK(!fdatasync(m_fileno(f)) && !b_fclose(f) && file_is(path, text, 5000));
	CHECK((f = b_fopen(path, "r")) && lseek(m_fileno(f), 100, SEEK_SET) == 100);
	CHECK(read(m_fileno(f), buf, sizeof(buf)) == 4900 && !memcmp(buf, text + 100, 4900));
	CHECK(!b_fclose(f));
	return 0;
}

static int read_with_getc(void)
{
	size_t n = 0;
	int c;
	CHECK(write_text(path, text, 20000));
	BFILE *f = b_fopen(path, "r");
	CHECK(f);
	while ((c = m_getc(f)) != EOF) {
		CHECK(n < 20000 && c == text[n]);
		n++;
	}
	CHECK(n == 20000 && m_feof(f) && !m_ferror(f) && b_feof(f));
	return 0;
}

static int write_with_putc(void)
{
	BFILE *f = b_fopen(path, "w");
	CHECK(f);
	for (int i = 0; i < 20000; i++)
		CHECK(m_putc(text[i], f) == text[i]);
	CHECK(!m_ferror(f) && !b_fclose(f) && file_is(path, text, 20000));
	return 0;
}

static int end_of_file(void)
{
	char buf[100];
	int fd;
	CHECK(write_text(path, text, 50));
	BFILE *f = b_fopen(path, "r");
	CHECK(f && !m_feof(f));
	CHECK(b_fread(buf, 1, 50, f) == 50 && !m_feof(f));
	CHECK(b_fread(buf, 1, 1, f) == 0 && m_feof(f) && !m_ferror(f));
	CHECK((fd = open(path, O_WRONLY | O_APPEND)) >= 0 && write(fd, "more", 4) == 4);
	/* the end stays until clearerr() */
	m_clearerr(f);
	CHECK(!m_feof(f) && b_fread(buf, 1, 100, f) == 4 && !memcmp(buf, "more", 4) && m_feof(f));
	CHECK(!b_fseek(f, 0, SEEK_SET) && !m_feof(f) && m_getc(f) == text[0]);
	while (m_getc(f) != EOF)
		;
	CHECK(m_feof(f));
	b_rewind(f);
	CHECK(!m_feof(f));
	while (b_fgets(buf, sizeof(buf), f))
		;
	CHECK(m_feof(f));
	CHECK(b_ungetc('x', f) == 'x' && !m_feof(f) && m_getc(f) == 'x' && m_getc(f) == EOF && m_feof(f));
	b_clearerr(f);
	CHECK(!m_feof(f));
	return 0;
}

static int errors(void)
{
	CHECK(write_text(path, text, 50));
	BFILE *f = b_fopen(path, "r");
	CHECK(f && b_fputc('x', f) == EOF && m_ferror(f) && b_ferror(f) && !m_feof(f));
	m_clearerr(f);
	CHECK(!m_ferror(f) && b_fgetc(f) == text[0] && !b_ferror(f) && !m_ferror(f));
	CHECK((f = b_fopen("/dev/full", "w")) && b_fputs("hello", f) >= 0 && b_fflush(f) == EOF && m_ferror(f));
	return 0;
}

static int mixed(void)
{
	char buf[64];
	long pos;
	CHECK(write_text(path, text, 20000));
	BFILE *f = b_fopen(path, "r+");
	CHECK(f && m_getc(f) == text[0] && b_fgetc(f) == text[1] && m_getc(f) == text[2] && b_ftell(f) == 3);
	CHECK(b_ungetc('!', f) == '!' && m_getc(f) == '!' && b_fread(buf, 1, 10, f) == 10 && !memcmp(buf, text + 3, 10));
	CHECK(!b_fseek(f, 5000, SEEK_SET) && m_getc(f) == text[5000] && b_ftello(f) == 5001);
	CHECK(!b_fgetpos(f, &pos) && pos == 5001 && !b_fseeko(f, -10, SEEK_END) && b_ftello(f) == 19990);
	CHECK(!b_fsetpos(f, &pos) && m_getc(f) == text[5001]);
	CHECK(!b_fseeko64(f, 0x100000000LL, SEEK_SET) && b_ftello64(f) == 0x100000000LL);
	if (sizeof(long) == 4) {
		errno = 0;
		CHECK(b_ftello(f) == -1 && errno == EOVERFLOW);
	}
	CHECK(!b_fseek(f, 7, SEEK_SET) && m_putc('#', f) == '#' && !b_fflush(f) && !b_fseek(f, 7, SEEK_SET) && m_getc(f) == '#');
	CHECK(!b_fclose(f));
	return 0;
}

static int more_openers(void)
{
	char buf[200] = "", *mem = NULL, *line;
	wchar_t *wmem = NULL;
	size_t size = 0;
	int fd, n = 0;
	BFILE *f;
	CHECK((fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600)) >= 0 && (f = b_fdopen(fd, "w+")) && m_fileno(f) == fd);
	CHECK(b_fprintf(f, "%d %s\n", 42, "lines") == 9 && !b_fseek(f, 0, SEEK_SET) && (line = b_fgetln(f, &size)) && size == 9);
	CHECK(!memcmp(line, "42 lines\n", 9) && m_getc(f) == EOF && m_feof(f) && !b_fclose(f) && fcntl(fd, F_GETFD) == -1);
	CHECK((f = b_tmpfile()) && m_fileno(f) > 2 && b_fwprintf(f, L"%d\n", 77) == 3);
	b_rewind(f);
	CHECK(b_fwscanf(f, L"%d", &n) == 1 && n == 77 && !b_fclose(f));
	CHECK((f = b_popen("echo out", "r")) && m_fileno(f) > 2 && m_getc(f) == 'o' && b_fgets(buf, 99, f) && !strcmp(buf, "ut\n"));
	CHECK(m_getc(f) == EOF && m_feof(f) && !b_pclose(f));
	CHECK((f = b_popen("exit 3", "r")) && WEXITSTATUS(b_pclose(f)) == 3);
	CHECK((f = b_fmemopen(text, 100, "r")) && m_fileno(f) == -1 && m_getc(f) == text[0] && b_fread(buf, 1, 200, f) == 99 && m_feof(f));
	CHECK(!b_fclose(f) && (f = b_open_memstream(&mem, &size)) && m_putc('a', f) == 'a' && b_fputs("bc", f) >= 0 && !b_fflush(f));
	CHECK(size == 3 && !strcmp(mem, "abc") && !b_fclose(f) && (f = b_open_wmemstream(&wmem, &size)) && b_fwprintf(f, L"wide") == 4);
	CHECK(!b_fclose(f) && size == 4 && !wcscmp(wmem, L"wide"));
	CHECK((f = b_setmntent("/proc/self/mounts", "r")) && b_getmntent(f) && !m_feof(f));
	while (b_getmntent(f))
		;
	CHECK(m_feof(f) && b_endmntent(f) == 1);
	return 0;
}

/* a file of an app that is not a file: how games open their assets */
static struct { long pos, seeks, closed; } own;
static int own_read(void *c, char *buf, int n)
{
	if (c != &own)
		return -1;
	n = n < 20000 - own.pos ? n : 20000 - own.pos;
	memcpy(buf, text + own.pos, n);
	own.pos += n;
	return n;
}
static long own_seek(void *c, long offset, int whence)
{
	if (c != &own || whence < 0 || whence > 2)
		return -1;
	own.seeks++;
	return own.pos = offset + (whence == SEEK_CUR ? own.pos : whence == SEEK_END ? 20000 : 0);
}
static int own_close(void *c)
{
	own.closed++;
	return c != &own;
}
static int own_functions(void)
{
	char buf[50];
	BFILE *f = b_funopen(&own, own_read, NULL, own_seek, own_close);
	CHECK(f && m_getc(f) == text[0] && b_fread(buf, 1, 50, f) == 50 && !memcmp(buf, text + 1, 50));
	CHECK(!b_fseek(f, 0, SEEK_END) && b_ftell(f) == 20000);
	CHECK(!b_fseek(f, 12345, SEEK_SET) && m_getc(f) == text[12345] && b_ftell(f) == 12346 && own.seeks);
	CHECK(b_fputc('x', f) == EOF && !b_fclose(f) && own.closed == 1);
	CHECK((f = b_funopen(&own, own_read, NULL, NULL, NULL)) && b_fseek(f, 5, SEEK_SET) && !b_fclose(f));
	return 0;
}

static int standard_streams(void)
{
	char buf[100] = "";
	int saved = dup(1);
	CHECK(m_fileno(&sF[0]) == 0 && m_fileno(&sF[1]) == 1 && m_fileno(&sF[2]) == 2);
	CHECK(b_freopen(path, "w", &sF[1]) == &sF[1] && m_fileno(&sF[1]) == 1);
	CHECK(b_fprintf(&sF[1], "to %s", "a file") == 9 && m_putc('\n', &sF[1]) == '\n');
	/* glibc's own stdout, as NDK code for API >= 23 passes it */
	CHECK(b_fputs("both\n", (BFILE *)stdout) >= 0 && b_fileno((BFILE *)stdout) == 1 && !b_fflush(&sF[1]));
	CHECK(file_is(path, "to a file\nboth\n", 15) && !b_ferror((BFILE *)stdout));
	CHECK(b_freopen(path, "r", &sF[0]) == &sF[0] && b_fgets(buf, 99, &sF[0]) && !strcmp(buf, "to a file\n") && m_getc(&sF[0]) == 'b');
	m_clearerr(&sF[0]);
	dup2(saved, 1);
	return 0;
}

static int reopened(void)
{
	CHECK(write_text(path, text, 100));
	BFILE *f = b_fopen(path, "r"), *g;
	CHECK(f && b_fread(why + 100, 1, 90, f) == 90 && b_fseek(f, 0, SEEK_END) == 0 && m_getc(f) == EOF && m_feof(f));
	why[100] = 0;
	CHECK((g = b_freopen("/proc/self/maps", "r", f)) == f && !m_feof(f) && m_fileno(f) == b_fileno(f) && m_getc(f) != EOF);
	CHECK(!b_freopen("/no/such/file", "r", f) && errno == ENOENT);
	return 0;
}

/* bionic keeps the FILE of a closed file for the next one */
static int closed_twice(void)
{
	BFILE *f = b_fopen(path, "w"), *g;
	CHECK(f && !b_fclose(f));
	errno = 0;
	CHECK(b_fclose(f) == EOF && errno == EBADF && m_fileno(f) == -1 && b_fileno(f) == -1);
	CHECK(b_fgetc(f) == EOF && b_fclose(f) == EOF);
	b_fputs("x", f);
	b_fflush(f);
	CHECK((g = b_fopen(path, "w")) && b_fputs("still fine", g) >= 0 && !b_fclose(g) && file_is(path, "still fine", 10));
	return 0;
}

static int fortified(void)
{
	char buf[60];
	CHECK(write_text(path, text, 200));
	BFILE *f = b_fopen(path, "r");
	CHECK(f && b___fread_chk(buf, 2, 25, f, sizeof(buf)) == 25 && !memcmp(buf, text, 50) && b_fgetc(f) == text[50]);
	return 0;
}

static int info(void)
{
	char *mem = NULL;
	size_t size;
	BFILE *f = b_open_memstream(&mem, &size);
	CHECK(f && !b_malloc_info(0, f) && !b_fclose(f) && size > 20 && !strncmp(mem, "<malloc", 7));
	return 0;
}

static void *worker(void *arg)
{
	char p[80], buf[64];
	snprintf(p, sizeof(p), "%s.%ld", path, (long)arg);
	for (int i = 0; i < 2000; i++) {
		BFILE *f = b_fopen(p, "w+");
		if (!f || b_fwrite(text + i, 1, 60, f) != 60 || b_fseek(f, 0, SEEK_SET) || b_fread(buf, 1, 61, f) != 60 || memcmp(buf, text + i, 60) ||
		    !m_feof(f) || m_fileno(f) != b_fileno(f) || b_fclose(f))
			return (void *)1;
	}
	unlink(p);
	return NULL;
}
static int threads(void)
{
	pthread_t t[4];
	void *bad = NULL, *r;
	for (long i = 0; i < 4; i++)
		CHECK(!pthread_create(&t[i], NULL, worker, (void *)i));
	for (int i = 0; i < 4; i++) {
		pthread_join(t[i], &r);
		bad = r ? r : bad;
	}
	CHECK(!bad);
	return 0;
}

static volatile int stop;
static void *open_and_close(void *arg)
{
	(void)arg;
	while (!stop)
		b_fclose(b_fopen("/dev/null", "r"));
	return NULL;
}
/* a child forked while other threads open and close files does so, too */
static int forked(void)
{
	pthread_t t[3];
	int bad = 0, status;
	for (int i = 0; i < 3; i++)
		CHECK(!pthread_create(&t[i], NULL, open_and_close, NULL));
	for (int i = 0; i < 2000 && !bad; i++) {
		pid_t pid = fork();
		if (!pid) {
			alarm(5);
			_exit(b_fclose(b_fopen("/dev/null", "r")) != 0);
		}
		bad = waitpid(pid, &status, 0) != pid || status;
	}
	stop = 1;
	for (int i = 0; i < 3; i++)
		pthread_join(t[i], NULL);
	CHECK(!bad);
	return 0;
}

/* what gnulib's fseeko(), fflush() and freadahead() do on Android with their copy of the struct */
static int gnulib(void)
{
	CHECK(write_text(path, text, 200));
	BFILE *f = b_fopen(path, "r+");
	CHECK(f && b_fgetc(f) == text[0]);
	CHECK(!(f->_p == f->_bf._base && f->_r == 0));
	CHECK(f->_ext._base && !((struct bionic_sbuf *)f->_ext._base)->_base);
	return 0;
}

int main(int argc, char **argv)
{
	static const struct { const char *name; int (*run)(void); } checks[] = {
		{"fileno() macro", number}, {"std::fstream's use of fileno()", fstream}, {"getc() macro", read_with_getc},
		{"putc() macro", write_with_putc}, {"feof() and clearerr() macros", end_of_file}, {"ferror() macro", errors},
		{"macros and functions mixed, positions", mixed}, {"fdopen, tmpfile, popen, fmemopen, memstreams, setmntent", more_openers},
		{"funopen", own_functions}, {"stdin, stdout, stderr", standard_streams}, {"freopen", reopened}, {"closed twice", closed_twice},
		{"__fread_chk", fortified}, {"malloc_info", info}, {"4 threads", threads}, {"forked children", forked},
		{"gnulib's view", gnulib},
	};
	int failed = 0;
	if (argc != 2 || !dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL)) {
		fprintf(stderr, "usage: filetest <libc_bio.so.0>  %s\n", argc == 2 ? dlerror() : "");
		return 2;
	}
#define LOOK_UP(type, name, args) b_##name = app_symbol(#name);
	FUNCTIONS(LOOK_UP)
	srget = app_symbol("__srget");
	swbuf = app_symbol("__swbuf");
	sF = app_symbol("__sF");
	snprintf(path, sizeof(path), "/tmp/filetest.%d", getpid());
	for (int i = 0; i < 20000; i++)
		text[i] = i % 71 == 70 ? '\n' : ' ' + 1 + i * 7 % 90;
	why = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++) {
		int status;
		*why = 0;
		pid_t pid = fork();
		if (!pid) {
			alarm(20);
			_exit(checks[i].run());
		}
		waitpid(pid, &status, 0);
		if (WIFSIGNALED(status))
			snprintf(why, 200, "%s", strsignal(WTERMSIG(status)));
		printf("%s %s%s%s\n", status ? "FAIL" : "ok  ", checks[i].name, status ? ": " : "", status ? why : "");
		fflush(stdout);
		failed += !!status;
	}
	unlink(path);
	printf("%d of %zu failed\n", failed, sizeof(checks) / sizeof(checks[0]));
	return !!failed;
}
