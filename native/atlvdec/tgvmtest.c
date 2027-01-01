/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tg_vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if UINTPTR_MAX > 0xffffffffu
#include <sys/mman.h>
#endif

#define TEST_INPUT_LEN 65536u
#define TEST_MAIN_OFF 0x4000u
#define TEST_SCRATCH (TEST_MAIN_OFF + 0x100u)

static uint8_t *g_input;
static int g_failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		g_failures++; \
	} \
} while (0)

struct low_prefix {
	size_t len;
};

static void *low_alloc(size_t size)
{
	size_t need = size + 16;
	if (need < size) return NULL;
#if UINTPTR_MAX > 0xffffffffu
	size_t len = (need + 4095u) & ~(size_t) 4095u;
	if (!len) len = 4096;
	unsigned char *base = mmap(NULL, len, PROT_READ | PROT_WRITE,
	                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
	if (base == MAP_FAILED) return NULL;
	((struct low_prefix *) base)->len = len;
	return base + 16;
#else
	unsigned char *base = malloc(need);
	if (!base) return NULL;
	((struct low_prefix *) base)->len = 0;
	return base + 16;
#endif
}

static void low_free(void *ptr)
{
	if (!ptr) return;
#if UINTPTR_MAX > 0xffffffffu
	unsigned char *base = (unsigned char *) ptr - 16;
	size_t len = ((struct low_prefix *) base)->len;
	munmap(base, len);
#else
	free((unsigned char *) ptr - 16);
#endif
}

static uint32_t input_addr(void) { return (uint32_t) (uintptr_t) g_input; }
static uint32_t main_addr(void) { return input_addr() + TEST_MAIN_OFF; }

static uint32_t get32(const void *p)
{
	uint32_t v;
	memcpy(&v, p, 4);
	return v;
}

static void put32(void *p, uint32_t v) { memcpy(p, &v, 4); }

static uint32_t test_crc32(const uint8_t *p, uint32_t n)
{
	uint32_t crc = 0xffffffffu;
	for (uint32_t i = 0; i < n; i++) {
		crc ^= p[i];
		for (int b = 0; b < 8; b++)
			crc = (crc >> 1) ^ (0xedb88320u & (uint32_t) -(int32_t) (crc & 1u));
	}
	return ~crc;
}

static void test_seal(uint8_t *p, uint32_t n)
{
	uint32_t state = 0x9e3779b9u, i = 0;
	for (; i + 4 <= n; i += 4) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		uint32_t v;
		memcpy(&v, p + i, 4);
		v ^= state;
		memcpy(p + i, &v, 4);
	}
	if (i < n) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		for (uint32_t j = 0; i < n; i++, j++) p[i] ^= (uint8_t) (state >> (8 * j));
	}
}

static const uint8_t k_sei_uuid[16] = {
	0x54, 0x47, 0x56, 0x4d, 0x2d, 0x41, 0x54, 0x4c,
	0x80, 0x4d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
};

/* Seal a clear TGVM payload: crc32 at 0, code_len at 4, code at 8, payload after.
 * CRC/sealing covers only the code section. */
static void seal_payload(uint8_t *payload, uint32_t code_len)
{
	put32(payload + 0, test_crc32(payload + 8, code_len));
	put32(payload + 4, code_len);
	test_seal(payload + 8, code_len);
}

/* Build an Annex-B H.264 SEI user_data_unregistered NAL carrying inner TGVM payload.
 * Optionally prepend a raw clear CSD prefix. Returns total bytes written, 0 on overflow. */
static uint32_t build_sei_au(uint8_t *dst, uint32_t cap, const uint8_t *prefix, uint32_t prefix_len,
                             const uint8_t *inner, uint32_t inner_len)
{
	if (prefix_len + 5 + 1 + 2 + 16 + inner_len + 1 > cap) return 0;
	uint32_t pos = 0;
	if (prefix_len) {
		memcpy(dst, prefix, prefix_len);
		pos += prefix_len;
	}
	dst[pos++] = 0;
	dst[pos++] = 0;
	dst[pos++] = 0;
	dst[pos++] = 1;
	dst[pos++] = 0x06; /* SEI NAL, nal_ref_idc=0, type=6 */
	unsigned zeros = 0;
#define PUT_RBSP(b) do { 	uint8_t _b = (uint8_t) (b); 	if (zeros >= 2 && _b <= 3) { if (pos >= cap) return 0; dst[pos++] = 3; zeros = 0; } 	if (pos >= cap) return 0; dst[pos++] = _b; 	zeros = _b == 0 ? zeros + 1 : 0; } while (0)
	PUT_RBSP(0x05); /* payloadType = user_data_unregistered */
	uint32_t size = 16 + inner_len;
	while (size >= 255) {
		PUT_RBSP(0xff);
		size -= 255;
	}
	PUT_RBSP(size);
	for (int i = 0; i < 16; i++) PUT_RBSP(k_sei_uuid[i]);
	for (uint32_t i = 0; i < inner_len; i++) PUT_RBSP(inner[i]);
	PUT_RBSP(0x80); /* rbsp_trailing_bits */
#undef PUT_RBSP
	return pos;
}

static const uint8_t k_csd_prefix[] = {
	0, 0, 0, 1, 0x67, 0x42, 0x80, 0x1e,
	0, 0, 0, 1, 0x68, 0xce, 0x38, 0x80,
};

typedef struct Code {
	uint8_t *b;
	uint32_t len;
	uint32_t cap;
} Code;

static void need(Code *c, uint32_t n)
{
	if (c->len + n > c->cap) {
		fprintf(stderr, "test code buffer overflow\n");
		exit(2);
	}
}

static void op(Code *c, uint8_t v)
{
	need(c, 1);
	c->b[c->len++] = v;
}

static void imm(Code *c, uint32_t v)
{
	need(c, 4);
	memcpy(c->b + c->len, &v, 4);
	c->len += 4;
}

static void push(Code *c, uint32_t v)
{
	op(c, TGVM_PUSH_IMM32);
	imm(c, v);
}

static void add(Code *c, uint32_t v)
{
	op(c, TGVM_ADD_IMM32);
	imm(c, v);
}

static void special(Code *c, uint32_t v)
{
	op(c, TGVM_PUSH_SPECIAL);
	imm(c, v);
}

static void write_top(Code *c, uint32_t target)
{
	push(c, target);
	op(c, TGVM_WRITE32);
}

static void read32(Code *c, uint32_t source)
{
	push(c, source);
	op(c, TGVM_READ32);
}

static void halt_blob(Code *c, uint32_t len)
{
	special(c, TGVM_SPEC_BLOB_BASE);
	push(c, len);
	op(c, TGVM_HALT);
}

static void reset_input(void)
{
	memset(g_input, 0, TEST_INPUT_LEN);
}

static void init_code(Code *c)
{
	memset(c, 0, sizeof(*c));
	c->b = g_input;
	c->cap = TEST_MAIN_OFF;
}

static uint32_t jz_placeholder(Code *c, uint32_t *imm_pos)
{
	op(c, TGVM_PUSH_IMM32);
	*imm_pos = c->len;
	imm(c, 0); /* signed delta consumed by JZ */
	uint32_t ip = c->len;
	op(c, TGVM_JZ);
	return ip;
}

static void patch_jz(Code *c, uint32_t imm_pos, uint32_t jz_ip, uint32_t target)
{
	int32_t delta = (int32_t) (target - jz_ip);
	memcpy(c->b + imm_pos, &delta, 4);
}

struct alloc_stats {
	void *ptrs[256];
	unsigned count;
	unsigned frees;
	unsigned bad_frees;
	unsigned alloc_fail_after;
};

static void *stats_alloc(void *user, uint32_t size)
{
	struct alloc_stats *s = user;
	if (s->alloc_fail_after && s->count >= s->alloc_fail_after) return NULL;
	void *p = low_alloc(size);
	if (!p) return NULL;
	if (s->count >= sizeof(s->ptrs) / sizeof(s->ptrs[0])) {
		low_free(p);
		return NULL;
	}
	s->ptrs[s->count++] = p;
	return p;
}

static void stats_free(void *user, void *ptr)
{
	struct alloc_stats *s = user;
	for (unsigned i = 0; i < s->count; i++) {
		if (s->ptrs[i] == ptr) {
			s->ptrs[i] = NULL;
			s->frees++;
			low_free(ptr);
			return;
		}
	}
	s->bad_frees++;
}

struct lookup_stats {
	int calls;
	char last[128];
	uint32_t base;
	const char *name;
};

static uint32_t fake_lookup(void *user, const char *name)
{
	struct lookup_stats *s = user;
	s->calls++;
	snprintf(s->last, sizeof(s->last), "%s", name);
	return s->name && !strcmp(s->name, name) ? s->base : 0;
}

static int run_default(Code *c, uint8_t **out, uint32_t *out_len)
{
	(void)c;
	struct tg_vm vm;
	if (tg_vm_init(&vm)) return -100;
	int rc = tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, out, out_len);
	tg_vm_destroy(&vm);
	return rc;
}

static void test_halt_and_specials(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;

	reset_input();
	init_code(&c);
	special(&c, TGVM_SPEC_BLOB_BASE);
	push(&c, 12);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(out == g_input);
	CHECK(len == 12);

	/* VM_EIP is the absolute address of the executing PUSH_SPECIAL instruction. */
	reset_input();
	init_code(&c);
	push(&c, 0x11111111u);
	write_top(&c, main_addr() + 0);
	uint32_t eip_ip = c.len;
	special(&c, TGVM_SPEC_VM_EIP);
	push(&c, 4);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(out == g_input + eip_ip);
	CHECK(len == 4);

	reset_input();
	init_code(&c);
	special(&c, TGVM_SPEC_BLOB_BASE);
	push(&c, 0);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(out == g_input);
	CHECK(len == 0);

	reset_input();
	init_code(&c);
	special(&c, 99);
	push(&c, 0);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	CHECK(out == NULL);
	CHECK(len == 0);
}

static void test_sp_special(void)
{
	struct alloc_stats stats;
	struct tg_vm vm;
	memset(&stats, 0, sizeof(stats));
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	CHECK(stats.count == 1);
	uint32_t stack_addr = (uint32_t) (uintptr_t) stats.ptrs[0];

	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	init_code(&c);
	/* Head pushes main_addr and 12; SP then reports its own stack cell (slot 2). */
	push(&c, main_addr());
	push(&c, 12);
	special(&c, TGVM_SPEC_SP);
	push(&c, main_addr() + 0x20);
	op(&c, TGVM_WRITE32); /* save SP address, leaving [main_addr, 12] for HALT */
	read32(&c, main_addr() + 0x20);
	op(&c, TGVM_READ32); /* read the word stored at the SP cell (the SP address itself) */
	push(&c, main_addr() + 0x24);
	op(&c, TGVM_WRITE32);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x20) == stack_addr + 2 * 4);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x24) == stack_addr + 2 * 4);
	CHECK(out == g_input + TEST_MAIN_OFF && len == 12);
	tg_vm_destroy(&vm);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 1);
}

static void test_push_add(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	init_code(&c);
	push(&c, 0xffffffffu);
	add(&c, 1);
	write_top(&c, main_addr() + 0);
	push(&c, 0x10);
	add(&c, 0xfffffff0u);
	write_top(&c, main_addr() + 4);
	push(&c, 0xdeadbeefu);
	add(&c, 0x12345678u);
	write_top(&c, main_addr() + 8);
	halt_blob(&c, 12);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 8) == 0xf0e21567u);

	reset_input();
	init_code(&c);
	op(&c, TGVM_PUSH_IMM32);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	op(&c, TGVM_ADD_IMM32);
	CHECK(run_default(&c, &out, &len) < 0);
}

static void mul_imm(Code *c, uint32_t v)
{
	op(c, TGVM_MUL_IMM32);
	imm(c, v);
}

static void sar_imm(Code *c, uint32_t v)
{
	op(c, TGVM_SAR_IMM32);
	imm(c, v);
}

static void test_arith_ops(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	init_code(&c);
	push(&c, 3);
	push(&c, 4);
	op(&c, TGVM_ADD);
	mul_imm(&c, 0x100);
	write_top(&c, main_addr() + 0);
	push(&c, 0xffffffffu);
	mul_imm(&c, 7);
	write_top(&c, main_addr() + 4);
	push(&c, 0xffffff9cu); /* -100 */
	sar_imm(&c, 3);
	write_top(&c, main_addr() + 8);
	push(&c, 0x80000000u);
	sar_imm(&c, 31);
	write_top(&c, main_addr() + 12);
	push(&c, 0x7fffffffu);
	sar_imm(&c, 0);
	write_top(&c, main_addr() + 16);
	push(&c, 0x12345678u);
	push(&c, 0x11111111u);
	op(&c, TGVM_ADD);
	write_top(&c, main_addr() + 20);
	halt_blob(&c, 24);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == 0x700u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0xfffffff9u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 8) == 0xfffffff3u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 12) == 0xffffffffu);
	CHECK(get32(g_input + TEST_MAIN_OFF + 16) == 0x7fffffffu);
	CHECK(get32(g_input + TEST_MAIN_OFF + 20) == 0x23456789u);

	/* ADD underflows with fewer than two operands. */
	reset_input();
	init_code(&c);
	push(&c, 1);
	op(&c, TGVM_ADD);
	CHECK(run_default(&c, &out, &len) < 0);

	/* SAR rejects shift counts >= 32. */
	reset_input();
	init_code(&c);
	push(&c, 1);
	sar_imm(&c, 32);
	CHECK(run_default(&c, &out, &len) < 0);

	/* Truncated MUL/SAR immediates fail. */
	reset_input();
	init_code(&c);
	op(&c, TGVM_MUL_IMM32);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	op(&c, TGVM_SAR_IMM32);
	CHECK(run_default(&c, &out, &len) < 0);
}

static void test_read_write_and_bounds(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	uint8_t pattern[16];
	for (int i = 0; i < 16; i++) pattern[i] = (uint8_t) (0x10 + i);
	reset_input();
	memcpy(g_input + TEST_MAIN_OFF + 1, pattern, sizeof(pattern));
	init_code(&c);
	read32(&c, main_addr() + 1);
	write_top(&c, main_addr() + 0x20);
	push(&c, 0xaabbccddu);
	write_top(&c, main_addr() + 0x24);
	halt_blob(&c, 0x30);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x20) == 0x13121110u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x24) == 0xaabbccddu);

	/* Crossing the input end must fail, and failed writes leave memory untouched. */
	reset_input();
	put32(g_input + TEST_INPUT_LEN - 4, 0x11223344u);
	init_code(&c);
	read32(&c, input_addr() + TEST_INPUT_LEN - 4);
	write_top(&c, main_addr() + 0);
	halt_blob(&c, 4);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF) == 0x11223344u);

	init_code(&c);
	op(&c, TGVM_READ32);
	/* stack empty -> underflow */
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, input_addr() - 4);
	op(&c, TGVM_READ32);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, input_addr() + TEST_INPUT_LEN - 3);
	op(&c, TGVM_READ32);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	memset(g_input + TEST_INPUT_LEN - 4, 0x5a, 4);
	init_code(&c);
	push(&c, 0xdeadbeefu);
	push(&c, input_addr() + TEST_INPUT_LEN - 3);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
	CHECK(memcmp(g_input + TEST_INPUT_LEN - 4, "\x5a\x5a\x5a\x5a", 4) == 0);

	reset_input();
	init_code(&c);
	push(&c, 0x12345678u);
	push(&c, 0x12345678u);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
}

static void test_heap_and_lifetime(void)
{
	struct alloc_stats stats;
	memset(&stats, 0, sizeof(stats));
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 0);
	CHECK(stats.count == 1);
	uint32_t stack_addr = (uint32_t) (uintptr_t) stats.ptrs[0];

	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	init_code(&c);
	push(&c, 16);
	push(&c, 0x80000001u);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0); /* save pinned heap pointer */
	read32(&c, main_addr() + 0);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 4); /* zeroed? */
	push(&c, 0x11223344u);
	read32(&c, main_addr() + 0);
	op(&c, TGVM_WRITE32);
	read32(&c, main_addr() + 0);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 8);
	/* Write inside stack region too (high stack slot). */
	push(&c, 0x55667788u);
	push(&c, stack_addr + 900 * 4);
	op(&c, TGVM_WRITE32);
	read32(&c, stack_addr + 900 * 4);
	write_top(&c, main_addr() + 12);
	/* Return the pinned heap block as the result. */
	read32(&c, main_addr() + 0);
	push(&c, 16);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(len == 16);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 8) == 0x11223344u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 12) == 0x55667788u);
	CHECK(out && get32(out) == 0x11223344u);
	CHECK(out != g_input);
	tg_vm_destroy(&vm);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 0);
	CHECK(vm.allocs == NULL);
	CHECK(vm.pinned == NULL);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 2); /* stack + one heap allocation */
	tg_vm_destroy(&vm);
	CHECK(stats.frees == 2);

	/* Failure after allocation still releases the per-run allocation before return. */
	memset(&stats, 0, sizeof(stats));
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	push(&c, 1);
	push(&c, 0x12345678u);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(vm.live_allocs == 0);
	CHECK(stats.frees == 1);
	tg_vm_destroy(&vm);
	CHECK(vm.live_allocs == 0);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 2);

	/* Zero-sized allocation and allocation failure are errors. */
	memset(&stats, 0, sizeof(stats));
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	reset_input();
	init_code(&c);
	push(&c, 0);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	tg_vm_destroy(&vm);
	memset(&stats, 0, sizeof(stats));
	stats.alloc_fail_after = 1; /* stack succeeds, heap allocation fails */
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	tg_vm_destroy(&vm);
	CHECK(stats.frees == 1);
}

static void test_tagged_pinned_lifetime(void)
{
	struct alloc_stats stats;
	memset(&stats, 0, sizeof(stats));
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	CHECK(stats.count == 1);

	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	uint32_t pinned_tag = 0x80000014u;
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, 10);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0); /* temporary allocation, positive tag */
	push(&c, 8);
	push(&c, pinned_tag);
	op(&c, TGVM_MALLOC); /* negative tag: pinned allocation */
	write_top(&c, main_addr() + 4);
	push(&c, 0x12345678u);
	read32(&c, main_addr() + 4);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(stats.frees == 1); /* only the temporary allocation */
	CHECK(stats.count == 3); /* stack + temp + pinned */
	uint32_t pinned_ptr = get32(g_input + TEST_MAIN_OFF + 4);
	CHECK(pinned_ptr != 0);

	/* A later run still sees the pinned allocation; its own temporary is freed. */
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, 10);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 12);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(stats.frees == 2);
	CHECK(stats.count == 4);

	/* Mallocing an already pinned tag reuses it without another allocation. */
	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, pinned_tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 8);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(stats.count == 4);
	CHECK(stats.frees == 2);
	CHECK(get32(g_input + TEST_MAIN_OFF + 8) == pinned_ptr);

	/* The same low bits with the high bit clear are a separate temporary tag. */
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, pinned_tag & 0x7fffffffu);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 16);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(get32(g_input + TEST_MAIN_OFF + 16) != pinned_ptr);
	CHECK(stats.frees == 3);

	reset_input();
	init_code(&c);
	push(&c, pinned_ptr);
	push(&c, 8);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(out == (uint8_t *) (uintptr_t) pinned_ptr && len == 8);
	CHECK(out && get32(out) == 0x12345678u);

	tg_vm_destroy(&vm);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 0);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 5); /* stack + 3 temps + 1 pinned */
}

static void test_tagged_pinned_reuse(void)
{
	struct alloc_stats stats;
	memset(&stats, 0, sizeof(stats));
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	CHECK(stats.count == 1);
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	uint32_t tag = 0x8000002au;

	/* Create pinned tag with two words. */
	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0);
	push(&c, 0x11223344u);
	read32(&c, main_addr() + 0);
	op(&c, TGVM_WRITE32);
	push(&c, 0x55667788u);
	read32(&c, main_addr() + 0);
	add(&c, 4);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	uint32_t ptr = get32(g_input + TEST_MAIN_OFF + 0);
	CHECK(ptr != 0 && vm.pinned_allocs == 1 && stats.count == 2 && stats.frees == 0);

	/* Same tag and size: same pointer, no allocation. */
	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 4);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == ptr);
	CHECK(stats.count == 2 && stats.frees == 0 && vm.pinned_allocs == 1);

	/* Shrink in place; bounds follow the requested length. */
	reset_input();
	init_code(&c);
	push(&c, 4);
	push(&c, tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 8);
	read32(&c, main_addr() + 8);
	push(&c, 5);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 8) == ptr);
	CHECK(stats.count == 2 && stats.frees == 0 && vm.pinned_allocs == 1);

	/* Grow back within capacity: same pointer, preserved first word, zeroed tail. */
	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 12);
	read32(&c, main_addr() + 12);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 20);
	read32(&c, main_addr() + 12);
	add(&c, 4);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 16);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 12) == ptr);
	CHECK(get32(g_input + TEST_MAIN_OFF + 20) == 0x11223344u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 16) == 0);
	CHECK(stats.count == 2 && stats.frees == 0);

	/* Growth beyond capacity reallocates the same tagged region and preserves its contents. */
	reset_input();
	init_code(&c);
	push(&c, 16);
	push(&c, tag);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 24);
	read32(&c, main_addr() + 24);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 28);
	read32(&c, main_addr() + 24);
	add(&c, 4);
	op(&c, TGVM_READ32);
	write_top(&c, main_addr() + 32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 24) != 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 28) == 0x11223344u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 32) == 0);
	CHECK(vm.pinned_allocs == 1);
	CHECK(stats.count == 3); /* stack + old allocation + grown allocation */
	CHECK(stats.frees == 1); /* old allocation freed during resize */
	CHECK(stats.bad_frees == 0);

	tg_vm_destroy(&vm);
	CHECK(vm.live_allocs == 0 && vm.pinned_allocs == 0);
	CHECK(stats.frees == 3);
}

static void test_heap_bounds(void)
{
	struct alloc_stats stats;
	memset(&stats, 0, sizeof(stats));
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	uint8_t *out = NULL;
	uint32_t len = 0;
	Code c;

	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0);
	/* Read 4 bytes at ptr+6 crosses allocation end -> failure. */
	read32(&c, main_addr() + 0);
	add(&c, 6);
	op(&c, TGVM_READ32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	tg_vm_destroy(&vm);
	CHECK(stats.frees == 2);
	CHECK(stats.bad_frees == 0);
}

static void test_stack_and_heap_halt_bounds(void)
{
	struct alloc_stats stats;
	struct tg_vm vm;
	uint8_t *out = NULL;
	uint32_t len = 0;
	Code c;

	memset(&stats, 0, sizeof(stats));
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	CHECK(stats.count == 1);
	uint32_t stack_addr = (uint32_t) (uintptr_t) stats.ptrs[0];
	uint32_t stack_end = stack_addr + TGVM_STACK_WORDS * 4u;

	/* Writes inside the stack region work at its start (away from the active top) and last word. */
	reset_input();
	init_code(&c);
	push(&c, 0x11223344u);
	push(&c, stack_addr + 32 * 4);
	op(&c, TGVM_WRITE32);
	push(&c, 0x55667788u);
	push(&c, stack_end - 4);
	op(&c, TGVM_WRITE32);
	read32(&c, stack_addr + 32 * 4);
	write_top(&c, main_addr() + 0);
	read32(&c, stack_end - 4);
	write_top(&c, main_addr() + 4);
	halt_blob(&c, 8);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == 0x11223344u);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0x55667788u);

	/* Crossing either end of the stack is rejected. */
	reset_input();
	init_code(&c);
	push(&c, stack_addr - 1);
	op(&c, TGVM_READ32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, stack_end - 3);
	op(&c, TGVM_READ32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, 0xdeadbeefu);
	push(&c, stack_end - 2);
	op(&c, TGVM_WRITE32);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);

	/* HALT with a zero-length result at the exact end of the stack is valid. */
	reset_input();
	init_code(&c);
	push(&c, stack_end);
	push(&c, 0);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(out == (uint8_t *) (uintptr_t) stack_end && len == 0);

	/* A HALT range crossing a heap allocation's end fails. */
	reset_input();
	init_code(&c);
	push(&c, 8);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0);
	read32(&c, main_addr() + 0);
	push(&c, 9);
	op(&c, TGVM_HALT);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(vm.live_allocs == 0); /* temporary allocation released after the failed run */
	tg_vm_destroy(&vm);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 2);
}

static void test_rep_mov(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	uint8_t expected[16];
	reset_input();
	for (int i = 0; i < 16; i++) g_input[TEST_MAIN_OFF + i] = (uint8_t) (0x30 + i);
	for (int i = 0; i < 8; i++) expected[i] = (uint8_t) (0x30 + i);
	init_code(&c);
	push(&c, main_addr());
	push(&c, main_addr() + 4);
	push(&c, 8);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 16);
	CHECK(run_default(&c, &out, &len) == 0);
	for (int i = 0; i < 8; i++) CHECK(g_input[TEST_MAIN_OFF + 4 + i] == expected[i]);

	/* Overlapping copies behave like memmove and preserve the original bytes. */
	reset_input();
	for (int i = 0; i < 16; i++) g_input[TEST_MAIN_OFF + i] = (uint8_t) (0x30 + i);
	init_code(&c);
	push(&c, main_addr());
	push(&c, main_addr() + 4);
	push(&c, 12);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) == 0);
	for (int i = 0; i < 4; i++) CHECK(g_input[TEST_MAIN_OFF + i] == (uint8_t) (0x30 + i));
	for (int i = 0; i < 12; i++)
		CHECK(g_input[TEST_MAIN_OFF + 4 + i] == (uint8_t) (0x30 + i));

	/* Zero-length copy is a no-op even with invalid addresses. */
	reset_input();
	init_code(&c);
	push(&c, 0xdeadbeefu);
	push(&c, 0x12345678u);
	push(&c, 0);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) == 0);

	/* Crossing a source/target boundary fails before changing either area. */
	reset_input();
	for (int i = 0; i < 8; i++) g_input[TEST_MAIN_OFF + 16 + i] = (uint8_t) (0x80 + i);
	init_code(&c);
	push(&c, input_addr() + TEST_INPUT_LEN - 4);
	push(&c, main_addr() + 16);
	push(&c, 8);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
	for (int i = 0; i < 8; i++) CHECK(g_input[TEST_MAIN_OFF + 16 + i] == (uint8_t) (0x80 + i));

	init_code(&c);
	push(&c, main_addr());
	push(&c, input_addr() + TEST_INPUT_LEN - 4);
	push(&c, 8);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	op(&c, TGVM_REP_MOV);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
}

static void test_jz_and_loops(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	uint32_t imm0, ip0;

	reset_input();
	init_code(&c);
	push(&c, 0);
	ip0 = jz_placeholder(&c, &imm0); /* pushes delta placeholder, then JZ */
	push(&c, 0x11111111u);
	write_top(&c, main_addr() + 0);
	uint32_t after0 = c.len;
	patch_jz(&c, imm0, ip0, after0);
	push(&c, 0x22222222u);
	write_top(&c, main_addr() + 4);
	halt_blob(&c, 8);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0x22222222u);

	reset_input();
	init_code(&c);
	push(&c, 0xffffffffu); /* nonzero falls through, but delta is still popped */
	ip0 = jz_placeholder(&c, &imm0);
	push(&c, 0x33333333u);
	write_top(&c, main_addr() + 0);
	uint32_t after1 = c.len;
	patch_jz(&c, imm0, ip0, after1);
	halt_blob(&c, 4);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF) == 0x33333333u);

	/* Counter loop with backward JZ; both condition and delta are popped each iteration. */
	reset_input();
	put32(g_input + TEST_MAIN_OFF + 0x20, 3);
	init_code(&c);
	uint32_t loop = c.len;
	read32(&c, main_addr() + 0x20);
	add(&c, 0xffffffffu);
	write_top(&c, main_addr() + 0x20);
	read32(&c, main_addr() + 0x20);
	uint32_t exit_imm;
	uint32_t jz_exit_ip = jz_placeholder(&c, &exit_imm);
	push(&c, 0);
	uint32_t back_imm;
	uint32_t jmp_back_ip = jz_placeholder(&c, &back_imm);
	uint32_t exit = c.len;
	patch_jz(&c, exit_imm, jz_exit_ip, exit);
	patch_jz(&c, back_imm, jmp_back_ip, loop);
	halt_blob(&c, 4);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x20) == 0);

	/* JZ target out of range, underflow, and exact code_len rejection. */
	reset_input();
	init_code(&c);
	push(&c, 0);
	push(&c, 100000);
	op(&c, TGVM_JZ);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, 0);
	push(&c, (uint32_t) -100000);
	op(&c, TGVM_JZ);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	push(&c, 0);
	op(&c, TGVM_JZ); /* only condition: delta pop consumes it, then condition underflows */
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	reset_input();
	init_code(&c);
	op(&c, TGVM_JZ); /* no values */
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);

	/* A nontaken branch ignores its delta, even if the target would be outside the code. */
	reset_input();
	init_code(&c);
	push(&c, 1);
	push(&c, 0x40000000u);
	op(&c, TGVM_JZ);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) == 0);

	/* Delta comes from the stack, so it can be read or computed at runtime. */
	reset_input();
	init_code(&c);
	push(&c, 0);
	read32(&c, main_addr() + 0x24);
	uint32_t dyn_jz_ip = c.len;
	op(&c, TGVM_JZ);
	push(&c, 0x11111111u);
	write_top(&c, main_addr() + 0);
	uint32_t dyn_target = c.len;
	push(&c, 0x22222222u);
	write_top(&c, main_addr() + 4);
	halt_blob(&c, 8);
	put32(g_input + TEST_MAIN_OFF + 0x24, dyn_target - dyn_jz_ip);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 4) == 0x22222222u);

	/* The target must be strictly inside [0, code_len): exact code_len is rejected.
	 * run_default passes the whole test input as the blob, so code_len is TEST_INPUT_LEN. */
	reset_input();
	init_code(&c);
	push(&c, 0);
	uint32_t exact_delta = TEST_INPUT_LEN - (c.len + 5); /* after PUSH_IMM32, JZ starts at +5 */
	push(&c, exact_delta);
	op(&c, TGVM_JZ);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
}

static void test_library_lookup(void)
{
	struct alloc_stats stats;
	struct lookup_stats lookup;
	memset(&stats, 0, sizeof(stats));
	memset(&lookup, 0, sizeof(lookup));
	lookup.base = 0x20300000u;
	lookup.name = "libtest.so";
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	vm.lib_lookup = fake_lookup;
	vm.lib_user = &lookup;

	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	strcpy((char *) g_input + TEST_MAIN_OFF + 0x100, "libtest.so");
	init_code(&c);
	push(&c, main_addr() + 0x100);
	op(&c, TGVM_LIB_BASE);
	write_top(&c, main_addr() + 0);
	halt_blob(&c, 4);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0) == lookup.base);
	CHECK(strcmp(lookup.last, "libtest.so") == 0);
	CHECK(lookup.calls == 1);

	/* Missing library -> 0 -> JZ error block -> HALT negative size. */
	memset(&lookup, 0, sizeof(lookup));
	reset_input();
	strcpy((char *) g_input + TEST_MAIN_OFF + 0x100, "libmissing.so");
	init_code(&c);
	push(&c, main_addr() + 0x100);
	op(&c, TGVM_LIB_BASE);
	uint32_t imm0, jz_ip = jz_placeholder(&c, &imm0);
	halt_blob(&c, 0);
	uint32_t error = c.len;
	push(&c, 0);
	push(&c, 0xffffffffu);
	op(&c, TGVM_HALT);
	patch_jz(&c, imm0, jz_ip, error);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(lookup.calls == 1);
	CHECK(out == NULL);
	CHECK(len == 0);

	/* Invalid or unterminated name is a VM error, not a lookup result. */
	reset_input();
	init_code(&c);
	push(&c, 0x12345678u);
	op(&c, TGVM_LIB_BASE);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);

	reset_input();
	memset(g_input + TEST_INPUT_LEN - 4, 'x', 4);
	init_code(&c);
	push(&c, input_addr() + TEST_INPUT_LEN - 4);
	op(&c, TGVM_LIB_BASE);
	halt_blob(&c, 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);

	/* A NUL-terminated name inside a MALLOC allocation works too. */
	memset(&lookup, 0, sizeof(lookup));
	lookup.base = 0x20400000u;
	lookup.name = "libheap.so";
	reset_input();
	strcpy((char *) g_input + TEST_MAIN_OFF + 0x100, "libheap.so");
	init_code(&c);
	push(&c, 16);
	push(&c, 1);
	op(&c, TGVM_MALLOC);
	write_top(&c, main_addr() + 0x10);
	push(&c, main_addr() + 0x100);
	read32(&c, main_addr() + 0x10);
	push(&c, 11);
	op(&c, TGVM_REP_MOV);
	read32(&c, main_addr() + 0x10);
	op(&c, TGVM_LIB_BASE);
	write_top(&c, main_addr() + 0x14);
	halt_blob(&c, 4);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF + 0x14) == lookup.base);
	CHECK(strcmp(lookup.last, "libheap.so") == 0);
	CHECK(vm.live_allocs == 0);

	/* Empty name is passed to the lookup and gets 0 if unknown. */
	memset(&lookup, 0, sizeof(lookup));
	reset_input();
	g_input[TEST_MAIN_OFF + 0x100] = 0;
	init_code(&c);
	push(&c, main_addr() + 0x100);
	op(&c, TGVM_LIB_BASE);
	write_top(&c, main_addr() + 0);
	halt_blob(&c, 4);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) == 0);
	CHECK(get32(g_input + TEST_MAIN_OFF) == 0);
	CHECK(lookup.calls == 1);
	CHECK(lookup.last[0] == '\0');

	tg_vm_destroy(&vm);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 2); /* stack + one heap allocation from this program */
}

static void test_stack_and_generic_errors(void)
{
	Code c;
	uint8_t *out = (uint8_t *) 0x1;
	uint32_t len = 123;

	reset_input();
	init_code(&c);
	for (int i = 0; i < TGVM_STACK_WORDS + 1; i++) push(&c, (uint32_t) i);
	halt_blob(&c, 0);
	CHECK(run_default(&c, &out, &len) < 0);
	CHECK(out == NULL);
	CHECK(len == 0);

	reset_input();
	init_code(&c);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, 1);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, main_addr());
	push(&c, 0);
	push(&c, 1);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, 0);
	push(&c, 0xffffffffu);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, 0);
	push(&c, 0x80000000u);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, input_addr() + TEST_INPUT_LEN);
	push(&c, 1);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, input_addr() + TEST_INPUT_LEN);
	push(&c, 0);
	op(&c, TGVM_HALT);
	CHECK(run_default(&c, &out, &len) == 0);
	CHECK(out == g_input + TEST_INPUT_LEN && len == 0);

	reset_input();
	init_code(&c);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	op(&c, 0xff);
	CHECK(run_default(&c, &out, &len) < 0);
	reset_input();
	init_code(&c);
	push(&c, 1);
	CHECK(run_default(&c, &out, &len) < 0);

	/* Underflow for each stack-consuming op. */
	const uint8_t consuming[] = {TGVM_ADD_IMM32, TGVM_MALLOC, TGVM_READ32,
	                             TGVM_WRITE32, TGVM_REP_MOV, TGVM_LIB_BASE};
	for (unsigned i = 0; i < sizeof(consuming); i++) {
		reset_input();
		init_code(&c);
		op(&c, consuming[i]);
		if (consuming[i] == TGVM_ADD_IMM32) imm(&c, 1);
		halt_blob(&c, 0);
		CHECK(run_default(&c, &out, &len) < 0);
	}
}

static void test_allocator_edges_and_container(void)
{
	/* tg_vm_init_ex rejects a broken hook pair. */
	struct tg_vm vm;
	memset(&vm, 0, sizeof(vm));
	CHECK(tg_vm_init_ex(&vm, stats_alloc, NULL, NULL) < 0);
	CHECK(tg_vm_init_ex(&vm, NULL, stats_free, NULL) < 0);
	CHECK(tg_vm_init_ex(NULL, NULL, NULL, NULL) < 0);

	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	reset_input();
	init_code(&c);
	halt_blob(&c, 7);

	uint8_t *inner = low_alloc(TEST_INPUT_LEN);
	uint8_t *container = low_alloc(TEST_INPUT_LEN);
	uint8_t *snapshot = low_alloc(TEST_INPUT_LEN);
	CHECK(inner != NULL && container != NULL && snapshot != NULL);
	uint32_t clen = c.len;
	uint32_t mlen = 7;
	uint32_t inner_len = 8 + clen + mlen;
	memcpy(inner + 8, g_input, clen);
	memset(inner + 8 + clen, 0x67, mlen);
	seal_payload(inner, clen);
	uint32_t total = build_sei_au(container, TEST_INPUT_LEN, NULL, 0, inner, inner_len);
	CHECK(total > 0);
	memcpy(snapshot, container, total);

	/* Wrong UUID: ignored and left untouched. */
	uint8_t fake[512];
	memcpy(fake, container, total);
	fake[4 + 1 + 1 + 1] ^= 0x01; /* mutate UUID byte after start code/NAL/type/size */
	uint32_t fake_len = total;
	memcpy(snapshot, fake, fake_len);
	uint32_t plen = 99;
	CHECK(tg_vm_find(fake, fake_len, &plen) == -1);
	CHECK(plen == 0);
	CHECK(memcmp(fake, snapshot, fake_len) == 0);

	/* CRC mismatch: ignored and left untouched (nothing mutates input). */
	memcpy(fake, container, total);
	uint32_t uuid_off = 4 + 1 + 1 + 1; /* 4-byte start + NAL hdr + type + size (size < 255) */
	fake[uuid_off + 16 + 8] ^= 0x5a;
	memcpy(snapshot, fake, total);
	CHECK(tg_vm_find(fake, total, &plen) == -1);
	CHECK(plen == 0);
	CHECK(memcmp(fake, snapshot, total) == 0);
	memcpy(fake, container, total);
	fake[uuid_off + 16] ^= 1; /* wrong stored CRC byte */
	memcpy(snapshot, fake, total);
	CHECK(tg_vm_find(fake, total, &plen) == -1);
	CHECK(memcmp(fake, snapshot, total) == 0);

	/* Find extracts the unsealed payload in place. */
	memcpy(snapshot, container, total);
	CHECK(tg_vm_find(container, total, &plen) == 0);
	CHECK(plen == inner_len);
	CHECK(get32(container + 4) == clen);
	CHECK(container[8 + clen] == 0x67); /* payload untouched */
	CHECK(memcmp(container + 8 + clen, inner + 8 + clen, mlen) == 0);
	CHECK(memcmp(container + 8, inner + 8, clen) != 0); /* code unsealed */
	CHECK(tg_vm_init(&vm) == 0);
	CHECK(tg_vm_unwrap(&vm, container, plen, &out, &len) == 1);
	CHECK(out == container);
	CHECK(len == mlen);
	tg_vm_destroy(&vm);

	/* Prefix find: a clear CSD NAL prefix is left untouched and payload compacted after it. */
	memcpy(inner + 8, g_input, clen);
	memset(inner + 8 + clen, 0x67, mlen);
	seal_payload(inner, clen);
	uint32_t pref = sizeof(k_csd_prefix);
	total = build_sei_au(container, TEST_INPUT_LEN, k_csd_prefix, pref, inner, inner_len);
	CHECK(total > 0);
	memcpy(snapshot, container, total);
	CHECK(tg_vm_find(container, total, &plen) == (int) pref);
	CHECK(plen == inner_len);
	CHECK(memcmp(container, k_csd_prefix, pref) == 0);
	CHECK(get32(container + pref + 4) == clen);
	uint32_t plen2 = 77;
	CHECK(tg_vm_find(container, 7, &plen2) == -1);
	CHECK(plen2 == 0);
	CHECK(tg_vm_init(&vm) == 0);
	CHECK(tg_vm_unwrap(&vm, container + pref, plen, &out, &len) == 1);
	CHECK(out == container + pref && len == mlen);
	tg_vm_destroy(&vm);

	/* Malformed payload code lengths are rejected by find and unwrap. */
	uint8_t *work = low_alloc(TEST_INPUT_LEN);
	CHECK(work != NULL);
	uint32_t bad_lens[] = {0, inner_len, inner_len + 1};
	for (unsigned i = 0; i < sizeof(bad_lens) / sizeof(bad_lens[0]); i++) {
		uint8_t in[64] = {0};
		put32(in + 0, 0);
		put32(in + 4, bad_lens[i]);
		uint32_t sn = build_sei_au(work, TEST_INPUT_LEN, NULL, 0, in, sizeof(in));
		CHECK(sn > 0);
		uint32_t wp = 0;
		CHECK(tg_vm_find(work, sn, &wp) == -1);
		CHECK(tg_vm_init(&vm) == 0);
		int urc = tg_vm_unwrap(&vm, in, sizeof(in), &out, &len);
		CHECK(bad_lens[i] == 0 ? urc == 0 : urc < 0);
		tg_vm_destroy(&vm);
	}

	/* Non-container AU passes through unchanged. */
	CHECK(tg_vm_init(&vm) == 0);
	memcpy(work, "\0\0\0\1\x65\x88", 6); /* IDR slice NAL */
	memcpy(snapshot, work, 6);
	CHECK(tg_vm_find(work, 6, &plen) == -1);
	CHECK(memcmp(work, snapshot, 6) == 0);
	uint8_t tiny[3] = {'T', 'G', 'V'};
	uint8_t *passthrough = NULL;
	uint32_t passlen = 0;
	CHECK(tg_vm_unwrap(&vm, tiny, sizeof(tiny), &passthrough, &passlen) == 0);
	CHECK(passthrough == tiny && passlen == sizeof(tiny));
	work[0] = 'X';
	CHECK(tg_vm_find(work, 6, &plen) == -1);
	tg_vm_destroy(&vm);
	low_free(work);
	low_free(inner);
	low_free(snapshot);
	low_free(container);
}

static void test_exec_arguments(void)
{
	struct tg_vm vm;
	CHECK(tg_vm_init(&vm) == 0);
	uint8_t *out = NULL;
	uint32_t len = 0;
	CHECK(tg_vm_exec(NULL, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, NULL, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, TEST_INPUT_LEN + 1, 0, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, TEST_INPUT_LEN, 0, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN + 1, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, g_input, TEST_INPUT_LEN, 1, TEST_INPUT_LEN, &out, &len) < 0);
	CHECK(tg_vm_exec(&vm, g_input, 0, 0, 0, &out, &len) < 0);
	CHECK(out == NULL && len == 0);
	tg_vm_destroy(&vm);
	struct tg_vm dead;
	memset(&dead, 0, sizeof(dead));
	CHECK(tg_vm_exec(&dead, g_input, TEST_INPUT_LEN, 0, TEST_INPUT_LEN, &out, &len) < 0);
}

static void test_container_heap_result_and_reuse(void)
{
	Code c;
	uint32_t clen = 0, payload_off = 8;
	for (int pass = 0; pass < 2; pass++) {
		reset_input();
		init_code(&c);
		push(&c, 4);
		push(&c, 0x80000007u);
		op(&c, TGVM_MALLOC);
		special(&c, TGVM_SPEC_BLOB_BASE);
		add(&c, payload_off);
		op(&c, TGVM_WRITE32); /* payload[0] = pinned heap pointer */
		push(&c, 0x11223344u);
		special(&c, TGVM_SPEC_BLOB_BASE);
		add(&c, payload_off);
		op(&c, TGVM_READ32);
		op(&c, TGVM_WRITE32); /* *heap = value */
		special(&c, TGVM_SPEC_BLOB_BASE);
		add(&c, payload_off);
		op(&c, TGVM_READ32);
		push(&c, 4);
		op(&c, TGVM_HALT);
		clen = c.len;
		payload_off = 8 + clen;
	}
	uint32_t mlen = 16;
	uint32_t inner_len = 8 + clen + mlen;
	uint8_t *inner = low_alloc(4096);
	uint8_t *container = low_alloc(4096);
	CHECK(inner != NULL && container != NULL);

	struct alloc_stats stats;
	memset(&stats, 0, sizeof(stats));
	struct tg_vm vm;
	CHECK(tg_vm_init_ex(&vm, stats_alloc, stats_free, &stats) == 0);
	uint8_t *out = NULL, *first_out = NULL;
	uint32_t len = 0, plen = 0;
	memcpy(inner + 8, g_input, clen);
	memset(inner + 8 + clen, 0, mlen);
	seal_payload(inner, clen);
	uint32_t total = build_sei_au(container, 4096, NULL, 0, inner, inner_len);
	CHECK(total > 0);
	CHECK(tg_vm_find(container, total, &plen) == 0);
	CHECK(plen == inner_len);
	CHECK(tg_vm_unwrap(&vm, container, plen, &out, &len) == 1);
	CHECK(len == 4 && out && get32(out) == 0x11223344u);
	first_out = out;
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);

	/* A second run with the same pinned tag reuses the allocation; no leak. */
	memcpy(inner + 8, g_input, clen);
	memset(inner + 8 + clen, 0, mlen);
	seal_payload(inner, clen);
	total = build_sei_au(container, 4096, NULL, 0, inner, inner_len);
	CHECK(total > 0);
	CHECK(tg_vm_find(container, total, &plen) == 0);
	CHECK(tg_vm_unwrap(&vm, container, plen, &out, &len) == 1);
	CHECK(len == 4 && out == first_out && get32(out) == 0x11223344u);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 1);
	tg_vm_destroy(&vm);
	CHECK(vm.live_allocs == 0);
	CHECK(vm.pinned_allocs == 0);
	CHECK(stats.bad_frees == 0);
	CHECK(stats.frees == 2); /* stack + one pinned program allocation */
	tg_vm_destroy(&vm);
	CHECK(stats.frees == 2);

	/* Short buffers are passed through unchanged. */
	CHECK(tg_vm_init(&vm) == 0);
	uint8_t tiny[3] = {'T', 'G', 'V'};
	uint8_t *passthrough = NULL;
	uint32_t passlen = 0;
	CHECK(tg_vm_unwrap(&vm, tiny, sizeof(tiny), &passthrough, &passlen) == 0);
	CHECK(passthrough == tiny && passlen == sizeof(tiny));
	tg_vm_destroy(&vm);
	low_free(inner);
	low_free(container);
}

static int run_with(struct tg_vm *vm, Code *c, uint8_t **out, uint32_t *len)
{
	return tg_vm_exec(vm, g_input, TEST_INPUT_LEN, 0, c->len, out, len);
}

static void make_alloc_prog(Code *c, uint32_t size, uint32_t tag)
{
	reset_input();
	init_code(c);
	push(c, size);
	push(c, tag);
	op(c, TGVM_MALLOC);
	push(c, 0);
	op(c, TGVM_HALT);
}

static void test_resource_limits(void)
{
	Code c;
	uint8_t *out = NULL;
	uint32_t len = 0;
	struct tg_vm vm;
	CHECK(tg_vm_init(&vm) == 0);
	CHECK(vm.max_steps == TGVM_DEFAULT_MAX_STEPS);
	CHECK(vm.max_heap_bytes == TGVM_DEFAULT_MAX_HEAP_BYTES);
	CHECK(vm.max_allocs == TGVM_DEFAULT_MAX_ALLOCS);
	CHECK(vm.steps_used == 0 && vm.heap_bytes == 0);

	/* Infinite loop hits the instruction budget instead of hanging. */
	reset_input();
	init_code(&c);
	uint32_t loop = c.len;
	push(&c, 0);
	uint32_t imm_pos = 0;
	uint32_t jz_ip = jz_placeholder(&c, &imm_pos);
	patch_jz(&c, imm_pos, jz_ip, loop);
	vm.max_steps = 100;
	CHECK(run_with(&vm, &c, &out, &len) < 0);
	CHECK(vm.steps_used == 100);

	/* Budget edge: the HALT program is exactly 3 instructions. */
	reset_input();
	init_code(&c);
	halt_blob(&c, 0);
	vm.max_steps = 3;
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.steps_used == 3);
	vm.max_steps = 2;
	CHECK(run_with(&vm, &c, &out, &len) < 0);
	CHECK(vm.steps_used == 2);
	vm.max_steps = 0; /* explicit unlimited */
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.steps_used == 3);
	vm.max_steps = TGVM_DEFAULT_MAX_STEPS;

	/* Heap byte quota rejects a new allocation; nothing is counted on failure. */
	make_alloc_prog(&c, 101, 0x80000001u);
	vm.max_heap_bytes = 100;
	CHECK(run_with(&vm, &c, &out, &len) < 0);
	CHECK(vm.heap_bytes == 0 && vm.pinned_allocs == 0 && vm.live_allocs == 0);

	/* Pinned allocation persists; shrink/grow within capacity and quota growth work. */
	make_alloc_prog(&c, 100, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.heap_bytes == 100 && vm.pinned_allocs == 1 && vm.live_allocs == 0);
	make_alloc_prog(&c, 50, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.heap_bytes == 100 && vm.pinned_allocs == 1);
	make_alloc_prog(&c, 150, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) < 0); /* grow beyond byte quota */
	CHECK(vm.heap_bytes == 100 && vm.pinned_allocs == 1);
	make_alloc_prog(&c, 100, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	vm.max_heap_bytes = 150;
	make_alloc_prog(&c, 150, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.heap_bytes == 150 && vm.pinned_allocs == 1);
	tg_vm_destroy(&vm);

	/* Allocation-count quota counts both live per-run and pinned allocations. */
	CHECK(tg_vm_init(&vm) == 0);
	vm.max_allocs = 2;
	make_alloc_prog(&c, 1, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	make_alloc_prog(&c, 1, 0x80000002u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.pinned_allocs == 2 && vm.heap_bytes == 2);
	make_alloc_prog(&c, 1, 0x80000003u);
	CHECK(run_with(&vm, &c, &out, &len) < 0);
	CHECK(vm.pinned_allocs == 2 && vm.heap_bytes == 2);
	/* Resizing an existing tag does not consume another allocation slot. */
	make_alloc_prog(&c, 2, 0x80000001u);
	CHECK(run_with(&vm, &c, &out, &len) == 0);
	CHECK(vm.pinned_allocs == 2 && vm.heap_bytes == 3);
	tg_vm_destroy(&vm);
	CHECK(vm.heap_bytes == 0 && vm.pinned_allocs == 0 && vm.live_allocs == 0);

	/* Per-run allocations are freed after each run, so repeated runs pass quota. */
	CHECK(tg_vm_init(&vm) == 0);
	vm.max_allocs = 1;
	vm.max_heap_bytes = 16;
	for (int i = 0; i < 2; i++) {
		make_alloc_prog(&c, 16, 0x00000001u);
		CHECK(run_with(&vm, &c, &out, &len) == 0);
		CHECK(vm.live_allocs == 0 && vm.heap_bytes == 0);
	}
	/* Two simultaneous per-run tags exceed the count quota. */
	reset_input();
	init_code(&c);
	push(&c, 1); push(&c, 1); op(&c, TGVM_MALLOC); /* [addr1] */
	push(&c, 1); push(&c, 2); op(&c, TGVM_MALLOC); /* [addr1,addr2] */
	push(&c, 0); op(&c, TGVM_HALT);
	CHECK(run_with(&vm, &c, &out, &len) < 0);
	CHECK(vm.live_allocs == 0 && vm.heap_bytes == 0);
	tg_vm_destroy(&vm);
}

int main(void)
{
	g_input = low_alloc(TEST_INPUT_LEN);
	if (!g_input) {
		fprintf(stderr, "cannot allocate test input\n");
		return 2;
	}
	test_halt_and_specials();
	test_sp_special();
	test_push_add();
	test_arith_ops();
	test_read_write_and_bounds();
	test_heap_and_lifetime();
	test_tagged_pinned_lifetime();
	test_tagged_pinned_reuse();
	test_heap_bounds();
	test_stack_and_heap_halt_bounds();
	test_rep_mov();
	test_jz_and_loops();
	test_library_lookup();
	test_stack_and_generic_errors();
	test_allocator_edges_and_container();
	test_container_heap_result_and_reuse();
	test_exec_arguments();
	test_resource_limits();
	low_free(g_input);
	if (g_failures) {
		fprintf(stderr, "tgvm tests: %d failure(s)\n", g_failures);
		return 1;
	}
	printf("tgvm tests: OK\n");
	return 0;
}
